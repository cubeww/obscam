#include "platform/DisplayInfo.h"

#include <QCoreApplication>
#include <QGuiApplication>
#include <QScreen>
#include <QtMath>
#include <algorithm>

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

} // namespace

QVector<DisplayDescriptor> DisplayInfo::enumerate()
{
    QVector<DisplayDescriptor> list;
#ifdef _WIN32
    EnumDisplayMonitors(nullptr, nullptr, enumMonitorProc, reinterpret_cast<LPARAM>(&list));
#endif
    if (list.isEmpty()) {
        const QList<QScreen *> screens = QGuiApplication::screens();
        for (int i = 0; i < screens.size(); ++i) {
            QScreen *s = screens[i];
            const qreal dpr = s->devicePixelRatio();
            const QRect g = s->geometry();
            const QRect a = s->availableGeometry();
            DisplayDescriptor d;
            d.deviceName = s->name();
            d.physicalRect = QRect(g.x(), g.y(), qRound(g.width() * dpr), qRound(g.height() * dpr));
            d.workAreaRect = QRect(a.x(), a.y(), qRound(a.width() * dpr), qRound(a.height() * dpr));
            d.scaleFactor = dpr;
            d.primary = (s == QGuiApplication::primaryScreen());
            list.push_back(d);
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
    fallback.primary = true;
    return fallback;
}

DisplayDescriptor DisplayInfo::displayContaining(const QPoint &physicalPoint)
{
    const QVector<DisplayDescriptor> list = enumerate();
    for (const DisplayDescriptor &d : list) {
        if (d.physicalRect.contains(physicalPoint)) {
            return d;
        }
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
    for (QScreen *s : QGuiApplication::screens()) {
        const qreal dpr = s->devicePixelRatio();
        const QRect g = s->geometry();
        const QRect phys(g.x(), g.y(), qRound(g.width() * dpr), qRound(g.height() * dpr));
        if (phys.contains(pt)) {
            return QPoint(g.x() + qRound((pt.x() - g.x()) / dpr),
                          g.y() + qRound((pt.y() - g.y()) / dpr));
        }
    }
    return pt;
}

QRect DisplayInfo::physicalToLogical(const QRect &rect)
{
    const QPoint tl = physicalToLogical(rect.topLeft());
    const DisplayDescriptor d = displayContaining(rect.center());
    const qreal dpr = (d.scaleFactor > 0.0) ? d.scaleFactor : 1.0;
    return QRect(tl.x(), tl.y(),
                 qMax(1, qRound(rect.width() / dpr)),
                 qMax(1, qRound(rect.height() / dpr)));
}

QPoint DisplayInfo::logicalToPhysical(const QPoint &pt)
{
    for (QScreen *s : QGuiApplication::screens()) {
        const QRect g = s->geometry();
        if (g.contains(pt)) {
            const qreal dpr = s->devicePixelRatio();
            return QPoint(g.x() + qRound((pt.x() - g.x()) * dpr),
                          g.y() + qRound((pt.y() - g.y()) * dpr));
        }
    }
    return pt;
}

} // namespace obscam::platform
