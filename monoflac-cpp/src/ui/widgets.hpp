#pragma once

#include <vector>

#include <QDragEnterEvent>
#include <QDragLeaveEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QList>
#include <QMimeData>
#include <QMouseEvent>
#include <QPoint>
#include <QSlider>
#include <QStringList>
#include <QTableWidget>
#include <QTimer>
#include <QWheelEvent>

namespace monoflac {

inline constexpr int kTrackPathRole = Qt::UserRole + 10;

// QSlider that jumps immediately to the exact clicked position on the groove
// and supports smooth dragging without fighting periodic clock updates.
class ClickSeekSlider : public QSlider {
    Q_OBJECT

public:
    explicit ClickSeekSlider(Qt::Orientation orientation, QWidget* parent = nullptr);

    bool isDragging() const { return dragging_; }

signals:
    void dragStarted();
    void dragMoved(int value);
    void seekCommitted(int value);

protected:
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;

private:
    int valueForMousePos(const QPointF& pos) const;
    bool dragging_ = false;
};

// Modern dark playlist table supporting:
// 1. Multi-selection via drag rubber-band, Ctrl+A, Shift+Click, Ctrl+Click
// 2. External drag-out of selected tracks (text/uri-list, gnome-copied-files, text/plain) to Audacious / file managers
// 3. Exact positional internal drag-and-drop reordering (single or multi-row, including ABOVE row 0)
// 4. Exact positional external file/folder drag-and-drop insertion
// 5. Crisp studio sky-cyan horizontal drop insertion indicator and centered empty state
class PlaylistTableWidget : public QTableWidget {
    Q_OBJECT

public:
    explicit PlaylistTableWidget(QWidget* parent = nullptr);
    void cancelHover();
    void setDragSelectEnabled(bool enabled);
    bool isDragSelectEnabled() const { return drag_select_enabled_; }
    std::vector<int> selectedRowIndices() const;

signals:
    void rowMoved(int from_row, int to_row);
    void rowsMoved(const QList<int>& rows, int insert_row);
    void filesDroppedAt(const QStringList& paths, int insert_row);
    void rowHovered(int row, const QPoint& viewport_pos);
    void rowHoverCleared();

protected:
    bool viewportEvent(QEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void leaveEvent(QEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    QMimeData* mimeData(const QList<QTableWidgetItem*>& items) const override;
    Qt::DropActions supportedDropActions() const override;
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dragMoveEvent(QDragMoveEvent* event) override;
    void dragLeaveEvent(QDragLeaveEvent* event) override;
    void dropEvent(QDropEvent* event) override;

private:
    int computeInsertRowForPos(const QPoint& pos) const;
    void clearDropIndicator();
    void updateDragSelection(const QPoint& vp_pos);
    void onDragSelectAutoScroll();

    int drop_insert_row_ = -1;
    QTimer* hover_timer_ = nullptr;
    QTimer* autoscroll_timer_ = nullptr;
    int pending_hover_row_ = -1;
    int shown_hover_row_ = -1;
    QPoint pending_hover_pos_;

    bool drag_select_enabled_ = false;
    bool drag_select_active_ = false;
    bool drag_anchor_below_end_ = false;
    bool drag_moved_ = false;
    int drag_anchor_row_ = -1;
    bool pending_item_drag_ = false;
    int pending_click_row_ = -1;
    QPoint drag_origin_vp_;
    QPoint drag_current_vp_;
};

}  // namespace monoflac
