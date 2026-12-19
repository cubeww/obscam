#include "platform/DisplayInfo.h"

#include <QCoreApplication>
#include <QGuiApplication>
#include <QScreen>
#include <QtMath>
#include <algorithm>
#include <limits>

#ifdef _WIN32
#include <windows.h>
#endif

namespace obscam::platform {
namespace {

#ifdef _WIN32
using GetDpiForMonitorFn = HRESULT(WINAPI *)(HMONITOR, int, UINT *, UINT *);

qreal queryMonitorScale(HMONITOR mon)
{
    static GetDpiForMonitorFn fn = []() -> GetDpiForMonitorFn {
        HMODULE mod = LoadLibraryW(L"shcore.dll");
        return mod ? reinterpret_cast<GetDpiForMonitorFn>(GetProcAddress(mod, "GetDpiForMonitor")) : nullptr;
    }();
    if (fn) {
        UINT dpiX = 96;
        UINT dpiY = 96;
        if (SUCCEEDED(fn(mon, 0 /*MDT_EFFECTIVE_DPI*/, &dpiX, &dpiY)) && dpiX > 0) {
            return static_cast<qreal>(dpiX) / 96.0;
        }
    }
    return 1.0;
}

BOOL CALLBACK enumMonitorProc(HMONITOR mon, HDC /*hdc*/, LPRECT /*lprc*/, LPARAM data)
{
    auto *list = reinterpret_cast<QVector<DisplayDescriptor> *>(data);
    MONITORINFOEXW mi{};
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(mon, &mi)) {
        return TRUE;
    }
    DisplayDescriptor d;
    d.deviceName = QString::fromWCharArray(mi.szDevice);
    DISPLAY_DEVICEW dd{};
    dd.cb = sizeof(dd);
    if (EnumDisplayDevicesW(mi.szDevice, 0, &dd, EDD_GET_DEVICE_INTERFACE_NAME)) {
        d.monitorDeviceId = QString::fromWCharArray(dd.DeviceID);
    }
    d.physicalRect = QRect(mi.rcMonitor.left, mi.rcMonitor.top,
                           mi.rcMonitor.right - mi.rcMonitor.left,
                           mi.rcMonitor.bottom - mi.rcMonitor.top);
    d.workAreaRect = QRect(mi.rcWork.left, mi.rcWork.top,
                           mi.rcWork.right - mi.rcWork.left,
                           mi.rcWork.bottom - mi.rcWork.top);
    d.scaleFactor = queryMonitorScale(mon);
    d.primary = (mi.dwFlags & MONITORINFOF_PRIMARY) != 0;
    list->push_back(d);
    return TRUE;
}
#endif

qint64 distSqToRect(const QRect &r, const QPoint &p)
{
    const qint64 dx = (p.x() < r.left()) ? (r.left() - p.x())
                                         : (p.x() > r.right() ? (p.x() - r.right()) : 0);
    const qint64 dy = (p.y() < r.top()) ? (r.top() - p.y())
                                        : (p.y() > r.bottom() ? (p.y() - r.bottom()) : 0);
    return dx * dx + dy * dy;
}

QPoint mapPointPhysToLog(const DisplayDescriptor &d, const QPoint &pt)
{
    const qreal dpr = (d.scaleFactor > 0.0) ? d.scaleFactor : 1.0;
    return QPoint(d.logicalRect.x() + qRound((pt.x() - d.physicalRect.x()) / dpr),
                  d.logicalRect.y() + qRound((pt.y() - d.physicalRect.y()) / dpr));
}

QPoint mapPointLogToPhys(const DisplayDescriptor &d, const QPoint &pt)
{
    const qreal dpr = (d.scaleFactor > 0.0) ? d.scaleFactor : 1.0;
    return QPoint(d.physicalRect.x() + qRound((pt.x() - d.logicalRect.x()) * dpr),
                  d.physicalRect.y() + qRound((pt.y() - d.logicalRect.y()) * dpr));
}

QRect mapRectWithinDisplay(const DisplayDescriptor &d, const QRect &rect)
{
    if (rect == d.physicalRect) {
        return d.logicalRect;
    }
    const qreal dpr = (d.scaleFactor > 0.0) ? d.scaleFactor : 1.0;
    const QPoint tl = mapPointPhysToLog(d, rect.topLeft());
    return QRect(tl.x(), tl.y(),
                 qMax(1, qRound(rect.width() / dpr)),
                 qMax(1, qRound(rect.height() / dpr)));
}

QScreen *matchQScreen(const DisplayDescriptor &d, const QList<QScreen *> &screens)
{
    for (QScreen *s : screens) {
        if (s && s->name().compare(d.deviceName, Qt::CaseInsensitive) == 0) {
            return s;
        }
    }
    if (d.primary) {
        if (QScreen *prim = QGuiApplication::primaryScreen()) {
            return prim;
        }
    }
    return nullptr;
}

} // namespace

