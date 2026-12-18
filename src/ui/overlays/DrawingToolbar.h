#pragma once

#include "ui/overlays/DrawingOverlay.h"

#include <QHash>
#include <QRect>
#include <QWidget>

class QPushButton;
class QToolButton;

namespace obscam::ui {

// Narrow two-column dark floating drawing toolbar (67x354, matching B243 / u-drawfull.jpg).
class DrawingToolbar final : public QWidget {
    Q_OBJECT

public:
    explicit DrawingToolbar(DrawingOverlay *overlay, QWidget *parent = nullptr);

    void showDockedTo(const QRect &physicalBounds);
    void hideToolbar();
    void refreshFromOverlay();

signals:
    void closeRequested();

protected:
    bool nativeEvent(const QByteArray &eventType, void *message, qintptr *result) override;
    void keyPressEvent(QKeyEvent *event) override;
    void showEvent(QShowEvent *event) override;

private:
    void openWidthMenu();

    DrawingOverlay *m_overlay = nullptr;
    QToolButton *m_boardBtn = nullptr;
    QHash<DrawingTool, QToolButton *> m_toolBtns;
    QToolButton *m_clearBtn = nullptr;
    QPushButton *m_colorSwatch = nullptr;
    QToolButton *m_widthBtn = nullptr;
    QToolButton *m_undoBtn = nullptr;
    QToolButton *m_redoBtn = nullptr;
};

} // namespace obscam::ui
