#pragma once

#include <functional>

#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariantMap>

#ifdef MONOFLAC_ENABLE_MPRIS
#include <QDBusAbstractAdaptor>
#include <QDBusObjectPath>
#endif

namespace monoflac {

#ifdef MONOFLAC_ENABLE_MPRIS

class MprisRootAdaptor : public QDBusAbstractAdaptor {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.mpris.MediaPlayer2")

    Q_PROPERTY(bool CanQuit READ canQuit)
    Q_PROPERTY(bool CanRaise READ canRaise)
    Q_PROPERTY(bool HasTrackList READ hasTrackList)
    Q_PROPERTY(QString Identity READ identity)
    Q_PROPERTY(QString DesktopEntry READ desktopEntry)
    Q_PROPERTY(QStringList SupportedUriSchemes READ supportedUriSchemes)
    Q_PROPERTY(QStringList SupportedMimeTypes READ supportedMimeTypes)

public:
    explicit MprisRootAdaptor(QObject* parent);

    bool canQuit() const { return true; }
    bool canRaise() const { return true; }
    bool hasTrackList() const { return false; }
    QString identity() const { return QStringLiteral("MonoFLAC"); }
    QString desktopEntry() const { return QStringLiteral("monoflac"); }
    QStringList supportedUriSchemes() const { return {QStringLiteral("file")}; }
    QStringList supportedMimeTypes() const {
        return {QStringLiteral("audio/flac"), QStringLiteral("audio/wav"),
                QStringLiteral("audio/ogg"), QStringLiteral("audio/mpeg")};
    }

public slots:
    void Raise();
    void Quit();
};

class MprisPlayerAdaptor : public QDBusAbstractAdaptor {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.mpris.MediaPlayer2.Player")

    Q_PROPERTY(QString PlaybackStatus READ playbackStatus)
    Q_PROPERTY(QVariantMap Metadata READ metadata)
    Q_PROPERTY(qlonglong Position READ position)
    Q_PROPERTY(double Volume READ volume WRITE setVolume)
    Q_PROPERTY(QString LoopStatus READ loopStatus WRITE setLoopStatus)
    Q_PROPERTY(bool Shuffle READ shuffle WRITE setShuffle)
    Q_PROPERTY(bool CanGoNext READ canGoNext)
    Q_PROPERTY(bool CanGoPrevious READ canGoPrevious)
    Q_PROPERTY(bool CanPlay READ canPlay)
    Q_PROPERTY(bool CanPause READ canPause)
    Q_PROPERTY(bool CanSeek READ canSeek)
    Q_PROPERTY(bool CanControl READ canControl)

public:
    explicit MprisPlayerAdaptor(QObject* parent);

    QString playbackStatus() const;
    QVariantMap metadata() const;
    qlonglong position() const;
    double volume() const;
    void setVolume(double vol);
    QString loopStatus() const;
    void setLoopStatus(const QString& status);
    bool shuffle() const;
    void setShuffle(bool enabled);
    bool canGoNext() const { return true; }
    bool canGoPrevious() const { return true; }
    bool canPlay() const { return true; }
    bool canPause() const { return true; }
    bool canSeek() const { return true; }
    bool canControl() const { return true; }

public slots:
    void Next();
    void Previous();
    void Pause();
    void PlayPause();
    void Stop();
    void Play();
    void Seek(qlonglong offset_us);
    void SetPosition(const QDBusObjectPath& track_id, qlonglong position_us);

signals:
    void Seeked(qlonglong Position);
};

#endif  // MONOFLAC_ENABLE_MPRIS

class MprisService : public QObject {
    Q_OBJECT

public:
    explicit MprisService(QObject* parent = nullptr);
    ~MprisService() override;

    bool start();
    void stop();

    void setPositionProvider(std::function<double()> provider);
    qlonglong positionUs() const;
    void emitSeeked(double position_sec);

    void updatePlaybackStatus(const QString& status);
    void updateVolume(double vol);
    void updateLoopStatus(const QString& status);
    void updateShuffle(bool enabled);
    void updateMetadata(const QString& title, const QString& artist, const QString& album,
                        double duration_sec, int track_index,
                        const QString& art_url = QString());

    QString playbackStatus() const { return playback_status_; }
    double volume() const { return volume_; }
    QString loopStatus() const { return loop_status_; }
    bool shuffle() const { return shuffle_; }
    QVariantMap metadata() const { return metadata_; }

signals:
    void playRequested();
    void pauseRequested();
    void playPauseRequested();
    void stopRequested();
    void nextRequested();
    void previousRequested();
    void seekRequested(double offset_sec);
    void setPositionRequested(double position_sec);
    void volumeChangeRequested(double volume);
    void loopStatusChangeRequested(const QString& status);
    void shuffleChangeRequested(bool enabled);
    void raiseRequested();
    void quitRequested();

private:
    void emitPropertiesChanged(const QVariantMap& changed);

    bool registered_ = false;
#ifdef MONOFLAC_ENABLE_MPRIS
    MprisPlayerAdaptor* player_adaptor_ = nullptr;
#endif
    std::function<double()> position_provider_;
    QString playback_status_ = QStringLiteral("Stopped");
    double volume_ = 1.0;
    QString loop_status_ = QStringLiteral("Playlist");
    bool shuffle_ = false;
    QVariantMap metadata_;
};

}  // namespace monoflac
