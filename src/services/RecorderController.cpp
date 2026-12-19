#include "services/RecorderController.h"

#include "core/AppState.h"
#include "core/Log.h"
#include "core/OutputNaming.h"
#include "media/MediaProbe.h"
#include "obs/AudioOnlyOutput.h"
#include "obs/FfmpegMediaOutput.h"
#include "obs/ObsEngine.h"
#include "obs/StillCapture.h"

#include <QClipboard>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QMetaObject>
#include <QStorageInfo>
#include <QTimer>
#include <QtMath>

#ifdef _WIN32
#include <windows.h>
#endif

namespace obscam {
namespace {

constexpr const char *kLogCategory = "recorder";

QString makeVideoFormatKey(const Settings &s)
{
    const auto &vf = s.videoFormat;
    const auto &rec = s.recording;
    return QStringLiteral("%1|%2|%3|%4|%5|%6|%7|%8")
        .arg(vf.sizeMode)
        .arg(vf.customWidth)
        .arg(vf.customHeight)
        .arg(vf.fpsNum)
        .arg(vf.fpsDen)
        .arg(vf.activeProfile().colorSpace)
        .arg(rec.enhancedCapture ? 1 : 0)
        .arg(rec.captureMethod);
}

QString stopCodeMessage(int code, const QString &lastError)
{
    if (!lastError.isEmpty()) {
        return lastError;
    }
    switch (code) {
    case OBS_OUTPUT_SUCCESS:
        return {};
    case OBS_OUTPUT_BAD_PATH:
        return QCoreApplication::translate("Obscam", "Invalid output file path.");
    case OBS_OUTPUT_NO_SPACE:
        return QCoreApplication::translate("Obscam", "Not enough free disk space.");
    case OBS_OUTPUT_UNSUPPORTED:
        return QCoreApplication::translate("Obscam", "Selected format or encoder is unsupported.");
    case OBS_OUTPUT_ENCODE_ERROR:
        return QCoreApplication::translate("Obscam", "An error occurred while encoding.");
    default:
        return QCoreApplication::translate("Obscam", "Recording stopped with error code %1.").arg(code);
    }
}

} // namespace

RecorderController::RecorderController(AppState *state, ObsEngine *obsEngine, StillCapture *stillCapture, QObject *parent)
    : QObject(parent)
    , m_state(state)
    , m_obs(obsEngine)
    , m_still(stillCapture)
{
    m_countdownTimer = new QTimer(this);
    m_countdownTimer->setInterval(33);
    connect(m_countdownTimer, &QTimer::timeout, this, &RecorderController::onCountdownTick);

    m_sourceReadyTimer = new QTimer(this);
    m_sourceReadyTimer->setInterval(15);
    connect(m_sourceReadyTimer, &QTimer::timeout, this, &RecorderController::onSourceReadyTick);

    m_telemetryTimer = new QTimer(this);
    m_telemetryTimer->setInterval(120);
    connect(m_telemetryTimer, &QTimer::timeout, this, &RecorderController::onTelemetryTick);

    m_repeatStillTimer = new QTimer(this);
    connect(m_repeatStillTimer, &QTimer::timeout, this, &RecorderController::captureImage);

    connect(m_state, &AppState::modeChanged, this, [this]() {
        stopRepeatCaptureIfInvalid();
        syncIdleSources();
    });
    connect(m_state, &AppState::targetChanged, this, [this]() {
        stopRepeatCaptureIfInvalid();
        syncIdleSources();
    });
    connect(m_state, &AppState::readinessChanged, this, [this]() {
        stopRepeatCaptureIfInvalid();
    });
    connect(m_state, &AppState::settingsChanged, this, [this]() {
        if (m_obs && m_obs->isInitialized()) {
            m_obs->audioRouter().sync(m_state->mode(), m_state->target(),
                                      m_state->settings().audio, m_state->settings().recording);
            const auto &aud = m_state->settings().audio;
            const bool devSpkOn = aud.recordSound && aud.speakerEnabled;
            m_obs->sceneGraph().syncDeviceAudioState(devSpkOn ? 0x1u : 0x0u, !devSpkOn);
            const auto &rec = m_state->settings().recording;
            const bool baseCursor = rec.showCursor && !SceneGraph::shouldMouseFxOwnCursor(m_state->mode(), rec);
            m_obs->sceneGraph().updateCursorVisibility(baseCursor);
            if (!m_state->isSessionActive() && makeVideoFormatKey(m_state->settings()) != m_lastSyncedVideoKey) {
                syncIdleSources();
            }
        }
        if (m_repeatStillTimer->isActive()) {
            if (!m_state->settings().image.repeatCapture || !m_state->stillCaptureReady()) {
                m_repeatStillTimer->stop();
                m_state->showTransientStatus(tr("Repeated image capture stopped."));
            } else {
                const int ms = qMax(100, qRound(m_state->settings().image.repeatIntervalSec * 1000.0));
                m_repeatStillTimer->setInterval(ms);
            }
        }
    });

    connect(m_still, &StillCapture::captured, this, [this](const QString &path) {
        m_state->showTransientStatus(tr("Image saved: %1").arg(QFileInfo(path).fileName()));
        emit stillSaved(path);
    });
    connect(m_still, &StillCapture::clipboardCaptured, this, [this](const QImage &image) {
        if (QClipboard *cb = QGuiApplication::clipboard()) {
            cb->setImage(image);
            m_state->showTransientStatus(tr("Screenshot copied to clipboard."));
            emit clipboardSaved();
        }
    });
    connect(m_still, &StillCapture::failed, this, [this](const QString &, const QString &err) {
        m_state->showTransientStatus(tr("Image capture failed: %1").arg(err));
    });

    syncIdleSources();
}

RecorderController::~RecorderController()
{
    shutdown();
}

void RecorderController::shutdown()
{
    if (m_shuttingDown) {
        return;
    }
    m_shuttingDown = true;
    m_countdownTimer->stop();
    cancelSourceReadyWait();
    m_telemetryTimer->stop();
    m_repeatStillTimer->stop();
    emit countdownUpdated(false, 0, 0.0);

    if (m_session.output) {
        disconnectOutputSignals();
        if (obs_output_active(m_session.output)) {
            obs_output_stop(m_session.output);
            // Allow the muxer up to 3 seconds to finalize cleanly on app exit.
            QElapsedTimer wait;
            wait.start();
            while (obs_output_active(m_session.output) && wait.elapsed() < 3000) {
                QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents, 50);
            }
            if (obs_output_active(m_session.output)) {
                obs_output_force_stop(m_session.output);
            }
        }
        m_session.releaseAll();
    }
    m_sidecarWriter.stop(false);
    m_webcamRecorder.stop(true);
    m_webcamRecorder.release();
    applyProcessPriority(QString(), true);
}

