#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>

#include <QCache>
#include <QLabel>
#include <QPixmap>
#include <QPoint>
#include <QString>
#include <QWidget>

#include "core/metadata.hpp"

namespace monoflac {

// Non-activating, input-transparent floating preview card shown when hovering
// over a playlist row. Displays HiDPI album cover art (embedded or folder fallback)
// along with artist, album, year, codec/resolution/bitrate, channels, duration,
// file size, and filename.
class TrackHoverCard : public QWidget {
    Q_OBJECT

public:
    explicit TrackHoverCard(QWidget* parent = nullptr);
    ~TrackHoverCard() override;

    // anchor_in_parent is in parentWidget()'s local coordinate space so positioning
    // is 100% consistent across Wayland/Hyprland, X11, and multi-monitor layouts.
    void showForTrack(const TrackInfo& track, const QPoint& anchor_in_parent);
    void updateTrackMetadata(const TrackInfo& track);
    void hideCard();

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    void ensurePlaceholderForDpr(qreal dpr);
    void requestCoverArt(const std::string& file_path, qreal dpr);
    void populateTextFields(const TrackInfo& track);
    void clampCurrentPosition();
    static QPixmap makeRoundedCover(const QPixmap& src, int size, int radius, qreal dpr);
    static QPixmap makePlaceholderVinyl(int size, int radius, qreal dpr);

    QLabel* cover_lbl_ = nullptr;
    QLabel* title_lbl_ = nullptr;
    QLabel* artist_lbl_ = nullptr;
    QLabel* album_lbl_ = nullptr;
    QLabel* format_lbl_ = nullptr;
    QLabel* details_lbl_ = nullptr;
    QLabel* filename_lbl_ = nullptr;

    struct AsyncState {
        std::atomic<uint64_t> latest_request_id{0};
        std::mutex invoke_mutex;
        TrackHoverCard* target = nullptr;
    };

    QCache<QString, QPixmap> cover_cache_;
    QPixmap placeholder_pixmap_;
    qreal placeholder_dpr_ = 0.0;
    std::string last_path_;
    QPoint last_local_pos_;
    uint64_t cover_request_id_ = 0;
    std::shared_ptr<AsyncState> async_state_;
};

}  // namespace monoflac
