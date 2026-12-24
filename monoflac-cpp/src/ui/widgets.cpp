#include "ui/widgets.hpp"

#include <algorithm>

#include <QApplication>
#include <QFont>
#include <QItemSelection>
#include <QItemSelectionModel>
#include <QMimeData>
#include <QPainter>
#include <QPainterPath>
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

namespace {
constexpr const char* kMonoFlacRowsMime = "application/x-monoflac-rows";
}  // namespace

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
    setSelectionBehavior(QAbstractItemView::SelectRows);
    setSelectionMode(QAbstractItemView::ExtendedSelection);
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

    autoscroll_timer_ = new QTimer(this);
    autoscroll_timer_->setInterval(30);
    connect(autoscroll_timer_, &QTimer::timeout, this, &PlaylistTableWidget::onDragSelectAutoScroll);

    if (auto* sb = verticalScrollBar()) {
        connect(sb, &QScrollBar::valueChanged, this, [this]() { cancelHover(); });
    }
}

std::vector<int> PlaylistTableWidget::selectedRowIndices() const {
    std::vector<int> rows;
    if (!selectionModel()) return rows;
    const QModelIndexList sel = selectionModel()->selectedRows();
    rows.reserve(static_cast<size_t>(sel.size()));
    for (const QModelIndex& idx : sel) {
        if (idx.row() >= 0 && idx.row() < rowCount()) {
            rows.push_back(idx.row());
        }
    }
    std::sort(rows.begin(), rows.end());
    rows.erase(std::unique(rows.begin(), rows.end()), rows.end());
    return rows;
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

void PlaylistTableWidget::setDragSelectEnabled(bool enabled) {
    if (drag_select_enabled_ == enabled) return;
    drag_select_enabled_ = enabled;
    if (!drag_select_enabled_) {
        if (autoscroll_timer_) autoscroll_timer_->stop();
        drag_select_active_ = false;
        drag_moved_ = false;
        drag_anchor_below_end_ = false;
        viewport()->update();
    }
}

void PlaylistTableWidget::updateDragSelection(const QPoint& vp_pos) {
    const int count = rowCount();
    if (count <= 0 || !selectionModel() || drag_anchor_row_ < 0) return;

    int cur_row = indexAt(vp_pos).row();
    if (cur_row < 0) {
        cur_row = (vp_pos.y() <= 0) ? 0 : (count - 1);
    }
    const int lo = std::clamp(std::min(drag_anchor_row_, cur_row), 0, count - 1);
    const int hi = std::clamp(std::max(drag_anchor_row_, cur_row), 0, count - 1);

    QItemSelection sel(model()->index(lo, 0), model()->index(hi, columnCount() - 1));
    selectionModel()->select(sel, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    selectionModel()->setCurrentIndex(model()->index(cur_row, 0), QItemSelectionModel::NoUpdate);
}

void PlaylistTableWidget::onDragSelectAutoScroll() {
    if (!drag_select_active_) {
        autoscroll_timer_->stop();
        return;
    }
    auto* sb = verticalScrollBar();
    if (!sb) return;

    constexpr int kMargin = 24;
    int step = 0;
    if (drag_current_vp_.y() < kMargin) {
        step = -1;
    } else if (drag_current_vp_.y() > viewport()->height() - kMargin) {
        step = 1;
    }

    if (step != 0) {
        sb->setValue(sb->value() + step);
        updateDragSelection(drag_current_vp_);
        viewport()->update();
    } else {
        autoscroll_timer_->stop();
    }
}

void PlaylistTableWidget::mousePressEvent(QMouseEvent* event) {
    cancelHover();

    if (event->button() == Qt::LeftButton && event->modifiers() == Qt::NoModifier) {
        const QPoint vp_pos = event->position().toPoint();
        const QModelIndex idx = indexAt(vp_pos);
        const int row = idx.row();

        setFocus();
        drag_origin_vp_ = vp_pos;
        drag_current_vp_ = vp_pos;
        drag_moved_ = false;

        if (!drag_select_enabled_) {
            // Default mode: normal drag immediately reorders / drags out to Audacious
            drag_select_active_ = false;
            if (row >= 0) {
                const bool already_selected = selectionModel() &&
                                              selectionModel()->isRowSelected(row, QModelIndex());
                if (!already_selected) {
                    selectRow(row);
                    setCurrentCell(row, idx.column(), QItemSelectionModel::NoUpdate);
                }
                pending_item_drag_ = true;
                pending_click_row_ = row;
            } else {
                pending_item_drag_ = false;
                pending_click_row_ = -1;
                clearSelection();
            }
            event->accept();
            return;
        }

        // Drag-Select mode ON (Ctrl+B / Select button)
        const bool already_selected = (row >= 0) && selectionModel() &&
                                      selectionModel()->isRowSelected(row, QModelIndex());
        if (row >= 0 && (already_selected || idx.column() == 0)) {
            if (!already_selected) {
                selectRow(row);
                setCurrentCell(row, 0, QItemSelectionModel::NoUpdate);
            }
            pending_item_drag_ = true;
            pending_click_row_ = row;
            drag_select_active_ = false;
            event->accept();
            return;
        }

        pending_item_drag_ = false;
        pending_click_row_ = -1;
        if (rowCount() > 0) {
            drag_select_active_ = true;
            if (row >= 0) {
                drag_anchor_row_ = row;
                drag_anchor_below_end_ = false;
                selectRow(row);
                setCurrentCell(row, idx.column(), QItemSelectionModel::NoUpdate);
            } else {
                drag_anchor_row_ = (vp_pos.y() <= 0) ? 0 : (rowCount() - 1);
                drag_anchor_below_end_ = (vp_pos.y() > 0);
                clearSelection();
            }
        } else {
            drag_select_active_ = false;
            clearSelection();
        }
        event->accept();
        return;
    }

    QTableWidget::mousePressEvent(event);
}

void PlaylistTableWidget::mouseMoveEvent(QMouseEvent* event) {
    const QPoint vp_pos = event->position().toPoint();

    if (pending_item_drag_ && (event->buttons() & Qt::LeftButton)) {
        if ((vp_pos - drag_origin_vp_).manhattanLength() >= QApplication::startDragDistance()) {
            pending_item_drag_ = false;
            pending_click_row_ = -1;
            startDrag(Qt::CopyAction);
        }
        event->accept();
        return;
    }

    if (drag_select_active_ && (event->buttons() & Qt::LeftButton)) {
        drag_current_vp_ = vp_pos;
        if (!drag_moved_ && (drag_current_vp_ - drag_origin_vp_).manhattanLength() >= 4) {
            drag_moved_ = true;
        }
        if (drag_moved_) {
            updateDragSelection(drag_current_vp_);
            constexpr int kMargin = 24;
            if (drag_current_vp_.y() < kMargin || drag_current_vp_.y() > viewport()->height() - kMargin) {
                if (!autoscroll_timer_->isActive()) autoscroll_timer_->start();
            } else if (autoscroll_timer_->isActive()) {
                autoscroll_timer_->stop();
            }
            viewport()->update();
        }
        event->accept();
        return;
    }

    if (event->buttons() != Qt::NoButton) {
        cancelHover();
        QTableWidget::mouseMoveEvent(event);
        return;
    }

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

void PlaylistTableWidget::mouseReleaseEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        if (pending_item_drag_) {
            const int row = pending_click_row_;
            pending_item_drag_ = false;
            pending_click_row_ = -1;
            if (row >= 0 && row < rowCount()) {
                selectRow(row);
                setCurrentCell(row, 0, QItemSelectionModel::NoUpdate);
            }
            event->accept();
            return;
        }
        if (drag_select_active_) {
            autoscroll_timer_->stop();
            drag_select_active_ = false;
            drag_anchor_below_end_ = false;
            drag_moved_ = false;
            viewport()->update();
            event->accept();
            return;
        }
    }
    QTableWidget::mouseReleaseEvent(event);
}

void PlaylistTableWidget::mouseDoubleClickEvent(QMouseEvent* event) {
    cancelHover();
    pending_item_drag_ = false;
    pending_click_row_ = -1;
    drag_select_active_ = false;
    drag_moved_ = false;
    if (autoscroll_timer_) autoscroll_timer_->stop();

    if (event->button() == Qt::LeftButton) {
        if (drag_select_enabled_) {
            event->accept();
            return;
        }
        const QModelIndex idx = indexAt(event->position().toPoint());
        if (idx.isValid()) {
            selectRow(idx.row());
            setCurrentCell(idx.row(), idx.column(), QItemSelectionModel::NoUpdate);
            emit cellDoubleClicked(idx.row(), idx.column());
        }
        event->accept();
        return;
    }

    QTableWidget::mouseDoubleClickEvent(event);
}

void PlaylistTableWidget::leaveEvent(QEvent* event) {
    cancelHover();
    QTableWidget::leaveEvent(event);
}

void PlaylistTableWidget::wheelEvent(QWheelEvent* event) {
    cancelHover();
    QTableWidget::wheelEvent(event);
}

QMimeData* PlaylistTableWidget::mimeData(const QList<QTableWidgetItem*>& items) const {
    std::vector<int> rows;
    for (const QTableWidgetItem* it : items) {
        if (it && it->row() >= 0 && it->row() < rowCount()) {
            rows.push_back(it->row());
        }
    }
    std::sort(rows.begin(), rows.end());
    rows.erase(std::unique(rows.begin(), rows.end()), rows.end());
    if (rows.empty()) {
        rows = selectedRowIndices();
    }
    if (rows.empty()) return nullptr;

    auto* mime = new QMimeData();
    QList<QUrl> urls;
    QStringList gnome_lines;
    gnome_lines.append(QStringLiteral("copy"));
    QStringList plain_paths;
    QStringList row_strs;

    for (int r : rows) {
        row_strs.append(QString::number(r));
        if (auto* cell = item(r, 0)) {
            const QString path = cell->data(kTrackPathRole).toString();
            if (!path.isEmpty()) {
                QUrl u = QUrl::fromLocalFile(path);
                urls.append(u);
                gnome_lines.append(QString::fromUtf8(u.toEncoded()));
                plain_paths.append(path);
            }
        }
    }

    if (!urls.isEmpty()) {
        mime->setUrls(urls);
        mime->setData(QStringLiteral("x-special/gnome-copied-files"), gnome_lines.join(QLatin1Char('\n')).toUtf8());
        mime->setText(plain_paths.join(QLatin1Char('\n')));
    }
    mime->setData(QLatin1String(kMonoFlacRowsMime), row_strs.join(QLatin1Char(',')).toLatin1());
    return mime;
}

Qt::DropActions PlaylistTableWidget::supportedDropActions() const {
    return Qt::CopyAction | Qt::MoveAction;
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
    const bool has_rubber = drag_select_active_ && drag_moved_;
    if (!is_empty && !has_drop && !has_rubber) return;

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

    if (has_rubber) {
        int anchor_y = drag_origin_vp_.y();
        if (!drag_anchor_below_end_ && drag_anchor_row_ >= 0 && drag_anchor_row_ < rowCount()) {
            const QRect ar = visualRect(model()->index(drag_anchor_row_, 0));
            if (ar.isValid()) {
                anchor_y = ar.center().y();
            } else {
                const int cur_top = rowAt(0);
                anchor_y = (cur_top >= 0 && drag_anchor_row_ < cur_top) ? 0 : viewport()->height();
            }
        }
        const QPoint p1(drag_origin_vp_.x(), anchor_y);
        const QRect rb = QRect(p1, drag_current_vp_).normalized().intersected(viewport()->rect().adjusted(1, 1, -2, -2));
        if (rb.width() >= 2 && rb.height() >= 2) {
            QPainterPath path;
            path.addRoundedRect(QRectF(rb), 3.0, 3.0);
            p.fillPath(path, QColor(56, 189, 248, 24));
            p.setPen(QPen(QColor(56, 189, 248, 140), 1.0));
            p.setBrush(Qt::NoBrush);
            p.drawPath(path);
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

    // Check internal reorder FIRST because internal mimeData() also includes text/uri-list
    // so tracks can be dragged directly out to Audacious and file managers.
    if (event->source() == this) {
        QList<int> moved_rows;
        if (event->mimeData()->hasFormat(QLatin1String(kMonoFlacRowsMime))) {
            const QByteArray raw = event->mimeData()->data(QLatin1String(kMonoFlacRowsMime));
            for (const QByteArray& part : raw.split(',')) {
                bool ok = false;
                int r = part.toInt(&ok);
                if (ok && r >= 0 && r < rowCount()) {
                    moved_rows.append(r);
                }
            }
        }
        if (moved_rows.isEmpty()) {
            for (int r : selectedRowIndices()) moved_rows.append(r);
        }
        if (moved_rows.isEmpty() && currentRow() >= 0) {
            moved_rows.append(currentRow());
        }

        if (!moved_rows.isEmpty()) {
            event->setDropAction(Qt::CopyAction);
            event->accept();
            if (moved_rows.size() == 1) {
                int from_row = moved_rows.front();
                int to_row = PlaylistStore::computeInternalMoveTarget(from_row, insert_row, rowCount());
                if (from_row != to_row) {
                    emit rowMoved(from_row, to_row);
                }
            } else {
                emit rowsMoved(moved_rows, insert_row);
            }
        } else {
            event->ignore();
        }
        return;
    }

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

    QTableWidget::dropEvent(event);
}

}  // namespace monoflac
