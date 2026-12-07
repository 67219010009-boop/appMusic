#include "ui/widgets.hpp"

#include <algorithm>

#include <QFont>
#include <QMimeData>
#include <QPainter>
#include <QPen>
#include <QPointF>
#include <QRectF>
#include <QScrollBar>
#include <QStyle>
#include <QStyleOptionSlider>
#include <QUrl>

#include "core/playlist_store.hpp"
#include "ui/icons.hpp"
#include "ui/theme.hpp"

namespace monoflac {

ClickSeekSlider::ClickSeekSlider(Qt::Orientation orientation, QWidget* parent)
    : QSlider(orientation, parent) {
    setFocusPolicy(Qt::NoFocus);
    setCursor(Qt::PointingHandCursor);
}

int ClickSeekSlider::valueForMousePos(const QPointF& pos) const {
    QStyleOptionSlider opt;
    initStyleOption(&opt);
    QRect groove = style()->subControlRect(QStyle::CC_Slider, &opt, QStyle::SC_SliderGroove, this);
    QRect handle = style()->subControlRect(QStyle::CC_Slider, &opt, QStyle::SC_SliderHandle, this);

    if (orientation() == Qt::Horizontal) {
        int slider_min = groove.x() + handle.width() / 2;
        int slider_max = groove.right() - handle.width() / 2;
        int span = std::max(1, slider_max - slider_min);
        int clamped = std::clamp(static_cast<int>(pos.x()), slider_min, slider_max);
        return QStyle::sliderValueFromPosition(minimum(), maximum(), clamped - slider_min, span, invertedAppearance());
    } else {
        int slider_min = groove.y() + handle.height() / 2;
        int slider_max = groove.bottom() - handle.height() / 2;
        int span = std::max(1, slider_max - slider_min);
        int clamped = std::clamp(static_cast<int>(pos.y()), slider_min, slider_max);
        return QStyle::sliderValueFromPosition(minimum(), maximum(), clamped - slider_min, span, !invertedAppearance());
    }
}

void ClickSeekSlider::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        dragging_ = true;
        emit dragStarted();
        int val = valueForMousePos(event->position());
        setValue(val);
        emit dragMoved(val);
        event->accept();
        return;
    }
    QSlider::mousePressEvent(event);
}

void ClickSeekSlider::mouseMoveEvent(QMouseEvent* event) {
    if (dragging_ && (event->buttons() & Qt::LeftButton)) {
        int val = valueForMousePos(event->position());
        setValue(val);
        emit dragMoved(val);
        event->accept();
        return;
    }
    QSlider::mouseMoveEvent(event);
}

void ClickSeekSlider::mouseReleaseEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton && dragging_) {
        int val = valueForMousePos(event->position());
        setValue(val);
        dragging_ = false;
        emit seekCommitted(val);
        event->accept();
        return;
    }
    QSlider::mouseReleaseEvent(event);
}

PlaylistTableWidget::PlaylistTableWidget(QWidget* parent) : QTableWidget(0, 4, parent) {
    setDragEnabled(true);
    setAcceptDrops(true);
    viewport()->setAcceptDrops(true);
    setMouseTracking(true);
    viewport()->setMouseTracking(true);
    setDropIndicatorShown(false);  // We paint our own crisp luminous insertion bar
    setDragDropOverwriteMode(false);
    setDragDropMode(QAbstractItemView::DragDrop);
    setDefaultDropAction(Qt::CopyAction);

    hover_timer_ = new QTimer(this);
    hover_timer_->setSingleShot(true);
    connect(hover_timer_, &QTimer::timeout, this, [this]() {
        if (pending_hover_row_ >= 0 && pending_hover_row_ < rowCount()) {
            shown_hover_row_ = pending_hover_row_;
            emit rowHovered(pending_hover_row_, pending_hover_pos_);
        }
    });

    if (auto* sb = verticalScrollBar()) {
        connect(sb, &QScrollBar::valueChanged, this, [this]() { cancelHover(); });
    }
}

bool PlaylistTableWidget::viewportEvent(QEvent* event) {
    if (event->type() == QEvent::Leave || event->type() == QEvent::HoverLeave) {
        cancelHover();
    }
    return QTableWidget::viewportEvent(event);
}

void PlaylistTableWidget::cancelHover() {
    hover_timer_->stop();
    pending_hover_row_ = -1;
    if (shown_hover_row_ != -1) {
        shown_hover_row_ = -1;
        emit rowHoverCleared();
    }
}

