#include "core/remote_server.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <regex>

#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMetaObject>
#include <QNetworkInterface>
#include <QPointer>
#include <QRandomGenerator>
#include <QRunnable>
#include <QTcpSocket>
#include <QThreadPool>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>

#include "core/fs_utf8.hpp"
#include "core/lrc_parser.hpp"
#include "core/metadata.hpp"

namespace monoflac {

namespace {

constexpr qint64 kMaxRequestBytes = 256 * 1024;
constexpr qint64 kStreamChunkBytes = 64 * 1024;
constexpr int kClientIdleTimeoutMs = 15000;
constexpr qint64 kAuthWindowMs = 60000;
constexpr qint64 kAuthBlockMs = 30000;
constexpr int kMaxAuthFailures = 10;

QString decodedQueryValue(const QUrlQuery& query, const QString& key) {
    QString raw = query.queryItemValue(key, QUrl::FullyEncoded);
    raw.replace(QLatin1Char('+'), QStringLiteral("%20"));
    return QUrl::fromPercentEncoding(raw.toUtf8());
}

bool constantTimeEquals(const std::string& a, const std::string& b) {
    if (a.size() != b.size()) return false;
    unsigned char diff = 0;
    for (size_t i = 0; i < a.size(); ++i) {
        diff |= static_cast<unsigned char>(a[i] ^ b[i]);
    }
    return diff == 0;
}

std::string trimCopy(std::string s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.erase(s.begin());
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
    return s;
}

std::string stripTrailingSlash(std::string s) {
    s = trimCopy(std::move(s));
    while (!s.empty() && s.back() == '/') s.pop_back();
    return s;
}

bool isPrivateLanIpv4(quint32 ipv4) {
    // 10.0.0.0/8, 172.16.0.0/12, 192.168.0.0/16
    if ((ipv4 & 0xFF000000U) == 0x0A000000U) return true;
    if ((ipv4 & 0xFFF00000U) == 0xAC100000U) return true;
    if ((ipv4 & 0xFFFF0000U) == 0xC0A80000U) return true;
    return false;
}

QByteArray guessAudioMime(const std::string& path) {
    std::string ext = pathToUtf8(utf8Path(path).extension());
    std::transform(ext.begin(), ext.end(), ext.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (ext == ".flac") return "audio/flac";
    if (ext == ".wav") return "audio/wav";
    if (ext == ".mp3") return "audio/mpeg";
    if (ext == ".ogg" || ext == ".oga") return "audio/ogg";
    if (ext == ".opus") return "audio/opus";
    if (ext == ".m4a" || ext == ".mp4" || ext == ".alac") return "audio/mp4";
    if (ext == ".aac") return "audio/aac";
    if (ext == ".ac3") return "audio/ac3";
    if (ext == ".ec3" || ext == ".eac3") return "audio/eac3";
    if (ext == ".mka") return "audio/x-matroska";
    if (ext == ".thd" || ext == ".mlp") return "audio/vnd.dolby.mlp";
    return "application/octet-stream";
}

QByteArray guessImageMime(const std::vector<uint8_t>& bytes) {
    if (bytes.size() >= 8 && bytes[0] == 0x89 && bytes[1] == 0x50 && bytes[2] == 0x4E && bytes[3] == 0x47) {
        return "image/png";
    }
    if (bytes.size() >= 12 && bytes[0] == 'R' && bytes[1] == 'I' && bytes[2] == 'F' && bytes[3] == 'F' &&
        bytes[8] == 'W' && bytes[9] == 'E' && bytes[10] == 'B' && bytes[11] == 'P') {
        return "image/webp";
    }
    if (bytes.size() >= 4 && bytes[0] == 'G' && bytes[1] == 'I' && bytes[2] == 'F') {
        return "image/gif";
    }
    return "image/jpeg";
}

QByteArray makeCorsHeaders() {
    return "Access-Control-Allow-Origin: *\r\n"
           "Access-Control-Allow-Headers: Authorization, Content-Type, Range\r\n"
           "Access-Control-Allow-Methods: GET, POST, HEAD, OPTIONS\r\n"
           "Access-Control-Expose-Headers: Content-Range, Content-Length, Accept-Ranges\r\n";
}

bool parseByteRange(const QByteArray& header, qint64 total_size, qint64& out_start, qint64& out_end) {
    if (total_size <= 0 || !header.startsWith("bytes=")) return false;
    QByteArray spec = header.mid(6).trimmed();
    int comma = spec.indexOf(',');
    if (comma >= 0) spec = spec.left(comma).trimmed();
    int dash = spec.indexOf('-');
    if (dash < 0) return false;

    QByteArray s_start = spec.left(dash).trimmed();
    QByteArray s_end = spec.mid(dash + 1).trimmed();

    bool ok1 = false, ok2 = false;
    if (s_start.isEmpty()) {
        qint64 suffix = s_end.toLongLong(&ok2);
        if (!ok2 || suffix <= 0) return false;
        out_start = std::max<qint64>(0, total_size - suffix);
        out_end = total_size - 1;
        return true;
    }

    qint64 start = s_start.toLongLong(&ok1);
    if (!ok1 || start < 0 || start >= total_size) return false;

    qint64 end = total_size - 1;
    if (!s_end.isEmpty()) {
        end = s_end.toLongLong(&ok2);
        if (!ok2 || end < start) return false;
        end = std::min(end, total_size - 1);
    }
    out_start = start;
    out_end = end;
    return true;
}

}  // namespace

struct RemoteServer::ClientConn {
    QTcpSocket* sock = nullptr;
    QTimer* idle_timer = nullptr;
    QByteArray buffer;
    bool handled = false;
};

RemoteServer::RemoteServer(PlaylistStore* store, QObject* parent)
    : QObject(parent), store_(store), async_state_(std::make_shared<AsyncState>()) {
    async_state_->target = this;
    connect(&server_, &QTcpServer::newConnection, this, &RemoteServer::onNewConnection);
}

RemoteServer::~RemoteServer() {
    if (async_state_) {
        async_state_->alive.store(false, std::memory_order_release);
        std::lock_guard<std::mutex> lock(async_state_->invoke_mutex);
        async_state_->target = nullptr;
    }
    stopQuickTunnel(true);
    stop();
}

void RemoteServer::setCallbacks(RemoteCallbacks callbacks) {
    callbacks_ = std::move(callbacks);
}

void RemoteServer::setToken(const std::string& token) {
    token_ = trimCopy(token);
}

void RemoteServer::setCustomTunnelUrl(const std::string& url) {
    custom_tunnel_url_ = stripTrailingSlash(url);
}

std::string RemoteServer::activeTunnelUrl() const {
    if (!custom_tunnel_url_.empty()) return custom_tunnel_url_;
    return quick_tunnel_url_;
}

bool RemoteServer::isQuickTunnelRunning() const {
    return tunnel_proc_ && tunnel_proc_->state() != QProcess::NotRunning;
}

bool RemoteServer::start(quint16 port) {
    if (server_.isListening() && server_.serverPort() == port) {
        return true;
    }
    stop();
    if (token_.empty()) {
        token_ = generateToken(12);
    }
    if (!server_.listen(QHostAddress::AnyIPv4, port)) {
        emit runningChanged(false, 0);
        return false;
    }
    emit runningChanged(true, server_.serverPort());
    return true;
}

void RemoteServer::stop() {
    if (server_.isListening()) {
        server_.close();
        emit runningChanged(false, 0);
    }
}

bool RemoteServer::startQuickTunnel() {
    if (isQuickTunnelRunning()) return true;
    if (!server_.isListening()) {
        emit tunnelStateChanged(false, QString(), QStringLiteral("Start Remote Server first"));
        return false;
    }

    stopQuickTunnel();
    quick_tunnel_url_.clear();

    auto* proc = new QProcess(this);
    proc->setProcessChannelMode(QProcess::MergedChannels);
    tunnel_proc_ = proc;

    const QString local_url = QStringLiteral("http://127.0.0.1:%1").arg(server_.serverPort());
    connect(proc, &QProcess::readyReadStandardOutput, this, [this, proc]() {
        const QByteArray data = proc->readAllStandardOutput();
        const std::string text = data.toStdString();
        const std::string url = extractCloudflareTunnelUrl(text);
        if (!url.empty() && url != quick_tunnel_url_) {
            quick_tunnel_url_ = url;
            emit tunnelStateChanged(true, QString::fromStdString(quick_tunnel_url_),
                                    QStringLiteral("Tunnel active"));
        }
    });
    connect(proc, &QProcess::errorOccurred, this, [this, proc](QProcess::ProcessError err) {
        if (proc != tunnel_proc_) return;
        QString msg = (err == QProcess::FailedToStart)
            ? QStringLiteral("cloudflared not installed")
            : QStringLiteral("Tunnel error");
        quick_tunnel_url_.clear();
        emit tunnelStateChanged(false, QString(), msg);
    });
    connect(proc, qOverload<int, QProcess::ExitStatus>(&QProcess::finished),
            this, [this, proc](int, QProcess::ExitStatus) {
        if (proc == tunnel_proc_) {
            quick_tunnel_url_.clear();
            tunnel_proc_ = nullptr;
            emit tunnelStateChanged(false, QString(), QStringLiteral("Stopped"));
        }
        proc->deleteLater();
    });

    emit tunnelStateChanged(true, QString(), QStringLiteral("Starting cloudflared..."));
    proc->start(QStringLiteral("cloudflared"),
                {QStringLiteral("tunnel"),
                 QStringLiteral("--no-autoupdate"),
                 QStringLiteral("--url"),
                 local_url});
    return true;
}

void RemoteServer::stopQuickTunnel(bool synchronous) {
    if (!tunnel_proc_) return;
    QProcess* proc = tunnel_proc_;
    tunnel_proc_ = nullptr;
    quick_tunnel_url_.clear();
    proc->disconnect(this);
    if (proc->state() != QProcess::NotRunning) {
        proc->terminate();
        if (synchronous) {
            if (!proc->waitForFinished(1000)) {
                proc->kill();
                proc->waitForFinished(500);
            }
            proc->deleteLater();
        } else {
            connect(proc, qOverload<int, QProcess::ExitStatus>(&QProcess::finished),
                    proc, [proc](int, QProcess::ExitStatus) { proc->deleteLater(); });
            QTimer::singleShot(1000, proc, [proc]() {
                if (proc->state() != QProcess::NotRunning) {
                    proc->kill();
                }
            });
        }
    } else {
        proc->deleteLater();
    }
    emit tunnelStateChanged(false, QString(), QStringLiteral("Stopped"));
}

bool RemoteServer::isTailscaleIpv4(const std::string& ip) {
    QHostAddress addr(QString::fromStdString(ip));
    if (addr.protocol() != QAbstractSocket::IPv4Protocol) return false;
    const quint32 v = addr.toIPv4Address();
    // CGNAT range used by Tailscale: 100.64.0.0/10
    return (v & 0xFFC00000U) == 0x64400000U;
}

std::string RemoteServer::detectLanIp() {
    std::string fallback;
    for (const QNetworkInterface& iface : QNetworkInterface::allInterfaces()) {
        const auto flags = iface.flags();
        if (!flags.testFlag(QNetworkInterface::IsUp) ||
            !flags.testFlag(QNetworkInterface::IsRunning) ||
            flags.testFlag(QNetworkInterface::IsLoopBack)) {
            continue;
        }
        for (const QNetworkAddressEntry& entry : iface.addressEntries()) {
            const QHostAddress ip = entry.ip();
            if (ip.protocol() != QAbstractSocket::IPv4Protocol) continue;
            const std::string s = ip.toString().toStdString();
            if (isTailscaleIpv4(s)) continue;
            if (isPrivateLanIpv4(ip.toIPv4Address())) return s;
            if (fallback.empty()) fallback = s;
        }
    }
    return fallback;
}

std::string RemoteServer::detectTailscaleIp() {
    for (const QNetworkInterface& iface : QNetworkInterface::allInterfaces()) {
        const auto flags = iface.flags();
        if (!flags.testFlag(QNetworkInterface::IsUp) ||
            !flags.testFlag(QNetworkInterface::IsRunning) ||
            flags.testFlag(QNetworkInterface::IsLoopBack)) {
            continue;
        }
        for (const QNetworkAddressEntry& entry : iface.addressEntries()) {
            const QHostAddress ip = entry.ip();
            if (ip.protocol() != QAbstractSocket::IPv4Protocol) continue;
            const std::string s = ip.toString().toStdString();
            if (isTailscaleIpv4(s)) return s;
        }
    }
    return {};
}

std::string RemoteServer::extractCloudflareTunnelUrl(const std::string& log_line) {
    static const std::regex kPattern(R"(https://[A-Za-z0-9-]+\.trycloudflare\.com)");
    std::smatch m;
    if (std::regex_search(log_line, m, kPattern)) {
        return m[0].str();
    }
    return {};
}

std::string RemoteServer::generateToken(int length) {
    static const char kChars[] = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";
    constexpr quint32 kCount = sizeof(kChars) - 1;
    std::string out;
    out.reserve(static_cast<size_t>(std::max(8, length)));
    auto* rng = QRandomGenerator::system();
    for (int i = 0; i < std::max(8, length); ++i) {
        out.push_back(kChars[rng->bounded(kCount)]);
    }
    return out;
}

std::string RemoteServer::buildPairingUri(
    const std::string& lan_url,
    const std::string& tailscale_url,
    const std::string& tunnel_url,
    const std::string& token) {
    QUrl url;
    url.setScheme(QStringLiteral("monoflac"));
    url.setHost(QStringLiteral("pair"));
    QUrlQuery q;
    if (!lan_url.empty()) q.addQueryItem(QStringLiteral("lan"), QString::fromStdString(stripTrailingSlash(lan_url)));
    if (!tailscale_url.empty()) q.addQueryItem(QStringLiteral("ts"), QString::fromStdString(stripTrailingSlash(tailscale_url)));
    if (!tunnel_url.empty()) q.addQueryItem(QStringLiteral("tunnel"), QString::fromStdString(stripTrailingSlash(tunnel_url)));
    if (!token.empty()) q.addQueryItem(QStringLiteral("token"), QString::fromStdString(token));
    url.setQuery(q);
    return url.toEncoded().toStdString();
}

void RemoteServer::onNewConnection() {
    while (QTcpSocket* sock = server_.nextPendingConnection()) {
        auto* timer = new QTimer(sock);
        timer->setSingleShot(true);
        auto* conn = new ClientConn{sock, timer, {}, false};
        connect(timer, &QTimer::timeout, sock, [sock, conn]() {
            if (!conn->handled) {
                conn->handled = true;
                sock->abort();
            }
        });
        timer->start(kClientIdleTimeoutMs);
        connect(sock, &QTcpSocket::disconnected, sock, [sock, conn]() {
            delete conn;
            sock->deleteLater();
        });
        connect(sock, &QTcpSocket::readyRead, this, [this, conn]() {
            if (conn->handled) return;
            conn->buffer.append(conn->sock->readAll());
            if (conn->buffer.size() > kMaxRequestBytes) {
                conn->handled = true;
                if (conn->idle_timer) conn->idle_timer->stop();
                sendJson(conn->sock, 413, "Payload Too Large", "{\"error\":\"payload_too_large\"}");
                return;
            }
            const int header_end = conn->buffer.indexOf("\r\n\r\n");
            if (header_end < 0) return;

            int content_length = 0;
            const QList<QByteArray> lines = conn->buffer.left(header_end).split('\n');
            for (int i = 1; i < lines.size(); ++i) {
                const QByteArray line = lines[i].trimmed();
                if (line.toLower().startsWith("content-length:")) {
                    content_length = std::max(0, line.mid(15).trimmed().toInt());
                    break;
                }
            }
            if (conn->buffer.size() < header_end + 4 + content_length) return;
            conn->handled = true;
            if (conn->idle_timer) conn->idle_timer->stop();
            handleHttpRequest(conn);
        });
    }
}

bool RemoteServer::isPeerRateLimited(const std::string& peer_ip, qint64 now_ms) {
    auto it = auth_failures_.find(peer_ip);
    if (it == auth_failures_.end()) return false;
    if (it->second.blocked_until_ms > now_ms) return true;
    if (it->second.blocked_until_ms > 0 && it->second.blocked_until_ms <= now_ms) {
        auth_failures_.erase(it);
    }
    return false;
}

void RemoteServer::recordAuthFailure(const std::string& peer_ip, qint64 now_ms) {
    if (auth_failures_.size() > 256) {
        for (auto it = auth_failures_.begin(); it != auth_failures_.end();) {
            const bool expired_window = (now_ms - it->second.window_start_ms > kAuthWindowMs);
            const bool expired_block = (it->second.blocked_until_ms <= now_ms);
            if (expired_window && expired_block) {
                it = auth_failures_.erase(it);
            } else {
                ++it;
            }
        }
    }
    auto& st = auth_failures_[peer_ip];
    if (st.window_start_ms == 0 || now_ms - st.window_start_ms > kAuthWindowMs) {
        st.window_start_ms = now_ms;
        st.count = 0;
        st.blocked_until_ms = 0;
    }
    st.count += 1;
    if (st.count >= kMaxAuthFailures) {
        st.blocked_until_ms = now_ms + kAuthBlockMs;
    }
}

void RemoteServer::clearAuthFailure(const std::string& peer_ip) {
    auth_failures_.erase(peer_ip);
}

bool RemoteServer::isAuthorized(const QByteArray& auth_header, const QString& query_token) const {
    if (token_.empty()) return true;
    std::string supplied;
    if (auth_header.toLower().startsWith("bearer ")) {
        supplied = trimCopy(auth_header.mid(7).toStdString());
    } else if (!query_token.isEmpty()) {
        supplied = trimCopy(query_token.toStdString());
    }
    if (supplied.empty()) return false;
    return constantTimeEquals(token_, supplied);
}

void RemoteServer::sendJson(QTcpSocket* sock, int status_code, const QByteArray& reason,
                            const QByteArray& body, bool head_only) {
    sendBytes(sock, status_code, reason, "application/json; charset=utf-8", body, {}, head_only);
}

void RemoteServer::sendBytes(QTcpSocket* sock, int status_code, const QByteArray& reason,
                             const QByteArray& content_type, const QByteArray& body,
                             const QByteArray& extra_headers, bool head_only) {
    if (!sock || sock->state() != QAbstractSocket::ConnectedState) return;
    QByteArray resp;
    resp.reserve(body.size() + 256);
    resp += "HTTP/1.1 " + QByteArray::number(status_code) + " " + reason + "\r\n";
    resp += "Content-Type: " + content_type + "\r\n";
    resp += "Content-Length: " + QByteArray::number(body.size()) + "\r\n";
    resp += makeCorsHeaders();
    if (!extra_headers.isEmpty()) resp += extra_headers;
    resp += "Connection: close\r\n\r\n";
    if (!head_only) resp += body;
    sock->write(resp);
    sock->disconnectFromHost();
}

QByteArray RemoteServer::buildStateJson() const {
    RemotePlaybackSnapshot snap;
    if (callbacks_.get_snapshot) {
        snap = callbacks_.get_snapshot();
    }
    QJsonObject root;
    root["state"] = QString::fromStdString(snap.state);
    root["playlist"] = QString::fromStdString(snap.playlist);
    root["track_index"] = snap.track_index;
    root["position"] = snap.position;
    root["duration"] = snap.duration;
    root["volume"] = snap.volume;
    root["play_mode"] = snap.play_mode;
    root["shuffle"] = snap.shuffle;
    root["eq_enabled"] = snap.eq_enabled;
    root["spatial_enabled"] = snap.spatial_enabled;
    root["eq_preset"] = QString::fromStdString(snap.eq_preset);
    root["pc_muted"] = snap.pc_muted;
    root["output_label"] = QString::fromStdString(snap.output_label);
    root["playlist_revision"] = static_cast<qint64>(snap.playlist_revision);

    QJsonObject tr;
    tr["title"] = QString::fromStdString(snap.track.title);
    tr["artist"] = QString::fromStdString(snap.track.artist);
    tr["album"] = QString::fromStdString(snap.track.album);
    tr["year"] = QString::fromStdString(snap.track.year);
    tr["codec"] = QString::fromStdString(snap.track.codec);
    tr["sample_rate"] = snap.track.sample_rate;
    tr["bit_depth"] = snap.track.bit_depth;
    tr["channels"] = snap.track.channels;
    tr["bitrate"] = static_cast<double>(snap.track.bitrate);
    tr["file_size"] = static_cast<double>(snap.track.file_size);
    tr["duration"] = snap.track.duration;
    tr["is_atmos"] = snap.track.is_atmos;
    tr["spec"] = QString::fromStdString(snap.track.formatSpec());
    root["track"] = tr;

    return QJsonDocument(root).toJson(QJsonDocument::Compact);
}

void RemoteServer::handleHttpRequest(ClientConn* conn) {
    QTcpSocket* sock = conn->sock;
    const int header_end = conn->buffer.indexOf("\r\n\r\n");
    const QByteArray header_block = conn->buffer.left(header_end);
    const QByteArray body = conn->buffer.mid(header_end + 4);
    const QList<QByteArray> lines = header_block.split('\n');
    if (lines.isEmpty()) {
        sendJson(sock, 400, "Bad Request", "{\"error\":\"bad_request\"}");
        return;
    }

    const QList<QByteArray> req_parts = lines[0].trimmed().split(' ');
    if (req_parts.size() < 2) {
        sendJson(sock, 400, "Bad Request", "{\"error\":\"bad_request\"}");
        return;
    }

    const QByteArray method = req_parts[0].toUpper();
    const bool head_only = (method == "HEAD");
    const QUrl url = QUrl::fromEncoded(req_parts[1]);
    const std::string path = url.path().toStdString();
    const QUrlQuery query(url);

    QByteArray auth_header;
    QByteArray range_header;
    for (int i = 1; i < lines.size(); ++i) {
        const QByteArray line = lines[i].trimmed();
        const int colon = line.indexOf(':');
        if (colon <= 0) continue;
        const QByteArray key = line.left(colon).trimmed().toLower();
        const QByteArray val = line.mid(colon + 1).trimmed();
        if (key == "authorization") auth_header = val;
        else if (key == "range") range_header = val;
    }

    if (method == "OPTIONS") {
        sendBytes(sock, 204, "No Content", "text/plain", {}, {}, true);
        return;
    }

    if ((method == "GET" || head_only) && path == "/api/ping") {
        sendJson(sock, 200, "OK", "{\"ok\":true,\"app\":\"MonoFLAC\",\"version\":\"1.2.0\"}", head_only);
        return;
    }

    if (path.rfind("/api/", 0) == 0) {
        const std::string peer_ip = sock->peerAddress().toString().toStdString();
        const qint64 now_ms = QDateTime::currentMSecsSinceEpoch();
        if (!isAuthorized(auth_header, decodedQueryValue(query, QStringLiteral("token")))) {
            if (isPeerRateLimited(peer_ip, now_ms)) {
                sendJson(sock, 429, "Too Many Requests", "{\"error\":\"too_many_requests\"}", head_only);
                return;
            }
            recordAuthFailure(peer_ip, now_ms);
            sendJson(sock, 401, "Unauthorized", "{\"error\":\"unauthorized\"}", head_only);
            return;
        }
        clearAuthFailure(peer_ip);
    }

    if ((method == "GET" || head_only) && path == "/api/state") {
        sendJson(sock, 200, "OK", buildStateJson(), head_only);
        return;
    }

    if ((method == "GET" || head_only) && path == "/api/playlists") {
        QJsonObject root;
        QJsonArray arr;
        if (store_) {
            root["active"] = QString::fromStdString(store_->activePlaylistName());
            for (const auto& name : store_->playlistNames()) {
                QJsonObject p;
                p["name"] = QString::fromStdString(name);
                p["count"] = static_cast<int>(store_->tracks(name).size());
                arr.append(p);
            }
        }
        root["playlists"] = arr;
        root["revision"] = store_ ? static_cast<qint64>(store_->revision()) : 0;
        sendJson(sock, 200, "OK", QJsonDocument(root).toJson(QJsonDocument::Compact), head_only);
        return;
    }

    if ((method == "GET" || head_only) && path == "/api/playlists/tracks") {
        std::string pl = decodedQueryValue(query, QStringLiteral("playlist")).toStdString();
        if (pl.empty() && store_) pl = store_->activePlaylistName();
        QJsonObject root;
        root["playlist"] = QString::fromStdString(pl);
        QJsonArray arr;
        if (store_) {
            const auto& tracks = store_->tracks(pl);
            for (int i = 0; i < static_cast<int>(tracks.size()); ++i) {
                const auto& t = tracks[static_cast<size_t>(i)];
                QJsonObject o;
                o["index"] = i;
                o["title"] = QString::fromStdString(t.title);
                o["artist"] = QString::fromStdString(t.artist);
                o["album"] = QString::fromStdString(t.album);
                o["duration"] = t.duration;
                o["codec"] = QString::fromStdString(t.codec);
                o["is_atmos"] = t.is_atmos;
                o["spec"] = QString::fromStdString(t.formatSpec());
                arr.append(o);
            }
        }
        root["tracks"] = arr;
        root["revision"] = store_ ? static_cast<qint64>(store_->revision()) : 0;
        sendJson(sock, 200, "OK", QJsonDocument(root).toJson(QJsonDocument::Compact), head_only);
        return;
    }

    auto resolveTrack = [&](std::string& out_pl, int& out_idx, TrackInfo& out_track) -> bool {
        if (!store_) return false;
        out_pl = decodedQueryValue(query, QStringLiteral("playlist")).toStdString();
        const QString idx_str = decodedQueryValue(query, QStringLiteral("index"));
        if (out_pl.empty() || idx_str.isEmpty()) {
            if (!callbacks_.get_snapshot) return false;
            auto snap = callbacks_.get_snapshot();
            if (out_pl.empty()) out_pl = snap.playlist;
            out_idx = idx_str.isEmpty() ? snap.track_index : idx_str.toInt();
        } else {
            bool ok = false;
            out_idx = idx_str.toInt(&ok);
            if (!ok) return false;
        }
        const auto& tracks = store_->tracks(out_pl);
        if (out_idx < 0 || out_idx >= static_cast<int>(tracks.size())) return false;
        out_track = tracks[static_cast<size_t>(out_idx)];
        return true;
    };

    if ((method == "GET" || head_only) && path == "/api/lyrics") {
        std::string pl;
        int idx = -1;
        TrackInfo track;
        if (!resolveTrack(pl, idx, track)) {
            sendJson(sock, 404, "Not Found", "{\"error\":\"track_not_found\"}", head_only);
            return;
        }
        auto state = async_state_;
        QPointer<RemoteServer> self(this);
        QPointer<QTcpSocket> qsock(sock);
        std::string track_path = track.path;
        std::string emb = track.embedded_lyrics;
        QThreadPool::globalInstance()->start(QRunnable::create(
            [state, self, qsock, head_only,
             track_path = std::move(track_path),
             emb = std::move(emb)]() mutable {
                if (!state->alive.load(std::memory_order_acquire)) return;
                auto lines_vec = loadLyricsForAudioFile(track_path, emb);
                if (lines_vec.empty() && emb.empty()) {
                    TrackInfo probed = extractTrackInfo(track_path);
                    lines_vec = loadLyricsForAudioFile(track_path, probed.embedded_lyrics);
                }
                if (!state->alive.load(std::memory_order_acquire)) return;
                QJsonObject root;
                root["has_word_timing"] = hasWordTiming(lines_vec);
                QJsonArray arr;
                for (const auto& l : lines_vec) {
                    QJsonObject lo;
                    lo["time"] = l.time_sec;
                    lo["end"] = l.end_sec;
                    lo["voice"] = QString::fromStdString(l.voice);
                    lo["text"] = QString::fromStdString(l.text);
                    lo["romaji"] = QString::fromStdString(l.romaji);
                    lo["th"] = QString::fromStdString(l.translation_th);
                    lo["en"] = QString::fromStdString(l.translation_en);
                    QJsonArray wa;
                    for (const auto& w : l.words) {
                        QJsonObject wo;
                        wo["text"] = QString::fromStdString(w.text);
                        wo["start"] = w.start_sec;
                        wo["end"] = w.end_sec;
                        wa.append(wo);
                    }
                    lo["words"] = wa;
                    QJsonArray rwa;
                    for (const auto& w : l.romaji_words) {
                        QJsonObject wo;
                        wo["text"] = QString::fromStdString(w.text);
                        wo["start"] = w.start_sec;
                        wo["end"] = w.end_sec;
                        rwa.append(wo);
                    }
                    lo["romaji_words"] = rwa;
                    arr.append(lo);
                }
                root["lines"] = arr;
                QByteArray payload = QJsonDocument(root).toJson(QJsonDocument::Compact);

                std::lock_guard<std::mutex> lock(state->invoke_mutex);
                if (!state->target) return;
                QMetaObject::invokeMethod(
                    state->target,
                    [self, qsock, head_only, payload = std::move(payload)]() {
                        if (!self || !qsock) return;
                        self->sendJson(qsock.data(), 200, "OK", payload, head_only);
                    },
                    Qt::QueuedConnection);
            }));
        return;
    }

    if ((method == "GET" || head_only) && path == "/api/cover") {
        std::string pl;
        int idx = -1;
        TrackInfo track;
        if (!resolveTrack(pl, idx, track)) {
            sendJson(sock, 404, "Not Found", "{\"error\":\"track_not_found\"}", head_only);
            return;
        }
        auto state = async_state_;
        QPointer<RemoteServer> self(this);
        QPointer<QTcpSocket> qsock(sock);
        std::string track_path = track.path;
        QThreadPool::globalInstance()->start(QRunnable::create(
            [state, self, qsock, head_only, track_path = std::move(track_path)]() mutable {
                if (!state->alive.load(std::memory_order_acquire)) return;
                auto bytes = extractCoverArtBytes(track_path);
                if (!state->alive.load(std::memory_order_acquire)) return;
                QByteArray mime;
                QByteArray data;
                if (!bytes.empty()) {
                    mime = guessImageMime(bytes);
                    data = QByteArray(reinterpret_cast<const char*>(bytes.data()), static_cast<int>(bytes.size()));
                }
                std::lock_guard<std::mutex> lock(state->invoke_mutex);
                if (!state->target) return;
                QMetaObject::invokeMethod(
                    state->target,
                    [self, qsock, head_only, mime = std::move(mime), data = std::move(data)]() {
                        if (!self || !qsock) return;
                        if (data.isEmpty()) {
                            self->sendJson(qsock.data(), 404, "Not Found", "{\"error\":\"cover_not_found\"}", head_only);
                        } else {
                            self->sendBytes(qsock.data(), 200, "OK", mime, data, "Cache-Control: max-age=3600\r\n", head_only);
                        }
                    },
                    Qt::QueuedConnection);
            }));
        return;
    }

    if ((method == "GET" || head_only) && path == "/api/stream") {
        std::string pl;
        int idx = -1;
        TrackInfo track;
        if (!resolveTrack(pl, idx, track)) {
            sendJson(sock, 404, "Not Found", "{\"error\":\"track_not_found\"}", head_only);
            return;
        }
        std::string quality = decodedQueryValue(query, QStringLiteral("quality")).toLower().toStdString();
        if (quality.empty()) quality = "lossless";
        double start_sec = std::max(0.0, decodedQueryValue(query, QStringLiteral("start")).toDouble());
        handleStreamRequest(sock, pl, idx, quality, start_sec, range_header, head_only);
        return;
    }

    if (method == "POST" && path.rfind("/api/control/", 0) == 0) {
        const std::string action = path.substr(std::string("/api/control/").size());
        handleControlRequest(sock, action, body);
        return;
    }

    sendJson(sock, 404, "Not Found", "{\"error\":\"not_found\"}", head_only);
}

void RemoteServer::startDirectFileStream(
    QTcpSocket* sock, const std::string& file_path,
    const QByteArray& range_header, bool head_only) {
    const QString qpath = QString::fromStdString(file_path);
    auto* file = new QFile(qpath, sock);
    if (!file->open(QIODevice::ReadOnly)) {
        file->deleteLater();
        sendJson(sock, 404, "Not Found", "{\"error\":\"cannot_open_file\"}", head_only);
        return;
    }

    const qint64 total_size = file->size();
    qint64 start = 0;
    qint64 end = (total_size > 0) ? (total_size - 1) : 0;
    bool partial = false;
    if (!range_header.isEmpty()) {
        if (!parseByteRange(range_header, total_size, start, end)) {
            QByteArray extra = "Content-Range: bytes */" + QByteArray::number(total_size) + "\r\n";
            sendBytes(sock, 416, "Range Not Satisfiable", "text/plain", {}, extra, head_only);
            return;
        }
        partial = true;
    }

    const qint64 length = (total_size > 0) ? (end - start + 1) : 0;
    QByteArray hdr;
    hdr += partial ? "HTTP/1.1 206 Partial Content\r\n" : "HTTP/1.1 200 OK\r\n";
    hdr += "Content-Type: " + guessAudioMime(file_path) + "\r\n";
    hdr += "Accept-Ranges: bytes\r\n";
    hdr += "Content-Length: " + QByteArray::number(length) + "\r\n";
    if (partial) {
        hdr += "Content-Range: bytes " + QByteArray::number(start) + "-" +
               QByteArray::number(end) + "/" + QByteArray::number(total_size) + "\r\n";
    }
    hdr += makeCorsHeaders();
    hdr += "Connection: close\r\n\r\n";
    sock->write(hdr);

    if (head_only || length <= 0) {
        file->close();
        sock->disconnectFromHost();
        return;
    }

    file->seek(start);
    auto remaining = std::make_shared<qint64>(length);
    auto pump = [sock, file, remaining]() {
        while (*remaining > 0 && sock->state() == QAbstractSocket::ConnectedState &&
               sock->bytesToWrite() < kStreamChunkBytes * 4) {
            const qint64 to_read = std::min<qint64>(kStreamChunkBytes, *remaining);
            const QByteArray chunk = file->read(to_read);
            if (chunk.isEmpty()) {
                *remaining = 0;
                break;
            }
            sock->write(chunk);
            *remaining -= chunk.size();
        }
        if (*remaining <= 0) {
            file->close();
            sock->disconnectFromHost();
        }
    };
    connect(sock, &QTcpSocket::bytesWritten, sock, [pump](qint64) { pump(); });
    pump();
}

void RemoteServer::handleStreamRequest(
    QTcpSocket* sock, const std::string& playlist, int index,
    const std::string& quality, double start_sec,
    const QByteArray& range_header, bool head_only) {
    if (!store_) {
        sendJson(sock, 404, "Not Found", "{\"error\":\"store_missing\"}", head_only);
        return;
    }
    const auto& tracks = store_->tracks(playlist);
    if (index < 0 || index >= static_cast<int>(tracks.size())) {
        sendJson(sock, 404, "Not Found", "{\"error\":\"track_not_found\"}", head_only);
        return;
    }
    const std::string file_path = tracks[static_cast<size_t>(index)].path;
    const QString qpath = QString::fromStdString(file_path);

    std::error_code ec;
    if (!std::filesystem::is_regular_file(utf8Path(file_path), ec)) {
        sendJson(sock, 404, "Not Found", "{\"error\":\"file_missing\"}", head_only);
        return;
    }

    // Optional FFmpeg Opus live transcoding for mobile / Tailscale / Tunnel (non-blocking)
    if ((quality == "high" || quality == "mobile") && !head_only) {
        const QString bitrate = (quality == "high") ? QStringLiteral("192k") : QStringLiteral("128k");
        auto* proc = new QProcess(this);
        QStringList args = {
            QStringLiteral("-nostdin"),
            QStringLiteral("-v"), QStringLiteral("error"),
        };
        if (start_sec > 0.1) {
            args << QStringLiteral("-ss") << QString::number(start_sec, 'f', 2);
        }
        args << QStringLiteral("-i") << qpath
             << QStringLiteral("-vn")
             << QStringLiteral("-ac") << QStringLiteral("2")
             << QStringLiteral("-c:a") << QStringLiteral("libopus")
             << QStringLiteral("-b:a") << bitrate
             << QStringLiteral("-f") << QStringLiteral("ogg")
             << QStringLiteral("pipe:1");

        auto started = std::make_shared<bool>(false);
        auto proc_finished = std::make_shared<bool>(false);
        QPointer<QTcpSocket> qsock(sock);
        QPointer<QProcess> qproc(proc);

        auto pumpProc = [qsock, qproc, proc_finished]() {
            if (!qsock || qsock->state() != QAbstractSocket::ConnectedState) return;
            while (qproc && qproc->bytesAvailable() > 0 &&
                   qsock->bytesToWrite() < kStreamChunkBytes * 4) {
                const QByteArray chunk = qproc->read(kStreamChunkBytes);
                if (chunk.isEmpty()) break;
                qsock->write(chunk);
            }
            const bool no_more_bytes = (!qproc || qproc->bytesAvailable() == 0);
            if (*proc_finished && no_more_bytes &&
                qsock->state() == QAbstractSocket::ConnectedState) {
                qsock->disconnectFromHost();
            }
        };

        connect(proc, &QProcess::started, this, [qsock, qproc, started, pumpProc]() {
            *started = true;
            if (!qsock || qsock->state() != QAbstractSocket::ConnectedState) {
                if (qproc) qproc->kill();
                return;
            }
            QByteArray hdr;
            hdr += "HTTP/1.1 200 OK\r\n";
            hdr += "Content-Type: audio/ogg\r\n";
            hdr += makeCorsHeaders();
            hdr += "Cache-Control: no-store\r\n";
            hdr += "Connection: close\r\n\r\n";
            qsock->write(hdr);
            pumpProc();
        });
        connect(proc, &QProcess::readyReadStandardOutput, this, [started, pumpProc]() {
            if (*started) pumpProc();
        });
        connect(sock, &QTcpSocket::bytesWritten, this, [started, pumpProc](qint64) {
            if (*started) pumpProc();
        });
        connect(proc, qOverload<int, QProcess::ExitStatus>(&QProcess::finished),
                this, [qsock, qproc, started, proc_finished, pumpProc](int, QProcess::ExitStatus) {
            *proc_finished = true;
            if (*started) {
                pumpProc();
            }
            if (qproc) qproc->deleteLater();
        });
        connect(proc, &QProcess::errorOccurred, this,
                [this, qsock, qproc, started, file_path, range_header, head_only](QProcess::ProcessError) {
            if (*started) return;
            if (qproc) {
                qproc->disconnect(this);
                qproc->deleteLater();
            }
            if (qsock && qsock->state() == QAbstractSocket::ConnectedState) {
                startDirectFileStream(qsock.data(), file_path, range_header, head_only);
            }
        });
        connect(sock, &QTcpSocket::disconnected, this, [qproc]() {
            if (qproc && qproc->state() != QProcess::NotRunning) {
                qproc->kill();
            }
        });

        proc->start(QStringLiteral("ffmpeg"), args);
        return;
    }

    startDirectFileStream(sock, file_path, range_header, head_only);
}

void RemoteServer::handleControlRequest(QTcpSocket* sock, const std::string& action, const QByteArray& body) {
    QJsonObject obj;
    if (!body.trimmed().isEmpty()) {
        const auto doc = QJsonDocument::fromJson(body);
        if (doc.isObject()) obj = doc.object();
    }

    if (action == "play") {
        if (obj.contains("index") && callbacks_.play_track) {
            std::string pl = obj.value("playlist").toString().toStdString();
            int idx = obj.value("index").toInt(-1);
            double pos = std::max(0.0, obj.value("position").toDouble(0.0));
            bool auto_play = obj.value("auto_play").toBool(true);
            callbacks_.play_track(pl, idx, pos, auto_play);
        } else if (callbacks_.play) {
            callbacks_.play();
        }
    } else if (action == "pause") {
        if (callbacks_.pause) callbacks_.pause();
    } else if (action == "toggle") {
        if (callbacks_.toggle_play_pause) callbacks_.toggle_play_pause();
    } else if (action == "stop") {
        if (callbacks_.stop) callbacks_.stop();
    } else if (action == "next") {
        if (callbacks_.next) callbacks_.next();
    } else if (action == "prev") {
        if (callbacks_.previous) callbacks_.previous();
    } else if (action == "seek") {
        if (callbacks_.seek) callbacks_.seek(std::max(0.0, obj.value("position").toDouble(0.0)));
    } else if (action == "volume") {
        if (callbacks_.set_volume) callbacks_.set_volume(std::clamp(obj.value("volume").toDouble(1.0), 0.0, 1.0));
    } else if (action == "mode") {
        if (callbacks_.set_mode) {
            int pm = std::clamp(obj.value("play_mode").toInt(1), 0, 2);
            bool sh = obj.value("shuffle").toBool(false);
            callbacks_.set_mode(pm, sh);
        }
    } else if (action == "eq") {
        if (callbacks_.set_eq) {
            bool en = obj.value("enabled").toBool(false);
            std::string preset = obj.value("preset").toString().toStdString();
            callbacks_.set_eq(en, preset);
        }
    } else if (action == "spatial") {
        if (callbacks_.set_spatial) callbacks_.set_spatial(obj.value("enabled").toBool(false));
    } else if (action == "mute") {
        if (callbacks_.set_muted) callbacks_.set_muted(obj.value("muted").toBool(false));
    } else if (action == "sync_phone") {
        if (callbacks_.sync_phone_playback) {
            bool active = obj.value("active").toBool(false);
            std::string pl = obj.value("playlist").toString().toStdString();
            int idx = obj.value("index").toInt(-1);
            double pos = std::max(0.0, obj.value("position").toDouble(0.0));
            bool playing = obj.value("playing").toBool(false);
            callbacks_.sync_phone_playback(active, pl, idx, pos, playing);
        }
    } else {
        sendJson(sock, 404, "Not Found", "{\"error\":\"unknown_control\"}");
        return;
    }

    sendJson(sock, 200, "OK", buildStateJson());
}

}  // namespace monoflac