void RecorderController::syncIdleSources()
{
    if (!m_obs || !m_obs->isInitialized()) {
        return;
    }
    const CaptureMode mode = m_state->mode();
    const CaptureTarget &target = m_state->target();

    if (m_state->isSessionActive()) {
        if ((mode == CaptureMode::Rectangle || mode == CaptureMode::AroundMouse)
            && m_lastSyncedMode == mode) {
            m_obs->sceneGraph().updateRegionCrop(target.regionRect);
        }
        return;
    }

    // Fast path for high-frequency Around Mouse movement and Rectangle drag moves
    // when neither the mode, region dimensions, nor video format settings changed.
    const QString videoKey = makeVideoFormatKey(m_state->settings());
    if ((mode == CaptureMode::Rectangle || mode == CaptureMode::AroundMouse)
        && m_lastSyncedMode == mode
        && target.regionRect.size() == m_lastSyncedRegionSize
        && videoKey == m_lastSyncedVideoKey
        && m_obs->sceneGraph().updateRegionCrop(target.regionRect)) {
        return;
    }

    m_obs->audioRouter().sync(mode, target, m_state->settings().audio, m_state->settings().recording);

    QSize baseSize;
    m_obs->sceneGraph().configure(mode, target, m_state->settings().recording, &baseSize, true);
    const auto &rec = m_state->settings().recording;
    const bool baseCursor = rec.showCursor && !SceneGraph::shouldMouseFxOwnCursor(mode, rec);
    m_obs->sceneGraph().updateCursorVisibility(baseCursor);
    const auto &aud = m_state->settings().audio;
    const bool devSpkOn = aud.recordSound && aud.speakerEnabled;
    m_obs->sceneGraph().syncDeviceAudioState(devSpkOn ? 0x1u : 0x0u, !devSpkOn);
    m_lastSyncedMode = mode;
    m_lastSyncedRegionSize = target.regionRect.size();
    m_lastSyncedVideoKey = videoKey;

    if (mode == CaptureMode::Fullscreen || mode == CaptureMode::Rectangle
        || mode == CaptureMode::AroundMouse
        || (mode == CaptureMode::SpecificWindow
            && (target.windowState == TargetWindowState::Selected
                || target.windowState == TargetWindowState::Minimized))
        || (mode == CaptureMode::Game && !target.gameProcess.isEmpty())
        || (mode == CaptureMode::Device && !target.deviceId.isEmpty())) {
        const auto &vf = m_state->settings().videoFormat;
        const bool rec601 = (vf.activeProfile().colorSpace == QLatin1String("Rec. 601"));
        const QSize outSize = EncoderFactory::resolveOutputSize(vf, baseSize, true);
        m_obs->reconfigureVideo(baseSize, outSize, static_cast<uint32_t>(vf.fpsNum), static_cast<uint32_t>(vf.fpsDen), rec601);
    }
}

void RecorderController::toggleRecord()
{
    const RecorderPhase phase = m_state->phase();
    if (phase == RecorderPhase::Idle || phase == RecorderPhase::Error) {
        start();
    } else if (phase == RecorderPhase::Countdown) {
        cancel();
    } else if (phase == RecorderPhase::Recording || phase == RecorderPhase::Paused) {
        stop();
    }
}

void RecorderController::start()
{
    startInternal(false);
}

void RecorderController::startImmediate()
{
    startInternal(true);
}

