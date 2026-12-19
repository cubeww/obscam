#pragma once

#include "core/AppTypes.h"
#include "core/Settings.h"
#include "obs/MouseFxSource.h"

#include <QImage>
#include <QPointF>
#include <QRect>
#include <QSize>
#include <QString>
#include <QVector>
#include <array>
#include <mutex>

#include <obs.h>

namespace obscam {

struct MonitorEntry {
    QString id;   // OBS monitor_id property value
    QString name; // Display label
    int index = 0;
};

struct VideoDeviceInfo {
    QString id;
    QString name;
};

struct VideoDeviceFormat {
    QString label;
    QString resolution;       // e.g. "1920x1080"
    qint64 frameInterval = 0; // 100-ns units (0 = matching/default)
    int videoFormat = 0;      // OBS dshow_input video_format enum
    bool isDefault = false;
};

struct DShowAudioDevice {
    QString id;
    QString name;
};

enum class OverlayLayer : int {
    Annotation = 0,
    Logo = 1,
    Keystroke = 2,
    Text = 3,
    Count = 4,
};

// Owns Obscam's single primary OBS scene (output channel 0) shared by still
// capture, previews, and recording outputs, plus the optional region blur filter.
class SceneGraph {
public:
    SceneGraph() = default;
    ~SceneGraph();

    SceneGraph(const SceneGraph &) = delete;
    SceneGraph &operator=(const SceneGraph &) = delete;

    bool initialize();
    void shutdown();

    static QVector<MonitorEntry> enumerateMonitors();
    static QVector<VideoDeviceInfo> enumerateVideoDevices();
    static QVector<VideoDeviceFormat> enumerateDeviceFormats(const QString &deviceId);
    static QVector<DShowAudioDevice> enumerateDeviceAudioInputs();
    static bool openDeviceConfigDialog(obs_source_t *src, const char *buttonProp);

    // Configures the base capture source(s) for the given mode and writes the
    // resolved capture canvas size (in physical pixels, rounded up to even when
    // requireEven is true).
    void configure(CaptureMode mode, const CaptureTarget &target, const RecordingSettings &rec,
                   QSize *outBaseSize = nullptr, bool requireEven = true);

    // Fast-path crop/position update for Rectangle drags and Around Mouse live
    // cursor panning without recreating monitor_capture or resetting video.
    bool updateRegionCrop(const QRect &regionRect);
    void resetBaseTransforms();

    // Returns true when MouseFxSource takes over drawing the OS cursor in screen
    // modes (so highlight halo, click ripples, and cursor stay pixel-locked on
    // the same sampled video_tick position without double cursors).
    static bool shouldMouseFxOwnCursor(CaptureMode mode, const RecordingSettings &rec)
    {
        return isScreenMode(mode) && rec.showCursor
               && (rec.addHighlightEffect || rec.addClickEffects || rec.cursorSizePct != 100);
    }

    void updateCursorVisibility(bool visible);
    void setRegionBlurEnabled(bool enabled);
    bool isRegionBlurEnabled() const { return m_blurEnabled; }

    // Game mode target window update without recreating game_capture.
    void setGameCaptureTargetWindow(const QString &obsWindowString);
    // Top-layer OBS text source for "Show FPS in video" (Decision 3).
    void updateFpsTextOverlay(bool visible, int anchorIndex, const QString &text,
                              bool recording, bool paused, const QSize &canvasSize);
    // Device mode audio mixer/mute routing on the active dshow_input source.
    void syncDeviceAudioState(uint32_t mixerMask, bool muted);

    // Managed RGBA overlay layers (composited in fixed z-order above base sources).
    void setOverlayImage(OverlayLayer layer, const QImage &image, const QPointF &pos = QPointF(0.0, 0.0));
    void clearOverlay(OverlayLayer layer);
    void clearAllOverlays();

    // GPU mouse effects layer (highlight halo, click ripples, and synced OS cursor).
    void configureMouseFx(const MouseFxConfig &cfg);
    void clearMouseFxRipples();

