#pragma once

#include <cstdint>
#include <vector>

#include <QLabel>
#include <QPixmap>
#include <QPushButton>
#include <QWidget>

#include "core/lrc_parser.hpp"

namespace monoflac {

class AppleLyricsCanvas;
class LyricsBodyWidget;
class ImmersiveArtWidget;

class LyricsView : public QWidget {
    Q_OBJECT

public:
    explicit LyricsView(QWidget* parent = nullptr);

    void setLyrics(const std::vector<LyricLine>& lines);
    void setTrackVisuals(const QString& title, const QString& artist,
                         const QString& album, const std::vector<uint8_t>& cover_bytes);
    void setPlaybackClock(double time_sec, bool playing);
    void setActiveTime(double time_sec);
    void setSubtitlePrefs(bool show_romaji, bool show_th, bool show_en);
    void setExpanded(bool expanded);
    bool isExpanded() const { return expanded_; }

signals:
    void lineClicked(double time_sec);
    void expandToggled(bool expanded);
    void subtitlePrefsChanged(bool show_romaji, bool show_th, bool show_en);

protected:
    void resizeEvent(QResizeEvent* event) override;

private:
    void updateHeaderStatus();
    void updateSubtitleButtons();
    void applyEffectiveSubtitleVisibility();
    void updateExpandButton();
    void updateResponsiveArtPanel();

    std::vector<LyricLine> lines_;
    bool has_romaji_ = false;
    bool has_th_ = false;
    bool has_en_ = false;
    bool show_romaji_ = true;
    bool show_th_ = true;
    bool show_en_ = false;
    bool en_fallback_dismissed_ = false;
    bool playing_ = false;
    bool expanded_ = false;

    QLabel* lbl_header_icon_ = nullptr;
    QLabel* lbl_status_badge_ = nullptr;
    QPushButton* btn_ro_ = nullptr;
    QPushButton* btn_th_ = nullptr;
    QPushButton* btn_en_ = nullptr;
    QPushButton* btn_expand_ = nullptr;

    LyricsBodyWidget* body_ = nullptr;
    ImmersiveArtWidget* art_panel_ = nullptr;
    AppleLyricsCanvas* canvas_ = nullptr;
};

}  // namespace monoflac
