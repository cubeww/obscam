#pragma once

#include <QElapsedTimer>
#include <QObject>
#include <memory>

class QDialog;
class QLabel;
class QTimer;

namespace obscam {

class AppState;
class ObsEngine;
class RecorderController;

// Watches elapsed time, written file size, and combined audio peak levels while
// recording, triggering RecorderController::stopWithPostAction once a configured
// AutoCompleteSettings threshold is met.
class AutoCompleteMonitor final : public QObject {
    Q_OBJECT

public:
    AutoCompleteMonitor(AppState *state, ObsEngine *obsEngine, RecorderController *recorder, QObject *parent = nullptr);
    ~AutoCompleteMonitor() override;

    void shutdown();

private:
    void onPhaseChanged();
    void onTick();
    void resetSilence();
    void showSilenceWarning(int remainingSec);
    void updateSilenceWarning(int remainingSec);
    void closeSilenceWarning();

    AppState *m_state = nullptr;
    ObsEngine *m_obs = nullptr;
    RecorderController *m_recorder = nullptr;
    QTimer *m_timer = nullptr;

    QElapsedTimer m_silenceClock;
    bool m_silenceRunning = false;
    bool m_triggered = false;

    std::unique_ptr<QDialog> m_warnDialog;
    QLabel *m_warnLabel = nullptr;
    int m_lastWarnSec = -1;
};

} // namespace obscam
