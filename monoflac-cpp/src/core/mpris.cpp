#include "core/mpris.hpp"

#include <algorithm>
#include <cmath>

#ifdef MONOFLAC_ENABLE_MPRIS
#include <QDBusConnection>
#include <QDBusMessage>
#endif

namespace monoflac {

#ifdef MONOFLAC_ENABLE_MPRIS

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

qlonglong MprisPlayerAdaptor::position() const {
    if (auto* svc = qobject_cast<MprisService*>(parent())) {
        return svc->positionUs();
    }
    return 0;
}

double MprisPlayerAdaptor::volume() const {
    if (auto* svc = qobject_cast<MprisService*>(parent())) {
        return svc->volume();
    }
    return 1.0;
}

void MprisPlayerAdaptor::setVolume(double vol) {
    if (auto* svc = qobject_cast<MprisService*>(parent())) {
        double clamped = std::isfinite(vol) ? std::clamp(vol, 0.0, 1.0) : 0.0;
        emit svc->volumeChangeRequested(clamped);
    }
}

QString MprisPlayerAdaptor::loopStatus() const {
    if (auto* svc = qobject_cast<MprisService*>(parent())) {
        return svc->loopStatus();
    }
    return QStringLiteral("None");
}

void MprisPlayerAdaptor::setLoopStatus(const QString& status) {
    if (status != QStringLiteral("None") &&
        status != QStringLiteral("Playlist") &&
        status != QStringLiteral("Track")) {
        return;
    }
    if (auto* svc = qobject_cast<MprisService*>(parent())) {
        emit svc->loopStatusChangeRequested(status);
    }
}

bool MprisPlayerAdaptor::shuffle() const {
    if (auto* svc = qobject_cast<MprisService*>(parent())) {
        return svc->shuffle();
    }
    return false;
}

void MprisPlayerAdaptor::setShuffle(bool enabled) {
    if (auto* svc = qobject_cast<MprisService*>(parent())) {
        emit svc->shuffleChangeRequested(enabled);
    }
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
void MprisPlayerAdaptor::SetPosition(const QDBusObjectPath& /*track_id*/, qlonglong position_us) {
    if (auto* svc = qobject_cast<MprisService*>(parent())) {
        emit svc->setPositionRequested(std::max(0.0, static_cast<double>(position_us) / 1000000.0));
    }
}

MprisService::MprisService(QObject* parent) : QObject(parent) {
    new MprisRootAdaptor(this);
    player_adaptor_ = new MprisPlayerAdaptor(this);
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

void MprisService::emitSeeked(double position_sec) {
    if (!registered_ || !player_adaptor_) return;
    double sec = (std::isfinite(position_sec) && position_sec > 0.0) ? position_sec : 0.0;
    emit player_adaptor_->Seeked(static_cast<qlonglong>(std::llround(sec * 1000000.0)));
}

void MprisService::updateMetadata(
    const QString& title, const QString& artist, const QString& album,
    double duration_sec, int track_index, const QString& art_url) {
    QVariantMap m;
    QString tid = QStringLiteral("/org/mpris/MediaPlayer2/monoflac/track/%1").arg(std::max(0, track_index));
    m[QStringLiteral("mpris:trackid")] = QVariant::fromValue(QDBusObjectPath(tid));
    m[QStringLiteral("mpris:length")] = static_cast<qlonglong>(std::max(0.0, duration_sec) * 1000000.0);
    m[QStringLiteral("xesam:title")] = title.isEmpty() ? QStringLiteral("Unknown Title") : title;
    m[QStringLiteral("xesam:artist")] = QStringList{artist.isEmpty() ? QStringLiteral("Unknown Artist") : artist};
    m[QStringLiteral("xesam:album")] = album;
    if (!art_url.isEmpty()) {
        m[QStringLiteral("mpris:artUrl")] = art_url;
    }
    metadata_ = m;
    emitPropertiesChanged({{QStringLiteral("Metadata"), m}});
}

#else  // !MONOFLAC_ENABLE_MPRIS (Windows / non-D-Bus builds)

MprisService::MprisService(QObject* parent) : QObject(parent) {}
MprisService::~MprisService() { stop(); }
bool MprisService::start() { return false; }
void MprisService::stop() { registered_ = false; }
void MprisService::emitPropertiesChanged(const QVariantMap&) {}
void MprisService::emitSeeked(double) {}

void MprisService::updateMetadata(
    const QString& title, const QString& artist, const QString& album,
    double duration_sec, int /*track_index*/, const QString& art_url) {
    QVariantMap m;
    m[QStringLiteral("mpris:length")] = static_cast<qlonglong>(std::max(0.0, duration_sec) * 1000000.0);
    m[QStringLiteral("xesam:title")] = title.isEmpty() ? QStringLiteral("Unknown Title") : title;
    m[QStringLiteral("xesam:artist")] = QStringList{artist.isEmpty() ? QStringLiteral("Unknown Artist") : artist};
    m[QStringLiteral("xesam:album")] = album;
    if (!art_url.isEmpty()) {
        m[QStringLiteral("mpris:artUrl")] = art_url;
    }
    metadata_ = m;
}

#endif  // MONOFLAC_ENABLE_MPRIS

void MprisService::setPositionProvider(std::function<double()> provider) {
    position_provider_ = std::move(provider);
}

qlonglong MprisService::positionUs() const {
    if (!position_provider_) return 0;
    double sec = position_provider_();
    if (!std::isfinite(sec) || sec < 0.0) return 0;
    return static_cast<qlonglong>(std::llround(sec * 1000000.0));
}

void MprisService::updatePlaybackStatus(const QString& status) {
    playback_status_ = status;
    emitPropertiesChanged({{QStringLiteral("PlaybackStatus"), status}});
}

void MprisService::updateVolume(double vol) {
    double clamped = std::isfinite(vol) ? std::clamp(vol, 0.0, 1.0) : 0.0;
    if (std::abs(clamped - volume_) <= 1e-4) return;
    volume_ = clamped;
    emitPropertiesChanged({{QStringLiteral("Volume"), volume_}});
}

void MprisService::updateLoopStatus(const QString& status) {
    if (status != QStringLiteral("None") &&
        status != QStringLiteral("Playlist") &&
        status != QStringLiteral("Track")) {
        return;
    }
    if (status == loop_status_) return;
    loop_status_ = status;
    emitPropertiesChanged({{QStringLiteral("LoopStatus"), loop_status_}});
}

void MprisService::updateShuffle(bool enabled) {
    if (enabled == shuffle_) return;
    shuffle_ = enabled;
    emitPropertiesChanged({{QStringLiteral("Shuffle"), shuffle_}});
}

}  // namespace monoflac
