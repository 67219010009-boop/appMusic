#include "ui/widgets.hpp"

#include <algorithm>

#include <QMimeData>
#include <QPainter>
#include <QScrollBar>
#include <QStyle>
#include <QStyleOptionSlider>
#include <QUrl>

#include "core/playlist_store.hpp"

namespace monoflac {

ClickSeekSlider::ClickSeekSlider(Qt::Orientation orientation, QWidget* parent)
    : QSlider(orientation, parent) {
    setFocusPolicy(Qt::NoFocus);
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
    if (drop_insert_row_ < 0) return;

    QPainter p(viewport());
    p.setRenderHint(QPainter::Antialiasing, true);

    int y = 2;
    if (rowCount() > 0) {
        if (drop_insert_row_ == 0) {
            QRect r = visualRect(model()->index(0, 0));
            y = std::max(2, r.top());
        } else if (drop_insert_row_ >= rowCount()) {
            QRect r = visualRect(model()->index(rowCount() - 1, 0));
            y = std::min(viewport()->height() - 3, r.bottom());
        } else {
            QRect r = visualRect(model()->index(drop_insert_row_, 0));
            y = std::max(2, r.top());
        }
    }

    const int w = viewport()->width();
    p.fillRect(0, y - 2, w, 5, QColor(190, 225, 255, 85));
    p.fillRect(0, y, w, 2, QColor(255, 255, 255, 255));
    p.setBrush(QColor(255, 255, 255));
    p.setPen(Qt::NoPen);
    p.drawEllipse(QPoint(5, y + 1), 3, 3);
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