void RecorderController::startInternal(bool skipCountdown)
{
    if (!m_obs || !m_obs->isInitialized()) {
        m_state->showTransientStatus(tr("libobs is not initialized."));
        return;
    }
    if (m_state->isSessionActive()) {
        return;
    }
    if (!m_state->targetReady()) {
        m_state->showTransientStatus(m_state->notReadyReason());
        return;
    }

    const CaptureMode mode = m_state->mode();
    if (mode == CaptureMode::None) {
        m_state->showTransientStatus(tr("Select a recording mode first."));
        return;
    }

    m_snapshot = m_state->settings();
    m_snapshotMode = mode;
    m_snapshotTarget = m_state->target();
    m_cancelRequested = false;
    m_autoStopPending = false;
    m_pendingPostAction = PostRecordAction::DoNothing;
    m_pendingStopReason.clear();

    const bool useCountdown = (!skipCountdown && m_snapshotMode != CaptureMode::AudioOnly
                               && m_snapshot.recording.showCountdown
                               && m_snapshot.recording.countdownSeconds > 0);
    if (useCountdown) {
        m_countdownTotalMs = static_cast<qint64>(m_snapshot.recording.countdownSeconds) * 1000;
        m_countdownClock.start();
        m_state->setPhase(RecorderPhase::Countdown);
        onCountdownTick();
        m_countdownTimer->start();
        return;
    }

    beginActualRecording();
}

void RecorderController::onCountdownTick()
{
    const qint64 elapsed = m_countdownClock.elapsed();
    if (elapsed >= m_countdownTotalMs) {
        m_countdownTimer->stop();
        emit countdownUpdated(false, 0, 1.0);
        beginActualRecording();
        return;
    }
    const qint64 remaining = m_countdownTotalMs - elapsed;
    const int sec = static_cast<int>(qCeil(static_cast<double>(remaining) / 1000.0));
    const qreal progress = static_cast<qreal>(elapsed) / static_cast<qreal>(m_countdownTotalMs);
    emit countdownUpdated(true, sec, progress);
}

void RecorderController::beginActualRecording()
{
    m_state->setPhase(RecorderPhase::Starting);
    ++m_sessionId;
    const quint64 sessionId = m_sessionId;

    QString err;
    const bool audioOnly = (m_snapshotMode == CaptureMode::AudioOnly);

    // Reconfigure audio & video while idle.
    const VideoCodecProfile &vprof = m_snapshot.videoFormat.activeProfile();
    const bool preservePcm = (!audioOnly && vprof.audioCodec == QLatin1String("PCM") && vprof.pcmPreserveOriginal);
    uint32_t sampleRate = audioOnly
                              ? static_cast<uint32_t>(m_snapshot.audioFormat.sampleRate)
                              : (preservePcm ? 48000u : static_cast<uint32_t>(vprof.audioSampleRate));
    if (!audioOnly && vprof.audioCodec == QLatin1String("Opus") && sampleRate != 48000u && sampleRate != 24000u) {
        sampleRate = 48000u;
    }
    const int channels = audioOnly ? m_snapshot.audioFormat.channels
                                   : (preservePcm ? 2 : vprof.audioChannels);
    if (!m_obs->reconfigureAudio(sampleRate, channels, &err)) {
        Log::warning(kLogCategory, QStringLiteral("Audio reconfigure warning: %1").arg(err));
    }
    m_obs->audioRouter().sync(m_snapshotMode, m_snapshotTarget, m_snapshot.audio, m_snapshot.recording);
    const uint32_t mixerMask = m_obs->audioRouter().activeMixerMask();

    if (!audioOnly) {
        const bool requireEven = EncoderFactory::codecRequiresEven(vprof.videoCodec);
        OutputPixelFormat pixFmt = OutputPixelFormat::Nv12;
        if (vprof.videoCodec == QLatin1String("rawvideo_yv12")) {
            pixFmt = OutputPixelFormat::I420;
            m_lastSyncedMode = CaptureMode::None;
        } else if (vprof.videoCodec == QLatin1String("rawvideo_rgb24")) {
            pixFmt = OutputPixelFormat::Bgra;
            m_lastSyncedMode = CaptureMode::None;
        }
        QSize baseSize;
        m_obs->sceneGraph().configure(m_snapshotMode, m_snapshotTarget, m_snapshot.recording, &baseSize, requireEven);
        const bool baseCursor = m_snapshot.recording.showCursor
                                && !SceneGraph::shouldMouseFxOwnCursor(m_snapshotMode, m_snapshot.recording);
        m_obs->sceneGraph().updateCursorVisibility(baseCursor);
        const bool devSpkOn = m_snapshot.audio.recordSound && m_snapshot.audio.speakerEnabled;
        m_obs->sceneGraph().syncDeviceAudioState(devSpkOn ? 0x1u : 0x0u, !devSpkOn);
        const QSize outSize = EncoderFactory::resolveOutputSize(m_snapshot.videoFormat, baseSize, requireEven);
        const bool rec601 = (vprof.colorSpace == QLatin1String("Rec. 601"));
        if (!m_obs->reconfigureVideo(baseSize, outSize,
                                     static_cast<uint32_t>(m_snapshot.videoFormat.fpsNum),
                                     static_cast<uint32_t>(m_snapshot.videoFormat.fpsDen),
                                     rec601, &err, pixFmt)) {
            m_state->setPhase(RecorderPhase::Error);
            m_state->showTransientStatus(err);
            emit recordingError(err);
            return;
        }
    }

    m_pendingMixerMask = mixerMask;
    m_pendingSampleRate = sampleRate;
    m_pendingChannels = channels;

    // For asynchronous window_capture (WGC/BitBlt), wait until the source reports
    // a populated frame (width & height > 0, valid even for pure-black windows)
    // and one main-canvas render completes before starting the output clock.
    if (m_snapshotMode == CaptureMode::SpecificWindow) {
        m_waitingForSourceReady = true;
        m_sourceFrameSeen = false;
        m_sourceReadyRenderTick = 0;
        m_waitingSessionId = sessionId;
        m_sourceReadyClock.start();
        onSourceReadyTick();
        if (m_waitingForSourceReady) {
            m_sourceReadyTimer->start();
        }
        return;
    }

    finishStartRecording(sessionId);
}

