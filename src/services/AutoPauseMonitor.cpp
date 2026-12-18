#include "services/AutoPauseMonitor.h"

#include "core/AppState.h"
#include "core/Log.h"
#include "services/RecorderController.h"

#include <QTimer>

#ifdef _WIN32
#include <windows.h>
#endif

namespace obscam {
namespace {

constexpr const char *kLogCategory = "auto-pause";

} // namespace

AutoPauseMonitor::AutoPauseMonitor(AppState *state, RecorderController *recorder, QObject *parent)
    : QObject(parent)
    , m_state(state)
    , m_recorder(recorder)
{
    m_timer = new QTimer(this);
    m_timer->setInterval(500);
    connect(m_timer, &QTimer::timeout, this, &AutoPauseMonitor::onTick);

    connect(m_state, &AppState::phaseChanged, this, &AutoPauseMonitor::onPhaseChanged);
}

AutoPauseMonitor::~AutoPauseMonitor()
{
    shutdown();
}

void AutoPauseMonitor::shutdown()
{
    if (m_timer) {
        m_timer->stop();
    }
    m_autoPaused = false;
    m_waitingForResume = false;
}

quint32 AutoPauseMonitor::systemIdleMs()
{
#ifdef _WIN32
    LASTINPUTINFO lii{};
    lii.cbSize = sizeof(LASTINPUTINFO);
    if (!GetLastInputInfo(&lii)) {
        return 0;
    }
    // 32-bit wrap-safe subtraction matching GetLastInputInfo's dwTime domain.
    return static_cast<quint32>(GetTickCount() - lii.dwTime);
#else
    return 0;
#endif
}

void AutoPauseMonitor::onPhaseChanged()
{
    const RecorderPhase phase = m_state->phase();
    if (phase == RecorderPhase::Recording) {
        m_autoPaused = false;
        m_waitingForResume = false;
        if (!m_timer->isActive()) {
            m_timer->start();
        }
    } else if (phase == RecorderPhase::Paused) {
        if (m_waitingForResume) {
            m_autoPaused = true;
        }
    } else {
        m_timer->stop();
        m_autoPaused = false;
        m_waitingForResume = false;
    }
}

void AutoPauseMonitor::onTick()
{
    const CaptureMode mode = m_state->mode();
    const auto &rec = m_state->settings().recording;
    if (!isScreenMode(mode) || !rec.autoPauseEnabled || !m_recorder->supportsPause()) {
        return;
    }

    const RecorderPhase phase = m_state->phase();
    const quint32 idle = systemIdleMs();
    const quint32 thresholdMs = static_cast<quint32>(qBound(5, rec.autoPauseIdleSeconds, 300)) * 1000u;

    if (phase == RecorderPhase::Recording && !m_waitingForResume) {
        if (idle >= thresholdMs) {
            m_waitingForResume = true;
            m_autoPaused = true;
            Log::info(kLogCategory, QStringLiteral("Auto-pausing after %1 ms of inactivity.").arg(idle));
            m_state->showTransientStatus(QStringLiteral("Auto-paused due to inactivity."));
            m_recorder->setPaused(true);
        }
    } else if (phase == RecorderPhase::Paused && m_autoPaused) {
        if (idle < 1000u) {
            m_autoPaused = false;
            m_waitingForResume = false;
            Log::info(kLogCategory, QStringLiteral("User input detected; resuming recording."));
            m_state->showTransientStatus(QStringLiteral("Resumed recording."));
            m_recorder->setPaused(false);
        }
    }
}

} // namespace obscam
