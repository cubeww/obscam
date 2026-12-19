#pragma once

#include <QPoint>
#include <QRect>
#include <QString>
#include <QVector>

class QScreen;

namespace obscam::platform {

struct DisplayDescriptor {
    int index = 0;            // 0-based index (primary is kept at index 0 when available)
    QString deviceName;       // Win32 GDI device name, e.g. "\\\\.\\DISPLAY1"
    QString monitorDeviceId;  // Win32 monitor interface ID (matches OBS monitor_capture monitor_id)
    QString label;            // Localized display label, e.g. "Display 1"
    QRect physicalRect;       // Physical pixel bounds in virtual screen space
    QRect workAreaRect;       // Physical pixel work area (excluding taskbar)
    QRect logicalRect;        // Matching QScreen::geometry() in Qt logical coordinates
    qreal scaleFactor = 1.0;
    bool primary = false;
};

// Multi-monitor physical/logical geometry helper backed by Win32
// EnumDisplayMonitors / EnumDisplayDevicesW / GetDpiForMonitor paired with QScreen.
class DisplayInfo {
public:
    static QVector<DisplayDescriptor> enumerate();
    static DisplayDescriptor primaryDisplay();
    static DisplayDescriptor findByDeviceName(const QString &deviceName, bool *matched = nullptr);
    static QScreen *screenForDisplay(const DisplayDescriptor &display);
    static DisplayDescriptor displayContaining(const QPoint &physicalPoint);
    static QRect virtualPhysicalBounds();

    // Clamps a rectangle of size rect.size() inside the physical bounds of the
    // display containing its center (shrinking only if larger than the display).
    static QRect clampRectToDisplay(const QRect &rect, const QPoint &anchorPoint);

    // Converts between Win32 physical pixel coordinates and Qt's logical global
    // coordinates using the exact matched display's physical/logical bounds.
    static QPoint physicalToLogical(const QPoint &pt);
    static QRect physicalToLogical(const QRect &rect);
    static QPoint logicalToPhysical(const QPoint &pt);
};

} // namespace obscam::platform