void RecorderController::cancelSourceReadyWait()
{
    m_waitingForSourceReady = false;
    m_sourceFrameSeen = false;
    m_sourceReadyRenderTick = 0;
    m_waitingSessionId = 0;
    if (m_sourceReadyTimer && m_sourceReadyTimer->isActive()) {
        m_sourceReadyTimer->stop();
    }
}

void RecorderController::stopRepeatCaptureIfInvalid()
{
    if (!m_repeatStillTimer || !m_repeatStillTimer->isActive()) {
        return;
    }
    if (!m_state->settings().image.repeatCapture || !m_state->stillCaptureReady()) {
        m_repeatStillTimer->stop();
        m_state->showTransientStatus(tr("Repeated image capture stopped."));
    }
}

void RecorderController::onSourceReadyTick()
{
    if (!m_waitingForSourceReady || m_shuttingDown || m_waitingSessionId != m_sessionId
        || m_state->phase() != RecorderPhase::Starting) {
        cancelSourceReadyWait();
        return;
    }

    obs_source_t *src = m_obs ? m_obs->sceneGraph().primarySource() : nullptr;
    const bool hasFrame = (src != nullptr && obs_source_get_width(src) > 0 && obs_source_get_height(src) > 0);
    if (hasFrame) {
        const uint64_t ticks = m_obs->renderedFrameCount();
        if (!m_sourceFrameSeen) {
            m_sourceFrameSeen = true;
            m_sourceReadyRenderTick = ticks;
        } else if (ticks > m_sourceReadyRenderTick) {
            const quint64 sid = m_waitingSessionId;
            const qint64 waitedMs = m_sourceReadyClock.elapsed();
            cancelSourceReadyWait();
            Log::info(kLogCategory, QStringLiteral("Window capture frame ready after %1 ms (%2x%3)")
                                        .arg(waitedMs)
                                        .arg(obs_source_get_width(src))
                                        .arg(obs_source_get_height(src)));
            finishStartRecording(sid);
            return;
        }
    } else {
        m_sourceFrameSeen = false;
    }

    constexpr qint64 kWindowReadyTimeoutMs = 3000;
    if (m_sourceReadyClock.elapsed() >= kWindowReadyTimeoutMs) {
        cancelSourceReadyWait();
        const bool minimized = (m_snapshotTarget.windowState == TargetWindowState::Minimized);
        Log::error(kLogCategory,
                   minimized ? QStringLiteral("Target window is minimized and did not deliver a frame.")
                             : QStringLiteral("Timed out waiting for the target window to deliver a frame."));
        const QString msg = minimized
                                ? tr("Target window is minimized and did not deliver a frame.")
                                : tr("Timed out waiting for the target window to deliver a frame.");
        m_state->setPhase(RecorderPhase::Error);
        m_state->showTransientStatus(msg);
        emit recordingError(msg);
    }
}

