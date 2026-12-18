#pragma once

#include <QObject>
#include <cstdint>

class QTimer;

namespace obscam {

class AppState;
class RecorderController;

// Monitors Win32 GetLastInputInfo() idle time during Screen Recording Mode when
// autoPauseEnabled is active. Pauses after autoPauseIdleSeconds of inactivity
// and resumes automatically only if this monitor initiated the pause.
class AutoPauseMonitor final : public QObject {
    Q_OBJECT

public:
    AutoPauseMonitor(AppState *state, RecorderController *recorder, QObject *parent = nullptr);
    ~AutoPauseMonitor() override;

    void shutdown();

private:
    static quint32 systemIdleMs();
    void onPhaseChanged();
    void onTick();

    AppState *m_state = nullptr;
    RecorderController *m_recorder = nullptr;
    QTimer *m_timer = nullptr;
    bool m_autoPaused = false;
    bool m_waitingForResume = false;
};

} // namespace obscam