    // Webcam PiP overlay backed by a raw dshow_input + SourceMirror + WebcamMaskFilter.
    void configureWebcamOverlay(bool visibleInScene, bool keepRawAlive, const WebcamOverlaySettings &cfg,
                                const QSize &canvasSize, bool suppressForDeviceMode);
    void refreshWebcamTransform(const QSize &canvasSize);
    obs_source_t *webcamRawSource() const { return m_webcamRawSource; }
    obs_source_t *webcamOverlaySource() const { return m_webcamMirrorSource; }
    obs_source_t *acquireWebcamOverlaySource() const
    {
        std::lock_guard<std::mutex> lock(m_webcamRefMutex);
        return (m_webcamMirrorSource && obs_initialized()) ? obs_source_get_ref(m_webcamMirrorSource) : nullptr;
    }
    QString activeWebcamDeviceId() const { return m_activeWebcamDeviceId; }

    obs_scene_t *scene() const { return m_scene; }
    obs_source_t *primarySource() const { return m_baseSources.isEmpty() ? nullptr : m_baseSources.first(); }
    QString activeDeviceId() const { return m_activeDeviceId; }
    bool consumePendingTeardown()
    {
        const bool pending = m_pendingTeardown;
        m_pendingTeardown = false;
        return pending;
    }

private:
    void clearBaseSources();
    void applyDeviceTransform();
    void destroyFpsTextSource();
    void destroyMouseFxSource();
    void destroyWebcamSources();
    void destroyOverlayLayers();
    void updateOverlayOrder();
    static int monitorMethodFromSettings(const RecordingSettings &rec);
    static int windowMethodFromSettings(const RecordingSettings &rec);
    static int alignWidth(int v, bool align)
    {
        const int c = qMax(16, v);
        return align ? ((c + 3) & ~3) : c;
    }
    static int alignHeight(int v, bool align)
    {
        const int c = qMax(16, v);
        return align ? ((c + 1) & ~1) : c;
    }

    obs_scene_t *m_scene = nullptr;
    obs_source_t *m_blurFilter = nullptr;
    bool m_blurEnabled = false;

    obs_source_t *m_fpsTextSource = nullptr;
    obs_sceneitem_t *m_fpsTextItem = nullptr;
    QString m_lastFpsText;
    uint32_t m_lastFpsColor = 0;

    obs_source_t *m_mouseFxSource = nullptr;
    obs_sceneitem_t *m_mouseFxItem = nullptr;
    bool m_mouseFxVisible = false;

    struct OverlaySlot {
        obs_source_t *source = nullptr;
        obs_sceneitem_t *item = nullptr;
        QPointF pos{0.0, 0.0};
        bool visible = false;
    };
    std::array<OverlaySlot, static_cast<size_t>(OverlayLayer::Count)> m_overlays{};

    mutable std::mutex m_webcamRefMutex;
    obs_source_t *m_webcamRawSource = nullptr;
    obs_source_t *m_webcamMirrorSource = nullptr;
    obs_source_t *m_webcamMaskFilter = nullptr;
    obs_sceneitem_t *m_webcamItem = nullptr;
    QString m_activeWebcamDeviceId;
    QString m_activeWebcamKey;
    WebcamOverlaySettings m_webcamCfg;
    bool m_webcamVisible = false;
    QSize m_lastCanvasSize{1920, 1080};

    QVector<obs_sceneitem_t *> m_baseItems;
    QVector<obs_source_t *> m_baseSources;
    CaptureMode m_activeMode = CaptureMode::None;
    QString m_activeMonitorId;
    QString m_activeWindowString;
    QString m_activeGameWindowString;
    QString m_activeDeviceId;
    QString m_activeDeviceKey;
    QSize m_deviceCanvasSize{1280, 720};
    int m_deviceRotateDeg = 0;
    bool m_deviceFlipH = false;
    bool m_deviceFlipV = false;
    QRect m_activeMonitorRect;
    QRect m_activeRegionRect;
    QVector<QRect> m_allDisplayRects;
    QStringList m_allMonitorIds;
    int m_activeMethod = -1;
    bool m_pendingTeardown = false;
};

} // namespace obscam