void RecorderController::finishStartRecording(quint64 sessionId)
{
    if (m_shuttingDown || sessionId != m_sessionId || m_state->phase() != RecorderPhase::Starting) {
        return;
    }

    QString err;
    const bool audioOnly = (m_snapshotMode == CaptureMode::AudioOnly);
    const VideoCodecProfile &vprof = m_snapshot.videoFormat.activeProfile();
    const uint32_t mixerMask = m_pendingMixerMask;
    const uint32_t sampleRate = m_pendingSampleRate;
    const int channels = m_pendingChannels;

    const QString targetLabel = OutputNaming::targetLabelFor(m_snapshotMode, m_snapshotTarget);
    QString ext;
    OutputMediaType mediaType = OutputMediaType::Video;
    if (audioOnly) {
        mediaType = OutputMediaType::Audio;
        ext = (m_snapshot.audioFormat.container == AudioContainer::Wav) ? QStringLiteral("wav") : QStringLiteral("mp3");
    } else {
        ext = m_snapshot.videoFormat.containerExtension();
    }

    const OutputNamingResult naming = OutputNaming::resolveNextPath(m_snapshot.general, mediaType, ext, targetLabel);
    m_activeOutputPath = naming.fullPath;
    if (naming.usedSequence) {
        m_state->updateSettings([next = naming.nextSequenceNumber](Settings &s) {
            s.general.sequenceNumber = next;
        });
    }

    bool created = false;
    if (audioOnly) {
        created = EncoderFactory::createAudioOnlySession(m_snapshot, mixerMask, m_activeOutputPath, &m_session, &err);
    } else {
        created = EncoderFactory::createVideoSession(m_snapshot, m_obs->summary().videoEncoders,
                                                     mixerMask, m_activeOutputPath, &m_session, &err);
    }

    if (!created) {
        m_state->setPhase(RecorderPhase::Error);
        m_state->showTransientStatus(err);
        emit recordingError(err);
        return;
    }

    connectOutputSignals();
    Log::info(kLogCategory, QStringLiteral("Starting output session #%1 -> %2").arg(m_sessionId).arg(m_activeOutputPath));

    if (!obs_output_start(m_session.output)) {
        const char *last = obs_output_get_last_error(m_session.output);
        QString logErr = (last && *last) ? QString::fromUtf8(last) : QStringLiteral("obs_output_start() failed.");
        const QString softFb = (!audioOnly && !m_session.usesRawFfmpeg)
                                   ? EncoderFactory::softwareFallbackForCodec(m_session.resolvedVideoCodec)
                                   : QString();
        bool startedFallback = false;
        if (!softFb.isEmpty() && m_obs->summary().videoEncoders.contains(softFb)) {
            Log::warning(kLogCategory, QStringLiteral("Encoder '%1' failed to start (%2); retrying with '%3'")
                                           .arg(m_session.resolvedVideoCodec, logErr, softFb));
            disconnectOutputSignals();
            m_session.releaseAll();
            QString fbErr;
            if (EncoderFactory::createVideoSession(m_snapshot, m_obs->summary().videoEncoders,
                                                   mixerMask, m_activeOutputPath, &m_session, &fbErr, softFb)) {
                connectOutputSignals();
                if (obs_output_start(m_session.output)) {
                    startedFallback = true;
                } else {
                    const char *fbLast = obs_output_get_last_error(m_session.output);
                    logErr = (fbLast && *fbLast) ? QString::fromUtf8(fbLast) : QStringLiteral("obs_output_start() failed.");
                }
            } else if (!fbErr.isEmpty()) {
                logErr = fbErr;
            }
        }
        if (!startedFallback) {
            err = (logErr != QLatin1String("obs_output_start() failed.")) ? logErr : tr("obs_output_start() failed.");
            disconnectOutputSignals();
            m_session.releaseAll();
            Log::error(kLogCategory, logErr);
            m_state->setPhase(RecorderPhase::Error);
            m_state->showTransientStatus(err);
            emit recordingError(err);
            return;
        }
    }

    applyProcessPriority(m_snapshot.recording.priority, false);
    if (!audioOnly && m_snapshot.audio.recordSound && m_snapshot.audio.saveSidecar && mixerMask != 0) {
        QString scErr;
        if (!m_sidecarWriter.start(m_activeOutputPath,
                                   m_snapshot.audio.sidecarFormat,
                                   m_snapshot.audio.mixTwoSounds,
                                   mixerMask,
                                   static_cast<int>(sampleRate),
                                   channels,
                                   vprof.audioBitrateKbps,
                                   &scErr)) {
            Log::warning(kLogCategory, QStringLiteral("Sidecar audio skipped: %1").arg(scErr));
        }
    }
    if (!audioOnly && m_snapshot.recording.saveWebcamSeparateMp4 && m_snapshotMode != CaptureMode::Device) {
        obs_source_t *rawCam = m_obs->sceneGraph().webcamRawSource();
        if (rawCam) {
            const QFileInfo mainFi(m_activeOutputPath);
            const QString camPath = QDir::toNativeSeparators(
                mainFi.dir().filePath(mainFi.completeBaseName() + QStringLiteral("_webcam.mp4")));
            QString camErr;
            if (!m_webcamRecorder.start(rawCam, m_obs->summary().videoEncoders,
                                        m_snapshot.videoFormat.fpsNum, m_snapshot.videoFormat.fpsDen,
                                        camPath, &camErr)) {
                Log::warning(kLogCategory, QStringLiteral("Separate webcam MP4 skipped: %1").arg(camErr));
            }
        } else {
            Log::warning(kLogCategory, QStringLiteral("Separate webcam MP4 requested, but no webcam device is active."));
        }
    }
    if (m_snapshot.recording.hideMainWindowWhileRecording) {
        emit hideMainWindowRequested(true);
    }
}

void RecorderController::stop()
{
    const RecorderPhase phase = m_state->phase();
    if (phase == RecorderPhase::Countdown) {
        cancel();
        return;
    }
    if (phase == RecorderPhase::Starting && m_waitingForSourceReady) {
        cancelSourceReadyWait();
        m_cancelRequested = false;
        m_autoStopPending = false;
        m_pendingPostAction = PostRecordAction::DoNothing;
        m_pendingStopReason.clear();
        m_externalTimeLimitMs = -1;
        m_state->setPhase(RecorderPhase::Idle);
        m_state->showTransientStatus(tr("Recording cancelled."));
        QTimer::singleShot(0, this, &RecorderController::syncIdleSources);
        return;
    }
    if (phase != RecorderPhase::Recording && phase != RecorderPhase::Paused && phase != RecorderPhase::Starting) {
        return;
    }
    if (phase == RecorderPhase::Recording) {
        m_accumulatedMs += m_segmentClock.elapsed();
    }
    m_telemetryTimer->stop();
    m_state->setPhase(RecorderPhase::Stopping);
    m_sidecarWriter.setPaused(true);
    m_webcamRecorder.stop(false);
    if (m_session.output) {
        if (m_session.usesRawFfmpeg) {
            FfmpegMediaOutput::beginStopping(m_session.output);
        }
        Log::info(kLogCategory, QStringLiteral("Stopping output session #%1").arg(m_sessionId));
        obs_output_stop(m_session.output);
    }
}

