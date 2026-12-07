#include "ui/lyrics_view.hpp"

#include <algorithm>

#include <QAbstractItemView>
#include <QColor>
#include <QFont>
#include <QFontMetrics>
#include <QHBoxLayout>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QStyle>
#include <QStyledItemDelegate>
#include <QVBoxLayout>

#include "ui/icons.hpp"
#include "ui/theme.hpp"

namespace monoflac {

namespace {

constexpr int kActiveRole = Qt::UserRole + 1;
constexpr int kEmptyMsgRole = Qt::UserRole + 2;
constexpr int kClickableRole = Qt::UserRole + 3;

// Sleek modern dark delegate for synced/static lyrics and centered empty state.
class LyricGlowDelegate : public QStyledItemDelegate {
public:
    explicit LyricGlowDelegate(QObject* parent = nullptr) : QStyledItemDelegate(parent) {}

    QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        const bool is_empty = index.data(kEmptyMsgRole).toBool();

        int view_w = option.rect.width();
        int view_h = 0;
        if (const auto* view = qobject_cast<const QAbstractItemView*>(option.widget)) {
            if (view_w <= 0) view_w = view->viewport()->width();
            view_h = view->viewport()->height();
        }
        if (view_w <= 0) view_w = 260;

        if (is_empty) {
            return QSize(view_w, std::max(160, view_h - theme::kSpaceLg));
        }

        const bool active = index.data(kActiveRole).toBool();
        QFont f = option.font;
        f.setPixelSize(active ? 14 : 12);
        f.setBold(active);
        QFontMetrics fm(f);

        const int horiz_inset = active ? 36 : 30;
        const int avail_w = std::max(60, view_w - horiz_inset);
        const QString text = index.data(Qt::DisplayRole).toString();
        QRect text_rect = fm.boundingRect(0, 0, avail_w, 1000, Qt::TextWordWrap, text);
        const int v_pad = active ? 20 : 12;
        return QSize(view_w, std::max(active ? 40 : 28, text_rect.height() + v_pad));
    }

    void paint(QPainter* painter, const QStyleOptionViewItem& option,
               const QModelIndex& index) const override {
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing, true);
        painter->setRenderHint(QPainter::TextAntialiasing, true);

        const bool active = index.data(kActiveRole).toBool();
        const bool is_empty = index.data(kEmptyMsgRole).toBool();
        const bool clickable = index.data(kClickableRole).toBool();
        const bool hovered = (option.state & QStyle::State_MouseOver) != 0;
        const QString text = index.data(Qt::DisplayRole).toString();

        if (is_empty) {
            paintEmptyState(painter, option);
            painter->restore();
            return;
        }

        const QRectF card = QRectF(option.rect).adjusted(4.0, 3.0, -4.0, -3.0);

        if (active) {
            // Subtle outer sky-cyan halo
            QColor outer_halo = theme::accent();
            outer_halo.setAlpha(14);
            QPainterPath outer_path;
            outer_path.addRoundedRect(
                card.adjusted(-2.0, -1.5, 2.0, 1.5),
                static_cast<qreal>(theme::kRadiusMd) + 2.0,
                static_cast<qreal>(theme::kRadiusMd) + 2.0);
            painter->fillPath(outer_path, outer_halo);

            QColor inner_halo = theme::accent();
            inner_halo.setAlpha(24);
            QPainterPath inner_path;
            inner_path.addRoundedRect(
                card.adjusted(-0.8, -0.8, 0.8, 0.8),
                static_cast<qreal>(theme::kRadiusMd) + 1.0,
                static_cast<qreal>(theme::kRadiusMd) + 1.0);
            painter->fillPath(inner_path, inner_halo);

            // Soft-tinted active card surface + crisp accent border
            QPainterPath card_path;
            card_path.addRoundedRect(
                card.adjusted(0.5, 0.5, -0.5, -0.5),
                static_cast<qreal>(theme::kRadiusMd),
                static_cast<qreal>(theme::kRadiusMd));
            painter->fillPath(card_path, theme::accentSoft());
            painter->setPen(QPen(theme::accentBorder(), 1.0));
            painter->drawPath(card_path);

            // Crisp 3px rounded left accent bar
            const QRectF bar_rect(
                card.left() + 5.0,
                card.top() + 6.0,
                3.0,
                std::max(8.0, card.height() - 12.0));
            QPainterPath bar_path;
            bar_path.addRoundedRect(bar_rect, 1.5, 1.5);
            painter->fillPath(bar_path, theme::accent());

            // Crisp single-pass 14px bold active text
            QFont f = option.font;
            f.setPixelSize(14);
            f.setBold(true);
            painter->setFont(f);
            painter->setPen(theme::textPrimary());

            const QRect tr = card.toRect().adjusted(16, 6, -12, -6);
            painter->drawText(tr, Qt::AlignVCenter | Qt::AlignLeft | Qt::TextWordWrap, text);
        } else {
            if (hovered && clickable) {
                QPainterPath hover_path;
                hover_path.addRoundedRect(
                    card,
                    static_cast<qreal>(theme::kRadiusSm),
                    static_cast<qreal>(theme::kRadiusSm));
                painter->fillPath(hover_path, theme::bgRowHover());
            }

            QFont f = option.font;
            f.setPixelSize(12);
            f.setBold(false);
            painter->setFont(f);

            if (hovered && clickable) {
                painter->setPen(theme::textPrimary());
            } else if (!clickable) {
                painter->setPen(theme::textSecondary());
            } else {
                painter->setPen(theme::textMuted());
            }

            const QRect tr = card.toRect().adjusted(12, 3, -10, -3);
            painter->drawText(tr, Qt::AlignVCenter | Qt::AlignLeft | Qt::TextWordWrap, text);
        }

