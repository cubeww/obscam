#include "platform/WindowTracker.h"

#include <QFileInfo>
#include <QTimer>

#ifdef _WIN32
#include <windows.h>
#include <dwmapi.h>
#include <tlhelp32.h>
#ifndef DWMWA_EXTENDED_FRAME_BOUNDS
#define DWMWA_EXTENDED_FRAME_BOUNDS 9
#endif
#ifndef DWMWA_CLOAKED
#define DWMWA_CLOAKED 14
#endif
#endif

namespace obscam::platform {
namespace {

#ifdef _WIN32
QString queryProcessExeName(DWORD pid)
{
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!h) {
        return {};
    }
    wchar_t buf[MAX_PATH * 4]{};
    DWORD len = static_cast<DWORD>(std::size(buf));
    QString exe;
    if (QueryFullProcessImageNameW(h, 0, buf, &len) && len > 0) {
        exe = QFileInfo(QString::fromWCharArray(buf, static_cast<int>(len))).fileName();
    }
    CloseHandle(h);
    return exe;
}

bool isWindowCloaked(HWND hwnd)
{
    DWORD cloaked = 0;
    if (SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked, sizeof(cloaked)))) {
        return cloaked != 0;
    }
    return false;
}

QRect queryVisibleRect(HWND hwnd)
{
    RECT r{};
    if (!IsIconic(hwnd) && SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof(r)))) {
        if (r.right > r.left && r.bottom > r.top) {
            return QRect(r.left, r.top, r.right - r.left, r.bottom - r.top);
        }
    }
    if (GetWindowRect(hwnd, &r)) {
        return QRect(r.left, r.top, r.right - r.left, r.bottom - r.top);
    }
    return {};
}

bool isCandidateTopLevelWindow(HWND hwnd, quint32 excludePid)
{
    if (!hwnd || !IsWindowVisible(hwnd) || isWindowCloaked(hwnd)) {
        return false;
    }
    if (GetAncestor(hwnd, GA_ROOT) != hwnd) {
        return false;
    }
    const LONG_PTR exStyle = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    if (exStyle & WS_EX_TOOLWINDOW) {
        return false;
    }
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid == 0 || (excludePid != 0 && pid == excludePid)) {
        return false;
    }
    wchar_t cls[256]{};
    const int clsLen = GetClassNameW(hwnd, cls, static_cast<int>(std::size(cls)));
    if (clsLen > 0) {
        const QString c = QString::fromWCharArray(cls, clsLen);
        if (c == QLatin1String("Progman") || c == QLatin1String("WorkerW")
            || c == QLatin1String("Shell_TrayWnd") || c == QLatin1String("Shell_SecondaryTrayWnd")
            || c == QLatin1String("Windows.UI.Core.CoreWindow")) {
            return false;
        }
    }
    if (GetWindowTextLengthW(hwnd) <= 0) {
        return false;
    }
    if (!IsIconic(hwnd)) {
        const QRect vr = queryVisibleRect(hwnd);
        if (vr.width() < 24 || vr.height() < 24) {
            return false;
        }
    }
    return true;
}

bool isIgnoredSnapChildClass(const QString &cls)
{
    return cls == QLatin1String("TITLE_BAR_SCAFFOLDING_WINDOW_CLASS")
           || cls == QLatin1String("InputNonClientPointerSource")
           || cls == QLatin1String("ApplicationFrameInputSinkWindow")
           || cls == QLatin1String("Microsoft.UI.Content.DesktopChildSiteBridge")
           || cls == QLatin1String("Intermediate D3D Window")
           || cls == QLatin1String("ScrollBar")
           || cls == QLatin1String("Button")
           || cls == QLatin1String("Static");
}

struct EnumCtx {
    quint32 excludePid = 0;
    QVector<WindowInfo> list;
};

BOOL CALLBACK enumWindowsProc(HWND hwnd, LPARAM lParam)
{
    auto *ctx = reinterpret_cast<EnumCtx *>(lParam);
    if (!isCandidateTopLevelWindow(hwnd, ctx->excludePid)) {
        return TRUE;
    }
    WindowInfo info = WindowTracker::inspectWindow(reinterpret_cast<quintptr>(hwnd));
    if (info.isValid() && !info.title.isEmpty()) {
        ctx->list.push_back(info);
    }
    return TRUE;
}
#endif

QString encodePart(QString s)
{
    s.replace(QStringLiteral("#"), QStringLiteral("#22"));
    s.replace(QStringLiteral(":"), QStringLiteral("#3A"));
    return s;
}

} // namespace