void RecorderController::stopWithPostAction(PostRecordAction action, const QString &reason)
{
    const RecorderPhase phase = m_state->phase();
    if (phase != RecorderPhase::Recording && phase != RecorderPhase::Paused && phase != RecorderPhase::Starting) {
        return;
    }
    m_autoStopPending = true;
    m_pendingPostAction = action;
    m_pendingStopReason = reason;
    if (!reason.isEmpty()) {
        Log::info(kLogCategory, QStringLiteral("Automatic stop requested: %1").arg(reason));
    }
    stop();
}

void RecorderController::cancel()
{
    const RecorderPhase phase = m_state->phase();
    if (phase == RecorderPhase::Countdown) {
        m_countdownTimer->stop();
        emit countdownUpdated(false, 0, 0.0);
        m_state->setPhase(RecorderPhase::Idle);
        m_state->showTransientStatus(tr("Recording cancelled."));
        return;
    }
    if (phase == RecorderPhase::Recording || phase == RecorderPhase::Paused || phase == RecorderPhase::Starting) {
        m_cancelRequested = true;
        m_autoStopPending = false;
        m_pendingPostAction = PostRecordAction::DoNothing;
        m_pendingStopReason.clear();
        stop();
    }
}

void RecorderController::togglePause()
{
    const RecorderPhase phase = m_state->phase();
    if (phase == RecorderPhase::Recording) {
        setPaused(true);
    } else if (phase == RecorderPhase::Paused) {
        setPaused(false);
    }
}

void RecorderController::setPaused(bool wantPause)
{
    const RecorderPhase phase = m_state->phase();
    if (phase != RecorderPhase::Recording && phase != RecorderPhase::Paused) {
        return;
    }
    const bool isPaused = (phase == RecorderPhase::Paused);
    if (isPaused == wantPause) {
        return;
    }
    if (!m_session.output || !m_session.supportsPause) {
        m_state->showTransientStatus(tr("Pause is not supported by the active output format."));
        return;
    }
    m_sidecarWriter.setPaused(wantPause);
    if (m_session.usesCustomAudioOutput) {
        AudioOnlyOutput::setPaused(m_session.output, wantPause);
    } else {
        obs_output_pause(m_session.output, wantPause);
    }
    m_webcamRecorder.setPaused(wantPause);
}

void RecorderController::captureImage()
{
    if (!m_obs || !m_obs->isInitialized() || !m_still) {
        return;
    }
    if (!m_state->stillCaptureReady()) {
        m_state->showTransientStatus(tr("Select a video capture target before taking a screenshot."));
        return;
    }
    const Settings &s = m_state->settings();
    const QString ext = StillCapture::extensionForFormat(s.image.format);
    const QString targetLabel = OutputNaming::targetLabelFor(m_state->mode(), m_state->target());
    const OutputNamingResult naming = OutputNaming::resolveNextPath(s.general, OutputMediaType::Image, ext, targetLabel);
    if (naming.usedSequence) {
        m_state->updateSettings([next = naming.nextSequenceNumber](Settings &st) {
            st.general.sequenceNumber = next;
        });
    }
    // Wait 2 rendered frames when idle so freshly attached DXGI/WGC sources deliver content.
    const int skip = m_state->isSessionActive() ? 0 : 2;
    m_still->requestCapture(naming.fullPath, s.image.format, s.image.customJpgQuality, skip,
                            s.image.addLogoOverlay, s.image.logo);
}

void RecorderController::captureToClipboard()
{
    if (!m_obs || !m_obs->isInitialized() || !m_still) {
        return;
    }
    if (!m_state->stillCaptureReady()) {
        m_state->showTransientStatus(tr("Select a video capture target before copying a screenshot."));
        return;
    }
    const int skip = m_state->isSessionActive() ? 0 : 2;
    m_still->requestClipboardCapture(skip);
}

void RecorderController::updateLiveRegionCrop(const QRect &physicalRect)
{
    if (m_obs && m_obs->isInitialized()) {
        m_obs->sceneGraph().updateRegionCrop(physicalRect);
    }
}

void RecorderController::setRegionBlur(bool enabled)
{
    if (m_obs && m_obs->isInitialized()) {
        m_obs->sceneGraph().setRegionBlurEnabled(enabled);
    }
}

void RecorderController::onTargetWindowLost()
{
    if (m_state->isSessionActive() && m_snapshotMode == CaptureMode::SpecificWindow) {
        Log::info(kLogCategory, QStringLiteral("Bound target window closed during recording; stopping session."));
        m_state->showTransientStatus(tr("Target window closed; recording stopped."));
        stop();
    }
}

void RecorderController::onGameTargetLost()
{
    if (m_state->isSessionActive() && m_snapshotMode == CaptureMode::Game) {
        Log::info(kLogCategory, QStringLiteral("Hooked game window closed or unhooked during recording; stopping session."));
        m_state->showTransientStatus(tr("Game window closed; recording stopped."));
        stop();
    }
}

