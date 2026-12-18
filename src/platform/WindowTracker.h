#pragma once

#include "core/Settings.h"

#include <QObject>
#include <QRect>
#include <QString>
#include <QVector>
#include <cstdint>

class QTimer;

namespace obscam::platform {

struct WindowInfo {
    quintptr hwnd = 0;
    quint32 pid = 0;
    QString exeName;     // Basename, e.g. "notepad.exe"
    QString className;   // Win32 window class
    QString title;       // Window title text
    QRect visibleRect;   // Physical bounds via DWMWA_EXTENDED_FRAME_BOUNDS
    bool minimized = false;

    bool isValid() const { return hwnd != 0 && pid != 0; }
};

// Enumerates and tracks a bound Win32 top-level window by HWND + PID + exe
// identity, reporting visible bounds (excluding invisible DWM shadow borders),
// title updates, minimize/restore transitions, and closure.
class WindowTracker final : public QObject {
    Q_OBJECT

public:
    explicit WindowTracker(QObject *parent = nullptr);

    void track(const WindowInfo &info);
    void clear();
    bool isTracking() const { return m_tracked.isValid(); }
    const WindowInfo &tracked() const { return m_tracked; }

    static quint32 currentProcessId();
    static WindowInfo inspectWindow(quintptr hwnd);
    static QRect clientRectOnScreen(quintptr hwnd);
    static WindowInfo foregroundWindow(quint32 excludePid = 0);
    static bool isWindowFullscreen(quintptr hwnd);
    static WindowInfo windowAtPoint(const QPoint &physicalPoint, quint32 excludePid = 0);
    // Resolves the snap target rectangle for area selection: returns the outer
    // DWM frame when hovering a window's non-client/title bar area, otherwise
    // descends through visible child HWNDs inside the client rect to snap to
    // content panes (e.g. client canvas, Explorer file list, sidebar).
    static QRect snapRectAtPoint(const QPoint &physicalPoint, quint32 excludePid = 0,
                                 WindowInfo *outWindow = nullptr);
    static QVector<WindowInfo> enumerateTopLevelWindows(quint32 excludePid = 0);

    // Inspects loaded graphics modules of pid (including 32-bit WOW64 processes)
    // against hooking flags. Returns true if an enabled graphics API is loaded.
    // Sets outAccessDenied when snapshot inspection is blocked (e.g. elevated process).
    static bool detectGraphicsApiForPid(quint32 pid, const HookingSettings &hooking, QString *outApi,
                                        bool *outAccessDenied = nullptr);

    // Encodes (title, className, exeName) into OBS's canonical "title:class:exe"
    // string used by window_capture and wasapi_process_output_capture.
    static QString encodeObsWindowString(const QString &title, const QString &className, const QString &exeName);

signals:
    void targetUpdated(const obscam::platform::WindowInfo &info);
    void targetLost();

private:
    void poll();

    QTimer *m_timer = nullptr;
    WindowInfo m_tracked;
};

} // namespace obscam::platform
