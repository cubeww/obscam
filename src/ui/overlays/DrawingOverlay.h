#pragma once

#include <QColor>
#include <QPointF>
#include <QPolygonF>
#include <QRect>
#include <QString>
#include <QVector>
#include <QWidget>

class QLineEdit;

namespace obscam {
class ObsEngine;
}

namespace obscam::ui {

enum class DrawingTool {
    Cursor,
    Pen,
    Highlighter,
    Line,
    Arrow,
    Box,
    Ellipse,
    Numbering,
    Text,
    Eraser,
};

// Transparent frameless live annotation canvas covering the active screen
// capture bounds. Excluded from screen capture (WDA_EXCLUDEFROMCAPTURE) so
// strokes are never doubled; instead, every change is pushed into SceneGraph's
// Annotation overlay layer. Click-through while the Cursor tool is active.
class DrawingOverlay final : public QWidget {
    Q_OBJECT

public:
    explicit DrawingOverlay(ObsEngine *obsEngine, QWidget *parent = nullptr);

    void setActive(bool active, const QRect &physicalBounds = {});
    bool isActive() const { return m_active; }
    void setBoundsPhysical(const QRect &physicalBounds);
    QRect boundsPhysical() const { return m_physicalBounds; }

    void setTool(DrawingTool tool);
    DrawingTool tool() const { return m_tool; }

    void setWhiteboard(bool enabled);
    void toggleWhiteboard() { setWhiteboard(!m_whiteboard); }
    bool isWhiteboard() const { return m_whiteboard; }

    void setActiveColor(const QColor &color);
    QColor activeColor() const;

    void setActiveStrokeWidth(int px);
    int activeStrokeWidth() const;

    void setFontSize(int px);
    int fontSize() const { return m_fontSize; }

    void undo();
    void redo();
    void clearAll();
    bool canUndo() const { return !m_undoStack.isEmpty(); }
    bool canRedo() const { return !m_redoStack.isEmpty(); }
    int itemCount() const { return m_items.size(); }

signals:
    void stateChanged();
    void closeRequested();
    void activated();

protected:
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void showEvent(QShowEvent *event) override;

private:
    struct StrokeItem {
        DrawingTool tool = DrawingTool::Pen;
        QColor color{255, 0, 0};
        int width = 6;
        int fontSize = 24;
        QPolygonF points; // in physical pixels relative to m_physicalBounds.topLeft()
        QString text;
        int number = 0;
    };

    void pushUndoSnapshot();
    bool eraseAt(const QPointF &physPos);
    void beginInlineText(const QPointF &physPos, const QPoint &localPos);
    void commitInlineText(bool accept);
    int nextNumber() const;
    QPointF localToPhysical(const QPointF &local) const;
    void paintItem(QPainter &p, const StrokeItem &item) const;
    void publishToScene();
    void refreshClickThrough();

    ObsEngine *m_obs = nullptr;
    bool m_active = false;
    QRect m_physicalBounds{0, 0, 1920, 1080};

    DrawingTool m_tool = DrawingTool::Pen;
    bool m_whiteboard = false;
    QColor m_drawColor{255, 0, 0};
    QColor m_highlighterColor{255, 255, 0};
    int m_drawWidth = 6;
    int m_highlighterWidth = 20;
    int m_fontSize = 24;

    QVector<StrokeItem> m_items;
    QVector<QVector<StrokeItem>> m_undoStack;
    QVector<QVector<StrokeItem>> m_redoStack;

    bool m_dragging = false;
    bool m_eraseSnapshotTaken = false;
    StrokeItem m_preview;
    bool m_hasPreview = false;

    QLineEdit *m_inlineEdit = nullptr;
    QPointF m_inlinePhysPos;
};

} // namespace obscam::ui