void RecorderController::toggleRepeatCapture()
{
    if (!m_state->settings().image.repeatCapture) {
        m_repeatStillTimer->stop();
        captureImage();
        return;
    }
    if (m_repeatStillTimer->isActive()) {
        m_repeatStillTimer->stop();
        m_state->showTransientStatus(tr("Repeated image capture stopped."));
    } else if (!m_state->stillCaptureReady()) {
        captureImage();
    } else {
        captureImage();
        const int ms = qMax(100, qRound(m_state->settings().image.repeatIntervalSec * 1000.0));
        m_repeatStillTimer->start(ms);
        m_state->showTransientStatus(tr("Repeated image capture started."));
    }
}

void RecorderController::onTelemetryTick()
{
    RecordingTelemetry t;
    const RecorderPhase phase = m_state->phase();
    t.elapsedMs = m_accumulatedMs + (phase == RecorderPhase::Recording ? m_segmentClock.elapsed() : 0);
    qint64 effectiveLimitMs = -1;
    if (m_snapshot.autoComplete.mode == AutoCompleteMode::ByTime && m_snapshot.autoComplete.maxSeconds > 0) {
        effectiveLimitMs = static_cast<qint64>(m_snapshot.autoComplete.maxSeconds) * 1000;
    }
    if (m_externalTimeLimitMs > 0) {
        effectiveLimitMs = (effectiveLimitMs > 0) ? qMin(effectiveLimitMs, m_externalTimeLimitMs) : m_externalTimeLimitMs;
    }
    if (effectiveLimitMs > 0) {
        t.remainingMs = qMax<qint64>(0, effectiveLimitMs - t.elapsedMs);
    }
    const qint64 diskBytes = QFileInfo(m_activeOutputPath).size();
    const qint64 reportedBytes = m_session.output ? static_cast<qint64>(obs_output_get_total_bytes(m_session.output)) : 0;
    t.bytesWritten = qMax(diskBytes, reportedBytes);
    t.freeDiskBytes = QStorageInfo(QFileInfo(m_activeOutputPath).absolutePath()).bytesAvailable();
    m_state->setTelemetry(t);
}

void RecorderController::connectOutputSignals()
{
    if (!m_session.output || m_signalsConnected) {
        return;
    }
    signal_handler_t *sh = obs_output_get_signal_handler(m_session.output);
    signal_handler_connect(sh, "start", onObsStart, this);
    signal_handler_connect(sh, "stop", onObsStop, this);
    signal_handler_connect(sh, "pause", onObsPause, this);
    signal_handler_connect(sh, "unpause", onObsUnpause, this);
    m_signalsConnected = true;
}

void RecorderController::disconnectOutputSignals()
{
    if (!m_session.output || !m_signalsConnected) {
        return;
    }
    signal_handler_t *sh = obs_output_get_signal_handler(m_session.output);
    signal_handler_disconnect(sh, "start", onObsStart, this);
    signal_handler_disconnect(sh, "stop", onObsStop, this);
    signal_handler_disconnect(sh, "pause", onObsPause, this);
    signal_handler_disconnect(sh, "unpause", onObsUnpause, this);
    m_signalsConnected = false;
}

void RecorderController::onObsStart(void *param, calldata_t * /*cd*/)
{
    auto *self = static_cast<RecorderController *>(param);
    const quint64 sid = self->m_sessionId;
    QMetaObject::invokeMethod(self, [self, sid]() { self->handleOutputStarted(sid); }, Qt::QueuedConnection);
}

void RecorderController::onObsStop(void *param, calldata_t *cd)
{
    auto *self = static_cast<RecorderController *>(param);
    const quint64 sid = self->m_sessionId;
    const int code = static_cast<int>(calldata_int(cd, "code"));
    QString lastErr;
    if (auto *out = static_cast<obs_output_t *>(calldata_ptr(cd, "output"))) {
        if (const char *s = obs_output_get_last_error(out)) {
            lastErr = QString::fromUtf8(s);
        }
    }
    QMetaObject::invokeMethod(self, [self, sid, code, lastErr]() {
        self->handleOutputStopped(sid, code, lastErr);
    }, Qt::QueuedConnection);
}

void RecorderController::onObsPause(void *param, calldata_t * /*cd*/)
{
    auto *self = static_cast<RecorderController *>(param);
    const quint64 sid = self->m_sessionId;
    QMetaObject::invokeMethod(self, [self, sid]() { self->handleOutputPaused(sid, true); }, Qt::QueuedConnection);
}

void RecorderController::onObsUnpause(void *param, calldata_t * /*cd*/)
{
    auto *self = static_cast<RecorderController *>(param);
    const quint64 sid = self->m_sessionId;
    QMetaObject::invokeMethod(self, [self, sid]() { self->handleOutputPaused(sid, false); }, Qt::QueuedConnection);
}

void RecorderController::handleOutputStarted(quint64 sessionId)
{
    if (sessionId != m_sessionId || m_shuttingDown) {
        return;
    }
    m_accumulatedMs = 0;
    m_segmentClock.start();
    m_state->setPhase(RecorderPhase::Recording);
    onTelemetryTick();
    m_telemetryTimer->start();
    Log::info(kLogCategory, QStringLiteral("Output session #%1 active").arg(sessionId));
}

