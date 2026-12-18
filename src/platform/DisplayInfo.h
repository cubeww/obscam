#pragma once

#include <QPoint>
#include <QRect>
#include <QString>
#include <QVector>

namespace obscam::platform {

struct DisplayDescriptor {
    int index = 0;         // 0-based index (primary is kept at index 0 when available)
    QString deviceName;    // e.g. "\\\\.\\DISPLAY1"
    QString label;         // e.g. "Display 1"
    QRect physicalRect;    // Physical pixel bounds in virtual screen space
    QRect workAreaRect;    // Physical pixel work area (excluding taskbar)
    qreal scaleFactor = 1.0;
    bool primary = false;
};

// Multi-monitor physical/logical geometry helper backed by Win32
// EnumDisplayMonitors / GetDpiForMonitor (with QScreen fallback).
class DisplayInfo {
public:
    static QVector<DisplayDescriptor> enumerate();
    static DisplayDescriptor primaryDisplay();
    static DisplayDescriptor displayContaining(const QPoint &physicalPoint);
    static QRect virtualPhysicalBounds();

    // Clamps a rectangle of size rect.size() inside the physical bounds of the
    // display containing its center (shrinking only if larger than the display).
    static QRect clampRectToDisplay(const QRect &rect, const QPoint &anchorPoint);

    // Converts a physical screen point/rect to Qt's logical global coordinates
    // using the matching screen's DPR (exact identity at 100% DPI).
    static QPoint physicalToLogical(const QPoint &pt);
    static QRect physicalToLogical(const QRect &rect);
    static QPoint logicalToPhysical(const QPoint &pt);
};

} // namespace obscam::platform
