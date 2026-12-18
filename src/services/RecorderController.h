#pragma once

#include "core/AppTypes.h"
#include "core/Settings.h"
#include "obs/EncoderFactory.h"
#include "obs/SidecarAudioWriter.h"
#include "obs/WebcamRecorder.h"

#include <QElapsedTimer>
#include <QObject>
#include <QString>
#include <cstdint>

#include <callback/calldata.h>

class QTimer;

namespace obscam {

class AppState;
class ObsEngine;
class StillCapture;

// Single authoritative dispatcher for recording start/stop/pause/cancel and
// still image capture. Shared by toolbar buttons, mode panel buttons, hotkeys,
// timers, and scheduled jobs.
class RecorderController final : public QObject {
    Q_OBJECT

public:
    RecorderController(AppState *state, ObsEngine *obsEngine, StillCapture *stillCapture, QObject *parent = nullptr);
    ~RecorderController() override;

    void shutdown();
    void setExternalTimeLimitMs(qint64 limitMs) { m_externalTimeLimitMs = limitMs; }
    bool supportsPause() const { return m_session.output != nullptr && m_session.supportsPause; }
    const Settings &activeSnapshot() const { return m_snapshot; }

public slots:
    void toggleRecord();
    void start();
    void startImmediate();
    void stop();
    void stopWithPostAction(PostRecordAction action, const QString &reason = {});
    void cancel();
    void togglePause();
    void setPaused(bool paused);
    void captureImage();
    void captureToClipboard();
    void toggleRepeatCapture();
    void updateLiveRegionCrop(const QRect &physicalRect);
    void setRegionBlur(bool enabled);
    void onTargetWindowLost();
    void onGameTargetLost();
    void syncIdleSources();

signals:
    void countdownUpdated(bool visible, int remainingSeconds, qreal progress);
    void recordingSaved(const QString &filePath);
    void recordingCompleted(const QString &filePath, bool automatic, obscam::PostRecordAction action);
    void stillSaved(const QString &filePath);
    void clipboardSaved();
    void recordingError(const QString &message);
    void hideMainWindowRequested(bool hide);

private:
    void startInternal(bool skipCountdown);
    void beginActualRecording();
    void finishStartRecording(quint64 sessionId);
    void onSourceReadyTick();
    void cancelSourceReadyWait();
    void stopRepeatCaptureIfInvalid();
    void onCountdownTick();
    void onTelemetryTick();
    void connectOutputSignals();
    void disconnectOutputSignals();

    static void onObsStart(void *param, calldata_t *cd);
    static void onObsStop(void *param, calldata_t *cd);
    static void onObsPause(void *param, calldata_t *cd);
    static void onObsUnpause(void *param, calldata_t *cd);

    void handleOutputStarted(quint64 sessionId);
    void handleOutputStopped(quint64 sessionId, int code, const QString &lastError);
    void handleOutputPaused(quint64 sessionId, bool paused);
    void applyProcessPriority(const QString &priority, bool restore);

    AppState *m_state = nullptr;
    ObsEngine *m_obs = nullptr;
    StillCapture *m_still = nullptr;

    Settings m_snapshot;
    CaptureMode m_snapshotMode = CaptureMode::None;
    CaptureTarget m_snapshotTarget;
    QString m_activeOutputPath;
    ActiveSessionObjects m_session;
    WebcamRecorder m_webcamRecorder;
    SidecarAudioWriter m_sidecarWriter;
    quint64 m_sessionId = 0;
    bool m_signalsConnected = false;
    bool m_cancelRequested = false;
    bool m_autoStopPending = false;
    PostRecordAction m_pendingPostAction = PostRecordAction::DoNothing;
    QString m_pendingStopReason;
    qint64 m_externalTimeLimitMs = -1;
    bool m_shuttingDown = false;

    QTimer *m_countdownTimer = nullptr;
    QElapsedTimer m_countdownClock;
    qint64 m_countdownTotalMs = 0;

    QTimer *m_sourceReadyTimer = nullptr;
    QElapsedTimer m_sourceReadyClock;
    bool m_waitingForSourceReady = false;
    bool m_sourceFrameSeen = false;
    uint64_t m_sourceReadyRenderTick = 0;
    quint64 m_waitingSessionId = 0;
    uint32_t m_pendingMixerMask = 0;
    uint32_t m_pendingSampleRate = 48000;
    int m_pendingChannels = 2;

    QTimer *m_telemetryTimer = nullptr;
    QElapsedTimer m_segmentClock;
    qint64 m_accumulatedMs = 0;

    QTimer *m_repeatStillTimer = nullptr;
    CaptureMode m_lastSyncedMode = CaptureMode::None;
    QSize m_lastSyncedRegionSize;
    QString m_lastSyncedVideoKey;
};

} // namespace obscam
