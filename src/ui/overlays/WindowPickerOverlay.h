#pragma once

#include "platform/DisplayInfo.h"
#include "platform/WindowTracker.h"

#include <QImage>
#include <QPoint>
#include <QRect>
#include <QWidget>

namespace obscam::ui {

// Full-virtual-desktop crosshair and circular magnified-lens overlay used for:
// - Mode::Window: hovering and clicking a top-level window (Specific window)
// - Mode::Area: clicking a hovered window or click-dragging an arbitrary rectangle (Select a recording area)
// Pressing Escape or right-clicking cancels cleanly.
class WindowPickerOverlay final : public QWidget {
    Q_OBJECT

public:
    enum class Mode {
        Window,
        Area,
    };

    explicit WindowPickerOverlay(QWidget *parent = nullptr);

    void begin(Mode mode, quint32 excludePid = 0);
    void cancel();
    Mode mode() const { return m_mode; }

signals:
    void windowPicked(const obscam::platform::WindowInfo &info);
    void areaPicked(const QRect &physicalRect);
    void displayPicked(const obscam::platform::DisplayDescriptor &display);
    void cancelled();

protected:
    void paintEvent(QPaintEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;

private:
    void captureDesktopSnapshot();
    void updateHoverWindow();
    QRect currentSelectionPhysical() const;
    QRect hoveredSnapRectPhysical() const;
    int dragThresholdPhysical() const;
    QPoint queryPhysicalCursor() const;
    QPoint queryMessagePhysicalCursor() const;

    Mode m_mode = Mode::Window;
    quint32 m_excludePid = 0;
    QRect m_virtualPhys;
    QImage m_snapshot; // Exact 1:1 physical pixels covering m_virtualPhys
    QPoint m_cursorPhys;

    // Area press/drag state (click without exceeding threshold snaps to m_hoveredWindow)
    bool m_pressed = false;
    bool m_dragging = false;
    QPoint m_dragOriginPhys;

    // Window hover state
    platform::WindowInfo m_hoveredWindow;
    QRect m_hoveredSnapRect;
    bool m_active = false;
    bool m_keyboardGrabbed = false;
};

} // namespace obscam::ui