void RecorderController::handleOutputPaused(quint64 sessionId, bool paused)
{
    if (sessionId != m_sessionId || m_shuttingDown) {
        return;
    }
    const RecorderPhase phase = m_state->phase();
    if (paused && phase == RecorderPhase::Recording) {
        m_sidecarWriter.setPaused(true);
        m_accumulatedMs += m_segmentClock.elapsed();
        m_state->setPhase(RecorderPhase::Paused);
        onTelemetryTick();
        Log::info(kLogCategory, QStringLiteral("Output session #%1 paused at %2 ms").arg(sessionId).arg(m_accumulatedMs));
    } else if (!paused && phase == RecorderPhase::Paused) {
        m_sidecarWriter.setPaused(false);
        m_segmentClock.start();
        m_state->setPhase(RecorderPhase::Recording);
        onTelemetryTick();
        Log::info(kLogCategory, QStringLiteral("Output session #%1 resumed").arg(sessionId));
    }
}

void RecorderController::handleOutputStopped(quint64 sessionId, int code, const QString &lastError)
{
    if (sessionId != m_sessionId || m_shuttingDown) {
        return;
    }
    m_telemetryTimer->stop();
    const bool wasCancel = m_cancelRequested;
    const bool wasAuto = m_autoStopPending && !wasCancel;
    const PostRecordAction postAction = wasAuto ? m_pendingPostAction : PostRecordAction::DoNothing;
    const QString stopReason = m_pendingStopReason;
    m_autoStopPending = false;
    m_pendingPostAction = PostRecordAction::DoNothing;
    m_pendingStopReason.clear();
    m_externalTimeLimitMs = -1;

    m_sidecarWriter.stop(wasCancel);
    const QString camPath = m_webcamRecorder.outputPath();
    m_webcamRecorder.stop(true);
    m_webcamRecorder.release();
    disconnectOutputSignals();
    m_session.releaseAll();
    applyProcessPriority(QString(), true);

    if (m_snapshot.recording.hideMainWindowWhileRecording) {
        emit hideMainWindowRequested(false);
    }

    const QString finishedPath = m_activeOutputPath;
    m_activeOutputPath.clear();

    if (m_cancelRequested) {
        m_cancelRequested = false;
        if (!finishedPath.isEmpty() && QFileInfo::exists(finishedPath)) {
            QFile::remove(finishedPath);
        }
        if (!camPath.isEmpty() && QFileInfo::exists(camPath)) {
            QFile::remove(camPath);
        }
        m_state->setPhase(RecorderPhase::Idle);
        m_state->showTransientStatus(tr("Recording cancelled."));
        Log::info(kLogCategory, QStringLiteral("Output session #%1 cancelled and discarded").arg(sessionId));
        return;
    }

    const bool wasAudioOnly = (m_snapshotMode == CaptureMode::AudioOnly);
    if (code != OBS_OUTPUT_SUCCESS) {
        const QString msg = stopCodeMessage(code, lastError);
        QString probeErr;
        if (!finishedPath.isEmpty() && QFileInfo::exists(finishedPath)
            && !media::MediaProbe::verifyDecodableFile(finishedPath, !wasAudioOnly, wasAudioOnly, &probeErr)) {
            QFile::remove(finishedPath);
        }
        Log::error(kLogCategory, QStringLiteral("Output session #%1 failed: %2").arg(sessionId).arg(msg));
        m_state->setPhase(RecorderPhase::Error);
        m_state->showTransientStatus(msg);
        QTimer::singleShot(0, this, &RecorderController::syncIdleSources);
        emit recordingError(msg);
        return;
    }

    QString verifyErr;
    if (!media::MediaProbe::verifyDecodableFile(finishedPath, !wasAudioOnly, wasAudioOnly, &verifyErr)) {
        if (!finishedPath.isEmpty() && QFileInfo::exists(finishedPath)) {
            QFile::remove(finishedPath);
        }
        Log::error(kLogCategory, QStringLiteral("Output session #%1 produced unusable media: %2").arg(sessionId).arg(verifyErr));
        m_state->setPhase(RecorderPhase::Error);
        m_state->showTransientStatus(verifyErr);
        QTimer::singleShot(0, this, &RecorderController::syncIdleSources);
        emit recordingError(verifyErr);
        return;
    }

    m_state->setPhase(RecorderPhase::Idle);
    QTimer::singleShot(0, this, &RecorderController::syncIdleSources);
    const QFileInfo fi(finishedPath);
    Log::info(kLogCategory, QStringLiteral("Output session #%1 saved: %2 (%3 bytes)")
                                .arg(sessionId).arg(finishedPath).arg(fi.size()));
    m_state->showTransientStatus(wasAuto && !stopReason.isEmpty()
                                     ? tr("%1 — Saved: %2").arg(stopReason, fi.fileName())
                                     : tr("Saved: %1").arg(fi.fileName()));
    emit recordingSaved(finishedPath);
    emit recordingCompleted(finishedPath, wasAuto, postAction);
}

void RecorderController::applyProcessPriority(const QString &priority, bool restore)
{
#ifdef _WIN32
    DWORD cls = NORMAL_PRIORITY_CLASS;
    if (!restore) {
        if (priority == QLatin1String("highest")) {
            cls = HIGH_PRIORITY_CLASS;
        } else if (priority == QLatin1String("high")) {
            cls = ABOVE_NORMAL_PRIORITY_CLASS;
        }
    }
    SetPriorityClass(GetCurrentProcess(), cls);
#else
    Q_UNUSED(priority)
    Q_UNUSED(restore)
#endif
}

} // namespace obscam
