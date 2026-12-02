#include "ui/lyrics_view.hpp"

#include <QAbstractItemView>
#include <QBrush>
#include <QColor>
#include <QFont>
#include <QFontMetrics>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QStyledItemDelegate>
#include <QVBoxLayout>

namespace monoflac {

namespace {

constexpr int kActiveRole = Qt::UserRole + 1;
constexpr int kEmptyMsgRole = Qt::UserRole + 2;

// Custom delegate that paints a luminous multi-pass OLED glow halo
// around the currently active synced lyric line so it stands out vividly.
class LyricGlowDelegate : public QStyledItemDelegate {
public:
    explicit LyricGlowDelegate(QObject* parent = nullptr) : QStyledItemDelegate(parent) {}

    QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        const bool active = index.data(kActiveRole).toBool();
        QFont f = option.font;
        f.setPixelSize(active ? 14 : 12);
        f.setBold(active);
        QFontMetrics fm(f);

        int view_w = option.rect.width();
        if (view_w <= 0) {
            if (const auto* view = qobject_cast<const QAbstractItemView*>(option.widget)) {
                view_w = view->viewport()->width();
            }
        }
        if (view_w <= 0) view_w = 260;

        const int avail_w = std::max(60, view_w - 32);
        const QString text = index.data(Qt::DisplayRole).toString();
        QRect text_rect = fm.boundingRect(0, 0, avail_w, 1000, Qt::TextWordWrap, text);
        const int v_pad = active ? 18 : 11;
        return QSize(view_w, std::max(active ? 36 : 26, text_rect.height() + v_pad));
    }

    void paint(QPainter* painter, const QStyleOptionViewItem& option,
               const QModelIndex& index) const override {
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing, true);
        painter->setRenderHint(QPainter::TextAntialiasing, true);

        const bool active = index.data(kActiveRole).toBool();
        const bool is_empty = index.data(kEmptyMsgRole).toBool();
        const bool hovered = (option.state & QStyle::State_MouseOver) != 0;
        const QString text = index.data(Qt::DisplayRole).toString();

        QRect r = option.rect.adjusted(4, 2, -4, -2);

        if (active) {
            // Soft outer luminous bloom layers
            for (int spread = 4; spread >= 1; --spread) {
                QRectF halo = QRectF(r).adjusted(-spread, -spread * 0.6, spread, spread * 0.6);
                QPainterPath hp;
                hp.addRoundedRect(halo, 6.0 + spread, 6.0 + spread);
                int alpha = 8 + (5 - spread) * 7;
                painter->fillPath(hp, QColor(190, 222, 255, alpha));
            }

            // Luminous inner pill surface
            QPainterPath card_path;
            card_path.addRoundedRect(QRectF(r), 5.0, 5.0);
            QLinearGradient grad(r.left(), r.top(), r.right(), r.top());
            grad.setColorAt(0.0, QColor(52, 64, 88, 225));
            grad.setColorAt(0.55, QColor(34, 42, 58, 210));
            grad.setColorAt(1.0, QColor(22, 27, 38, 190));
            painter->fillPath(card_path, grad);

            // Crisp luminous border
            painter->setPen(QPen(QColor(210, 230, 255, 130), 1.0));
            painter->drawPath(card_path);

            // Glowing left accent bar
            QRectF glow_bar(r.left() + 1, r.top() + 4, 6, r.height() - 8);
            painter->fillRect(glow_bar, QColor(220, 238, 255, 85));
            QRectF core_bar(r.left() + 1, r.top() + 3, 3, r.height() - 6);
            painter->fillRect(core_bar, QColor(255, 255, 255, 255));

            // Multi-pass text glow bloom + pure bright white foreground
            QFont f = option.font;
            f.setPixelSize(14);
            f.setBold(true);
            painter->setFont(f);

            QRect tr = r.adjusted(14, 4, -10, -4);
            const int flags = Qt::AlignVCenter | Qt::AlignLeft | Qt::TextWordWrap;

            painter->setPen(QColor(175, 215, 255, 55));
            for (int dx : {-2, 0, 2}) {
                for (int dy : {-2, 0, 2}) {
                    if (dx == 0 && dy == 0) continue;
                    painter->drawText(tr.translated(dx, dy), flags, text);
                }
            }
            painter->setPen(QColor(235, 245, 255, 95));
            for (int dx : {-1, 1}) {
                painter->drawText(tr.translated(dx, 0), flags, text);
                painter->drawText(tr.translated(0, dx), flags, text);
            }

            painter->setPen(QColor(255, 255, 255));
            painter->drawText(tr, flags, text);
        } else {
            if (hovered && !is_empty) {
                QPainterPath hp;
                hp.addRoundedRect(QRectF(r), 4.0, 4.0);
                painter->fillPath(hp, QColor(26, 31, 44, 160));
            }
            QFont f = option.font;
            f.setPixelSize(12);
            f.setBold(false);
            painter->setFont(f);

            QRect tr = r.adjusted(12, 2, -10, -2);
            int flags = (is_empty ? Qt::AlignCenter : (Qt::AlignVCenter | Qt::AlignLeft)) | Qt::TextWordWrap;
            painter->setPen(hovered && !is_empty ? QColor(210, 220, 236) : QColor(126, 136, 158));
            painter->drawText(tr, flags, text);
        }

        painter->restore();
    }
};

}  // namespace

LyricsView::LyricsView(QWidget* parent) : QWidget(parent) {
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    auto* header = new QLabel(QStringLiteral("LYRICS"), this);
    header->setObjectName(QStringLiteral("metaLabel"));
    header->setContentsMargins(10, 6, 10, 6);
    header->setStyleSheet(QStringLiteral(
        "background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 #171b24, stop:1 #101219);"
        "border-left: 1px solid #232836; border-bottom: 1px solid #272d3d; font-weight: bold;"));
    layout->addWidget(header);

    list_ = new QListWidget(this);
    list_->setObjectName(QStringLiteral("lyricsList"));
    list_->setWordWrap(true);
    list_->setResizeMode(QListView::Adjust);
    list_->setMouseTracking(true);
    list_->setSelectionMode(QAbstractItemView::NoSelection);
    list_->setItemDelegate(new LyricGlowDelegate(list_));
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
        item->setData(kActiveRole, false);
        item->setData(kEmptyMsgRole, true);
        list_->addItem(item);
        return;
    }

    for (const auto& l : lines_) {
        QString text = l.text.empty() ? QStringLiteral("—") : QString::fromStdString(l.text);
        auto* item = new QListWidgetItem(text);
        item->setData(kActiveRole, false);
        item->setData(kEmptyMsgRole, false);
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
        prev->setData(kActiveRole, false);
    }

    active_index_ = new_idx;

    if (active_index_ >= 0 && active_index_ < list_->count()) {
        auto* cur = list_->item(active_index_);
        const std::string& raw = lines_[active_index_].text;
        QString txt = raw.empty() ? QStringLiteral("—") : QString::fromStdString(raw);
        cur->setText(QStringLiteral("▶  ") + txt);
        cur->setData(kActiveRole, true);
        list_->doItemsLayout();
        list_->scrollToItem(cur, QAbstractItemView::PositionAtCenter);
    } else {
        list_->doItemsLayout();
    }
    list_->viewport()->update();
}

}  // namespace monoflac
