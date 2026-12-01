#include "ui/widgets.hpp"

#include <algorithm>

#include <QMimeData>
#include <QStyle>
#include <QStyleOptionSlider>
#include <QUrl>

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
    setDropIndicatorShown(true);
    setDragDropOverwriteMode(false);
    setDragDropMode(QAbstractItemView::DragDrop);
    setDefaultDropAction(Qt::MoveAction);
}

void PlaylistTableWidget::dragEnterEvent(QDragEnterEvent* event) {
    if (event->source() == this || event->mimeData()->hasUrls()) {
        event->acceptProposedAction();
    } else {
        QTableWidget::dragEnterEvent(event);
    }
}

void PlaylistTableWidget::dragMoveEvent(QDragMoveEvent* event) {
    if (event->source() == this) {
        QTableWidget::dragMoveEvent(event);
        event->acceptProposedAction();
    } else if (event->mimeData()->hasUrls()) {
        event->acceptProposedAction();
    } else {
        QTableWidget::dragMoveEvent(event);
    }
}

void PlaylistTableWidget::dropEvent(QDropEvent* event) {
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
            emit filesDropped(paths);
        }
        return;
    }

    if (event->source() == this) {
        int from_row = currentRow();
        QModelIndex idx = indexAt(event->position().toPoint());
        int to_row = idx.isValid() ? idx.row() : (rowCount() - 1);
        // Use CopyAction (not MoveAction) so QAbstractItemView::startDrag()
        // does NOT call clearOrRemove() and delete the moved row!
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