WindowTracker::WindowTracker(QObject *parent)
    : QObject(parent)
{
    m_timer = new QTimer(this);
    m_timer->setInterval(50);
    connect(m_timer, &QTimer::timeout, this, &WindowTracker::poll);
}

void WindowTracker::track(const WindowInfo &info)
{
    m_tracked = info;
    if (m_tracked.isValid()) {
        m_timer->start();
    } else {
        m_timer->stop();
    }
}

void WindowTracker::clear()
{
    m_timer->stop();
    m_tracked = {};
}

quint32 WindowTracker::currentProcessId()
{
#ifdef _WIN32
    return static_cast<quint32>(GetCurrentProcessId());
#else
    return 0;
#endif
}

WindowInfo WindowTracker::inspectWindow(quintptr hwndVal)
{
    WindowInfo info;
#ifdef _WIN32
    auto *hwnd = reinterpret_cast<HWND>(hwndVal);
    if (!hwnd || !IsWindow(hwnd)) {
        return info;
    }
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid == 0) {
        return info;
    }
    info.hwnd = hwndVal;
    info.pid = static_cast<quint32>(pid);
    info.exeName = queryProcessExeName(pid);

    wchar_t cls[256]{};
    const int clsLen = GetClassNameW(hwnd, cls, static_cast<int>(std::size(cls)));
    if (clsLen > 0) {
        info.className = QString::fromWCharArray(cls, clsLen);
    }

    const int titleLen = GetWindowTextLengthW(hwnd);
    if (titleLen > 0) {
        QString t(titleLen + 1, QChar());
        const int copied = GetWindowTextW(hwnd, reinterpret_cast<wchar_t *>(t.data()), titleLen + 1);
        t.truncate(copied);
        info.title = t.trimmed();
    }

    info.minimized = IsIconic(hwnd) != FALSE;
    info.visibleRect = queryVisibleRect(hwnd);
#else
    Q_UNUSED(hwndVal)
#endif
    return info;
}

QRect WindowTracker::clientRectOnScreen(quintptr hwndVal)
{
#ifdef _WIN32
    auto *hwnd = reinterpret_cast<HWND>(hwndVal);
    if (!hwnd || !IsWindow(hwnd) || IsIconic(hwnd)) {
        return {};
    }
    RECT cr{};
    if (!GetClientRect(hwnd, &cr) || cr.right <= cr.left || cr.bottom <= cr.top) {
        return {};
    }
    POINT tl{cr.left, cr.top};
    if (!ClientToScreen(hwnd, &tl)) {
        return {};
    }
    return QRect(tl.x, tl.y, cr.right - cr.left, cr.bottom - cr.top);
#else
    Q_UNUSED(hwndVal)
    return {};
#endif
}

WindowInfo WindowTracker::foregroundWindow(quint32 excludePid)
{
#ifdef _WIN32
    HWND hwnd = GetForegroundWindow();
    if (!hwnd) {
        return {};
    }
    hwnd = GetAncestor(hwnd, GA_ROOT);
    if (!hwnd || !IsWindowVisible(hwnd) || IsIconic(hwnd) || isWindowCloaked(hwnd)) {
        return {};
    }
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid == 0 || (excludePid != 0 && static_cast<quint32>(pid) == excludePid)) {
        return {};
    }
    return inspectWindow(reinterpret_cast<quintptr>(hwnd));
#else
    Q_UNUSED(excludePid)
    return {};
#endif
}

bool WindowTracker::isWindowFullscreen(quintptr hwndVal)
{
#ifdef _WIN32
    auto *hwnd = reinterpret_cast<HWND>(hwndVal);
    if (!hwnd || !IsWindow(hwnd) || IsIconic(hwnd)) {
        return false;
    }
    HMONITOR mon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (!mon || !GetMonitorInfoW(mon, &mi)) {
        return false;
    }
    const QRect vr = queryVisibleRect(hwnd);
    const QRect mr(mi.rcMonitor.left, mi.rcMonitor.top, mi.rcMonitor.right - mi.rcMonitor.left,
                   mi.rcMonitor.bottom - mi.rcMonitor.top);
    return vr.width() >= mr.width() && vr.height() >= mr.height()
           && vr.left() <= mr.left() + 1 && vr.top() <= mr.top() + 1;
#else
    Q_UNUSED(hwndVal)
    return false;
#endif
}

