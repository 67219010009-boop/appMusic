#include "core/mpris.hpp"

#include <QDBusConnection>
#include <QDBusMessage>

namespace monoflac {

namespace {
constexpr const char* kMprisObjectPath = "/org/mpris/MediaPlayer2";
constexpr const char* kMprisServiceName = "org.mpris.MediaPlayer2.monoflac";
constexpr const char* kMprisPlayerIface = "org.mpris.MediaPlayer2.Player";
}  // namespace

MprisRootAdaptor::MprisRootAdaptor(QObject* parent) : QDBusAbstractAdaptor(parent) {}

void MprisRootAdaptor::Raise() {
    if (auto* svc = qobject_cast<MprisService*>(parent())) {
        emit svc->raiseRequested();
    }
}

void MprisRootAdaptor::Quit() {
    if (auto* svc = qobject_cast<MprisService*>(parent())) {
        emit svc->quitRequested();
    }
}

MprisPlayerAdaptor::MprisPlayerAdaptor(QObject* parent) : QDBusAbstractAdaptor(parent) {}

QString MprisPlayerAdaptor::playbackStatus() const {
    if (auto* svc = qobject_cast<MprisService*>(parent())) {
        return svc->playbackStatus();
    }
    return QStringLiteral("Stopped");
}

QVariantMap MprisPlayerAdaptor::metadata() const {
    if (auto* svc = qobject_cast<MprisService*>(parent())) {
        return svc->metadata();
    }
    return {};
}

void MprisPlayerAdaptor::Next() {
    if (auto* svc = qobject_cast<MprisService*>(parent())) emit svc->nextRequested();
}
void MprisPlayerAdaptor::Previous() {
    if (auto* svc = qobject_cast<MprisService*>(parent())) emit svc->previousRequested();
}
void MprisPlayerAdaptor::Pause() {
    if (auto* svc = qobject_cast<MprisService*>(parent())) emit svc->pauseRequested();
}
void MprisPlayerAdaptor::PlayPause() {
    if (auto* svc = qobject_cast<MprisService*>(parent())) emit svc->playPauseRequested();
}
void MprisPlayerAdaptor::Stop() {
    if (auto* svc = qobject_cast<MprisService*>(parent())) emit svc->stopRequested();
}
void MprisPlayerAdaptor::Play() {
    if (auto* svc = qobject_cast<MprisService*>(parent())) emit svc->playRequested();
}
void MprisPlayerAdaptor::Seek(qlonglong offset_us) {
    if (auto* svc = qobject_cast<MprisService*>(parent())) {
        emit svc->seekRequested(static_cast<double>(offset_us) / 1000000.0);
    }
}

MprisService::MprisService(QObject* parent) : QObject(parent) {
    new MprisRootAdaptor(this);
    new MprisPlayerAdaptor(this);
}

MprisService::~MprisService() {
    stop();
}

bool MprisService::start() {
    auto bus = QDBusConnection::sessionBus();
    if (!bus.isConnected()) return false;
    if (!bus.registerService(QString::fromLatin1(kMprisServiceName))) return false;
    if (!bus.registerObject(QString::fromLatin1(kMprisObjectPath), this)) {
        bus.unregisterService(QString::fromLatin1(kMprisServiceName));
        return false;
    }
    registered_ = true;
    return true;
}

void MprisService::stop() {
    if (!registered_) return;
    auto bus = QDBusConnection::sessionBus();
    bus.unregisterObject(QString::fromLatin1(kMprisObjectPath));
    bus.unregisterService(QString::fromLatin1(kMprisServiceName));
    registered_ = false;
}

void MprisService::emitPropertiesChanged(const QVariantMap& changed) {
    if (!registered_) return;
    QDBusMessage msg = QDBusMessage::createSignal(
        QString::fromLatin1(kMprisObjectPath),
        QStringLiteral("org.freedesktop.DBus.Properties"),
        QStringLiteral("PropertiesChanged"));
    msg << QString::fromLatin1(kMprisPlayerIface) << changed << QStringList();
    QDBusConnection::sessionBus().send(msg);
}

void MprisService::updatePlaybackStatus(const QString& status) {
    playback_status_ = status;
    emitPropertiesChanged({{QStringLiteral("PlaybackStatus"), status}});
}

void MprisService::updateMetadata(
    const QString& title, const QString& artist, const QString& album,
    double duration_sec, int track_index) {
    QVariantMap m;
    QString tid = QStringLiteral("/org/mpris/MediaPlayer2/monoflac/track/%1").arg(std::max(0, track_index));
    m[QStringLiteral("mpris:trackid")] = QVariant::fromValue(QDBusObjectPath(tid));
    m[QStringLiteral("mpris:length")] = static_cast<qlonglong>(std::max(0.0, duration_sec) * 1000000.0);
    m[QStringLiteral("xesam:title")] = title.isEmpty() ? QStringLiteral("Unknown Title") : title;
    m[QStringLiteral("xesam:artist")] = QStringList{artist.isEmpty() ? QStringLiteral("Unknown Artist") : artist};
    m[QStringLiteral("xesam:album")] = album;
    metadata_ = m;
    emitPropertiesChanged({{QStringLiteral("Metadata"), m}});
}

}  // namespace monoflac