        painter->restore();
    }

private:
    void paintEmptyState(QPainter* painter, const QStyleOptionViewItem& option) const {
        const QRect bounds = option.rect.adjusted(theme::kSpaceLg, theme::kSpaceLg,
                                                  -theme::kSpaceLg, -theme::kSpaceLg);
        const int max_text_w = std::max(100, std::min(230, bounds.width()));

        QFont title_font = option.font;
        title_font.setPixelSize(13);
        title_font.setWeight(QFont::DemiBold);
        QFontMetrics title_fm(title_font);

        QFont hint_font = option.font;
        hint_font.setPixelSize(11);
        hint_font.setWeight(QFont::Normal);
        QFontMetrics hint_fm(hint_font);

        const QString title_text = QStringLiteral("No lyrics available");
        const QString hint_text = QStringLiteral("Add a matching .lrc file or embedded lyrics tag");

        const QRect title_box = title_fm.boundingRect(
            0, 0, max_text_w, 200, Qt::AlignHCenter | Qt::TextWordWrap, title_text);
        const QRect hint_box = hint_fm.boundingRect(
            0, 0, max_text_w, 200, Qt::AlignHCenter | Qt::TextWordWrap, hint_text);

        constexpr int kBadgeSize = 48;
        constexpr int kIconSize = 24;
        const int total_h = kBadgeSize + theme::kSpaceMd + title_box.height() +
                            theme::kSpaceXs + hint_box.height();
        int y = bounds.top() + std::max(0, (bounds.height() - total_h) / 2);

        // Centered MusicNote icon inside subtle elevated disc
        const QRectF badge_rect(
            bounds.center().x() - kBadgeSize * 0.5,
            static_cast<qreal>(y),
            static_cast<qreal>(kBadgeSize),
            static_cast<qreal>(kBadgeSize));
        painter->setPen(QPen(theme::borderSubtle(), 1.0));
        painter->setBrush(theme::bgElevated());
        painter->drawEllipse(badge_rect);

        const QRectF icon_rect(
            badge_rect.center().x() - kIconSize * 0.5,
            badge_rect.center().y() - kIconSize * 0.5,
            static_cast<qreal>(kIconSize),
            static_cast<qreal>(kIconSize));
        icons::paint(painter, icon_rect, IconId::MusicNote, theme::textDisabled());

        y += kBadgeSize + theme::kSpaceMd;

        // Primary empty-state line
        painter->setFont(title_font);
        painter->setPen(theme::textSecondary());
        const QRect title_rect(bounds.center().x() - max_text_w / 2, y, max_text_w, title_box.height() + 2);
        painter->drawText(title_rect, Qt::AlignHCenter | Qt::AlignTop | Qt::TextWordWrap, title_text);

        y += title_box.height() + theme::kSpaceXs;

        // Secondary helper line
        painter->setFont(hint_font);
        painter->setPen(theme::textMuted());
        const QRect hint_rect(bounds.center().x() - max_text_w / 2, y, max_text_w, hint_box.height() + 4);
        painter->drawText(hint_rect, Qt::AlignHCenter | Qt::AlignTop | Qt::TextWordWrap, hint_text);
    }
};

}  // namespace

