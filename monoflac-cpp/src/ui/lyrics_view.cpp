#include "ui/lyrics_view.hpp"

#include <QBrush>
#include <QColor>
#include <QFont>
#include <QVBoxLayout>

namespace monoflac {

LyricsView::LyricsView(QWidget* parent) : QWidget(parent) {
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    auto* header = new QLabel(QStringLiteral("LYRICS"), this);
    header->setObjectName(QStringLiteral("metaLabel"));
    header->setContentsMargins(10, 6, 10, 6);
    header->setStyleSheet(QStringLiteral("background-color: #0f0f0f; border-left: 1px solid #222222; border-bottom: 1px solid #222222; font-weight: bold;"));
    layout->addWidget(header);

    list_ = new QListWidget(this);
    list_->setObjectName(QStringLiteral("lyricsList"));
    list_->setWordWrap(true);
    list_->setSelectionMode(QAbstractItemView::NoSelection);
    connect(list_, &QListWidget::itemClicked, this, [this](QListWidgetItem* item) {
        int row = list_->row(item);
        if (row >= 0 && row < static_cast<int>(lines_.size()) && lines_[row].time_sec >= 0.0) {
            emit lineClicked(lines_[row].time_sec);
        }
    });
    layout->addWidget(list_, 1);

    setLyrics({});
}

void LyricsView::setLyrics(const std::vector<LyricLine>& lines) {
    lines_ = lines;
    active_index_ = -1;
    list_->clear();

    if (lines_.empty()) {
        auto* item = new QListWidgetItem(QStringLiteral("No lyrics available (.lrc or embedded)"));
        item->setForeground(QBrush(QColor("#666666")));
        item->setTextAlignment(Qt::AlignCenter);
        list_->addItem(item);
        return;
    }

    for (const auto& l : lines_) {
        QString text = l.text.empty() ? QStringLiteral("—") : QString::fromStdString(l.text);
        auto* item = new QListWidgetItem(text);
        item->setForeground(QBrush(QColor("#707070")));
        list_->addItem(item);
    }
}

void LyricsView::setActiveTime(double time_sec) {
    if (lines_.empty()) return;
    int new_idx = findActiveLyricIndex(lines_, time_sec);
    if (new_idx == active_index_) return;

    if (active_index_ >= 0 && active_index_ < list_->count()) {
        auto* prev = list_->item(active_index_);
        const std::string& raw = lines_[active_index_].text;
        prev->setText(raw.empty() ? QStringLiteral("—") : QString::fromStdString(raw));
        prev->setForeground(QBrush(QColor("#707070")));
        prev->setBackground(QBrush(Qt::transparent));
        QFont f = prev->font();
        f.setBold(false);
        f.setPixelSize(12);
        prev->setFont(f);
    }

    active_index_ = new_idx;

    if (active_index_ >= 0 && active_index_ < list_->count()) {
        auto* cur = list_->item(active_index_);
        const std::string& raw = lines_[active_index_].text;
        QString txt = raw.empty() ? QStringLiteral("—") : QString::fromStdString(raw);
        cur->setText(QStringLiteral("▶  ") + txt);
        cur->setForeground(QBrush(QColor("#ffffff")));
        cur->setBackground(QBrush(QColor("#1a1a1a")));
        QFont f = cur->font();
        f.setBold(true);
        f.setPixelSize(13);
        cur->setFont(f);
        list_->scrollToItem(cur, QAbstractItemView::PositionAtCenter);
    }
}

}  // namespace monoflac
