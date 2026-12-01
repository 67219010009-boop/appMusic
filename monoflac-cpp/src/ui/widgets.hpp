#pragma once

#include <QDragEnterEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QMouseEvent>
#include <QSlider>
#include <QStringList>
#include <QTableWidget>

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

// Audacious-style playlist table supporting:
// 1. Internal drag-and-drop row reordering (emits rowMoved without Qt cell corruption)
// 2. External file/folder drag-and-drop (emits filesDropped)
class PlaylistTableWidget : public QTableWidget {
    Q_OBJECT

public:
    explicit PlaylistTableWidget(QWidget* parent = nullptr);

signals:
    void rowMoved(int from_row, int to_row);
    void filesDropped(const QStringList& paths);

protected:
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dragMoveEvent(QDragMoveEvent* event) override;
    void dropEvent(QDropEvent* event) override;
};

}  // namespace monoflac