QVector<DisplayDescriptor> DisplayInfo::enumerate()
{
    QVector<DisplayDescriptor> list;
#ifdef _WIN32
    EnumDisplayMonitors(nullptr, nullptr, enumMonitorProc, reinterpret_cast<LPARAM>(&list));
#endif
    const QList<QScreen *> screens = QGuiApplication::screens();
    if (list.isEmpty()) {
        for (int i = 0; i < screens.size(); ++i) {
            QScreen *s = screens[i];
            const qreal dpr = s->devicePixelRatio();
            const QRect g = s->geometry();
            const QRect a = s->availableGeometry();
            DisplayDescriptor d;
            d.deviceName = s->name();
            d.physicalRect = QRect(g.x(), g.y(), qRound(g.width() * dpr), qRound(g.height() * dpr));
            d.workAreaRect = QRect(a.x(), a.y(), qRound(a.width() * dpr), qRound(a.height() * dpr));
            d.logicalRect = g;
            d.scaleFactor = dpr;
            d.primary = (s == QGuiApplication::primaryScreen());
            list.push_back(d);
        }
    } else {
        for (DisplayDescriptor &d : list) {
            if (QScreen *s = matchQScreen(d, screens)) {
                d.logicalRect = s->geometry();
                if (s->devicePixelRatio() > 0.0) {
                    d.scaleFactor = s->devicePixelRatio();
                }
            } else {
                const qreal dpr = (d.scaleFactor > 0.0) ? d.scaleFactor : 1.0;
                d.logicalRect = QRect(d.physicalRect.x(), d.physicalRect.y(),
                                      qMax(1, qRound(d.physicalRect.width() / dpr)),
                                      qMax(1, qRound(d.physicalRect.height() / dpr)));
            }
        }
    }

    // Place primary display first, then left-to-right, top-to-bottom.
    std::stable_sort(list.begin(), list.end(), [](const DisplayDescriptor &a, const DisplayDescriptor &b) {
        if (a.primary != b.primary) {
            return a.primary;
        }
        if (a.physicalRect.x() != b.physicalRect.x()) {
            return a.physicalRect.x() < b.physicalRect.x();
        }
        return a.physicalRect.y() < b.physicalRect.y();
    });

    for (int i = 0; i < list.size(); ++i) {
        list[i].index = i;
        list[i].label = QCoreApplication::translate("Obscam", "Display %1").arg(i + 1);
    }
    return list;
}

DisplayDescriptor DisplayInfo::primaryDisplay()
{
    const QVector<DisplayDescriptor> list = enumerate();
    if (!list.isEmpty()) {
        return list.first();
    }
    DisplayDescriptor fallback;
    fallback.label = QCoreApplication::translate("Obscam", "Display %1").arg(1);
    fallback.deviceName = QStringLiteral("\\\\.\\DISPLAY1");
    fallback.physicalRect = QRect(0, 0, 1920, 1080);
    fallback.workAreaRect = QRect(0, 0, 1920, 1040);
    fallback.logicalRect = QRect(0, 0, 1920, 1080);
    fallback.primary = true;
    return fallback;
}

DisplayDescriptor DisplayInfo::findByDeviceName(const QString &deviceName, bool *matched)
{
    if (matched) {
        *matched = false;
    }
    const QVector<DisplayDescriptor> list = enumerate();
    if (!deviceName.isEmpty()) {
        for (const DisplayDescriptor &d : list) {
            if (d.deviceName.compare(deviceName, Qt::CaseInsensitive) == 0
                || (!d.monitorDeviceId.isEmpty()
                    && d.monitorDeviceId.compare(deviceName, Qt::CaseInsensitive) == 0)) {
                if (matched) {
                    *matched = true;
                }
                return d;
            }
        }
    }
    return list.isEmpty() ? primaryDisplay() : list.first();
}

