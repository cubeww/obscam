#pragma once

#include "platform/DisplayInfo.h"
#include "platform/WindowTracker.h"

#include <QImage>
#include <QObject>
#include <QPoint>
#include <QPointer>
#include <QRect>
#include <QString>
#include <QVector>

namespace obscam::ui {

// Multi-monitor crosshair and circular magnified-lens overlay used for:
// - Mode::Window: hovering and clicking a top-level window (Specific window)
// - Mode::Area: clicking a hovered window/screen or click-dragging an arbitrary
//   rectangle (Select a recording area)
//
// Creates one native frameless pane per display so every monitor renders its
// own 1:1 physical snapshot at its native PerMonitorV2 DPI without stretching
// or clipping across mixed-DPI displays. Pressing Escape or right-clicking
// cancels cleanly.
class WindowPickerOverlay final : public QObject {
    Q_OBJECT

public:
    enum class Mode {
        Window,
        Area,
    };

    explicit WindowPickerOverlay(QObject *parent = nullptr);
    ~WindowPickerOverlay() override;

    void begin(Mode mode, quint32 excludePid = 0);
    void cancel();
    void hide();
    Mode mode() const { return m_mode; }

signals:
    void windowPicked(const obscam::platform::WindowInfo &info);
    void areaPicked(const QRect &physicalRect);
    void displayPicked(const obscam::platform::DisplayDescriptor &display);
    void cancelled();

private:
    class PickerPane;
    friend class PickerPane;

    struct PaintState {
        QRect highlightPhys;
        bool dimOutside = false;
        bool insetBorder = false;
        QString bannerText;
        QString pillPrimary;
        QString pillSecondary;
    };

    void teardownPanes(bool immediateDelete = false);
    void updateAllPanes();
    void updateHoverWindow();
    int displayIndexContaining(const QPoint &physicalPoint) const;
    QRect currentSelectionPhysical() const;
    QRect hoveredSnapRectPhysical() const;
    int dragThresholdPhysical() const;
    QPoint queryPhysicalCursor() const;
    QPoint queryMessagePhysicalCursor() const;
    PaintState buildPaintState() const;
    QImage samplePhysicalRegion(const QRect &srcPhys) const;

    void handleMouseMove(const QPoint &cursorPhys);
    void handleMousePress(Qt::MouseButton button, const QPoint &cursorPhys);
    void handleMouseRelease(Qt::MouseButton button, const QPoint &cursorPhys);

    Mode m_mode = Mode::Window;
    quint32 m_excludePid = 0;
    QVector<platform::DisplayDescriptor> m_displays;
    QVector<QImage> m_snapshots; // Per-display 1:1 physical snapshots
    QVector<QPointer<PickerPane>> m_panes;
    QPointer<PickerPane> m_keyboardGrabPane;
    QRect m_virtualPhys;
    QPoint m_cursorPhys;

    // Area press/drag state (click without exceeding threshold snaps to m_hoveredWindow)
    bool m_pressed = false;
    bool m_dragging = false;
    QPoint m_dragOriginPhys;

    // Window hover state
    platform::WindowInfo m_hoveredWindow;
    QRect m_hoveredSnapRect;
    bool m_active = false;
};

} // namespace obscam::ui
