#pragma once

#include <QDragEnterEvent>
#include <QDragLeaveEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QMouseEvent>
#include <QPoint>
#include <QSlider>
#include <QStringList>
#include <QTableWidget>
#include <QTimer>
#include <QWheelEvent>

namespace monoflac {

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
// 1. Exact positional drag-and-drop row reordering (including dropping ABOVE row 0)
// 2. Exact positional external file/folder drag-and-drop insertion
// 3. Crisp studio sky-cyan horizontal drop insertion indicator and centered empty state
class PlaylistTableWidget : public QTableWidget {
    Q_OBJECT

public:
    explicit PlaylistTableWidget(QWidget* parent = nullptr);
    void cancelHover();

signals:
    void rowMoved(int from_row, int to_row);
    void filesDroppedAt(const QStringList& paths, int insert_row);
    void rowHovered(int row, const QPoint& viewport_pos);
    void rowHoverCleared();

protected:
    bool viewportEvent(QEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void leaveEvent(QEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dragMoveEvent(QDragMoveEvent* event) override;
    void dragLeaveEvent(QDragLeaveEvent* event) override;
    void dropEvent(QDropEvent* event) override;

private:
    int computeInsertRowForPos(const QPoint& pos) const;
    void clearDropIndicator();

    int drop_insert_row_ = -1;
    QTimer* hover_timer_ = nullptr;
    int pending_hover_row_ = -1;
    int shown_hover_row_ = -1;
    QPoint pending_hover_pos_;
};

}  // namespace monoflac