LyricsView::LyricsView(QWidget* parent) : QWidget(parent) {
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    auto* header = new QWidget(this);
    header->setObjectName(QStringLiteral("lyricsHeader"));
    header->setAttribute(Qt::WA_StyledBackground, true);

    auto* header_layout = new QHBoxLayout(header);
    header_layout->setContentsMargins(theme::kSpaceMd, theme::kSpaceSm, theme::kSpaceMd, theme::kSpaceSm);
    header_layout->setSpacing(theme::kSpaceSm);

    lbl_header_icon_ = new QLabel(header);
    lbl_header_icon_->setFixedSize(16, 16);
    lbl_header_icon_->setAlignment(Qt::AlignCenter);
    header_layout->addWidget(lbl_header_icon_);

    auto* title_lbl = new QLabel(QStringLiteral("LYRICS"), header);
    title_lbl->setObjectName(QStringLiteral("sectionHeader"));
    header_layout->addWidget(title_lbl);

    header_layout->addStretch(1);

    lbl_status_badge_ = new QLabel(header);
    lbl_status_badge_->setObjectName(QStringLiteral("modeBadge"));
    header_layout->addWidget(lbl_status_badge_);

    layout->addWidget(header);

    list_ = new QListWidget(this);
    list_->setObjectName(QStringLiteral("lyricsList"));
    list_->setWordWrap(true);
    list_->setResizeMode(QListView::Adjust);
    list_->setMouseTracking(true);
    list_->viewport()->setMouseTracking(true);
    list_->viewport()->installEventFilter(this);
    list_->setSelectionMode(QAbstractItemView::NoSelection);
    list_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    list_->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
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

bool LyricsView::eventFilter(QObject* watched, QEvent* event) {
    if (watched == list_->viewport()) {
        if (event->type() == QEvent::MouseMove) {
            auto* me = static_cast<QMouseEvent*>(event);
            QListWidgetItem* item = list_->itemAt(me->pos());
            const bool clickable = item && item->data(kClickableRole).toBool();
            list_->viewport()->setCursor(clickable ? Qt::PointingHandCursor : Qt::ArrowCursor);
        } else if (event->type() == QEvent::Leave) {
            list_->viewport()->unsetCursor();
        } else if (event->type() == QEvent::Resize && lines_.empty()) {
            list_->doItemsLayout();
        }
    }
    return QWidget::eventFilter(watched, event);
}

void LyricsView::updateHeaderStatus(bool has_lyrics, bool synced) {
    QColor icon_color = theme::textMuted();
    if (has_lyrics) {
        icon_color = synced ? theme::accent() : theme::textSecondary();
    }
    lbl_header_icon_->setPixmap(icons::pixmap(
        IconId::Lyrics, 14, icon_color, std::max<qreal>(2.0, devicePixelRatioF())));

    if (!has_lyrics) {
        lbl_status_badge_->setVisible(false);
        return;
    }

    lbl_status_badge_->setVisible(true);
    lbl_status_badge_->setText(synced ? QStringLiteral("Synced") : QStringLiteral("Static"));
    lbl_status_badge_->setProperty("active", synced);
    lbl_status_badge_->style()->unpolish(lbl_status_badge_);
    lbl_status_badge_->style()->polish(lbl_status_badge_);
}

void LyricsView::setLyrics(const std::vector<LyricLine>& lines) {
    lines_ = lines;
    active_index_ = -1;
    list_->clear();
    list_->viewport()->unsetCursor();

    if (lines_.empty()) {
        updateHeaderStatus(false, false);
        auto* item = new QListWidgetItem();
        item->setFlags(Qt::NoItemFlags);
        item->setData(kActiveRole, false);
        item->setData(kEmptyMsgRole, true);
        item->setData(kClickableRole, false);
        list_->addItem(item);
        return;
    }

    const bool has_synced = std::any_of(
        lines_.begin(), lines_.end(),
        [](const LyricLine& l) { return l.time_sec >= 0.0; });
    updateHeaderStatus(true, has_synced);

    for (const auto& l : lines_) {
        QString text = l.text.empty() ? QStringLiteral("—") : QString::fromStdString(l.text);
        auto* item = new QListWidgetItem(text);
        item->setData(kActiveRole, false);
        item->setData(kEmptyMsgRole, false);
        item->setData(kClickableRole, l.time_sec >= 0.0);
        list_->addItem(item);
    }
}

void LyricsView::setActiveTime(double time_sec) {
    if (lines_.empty()) return;
    int new_idx = findActiveLyricIndex(lines_, time_sec);
    if (new_idx == active_index_) return;

    if (active_index_ >= 0 && active_index_ < list_->count()) {
        auto* prev = list_->item(active_index_);
        prev->setData(kActiveRole, false);
    }

    active_index_ = new_idx;

    if (active_index_ >= 0 && active_index_ < list_->count()) {
        auto* cur = list_->item(active_index_);
        cur->setData(kActiveRole, true);
        list_->doItemsLayout();
        list_->scrollToItem(cur, QAbstractItemView::PositionAtCenter);
    } else {
        list_->doItemsLayout();
    }
    list_->viewport()->update();
}

}  // namespace monoflac