bool WindowTracker::detectGraphicsApiForPid(quint32 pid, const HookingSettings &hooking, QString *outApi,
                                            bool *outAccessDenied)
{
    if (outApi) {
        outApi->clear();
    }
    if (outAccessDenied) {
        *outAccessDenied = false;
    }
#ifdef _WIN32
    if (pid == 0) {
        return false;
    }
    HANDLE snap = INVALID_HANDLE_VALUE;
    DWORD lastErr = 0;
    for (int attempt = 0; attempt < 3; ++attempt) {
        snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid);
        if (snap != INVALID_HANDLE_VALUE) {
            break;
        }
        lastErr = GetLastError();
        if (lastErr != ERROR_BAD_LENGTH) {
            break;
        }
    }
    if (snap == INVALID_HANDLE_VALUE) {
        if (outAccessDenied && (lastErr == ERROR_ACCESS_DENIED || lastErr == ERROR_PARTIAL_COPY)) {
            *outAccessDenied = true;
        }
        return false;
    }

    // Track highest-priority detected API rather than returning on the first DLL,
    // because DX12/Vulkan apps commonly also load dxgi/opengl32 indirectly.
    bool hasDx12 = false;
    bool hasVulkan = false;
    bool hasDx11 = false;
    bool hasDx10 = false;
    bool hasDx9 = false;
    bool hasDx8 = false;
    bool hasDdraw = false;
    bool hasGl = false;

    MODULEENTRY32W me{};
    me.dwSize = sizeof(me);
    if (Module32FirstW(snap, &me)) {
        do {
            const QString mod = QString::fromWCharArray(me.szModule).toLower();
            if (mod == QLatin1String("d3d12.dll")) {
                hasDx12 = true;
            } else if (mod == QLatin1String("vulkan-1.dll")) {
                hasVulkan = true;
            } else if (mod == QLatin1String("d3d11.dll")) {
                hasDx11 = true;
            } else if (mod == QLatin1String("d3d10.dll") || mod == QLatin1String("d3d10_1.dll")) {
                hasDx10 = true;
            } else if (mod == QLatin1String("d3d9.dll")) {
                hasDx9 = true;
            } else if (mod == QLatin1String("d3d8.dll")) {
                hasDx8 = true;
            } else if (mod == QLatin1String("ddraw.dll")) {
                hasDdraw = true;
            } else if (mod == QLatin1String("opengl32.dll")) {
                hasGl = true;
            }
        } while (Module32NextW(snap, &me));
    }
    CloseHandle(snap);

    auto pick = [&](bool present, bool enabled, const QString &label) -> bool {
        if (present && enabled) {
            if (outApi) {
                *outApi = label;
            }
            return true;
        }
        return false;
    };

    if (pick(hasDx12, hooking.directX12, QStringLiteral("dx12"))) return true;
    if (pick(hasVulkan, hooking.vulkan, QStringLiteral("vulkan"))) return true;
    if (pick(hasDx11, hooking.directX11, QStringLiteral("dx11"))) return true;
    if (pick(hasDx10, hooking.directX10, QStringLiteral("dx10"))) return true;
    if (pick(hasDx9, hooking.directX9, QStringLiteral("dx9"))) return true;
    if (pick(hasDx8, hooking.directX8, QStringLiteral("dx8"))) return true;
    if (pick(hasDdraw, hooking.directDraw || hooking.directX7, QStringLiteral("ddraw"))) return true;
    if (pick(hasGl, hooking.openGl, QStringLiteral("opengl"))) return true;
    return false;
#else
    Q_UNUSED(pid)
    Q_UNUSED(hooking)
    return false;
#endif
}

WindowInfo WindowTracker::windowAtPoint(const QPoint &physicalPoint, quint32 excludePid)
{
#ifdef _WIN32
    // Walk top-level windows in Z-order (front to back) so we skip our own
    // fullscreen picker overlay and any excluded-PID windows cleanly.
    for (HWND hwnd = GetTopWindow(nullptr); hwnd != nullptr; hwnd = GetWindow(hwnd, GW_HWNDNEXT)) {
        if (IsIconic(hwnd)) {
            continue;
        }
        if (!isCandidateTopLevelWindow(hwnd, excludePid)) {
            continue;
        }
        const QRect vr = queryVisibleRect(hwnd);
        if (vr.contains(physicalPoint)) {
            return inspectWindow(reinterpret_cast<quintptr>(hwnd));
        }
    }
#else
    Q_UNUSED(physicalPoint)
    Q_UNUSED(excludePid)
#endif
    return {};
}