void PlaylistTableWidget::mouseMoveEvent(QMouseEvent* event) {
    if (event->buttons() != Qt::NoButton) {
        cancelHover();
        QTableWidget::mouseMoveEvent(event);
        return;
    }

    QPoint vp_pos = event->position().toPoint();
    int row = indexAt(vp_pos).row();
    if (row < 0 || row >= rowCount()) {
        cancelHover();
    } else {
        pending_hover_pos_ = vp_pos;
        if (row != pending_hover_row_) {
            pending_hover_row_ = row;
            // Fast 70ms switch when already hovering another row; 220ms initial delay
            hover_timer_->start(shown_hover_row_ >= 0 ? 70 : 220);
        }
    }

    QTableWidget::mouseMoveEvent(event);
}

void PlaylistTableWidget::mousePressEvent(QMouseEvent* event) {
    cancelHover();
    QTableWidget::mousePressEvent(event);
}

void PlaylistTableWidget::leaveEvent(QEvent* event) {
    cancelHover();
    QTableWidget::leaveEvent(event);
}

void PlaylistTableWidget::wheelEvent(QWheelEvent* event) {
    cancelHover();
    QTableWidget::wheelEvent(event);
}

int PlaylistTableWidget::computeInsertRowForPos(const QPoint& pos) const {
    const int count = rowCount();
    if (count <= 0) return 0;

    QModelIndex idx = indexAt(pos);
    if (!idx.isValid()) {
        return (pos.y() <= 0) ? 0 : count;
    }
    QRect r = visualRect(idx);
    return PlaylistStore::computeDropInsertRow(idx.row(), pos.y(), r.top(), r.height(), count);
}

void PlaylistTableWidget::clearDropIndicator() {
    if (drop_insert_row_ != -1) {
        drop_insert_row_ = -1;
        viewport()->update();
    }
}

void PlaylistTableWidget::paintEvent(QPaintEvent* event) {
    QTableWidget::paintEvent(event);

    const bool is_empty = (rowCount() == 0);
    const bool has_drop = (drop_insert_row_ >= 0);
    if (!is_empty && !has_drop) return;

    QPainter p(viewport());
    p.setRenderHint(QPainter::Antialiasing, true);

    if (is_empty) {
        const QRect vp = viewport()->rect();
        if (vp.width() >= 140 && vp.height() >= 96) {
            constexpr qreal kBadgeSize = 52.0;
            constexpr qreal kIconSize = 26.0;
            constexpr qreal kTitleHeight = 22.0;
            constexpr qreal kHintHeight = 36.0;
            constexpr qreal kTotalHeight = kBadgeSize + 14.0 + kTitleHeight + 4.0 + kHintHeight;

            const qreal cx = vp.width() * 0.5;
            const qreal top_y = std::max<qreal>(16.0, (vp.height() - kTotalHeight) * 0.5);

            // Subtle circular emblem holding the vector MusicNote icon
            const QRectF badge_rect(cx - kBadgeSize * 0.5, top_y, kBadgeSize, kBadgeSize);
            p.setBrush(has_drop ? theme::accentSoft() : theme::bgSurface());
            p.setPen(QPen(has_drop ? theme::accentBorder() : theme::borderDefault(), 1.0));
            p.drawEllipse(badge_rect);

            const QRectF icon_rect(
                cx - kIconSize * 0.5,
                top_y + (kBadgeSize - kIconSize) * 0.5,
                kIconSize,
                kIconSize);
            icons::paint(&p, icon_rect, IconId::MusicNote,
                         has_drop ? theme::accent() : theme::textDisabled());

            // Primary title
            QFont title_font = font();
            title_font.setPixelSize(14);
            title_font.setWeight(QFont::DemiBold);
            p.setFont(title_font);
            p.setPen(theme::textPrimary());
            const qreal text_margin = 24.0;
            const qreal text_w = std::max<qreal>(80.0, vp.width() - text_margin * 2.0);
            const QRectF title_rect(text_margin, top_y + kBadgeSize + 14.0, text_w, kTitleHeight);
            p.drawText(title_rect, Qt::AlignHCenter | Qt::AlignVCenter,
                       QStringLiteral("Playlist is empty"));

            // Muted helper hint
            QFont hint_font = font();
            hint_font.setPixelSize(12);
            hint_font.setWeight(QFont::Normal);
            p.setFont(hint_font);
            p.setPen(theme::textMuted());
            const QRectF hint_rect(text_margin, title_rect.bottom() + 4.0, text_w, kHintHeight);
            p.drawText(hint_rect, Qt::AlignHCenter | Qt::AlignTop | Qt::TextWordWrap,
                       QStringLiteral("Drop FLAC/audio files here or click Files"));
        }
    }

    if (!has_drop) return;

    const int vp_h = viewport()->height();
    int y = 5;
    if (rowCount() > 0) {
        if (drop_insert_row_ == 0) {
            QRect r = visualRect(model()->index(0, 0));
            y = r.top();
        } else if (drop_insert_row_ >= rowCount()) {
            QRect r = visualRect(model()->index(rowCount() - 1, 0));
            y = r.bottom();
        } else {
            QRect r = visualRect(model()->index(drop_insert_row_, 0));
            y = r.top();
        }
    }
    if (vp_h >= 12) {
        y = std::clamp(y, 5, vp_h - 6);
    }

    const qreal w = static_cast<qreal>(viewport()->width());
    const qreal line_y = static_cast<qreal>(y);

    // Subtle sky-cyan glow
    QColor glow_outer = theme::accent();
    glow_outer.setAlpha(28);
    p.fillRect(QRectF(0.0, line_y - 4.0, w, 10.0), glow_outer);

    QColor glow_inner = theme::accent();
    glow_inner.setAlpha(68);
    p.fillRect(QRectF(0.0, line_y - 2.0, w, 6.0), glow_inner);

    // Solid 2px accent insertion line
    p.fillRect(QRectF(6.0, line_y, std::max<qreal>(0.0, w - 10.0), 2.0), theme::accent());

    // Crisp 4px left circular node
    p.setPen(QPen(theme::accentHover(), 1.0));
    p.setBrush(theme::accent());
    p.drawEllipse(QPointF(6.0, line_y + 1.0), 4.0, 4.0);
}

