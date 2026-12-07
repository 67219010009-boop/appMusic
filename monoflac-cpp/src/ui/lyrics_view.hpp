#pragma once

#include <vector>

#include <QEvent>
#include <QLabel>
#include <QListWidget>
#include <QWidget>

#include "core/lrc_parser.hpp"

namespace monoflac {

class LyricsView : public QWidget {
    Q_OBJECT

public:
    explicit LyricsView(QWidget* parent = nullptr);

    void setLyrics(const std::vector<LyricLine>& lines);
    void setActiveTime(double time_sec);

signals:
    void lineClicked(double time_sec);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void updateHeaderStatus(bool has_lyrics, bool synced);

    std::vector<LyricLine> lines_;
    int active_index_ = -1;
    QLabel* lbl_header_icon_ = nullptr;
    QLabel* lbl_status_badge_ = nullptr;
    QListWidget* list_ = nullptr;
};

}  // namespace monoflac