QScreen *DisplayInfo::screenForDisplay(const DisplayDescriptor &display)
{
    const QList<QScreen *> screens = QGuiApplication::screens();
    if (QScreen *s = matchQScreen(display, screens)) {
        return s;
    }
    return screens.isEmpty() ? nullptr : screens.first();
}

DisplayDescriptor DisplayInfo::displayContaining(const QPoint &physicalPoint)
{
    const QVector<DisplayDescriptor> list = enumerate();
    for (const DisplayDescriptor &d : list) {
        if (d.physicalRect.contains(physicalPoint)) {
            return d;
        }
    }
    if (!list.isEmpty()) {
        int best = 0;
        qint64 bestDist = std::numeric_limits<qint64>::max();
        for (int i = 0; i < list.size(); ++i) {
            const qint64 dist = distSqToRect(list[i].physicalRect, physicalPoint);
            if (dist < bestDist) {
                bestDist = dist;
                best = i;
            }
        }
        return list[best];
    }
    return primaryDisplay();
}

QRect DisplayInfo::virtualPhysicalBounds()
{
    const QVector<DisplayDescriptor> list = enumerate();
    QRect bounds;
    for (const DisplayDescriptor &d : list) {
        bounds = bounds.united(d.physicalRect);
    }
    return bounds.isEmpty() ? QRect(0, 0, 1920, 1080) : bounds;
}

QRect DisplayInfo::clampRectToDisplay(const QRect &rect, const QPoint &anchorPoint)
{
    const QRect bounds = displayContaining(anchorPoint).physicalRect;
    const int w = qBound(16, rect.width(), qMax(16, bounds.width()));
    const int h = qBound(16, rect.height(), qMax(16, bounds.height()));
    const int maxX = bounds.x() + bounds.width() - w;
    const int maxY = bounds.y() + bounds.height() - h;
    const int x = qBound(bounds.x(), rect.x(), qMax(bounds.x(), maxX));
    const int y = qBound(bounds.y(), rect.y(), qMax(bounds.y(), maxY));
    return QRect(x, y, w, h);
}

QPoint DisplayInfo::physicalToLogical(const QPoint &pt)
{
    const QVector<DisplayDescriptor> list = enumerate();
    if (list.isEmpty()) {
        return pt;
    }
    for (const DisplayDescriptor &d : list) {
        if (d.physicalRect.contains(pt)) {
            return mapPointPhysToLog(d, pt);
        }
    }
    int best = 0;
    qint64 bestDist = std::numeric_limits<qint64>::max();
    for (int i = 0; i < list.size(); ++i) {
        const qint64 dist = distSqToRect(list[i].physicalRect, pt);
        if (dist < bestDist) {
            bestDist = dist;
            best = i;
        }
    }
    return mapPointPhysToLog(list[best], pt);
}

QRect DisplayInfo::physicalToLogical(const QRect &rect)
{
    const QVector<DisplayDescriptor> list = enumerate();
    if (list.isEmpty()) {
        return rect;
    }
    for (const DisplayDescriptor &d : list) {
        if (rect == d.physicalRect) {
            return d.logicalRect;
        }
    }
    int overlapCount = 0;
    int singleIdx = -1;
    QRect combined;
    for (int i = 0; i < list.size(); ++i) {
        const QRect inter = rect.intersected(list[i].physicalRect);
        if (!inter.isEmpty()) {
            ++overlapCount;
            singleIdx = i;
            combined = combined.united(mapRectWithinDisplay(list[i], inter));
        }
    }
    if (overlapCount > 1 && !combined.isEmpty()) {
        return combined;
    }
    const DisplayDescriptor d = (overlapCount == 1) ? list[singleIdx] : displayContaining(rect.center());
    return mapRectWithinDisplay(d, rect);
}

QPoint DisplayInfo::logicalToPhysical(const QPoint &pt)
{
    const QVector<DisplayDescriptor> list = enumerate();
    if (list.isEmpty()) {
        return pt;
    }
    for (const DisplayDescriptor &d : list) {
        if (d.logicalRect.contains(pt)) {
            return mapPointLogToPhys(d, pt);
        }
    }
    int best = 0;
    qint64 bestDist = std::numeric_limits<qint64>::max();
    for (int i = 0; i < list.size(); ++i) {
        const qint64 dist = distSqToRect(list[i].logicalRect, pt);
        if (dist < bestDist) {
            bestDist = dist;
            best = i;
        }
    }
    return mapPointLogToPhys(list[best], pt);
}

} // namespace obscam::platform