void PlaylistTableWidget::dragEnterEvent(QDragEnterEvent* event) {
    cancelHover();
    if (event->source() == this || event->mimeData()->hasUrls()) {
        event->setDropAction(Qt::CopyAction);
        event->accept();
        drop_insert_row_ = computeInsertRowForPos(event->position().toPoint());
        viewport()->update();
    } else {
        QTableWidget::dragEnterEvent(event);
    }
}

void PlaylistTableWidget::dragMoveEvent(QDragMoveEvent* event) {
    if (event->source() == this || event->mimeData()->hasUrls()) {
        event->setDropAction(Qt::CopyAction);
        event->accept();
        QPoint pos = event->position().toPoint();
        // Smooth edge auto-scrolling when dragging near top or bottom of a tall playlist
        constexpr int kScrollMargin = 24;
        if (auto* sb = verticalScrollBar()) {
            if (pos.y() < kScrollMargin) {
                sb->setValue(sb->value() - 1);
            } else if (pos.y() > viewport()->height() - kScrollMargin) {
                sb->setValue(sb->value() + 1);
            }
        }
        int next_row = computeInsertRowForPos(pos);
        if (next_row != drop_insert_row_) {
            drop_insert_row_ = next_row;
            viewport()->update();
        }
    } else {
        QTableWidget::dragMoveEvent(event);
    }
}

void PlaylistTableWidget::dragLeaveEvent(QDragLeaveEvent* event) {
    clearDropIndicator();
    QTableWidget::dragLeaveEvent(event);
}

void PlaylistTableWidget::dropEvent(QDropEvent* event) {
    const int insert_row = computeInsertRowForPos(event->position().toPoint());
    clearDropIndicator();

    if (event->mimeData()->hasUrls()) {
        QStringList paths;
        for (const QUrl& url : event->mimeData()->urls()) {
            if (url.isLocalFile()) {
                paths.append(url.toLocalFile());
            }
        }
        event->setDropAction(Qt::CopyAction);
        event->accept();
        if (!paths.isEmpty()) {
            emit filesDroppedAt(paths, insert_row);
        }
        return;
    }

    if (event->source() == this) {
        int from_row = currentRow();
        int to_row = PlaylistStore::computeInternalMoveTarget(from_row, insert_row, rowCount());
        if (from_row >= 0 && to_row >= 0 && from_row != to_row && to_row < rowCount()) {
            event->setDropAction(Qt::CopyAction);
            event->accept();
            emit rowMoved(from_row, to_row);
        } else {
            event->ignore();
        }
        return;
    }

    QTableWidget::dropEvent(event);
}

}  // namespace monoflac
