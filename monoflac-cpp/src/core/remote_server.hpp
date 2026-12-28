#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>

#include <QObject>
#include <QProcess>
#include <QString>
#include <QTcpServer>

#include "core/playlist_store.hpp"

namespace monoflac {

struct RemotePlaybackSnapshot {
    std::string state = "stopped";  // "playing", "paused", "stopped"
    std::string playlist = "Default";
    int track_index = -1;
    double position = 0.0;
    double duration = 0.0;
    double volume = 1.0;
    int play_mode = 1;
    bool shuffle = false;
    bool eq_enabled = false;
    bool spatial_enabled = false;
    std::string eq_preset = "Flat";
    bool pc_muted = false;
    std::string output_label = "Auto";
    uint64_t playlist_revision = 0;
    TrackInfo track;
};

struct RemoteCallbacks {
    std::function<RemotePlaybackSnapshot()> get_snapshot;
    std::function<void(const std::string& playlist, int index, double position_sec, bool auto_play)> play_track;
    std::function<void()> play;
    std::function<void()> pause;
    std::function<void()> toggle_play_pause;
    std::function<void()> stop;
    std::function<void()> next;
    std::function<void()> previous;
    std::function<void(double position_sec)> seek;
    std::function<void(double volume)> set_volume;
    std::function<void(int play_mode, bool shuffle)> set_mode;
    std::function<void(bool enabled, const std::string& preset)> set_eq;
    std::function<void(bool enabled)> set_spatial;
    std::function<void(bool muted)> set_muted;
    std::function<void(bool active, const std::string& playlist, int index, double position_sec, bool playing)> sync_phone_playback;
};

class RemoteServer : public QObject {
    Q_OBJECT

public:
    explicit RemoteServer(PlaylistStore* store, QObject* parent = nullptr);
    ~RemoteServer() override;

    void setCallbacks(RemoteCallbacks callbacks);
    void setToken(const std::string& token);
    std::string token() const { return token_; }

    void setCustomTunnelUrl(const std::string& url);
    std::string customTunnelUrl() const { return custom_tunnel_url_; }
    std::string activeTunnelUrl() const;
    bool isQuickTunnelRunning() const;

    bool start(quint16 port = 8765);
    void stop();
    bool isRunning() const { return server_.isListening(); }
    quint16 port() const { return server_.serverPort(); }

    bool startQuickTunnel();
    void stopQuickTunnel(bool synchronous = false);

    // Static cross-platform network & pairing helpers
    static bool isTailscaleIpv4(const std::string& ip);
    static std::string detectLanIp();
    static std::string detectTailscaleIp();
    static std::string extractCloudflareTunnelUrl(const std::string& log_line);
    static std::string generateToken(int length = 12);
    static std::string buildPairingUri(
        const std::string& lan_url,
        const std::string& tailscale_url,
        const std::string& tunnel_url,
        const std::string& token);

signals:
    void runningChanged(bool running, quint16 port);
    void tunnelStateChanged(bool running, const QString& url, const QString& status);

private slots:
    void onNewConnection();

private:
    struct ClientConn;

    struct AsyncState {
        std::atomic<bool> alive{true};
        std::mutex invoke_mutex;
        RemoteServer* target = nullptr;
    };

    struct AuthFailureState {
        int count = 0;
        qint64 window_start_ms = 0;
        qint64 blocked_until_ms = 0;
    };

    void handleHttpRequest(ClientConn* conn);
    void sendJson(QTcpSocket* sock, int status_code, const QByteArray& reason, const QByteArray& body, bool head_only = false);
    void sendBytes(QTcpSocket* sock, int status_code, const QByteArray& reason,
                   const QByteArray& content_type, const QByteArray& body,
                   const QByteArray& extra_headers = {}, bool head_only = false);
    void startDirectFileStream(QTcpSocket* sock, const std::string& file_path,
                               const QByteArray& range_header, bool head_only);
    void handleStreamRequest(QTcpSocket* sock, const std::string& playlist, int index,
                             const std::string& quality, double start_sec,
                             const QByteArray& range_header, bool head_only);
    void handleControlRequest(QTcpSocket* sock, const std::string& action, const QByteArray& body);
    bool isAuthorized(const QByteArray& auth_header, const QString& query_token) const;
    bool isPeerRateLimited(const std::string& peer_ip, qint64 now_ms);
    void recordAuthFailure(const std::string& peer_ip, qint64 now_ms);
    void clearAuthFailure(const std::string& peer_ip);
    QByteArray buildStateJson() const;

    PlaylistStore* store_ = nullptr;
    RemoteCallbacks callbacks_;
    QTcpServer server_;
    std::string token_;
    std::string custom_tunnel_url_;
    std::string quick_tunnel_url_;
    QProcess* tunnel_proc_ = nullptr;
    std::shared_ptr<AsyncState> async_state_;
    std::unordered_map<std::string, AuthFailureState> auth_failures_;
};

}  // namespace monoflac
