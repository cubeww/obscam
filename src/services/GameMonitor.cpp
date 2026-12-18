#include "services/GameMonitor.h"

#include "core/AppState.h"
#include "core/Log.h"
#include "obs/ObsEngine.h"
#include "ui/overlays/FpsHudOverlay.h"

#include <QFileInfo>
#include <QMetaObject>
#include <QTimer>
#include <QtMath>
#include <cstring>

#ifdef _WIN32
#include <windows.h>
#endif

namespace obscam {
namespace {

constexpr const char *kLogCategory = "game-monitor";

bool isShellClass(const QString &cls)
{
    return cls == QLatin1String("Progman") || cls == QLatin1String("WorkerW")
           || cls == QLatin1String("Shell_TrayWnd") || cls == QLatin1String("Shell_SecondaryTrayWnd")
           || cls == QLatin1String("Windows.UI.Core.CoreWindow");
}

bool isShellOrSystemExe(const QString &exeLower, bool allowUwp)
{
    if (exeLower.isEmpty()) {
        return true;
    }
    if (!allowUwp && exeLower == QLatin1String("applicationframehost.exe")) {
        return true;
    }
    return exeLower == QLatin1String("explorer.exe")
           || exeLower == QLatin1String("searchhost.exe")
           || exeLower == QLatin1String("startmenuexperiencehost.exe")
           || exeLower == QLatin1String("textinputhost.exe")
           || exeLower == QLatin1String("shellexperiencehost.exe")
           || exeLower == QLatin1String("dwm.exe")
           || exeLower == QLatin1String("lockapp.exe")
           || exeLower == QLatin1String("taskmgr.exe")
           || exeLower == QLatin1String("obscam.exe");
}

bool isForegroundMatchingOrSelf(quintptr gameHwnd, quint32 selfPid)
{
#ifdef _WIN32
    HWND fg = GetForegroundWindow();
    if (!fg) {
        return false;
    }
    HWND root = GetAncestor(fg, GA_ROOT);
    if (root && reinterpret_cast<quintptr>(root) == gameHwnd) {
        return true;
    }
    DWORD pid = 0;
    GetWindowThreadProcessId(root ? root : fg, &pid);
    return pid != 0 && static_cast<quint32>(pid) == selfPid;
#else
    Q_UNUSED(gameHwnd)
    Q_UNUSED(selfPid)
    return true;
#endif
}

} // namespace

GameMonitor::GameMonitor(AppState *state, ObsEngine *obsEngine, ui::FpsHudOverlay *hudOverlay, QObject *parent)
    : QObject(parent)
    , m_state(state)
    , m_obs(obsEngine)
    , m_hud(hudOverlay)
{
    m_timer = new QTimer(this);
    m_timer->setInterval(250);
    connect(m_timer, &QTimer::timeout, this, &GameMonitor::poll);

    connect(m_state, &AppState::phaseChanged, this, [this]() {
        if (m_active) {
            updateOverlaysForState();
        }
    });
    connect(m_state, &AppState::settingsChanged, this, [this]() {
        if (!m_active) {
            return;
        }
        // Immediately drop a hooked game if the user just blocked its process while idle.
        if (m_hooked && !m_state->isSessionActive()) {
            platform::WindowInfo info;
            info.hwnd = m_hookedHwnd;
            info.pid = m_hookedPid;
            info.exeName = m_hookedExe;
            info.className = m_hookedClass;
            if (isProcessIgnored(info)) {
                Log::info(kLogCategory, QStringLiteral("Unhooking blocked game process: %1").arg(m_hookedExe));
                if (m_obs && m_obs->isInitialized()) {
                    m_obs->sceneGraph().setGameCaptureTargetWindow({});
                }
                clearHookedTarget(false);
                return;
            }
        }
        updateOverlaysForState();
    });
}

GameMonitor::~GameMonitor()
{
    setActive(false);
}

void GameMonitor::setActive(bool active)
{
    if (m_active == active) {
        return;
    }
    m_active = active;
    if (!m_active) {
        m_timer->stop();
        m_fpsMonitor.stop();
        detachSource();
        m_pendingCandidate = {};
        m_pendingApi.clear();
        if (m_obs && m_obs->isInitialized()) {
            m_obs->sceneGraph().updateFpsTextOverlay(false, 0, {}, false, false, {});
        }
        if (m_hud) {
            m_hud->hideOverlay();
        }
        clearHookedTarget(false);
        return;
    }

    m_fpsMonitor.start();
    ensureSourceAttached();
    poll();
    m_timer->start();
}

void GameMonitor::refreshOverlays()
{
    if (m_active) {
        updateOverlaysForState();
    }
}

void GameMonitor::ensureSourceAttached()
{
    if (!m_obs || !m_obs->isInitialized()) {
        detachSource();
        return;
    }
    obs_source_t *src = m_obs->sceneGraph().primarySource();
    if (!src) {
        detachSource();
        return;
    }
    const char *id = obs_source_get_id(src);
    if (!id || std::strcmp(id, "game_capture") != 0) {
        detachSource();
        return;
    }

    if (m_attachedWeak) {
        if (obs_source_t *existing = obs_weak_source_get_source(m_attachedWeak)) {
            const bool same = (existing == src);
            obs_source_release(existing);
            if (same) {
                return;
            }
        }
        detachSource();
    }

    ++m_attachGen;
    m_attachedWeak = obs_source_get_weak_source(src);
    if (signal_handler_t *sh = obs_source_get_signal_handler(src)) {
        signal_handler_connect(sh, "hooked", onObsHooked, this);
        signal_handler_connect(sh, "unhooked", onObsUnhooked, this);
    }

    // Check if the game_capture source is already hooked (e.g. reused instance).
    if (proc_handler_t *ph = obs_source_get_proc_handler(src)) {
        calldata_t cd{};
        if (proc_handler_call(ph, "get_hooked", &cd)) {
            if (calldata_bool(&cd, "hooked")) {
                const char *t = calldata_string(&cd, "title");
                const char *c = calldata_string(&cd, "class");
                const char *e = calldata_string(&cd, "executable");
                handleHooked(m_attachGen,
                             t ? QString::fromUtf8(t) : QString(),
                             c ? QString::fromUtf8(c) : QString(),
                             e ? QString::fromUtf8(e) : QString());
            }
        }
        calldata_free(&cd);
    }
}

void GameMonitor::detachSource()
{
    ++m_attachGen;
    if (!m_attachedWeak) {
        return;
    }
    if (obs_initialized()) {
        if (obs_source_t *src = obs_weak_source_get_source(m_attachedWeak)) {
            if (signal_handler_t *sh = obs_source_get_signal_handler(src)) {
                signal_handler_disconnect(sh, "hooked", onObsHooked, this);
                signal_handler_disconnect(sh, "unhooked", onObsUnhooked, this);
            }
            obs_source_release(src);
        }
    }
    obs_weak_source_release(m_attachedWeak);
    m_attachedWeak = nullptr;
}

bool GameMonitor::isProcessIgnored(const platform::WindowInfo &info) const
{
    const auto &hooking = m_state->settings().hooking;
    if (isShellClass(info.className)) {
        return true;
    }
    const QString exeLower = info.exeName.trimmed().toLower();
    if (isShellOrSystemExe(exeLower, hooking.uwp)) {
        return true;
    }
    if (hooking.disableDxOnBrowsers
        && (exeLower == QLatin1String("firefox.exe") || exeLower == QLatin1String("iexplore.exe"))) {
        return true;
    }
    const QString baseLower = QFileInfo(exeLower).completeBaseName();
    for (const QString &raw : hooking.blockedProcesses) {
        const QString entry = raw.trimmed().toLower();
        if (entry.isEmpty()) {
            continue;
        }
        if (entry == exeLower || entry == baseLower || entry == (baseLower + QLatin1String(".exe"))) {
            return true;
        }
    }
    return false;
}

void GameMonitor::poll()
{
    if (!m_active || !m_obs || !m_obs->isInitialized()) {
        return;
    }
    ensureSourceAttached();
    const quint32 selfPid = platform::WindowTracker::currentProcessId();

    // Validate the currently hooked game window and refresh its geometry/size.
    if (m_hooked) {
        if (m_hookedHwnd != 0) {
            const platform::WindowInfo cur = platform::WindowTracker::inspectWindow(m_hookedHwnd);
            if (!cur.isValid() || (m_hookedPid != 0 && cur.pid != m_hookedPid)) {
                Log::info(kLogCategory, QStringLiteral("Hooked game window closed: %1").arg(m_hookedExe));
                m_obs->sceneGraph().setGameCaptureTargetWindow({});
                clearHookedTarget(true);
            } else {
                QSize nextSize = m_hookedSize;
                if (obs_source_t *src = m_obs->sceneGraph().primarySource()) {
                    const uint32_t sw = obs_source_get_width(src);
                    const uint32_t sh = obs_source_get_height(src);
                    if (sw >= 16 && sh >= 16) {
                        nextSize = QSize(static_cast<int>(sw), static_cast<int>(sh));
                    }
                }
                if (nextSize.width() < 16 && cur.visibleRect.width() >= 16) {
                    nextSize = cur.visibleRect.size();
                }

                const QRect clientRect = cur.minimized
                                             ? QRect()
                                             : platform::WindowTracker::clientRectOnScreen(m_hookedHwnd);
                const QRect anchorRect = clientRect.isValid() ? clientRect : cur.visibleRect;
                const QString nextTitle = cur.title.isEmpty() ? m_hookedTitle : cur.title;
                if (anchorRect != m_hookedRect || cur.minimized != m_hookedMinimized
                    || nextSize != m_hookedSize || nextTitle != m_hookedTitle) {
                    m_hookedRect = anchorRect;
                    m_hookedMinimized = cur.minimized;
                    m_hookedSize = nextSize;
                    m_hookedTitle = nextTitle;
                    CaptureTarget t = m_state->target();
                    t.gameWindowRect = m_hookedRect;
                    t.gameMinimized = m_hookedMinimized;
                    t.gameSize = m_hookedSize;
                    t.gameWindowTitle = m_hookedTitle;
                    m_state->setTarget(t);
                }
            }
        }
    }

    // While idle, inspect the foreground window for a compatible graphics target.
    if (!m_state->isSessionActive()) {
        if (!m_hooked && m_pendingCandidate.isValid() && isProcessIgnored(m_pendingCandidate)) {
            m_pendingCandidate = {};
            m_pendingApi.clear();
            m_obs->sceneGraph().setGameCaptureTargetWindow({});
        }
        const platform::WindowInfo fg = platform::WindowTracker::foregroundWindow(selfPid);
        if (fg.isValid() && fg.hwnd != m_hookedHwnd && !isProcessIgnored(fg)) {
            QString api;
            bool accessDenied = false;
            const bool apiOk = platform::WindowTracker::detectGraphicsApiForPid(
                fg.pid, m_state->settings().hooking, &api, &accessDenied);
            const bool allowAttempt = apiOk || (accessDenied && platform::WindowTracker::isWindowFullscreen(fg.hwnd));
            if (allowAttempt) {
                const QString obsWin = platform::WindowTracker::encodeObsWindowString(
                    fg.title, fg.className, fg.exeName);
                m_pendingCandidate = fg;
                m_pendingApi = api;
                m_obs->sceneGraph().setGameCaptureTargetWindow(obsWin);
            }
        }
    }

    updateOverlaysForState();
}

void GameMonitor::onObsHooked(void *param, calldata_t *cd)
{
    auto *self = static_cast<GameMonitor *>(param);
    if (!self) {
        return;
    }
    const quint64 gen = self->m_attachGen;
    const char *t = calldata_string(cd, "title");
    const char *c = calldata_string(cd, "class");
    const char *e = calldata_string(cd, "executable");
    const QString title = t ? QString::fromUtf8(t) : QString();
    const QString cls = c ? QString::fromUtf8(c) : QString();
    const QString exe = e ? QString::fromUtf8(e) : QString();
    QMetaObject::invokeMethod(self, [self, gen, title, cls, exe]() {
        self->handleHooked(gen, title, cls, exe);
    }, Qt::QueuedConnection);
}

void GameMonitor::onObsUnhooked(void *param, calldata_t * /*cd*/)
{
    auto *self = static_cast<GameMonitor *>(param);
    if (!self) {
        return;
    }
    const quint64 gen = self->m_attachGen;
    QMetaObject::invokeMethod(self, [self, gen]() {
        self->handleUnhooked(gen);
    }, Qt::QueuedConnection);
}

void GameMonitor::handleHooked(quint64 gen, const QString &title, const QString &cls, const QString &exe)
{
    if (!m_active || gen != m_attachGen || exe.isEmpty()) {
        return;
    }

    platform::WindowInfo matched;
    if (m_pendingCandidate.isValid()
        && m_pendingCandidate.exeName.compare(exe, Qt::CaseInsensitive) == 0
        && (cls.isEmpty() || m_pendingCandidate.className == cls)) {
        matched = platform::WindowTracker::inspectWindow(m_pendingCandidate.hwnd);
    }
    if (!matched.isValid()) {
        const auto all = platform::WindowTracker::enumerateTopLevelWindows(platform::WindowTracker::currentProcessId());
        for (const auto &w : all) {
            if (w.exeName.compare(exe, Qt::CaseInsensitive) == 0
                && (cls.isEmpty() || w.className == cls)) {
                matched = w;
                if (title.isEmpty() || w.title == title) {
                    break;
                }
            }
        }
    }

    QString api;
    if (matched.isValid()) {
        platform::WindowTracker::detectGraphicsApiForPid(matched.pid, m_state->settings().hooking, &api);
    }
    if (api.isEmpty() && m_pendingCandidate.exeName.compare(exe, Qt::CaseInsensitive) == 0) {
        api = m_pendingApi;
    }

    QSize sz;
    if (m_obs && m_obs->isInitialized()) {
        if (obs_source_t *src = m_obs->sceneGraph().primarySource()) {
            const uint32_t sw = obs_source_get_width(src);
            const uint32_t sh = obs_source_get_height(src);
            if (sw >= 16 && sh >= 16) {
                sz = QSize(static_cast<int>(sw), static_cast<int>(sh));
            }
        }
    }
    if (sz.width() < 16 && matched.isValid() && matched.visibleRect.width() >= 16) {
        sz = matched.visibleRect.size();
    }

    m_hooked = true;
    m_hookedHwnd = matched.hwnd;
    m_hookedPid = matched.pid;
    m_hookedExe = exe;
    m_hookedClass = cls;
    m_hookedTitle = title.isEmpty() ? matched.title : title;
    m_hookedApi = api;
    const QRect clientRect = (matched.isValid() && !matched.minimized)
                                 ? platform::WindowTracker::clientRectOnScreen(matched.hwnd)
                                 : QRect();
    m_hookedRect = clientRect.isValid() ? clientRect : matched.visibleRect;
    m_hookedSize = sz;
    m_hookedMinimized = matched.minimized;
    m_fpsMonitor.setTargetPid(m_hookedPid);

    Log::info(kLogCategory, QStringLiteral("game_capture hooked: %1 (%2) %3x%4")
                                .arg(m_hookedExe, m_hookedApi.isEmpty() ? QStringLiteral("unknown") : m_hookedApi)
                                .arg(m_hookedSize.width())
                                .arg(m_hookedSize.height()));

    CaptureTarget t = m_state->target();
    t.gameWindowHandle = m_hookedHwnd;
    t.gameWindowTitle = m_hookedTitle;
    t.gameWindowRect = m_hookedRect;
    t.gameMinimized = m_hookedMinimized;
    t.gameProcess = m_hookedExe;
    t.gameApi = m_hookedApi;
    t.gameSize = m_hookedSize;
    m_state->setTarget(t);

    updateOverlaysForState();
}

void GameMonitor::handleUnhooked(quint64 gen)
{
    if (!m_active || gen != m_attachGen) {
        return;
    }
    if (!m_hooked) {
        return;
    }
    Log::info(kLogCategory, QStringLiteral("game_capture unhooked: %1").arg(m_hookedExe));
    m_pendingCandidate = {};
    m_pendingApi.clear();
    if (m_obs && m_obs->isInitialized()) {
        m_obs->sceneGraph().setGameCaptureTargetWindow({});
    }
    clearHookedTarget(true);
}

void GameMonitor::clearHookedTarget(bool emitLost)
{
    const bool wasHooked = m_hooked || !m_state->target().gameProcess.isEmpty();
    m_hooked = false;
    m_hookedHwnd = 0;
    m_hookedPid = 0;
    m_hookedExe.clear();
    m_hookedClass.clear();
    m_hookedTitle.clear();
    m_hookedApi.clear();
    m_hookedRect = {};
    m_hookedSize = {};
    m_hookedMinimized = false;
    m_fpsMonitor.setTargetPid(0);

    if (m_hud) {
        m_hud->hideOverlay();
    }
    if (m_obs && m_obs->isInitialized()) {
        m_obs->sceneGraph().updateFpsTextOverlay(false, 0, {}, false, false, {});
    }

    if (wasHooked) {
        CaptureTarget t = m_state->target();
        t.gameWindowHandle = 0;
        t.gameWindowTitle.clear();
        t.gameWindowRect = {};
        t.gameMinimized = false;
        t.gameProcess.clear();
        t.gameApi.clear();
        t.gameSize = {};
        m_state->setTarget(t);
        if (emitLost) {
            emit gameLost();
        }
    }
}

void GameMonitor::updateOverlaysForState()
{
    if (!m_active || !m_hooked) {
        if (m_hud) {
            m_hud->hideOverlay();
        }
        if (m_obs && m_obs->isInitialized()) {
            m_obs->sceneGraph().updateFpsTextOverlay(false, 0, {}, false, false, {});
        }
        return;
    }

    const Settings &s = m_state->settings();
    const RecorderPhase phase = m_state->phase();
    const bool recording = (phase == RecorderPhase::Recording || phase == RecorderPhase::Starting
                            || phase == RecorderPhase::Stopping);
    const bool paused = (phase == RecorderPhase::Paused);
    double fps = 0.0;
    if (!m_fpsMonitor.sampleFps(&fps)) {
        fps = obs_initialized() ? obs_get_active_fps() : 0.0;
    }
    const QString fpsText = QString::number(qMax(0, qRound(fps)));

    if (m_hud) {
        const quint32 selfPid = platform::WindowTracker::currentProcessId();
        const bool showHud = s.fps.showOverlay && !m_hookedMinimized && m_hookedRect.isValid()
                             && (m_hookedHwnd == 0 || isForegroundMatchingOrSelf(m_hookedHwnd, selfPid));
        m_hud->updateOverlay(showHud, m_hookedRect, s.fps.anchorIndex, fpsText, recording, paused);
    }

    if (m_obs && m_obs->isInitialized()) {
        QSize canvas = m_obs->baseSize();
        if (canvas.width() < 16 || canvas.height() < 16) {
            canvas = m_hookedSize;
        }
        m_obs->sceneGraph().updateFpsTextOverlay(s.general.showFpsInVideo, s.fps.anchorIndex,
                                                 fpsText, recording, paused, canvas);
    }
}

} // namespace obscam
