#pragma once

#include <vector>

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

private:
    std::vector<LyricLine> lines_;
    int active_index_ = -1;
    QListWidget* list_ = nullptr;
};

}  // namespace monoflac