QRect WindowTracker::snapRectAtPoint(const QPoint &physicalPoint, quint32 excludePid, WindowInfo *outWindow)
{
    const WindowInfo top = windowAtPoint(physicalPoint, excludePid);
    if (outWindow) {
        *outWindow = top;
    }
    if (!top.isValid() || !top.visibleRect.isValid()) {
        return {};
    }
    const QRect outer = top.visibleRect;
#ifdef _WIN32
    auto *topHwnd = reinterpret_cast<HWND>(top.hwnd);
    if (!topHwnd || !IsWindow(topHwnd)) {
        return outer;
    }
    const QRect client = clientRectOnScreen(top.hwnd).intersected(outer);
    if (!client.isValid() || client.width() < 24 || client.height() < 24 || !client.contains(physicalPoint)) {
        // Cursor is on the title bar or window frame -> snap to the whole outer window.
        return outer;
    }

    QRect best = client;
    HWND cur = topHwnd;
    constexpr int kMaxDepth = 16;
    constexpr int kMinPaneW = 48;
    constexpr int kMinPaneH = 36;
    for (int depth = 0; depth < kMaxDepth; ++depth) {
        HWND matched = nullptr;
        QRect matchedRect;
        for (HWND ch = GetTopWindow(cur); ch != nullptr; ch = GetWindow(ch, GW_HWNDNEXT)) {
            if (!IsWindowVisible(ch)) {
                continue;
            }
            const LONG_PTR ex = GetWindowLongPtrW(ch, GWL_EXSTYLE);
            if (ex & WS_EX_TRANSPARENT) {
                continue;
            }
            RECT r{};
            if (!GetWindowRect(ch, &r) || r.right <= r.left || r.bottom <= r.top) {
                continue;
            }
            const QRect clipped = QRect(r.left, r.top, r.right - r.left, r.bottom - r.top).intersected(best);
            if (!clipped.contains(physicalPoint) || clipped.width() < kMinPaneW || clipped.height() < kMinPaneH) {
                continue;
            }
            wchar_t cls[256]{};
            const int clsLen = GetClassNameW(ch, cls, static_cast<int>(std::size(cls)));
            if (clsLen > 0 && isIgnoredSnapChildClass(QString::fromWCharArray(cls, clsLen))) {
                continue;
            }
            matched = ch;
            matchedRect = clipped;
            break;
        }
        if (!matched) {
            break;
        }
        cur = matched;
        best = matchedRect;
    }
    return best;
#else
    return outer;
#endif
}

QVector<WindowInfo> WindowTracker::enumerateTopLevelWindows(quint32 excludePid)
{
#ifdef _WIN32
    EnumCtx ctx;
    ctx.excludePid = excludePid;
    EnumWindows(enumWindowsProc, reinterpret_cast<LPARAM>(&ctx));
    return ctx.list;
#else
    Q_UNUSED(excludePid)
    return {};
#endif
}

QString WindowTracker::encodeObsWindowString(const QString &title, const QString &className, const QString &exeName)
{
    return encodePart(title) + QLatin1Char(':') + encodePart(className) + QLatin1Char(':') + encodePart(exeName);
}

void WindowTracker::poll()
{
    if (!m_tracked.isValid()) {
        m_timer->stop();
        return;
    }
#ifdef _WIN32
    auto *hwnd = reinterpret_cast<HWND>(m_tracked.hwnd);
    if (!IsWindow(hwnd) || !IsWindowVisible(hwnd)) {
        clear();
        emit targetLost();
        return;
    }
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (static_cast<quint32>(pid) != m_tracked.pid) {
        clear();
        emit targetLost();
        return;
    }
    const QString exe = queryProcessExeName(pid);
    if (!m_tracked.exeName.isEmpty() && !exe.isEmpty()
        && exe.compare(m_tracked.exeName, Qt::CaseInsensitive) != 0) {
        clear();
        emit targetLost();
        return;
    }

    WindowInfo updated = m_tracked;
    updated.minimized = IsIconic(hwnd) != FALSE;
    if (!updated.minimized) {
        const QRect vr = queryVisibleRect(hwnd);
        if (vr.width() > 0 && vr.height() > 0) {
            updated.visibleRect = vr;
        }
    }
    const int titleLen = GetWindowTextLengthW(hwnd);
    if (titleLen > 0) {
        QString t(titleLen + 1, QChar());
        const int copied = GetWindowTextW(hwnd, reinterpret_cast<wchar_t *>(t.data()), titleLen + 1);
        t.truncate(copied);
        const QString trimmed = t.trimmed();
        if (!trimmed.isEmpty()) {
            updated.title = trimmed;
        }
    }

    if (updated.minimized != m_tracked.minimized || updated.visibleRect != m_tracked.visibleRect
        || updated.title != m_tracked.title) {
        m_tracked = updated;
        emit targetUpdated(m_tracked);
    }
#endif
}

} // namespace obscam::platform
