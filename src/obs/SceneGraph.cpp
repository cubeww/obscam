#include "obs/SceneGraph.h"

#include "core/Log.h"
#include "core/PixelFpsFont.h"
#include "obs/BlurRegionFilter.h"
#include "obs/RgbaImageSource.h"
#include "obs/WebcamMaskFilter.h"
#include "platform/DisplayInfo.h"
#include "platform/WindowTracker.h"

#include <QCoreApplication>
#include <QSet>
#include <cstring>
#include <obs.hpp>

namespace obscam {
namespace {

constexpr const char *kLogCategory = "scene";

obs_deinterlace_mode deinterlaceModeFromIndex(int index)
{
    switch (index) {
    case 1: return OBS_DEINTERLACE_MODE_DISCARD;
    case 2: return OBS_DEINTERLACE_MODE_RETRO;
    case 3: return OBS_DEINTERLACE_MODE_BLEND;
    case 4: return OBS_DEINTERLACE_MODE_LINEAR;
    case 5: return OBS_DEINTERLACE_MODE_YADIF;
    default: return OBS_DEINTERLACE_MODE_DISABLE;
    }
}

QSize parseResolutionString(const QString &res)
{
    const int x = res.indexOf(QLatin1Char('x'), 0, Qt::CaseInsensitive);
    if (x <= 0 || x + 1 >= res.size()) {
        return {};
    }
    bool okW = false;
    bool okH = false;
    const int w = res.left(x).trimmed().toInt(&okW);
    const int h = res.mid(x + 1).trimmed().toInt(&okH);
    if (!okW || !okH || w < 16 || h < 16) {
        return {};
    }
    return {w, h};
}

} // namespace

SceneGraph::~SceneGraph()
{
    shutdown();
}

bool SceneGraph::initialize()
{
    if (m_scene) {
        return true;
    }
    m_scene = obs_scene_create("obscam_main_scene");
    if (!m_scene) {
        Log::error(kLogCategory, QStringLiteral("Failed to create primary OBS scene"));
        return false;
    }
    obs_set_output_source(0, obs_scene_get_source(m_scene));
    return true;
}

void SceneGraph::shutdown()
{
    if (obs_initialized()) {
        obs_set_output_source(0, nullptr);
    }
    destroyFpsTextSource();
    destroyMouseFxSource();
    destroyOverlayLayers();
    destroyWebcamSources();
    if (m_blurFilter) {
        if (m_scene && obs_initialized()) {
            obs_source_filter_remove(obs_scene_get_source(m_scene), m_blurFilter);
        }
        obs_source_release(m_blurFilter);
        m_blurFilter = nullptr;
        m_blurEnabled = false;
        m_pendingTeardown = true;
    }
    clearBaseSources();
    if (m_scene) {
        if (obs_initialized()) {
            obs_source_remove(obs_scene_get_source(m_scene));
        }
        obs_scene_release(m_scene);
        m_scene = nullptr;
    }
}

void SceneGraph::clearBaseSources()
{
    for (obs_sceneitem_t *item : m_baseItems) {
        if (item) {
            obs_sceneitem_remove(item);
        }
    }
    m_baseItems.clear();
    for (obs_source_t *src : m_baseSources) {
        if (src) {
            if (obs_initialized()) {
                obs_source_remove(src);
            }
            obs_source_release(src);
            m_pendingTeardown = true;
        }
    }
    m_baseSources.clear();
    m_activeMode = CaptureMode::None;
    m_activeMonitorId.clear();
    m_allDisplayRects.clear();
    m_allMonitorIds.clear();
    m_activeWindowString.clear();
    m_activeGameWindowString.clear();
    m_activeDeviceId.clear();
    m_activeDeviceKey.clear();
    m_deviceCanvasSize = {1280, 720};
    m_deviceRotateDeg = 0;
    m_deviceFlipH = false;
    m_deviceFlipV = false;
    m_activeMonitorRect = {};
    m_activeRegionRect = {};
    m_activeMethod = -1;
}

int SceneGraph::monitorMethodFromSettings(const RecordingSettings &rec)
{
    // monitor_capture: Auto = 0, DXGI = 1, WGC = 2.
    if (!rec.enhancedCapture) {
        return 1;
    }
    if (rec.captureMethod == QLatin1String("dxgi")) {
        return 1;
    }
    if (rec.captureMethod == QLatin1String("wgc")) {
        return 2;
    }
    return 0;
}

int SceneGraph::windowMethodFromSettings(const RecordingSettings &rec)
{
    // window_capture: Auto = 0, BitBlt = 1, WGC = 2.
    // Prefer WGC for Auto/WGC so covered windows continue capturing cleanly.
    if (!rec.enhancedCapture || rec.captureMethod == QLatin1String("dxgi")) {
        return 1;
    }
    return 2;
}

QVector<MonitorEntry> SceneGraph::enumerateMonitors()
{
    QVector<MonitorEntry> list;
    obs_properties_t *props = obs_get_source_properties("monitor_capture");
    if (!props) {
        return list;
    }
    obs_property_t *monProp = obs_properties_get(props, "monitor_id");
    if (monProp) {
        const size_t count = obs_property_list_item_count(monProp);
        for (size_t i = 0; i < count; ++i) {
            const char *id = obs_property_list_item_string(monProp, i);
            const char *name = obs_property_list_item_name(monProp, i);
            if (id && *id) {
                list.push_back(MonitorEntry{
                    QString::fromUtf8(id),
                    name ? QString::fromUtf8(name) : QCoreApplication::translate("Obscam", "Display %1").arg(i + 1),
                    static_cast<int>(i),
                });
            }
        }
    }
    obs_properties_destroy(props);
    return list;
}

QVector<VideoDeviceInfo> SceneGraph::enumerateVideoDevices()
{
    QVector<VideoDeviceInfo> list;
    if (!obs_initialized()) {
        return list;
    }
    obs_properties_t *props = obs_get_source_properties("dshow_input");
    if (!props) {
        return list;
    }
    if (obs_property_t *devProp = obs_properties_get(props, "video_device_id")) {
        const size_t count = obs_property_list_item_count(devProp);
        for (size_t i = 0; i < count; ++i) {
            const char *id = obs_property_list_item_string(devProp, i);
            const char *name = obs_property_list_item_name(devProp, i);
            if (id && *id) {
                list.push_back(VideoDeviceInfo{
                    QString::fromUtf8(id),
                    name ? QString::fromUtf8(name) : QString::fromUtf8(id),
                });
            }
        }
    }
    obs_properties_destroy(props);
    return list;
}

QVector<VideoDeviceFormat> SceneGraph::enumerateDeviceFormats(const QString &deviceId)
{
    QVector<VideoDeviceFormat> list;
    list.push_back(VideoDeviceFormat{QCoreApplication::translate("Obscam", "Auto (Device Default)"), QString(), 0, 0, true});
    if (!obs_initialized() || deviceId.isEmpty()) {
        return list;
    }
    obs_properties_t *props = obs_get_source_properties("dshow_input");
    if (!props) {
        return list;
    }
    OBSDataAutoRelease s = obs_data_create();
    const QByteArray devUtf8 = deviceId.toUtf8();
    obs_data_set_string(s, "video_device_id", devUtf8.constData());
    obs_data_set_int(s, "res_type", 1); // ResType_Custom

    if (obs_property_t *devProp = obs_properties_get(props, "video_device_id")) {
        obs_property_modified(devProp, s);
    }
    if (obs_property_t *resTypeProp = obs_properties_get(props, "res_type")) {
        obs_property_modified(resTypeProp, s);
    }

    QSet<QString> seenLabels;
    if (obs_property_t *resProp = obs_properties_get(props, "resolution")) {
        const size_t resCount = obs_property_list_item_count(resProp);
        for (size_t r = 0; r < resCount; ++r) {
            const char *resStr = obs_property_list_item_string(resProp, r);
            if (!resStr || !*resStr) {
                continue;
            }
            const QString qRes = QString::fromUtf8(resStr);
            obs_data_set_string(s, "resolution", resStr);
            obs_property_modified(resProp, s);

            obs_property_t *fpsProp = obs_properties_get(props, "frame_interval");
            obs_property_t *fmtProp = obs_properties_get(props, "video_format");

            QVector<QPair<int, QString>> formats;
            if (fmtProp) {
                const size_t fc = obs_property_list_item_count(fmtProp);
                for (size_t f = 0; f < fc; ++f) {
                    if (obs_property_list_item_disabled(fmtProp, f)) {
                        continue;
                    }
                    const int fval = static_cast<int>(obs_property_list_item_int(fmtProp, f));
                    const char *fname = obs_property_list_item_name(fmtProp, f);
                    if (fval != 0) {
                        formats.push_back({fval, fname ? QString::fromUtf8(fname) : QString()});
                    }
                }
            }
            if (formats.isEmpty()) {
                formats.push_back({0, QString()});
            }

            bool addedForRes = false;
            if (fpsProp) {
                const size_t ic = obs_property_list_item_count(fpsProp);
                for (size_t i = 0; i < ic; ++i) {
                    if (obs_property_list_item_disabled(fpsProp, i)) {
                        continue;
                    }
                    const qint64 interval = static_cast<qint64>(obs_property_list_item_int(fpsProp, i));
                    if (interval <= 0) {
                        continue;
                    }
                    const double fps = 10000000.0 / static_cast<double>(interval);
                    const QString fpsText = QString::number(fps, 'f', 2);
                    for (const auto &fmt : formats) {
                        QString label = QStringLiteral("%1, %2 fps").arg(qRes, fpsText);
                        if (!fmt.second.isEmpty()) {
                            label += QStringLiteral(" (%1)").arg(fmt.second);
                        }
                        if (!seenLabels.contains(label)) {
                            seenLabels.insert(label);
                            list.push_back(VideoDeviceFormat{label, qRes, interval, fmt.first, false});
                            addedForRes = true;
                        }
                    }
                }
            }
            if (!addedForRes && !seenLabels.contains(qRes)) {
                seenLabels.insert(qRes);
                list.push_back(VideoDeviceFormat{qRes, qRes, 0, 0, false});
            }
        }
    }

    obs_properties_destroy(props);
    return list;
}

QVector<DShowAudioDevice> SceneGraph::enumerateDeviceAudioInputs()
{
    QVector<DShowAudioDevice> list;
    if (!obs_initialized()) {
        return list;
    }
    obs_properties_t *props = obs_get_source_properties("dshow_input");
    if (!props) {
        return list;
    }
    if (obs_property_t *audProp = obs_properties_get(props, "audio_device_id")) {
        const size_t count = obs_property_list_item_count(audProp);
        for (size_t i = 0; i < count; ++i) {
            const char *id = obs_property_list_item_string(audProp, i);
            const char *name = obs_property_list_item_name(audProp, i);
            if (id && *id) {
                list.push_back(DShowAudioDevice{
                    QString::fromUtf8(id),
                    name ? QString::fromUtf8(name) : QString::fromUtf8(id),
                });
            }
        }
    }
    obs_properties_destroy(props);
    return list;
}

bool SceneGraph::openDeviceConfigDialog(obs_source_t *src, const char *buttonProp)
{
    if (!src || !buttonProp || !obs_initialized()) {
        return false;
    }
    obs_properties_t *props = obs_source_properties(src);
    if (!props) {
        return false;
    }
    bool ok = false;
    if (obs_property_t *btn = obs_properties_get(props, buttonProp)) {
        if (obs_property_enabled(btn)) {
            obs_property_button_clicked(btn, src);
            ok = true;
        }
    }
    obs_properties_destroy(props);
    return ok;
}

void SceneGraph::configure(CaptureMode mode, const CaptureTarget &target, const RecordingSettings &rec,
                           QSize *outBaseSize, bool requireEven)
{
    if (!m_scene) {
        if (outBaseSize) {
            *outBaseSize = {1920, 1080};
        }
        return;
    }

    if (mode != CaptureMode::Game && m_fpsTextItem) {
        obs_sceneitem_set_visible(m_fpsTextItem, false);
    }

    if (mode == CaptureMode::Game) {
        const bool canReuse = (m_baseSources.size() == 1 && m_baseItems.size() == 1
                               && m_activeMode == CaptureMode::Game);
        if (!canReuse) {
            clearBaseSources();
            OBSDataAutoRelease s = obs_data_create();
            obs_data_set_string(s, "capture_mode", "window");
            obs_data_set_string(s, "window", "");
            obs_data_set_int(s, "priority", 0);
            obs_data_set_bool(s, "capture_cursor", rec.showCursor);
            obs_data_set_bool(s, "anti_cheat_hook", true);
            obs_data_set_int(s, "hook_rate", 2); // Fast
            obs_data_set_bool(s, "capture_overlays", false);
            obs_data_set_bool(s, "limit_framerate", false);
            obs_data_set_bool(s, "sli_compatibility", false);
            obs_data_set_bool(s, "allow_transparency", false);

            obs_source_t *src = obs_source_create("game_capture", "obscam_game_0", s, nullptr);
            if (src) {
                obs_sceneitem_t *item = obs_scene_add(m_scene, src);
                vec2 pos{0.0f, 0.0f};
                obs_sceneitem_set_pos(item, &pos);
                obs_sceneitem_crop crop{0, 0, 0, 0};
                obs_sceneitem_set_crop(item, &crop);
                m_baseSources.push_back(src);
                m_baseItems.push_back(item);
                Log::info(kLogCategory, QStringLiteral("Created game_capture source"));
            }
            if (m_fpsTextItem) {
                obs_sceneitem_set_order(m_fpsTextItem, OBS_ORDER_MOVE_TOP);
            }
        } else {
            updateCursorVisibility(rec.showCursor);
        }

        m_activeMode = mode;
        if (!m_baseItems.isEmpty()) {
            vec2 one{1.0f, 1.0f};
            obs_sceneitem_set_scale(m_baseItems.first(), &one);
            vec2 pos{0.0f, 0.0f};
            obs_sceneitem_set_pos(m_baseItems.first(), &pos);
        }

        QSize sz = target.gameSize;
        if ((sz.width() < 16 || sz.height() < 16) && !m_baseSources.isEmpty()) {
            const uint32_t sw = obs_source_get_width(m_baseSources.first());
            const uint32_t sh = obs_source_get_height(m_baseSources.first());
            if (sw >= 16 && sh >= 16) {
                sz = QSize(static_cast<int>(sw), static_cast<int>(sh));
            }
        }
        if (sz.width() < 16 || sz.height() < 16) {
            sz = {1280, 720};
        }
        if (outBaseSize) {
            *outBaseSize = QSize(alignWidth(sz.width(), requireEven), alignHeight(sz.height(), requireEven));
        }
        return;
    }

    if (mode == CaptureMode::Device) {
        if (target.deviceId.isEmpty()) {
            clearBaseSources();
            m_activeMode = mode;
            if (outBaseSize) {
                *outBaseSize = {1280, 720};
            }
            return;
        }

        const bool useCustomAudio = target.deviceUseCustomAudio && !target.deviceAudioId.isEmpty();
        const QString deviceKey = QStringLiteral("%1|%2|%3|%4|%5|%6|%7")
                                      .arg(target.deviceId)
                                      .arg(target.deviceUseCustomFormat ? 1 : 0)
                                      .arg(target.deviceResolution)
                                      .arg(target.deviceFrameInterval)
                                      .arg(target.deviceVideoFormat)
                                      .arg(useCustomAudio ? 1 : 0)
                                      .arg(useCustomAudio ? target.deviceAudioId : QString());

        const bool canReuse = (m_baseSources.size() == 1 && m_baseItems.size() == 1
                               && m_activeMode == CaptureMode::Device
                               && m_activeDeviceKey == deviceKey);
        if (!canReuse) {
            clearBaseSources();
            OBSDataAutoRelease s = obs_data_create();
            obs_data_set_string(s, "video_device_id", target.deviceId.toUtf8().constData());
            obs_data_set_int(s, "res_type", target.deviceUseCustomFormat ? 1 : 0);
            if (target.deviceUseCustomFormat && !target.deviceResolution.isEmpty()) {
                obs_data_set_string(s, "resolution", target.deviceResolution.toUtf8().constData());
                if (target.deviceFrameInterval != 0) {
                    obs_data_set_int(s, "frame_interval", target.deviceFrameInterval);
                }
                if (target.deviceVideoFormat != 0) {
                    obs_data_set_int(s, "video_format", target.deviceVideoFormat);
                }
            }
            obs_data_set_bool(s, "flip_vertically", false);
            obs_data_set_bool(s, "deactivate_when_not_showing", false);
            obs_data_set_int(s, "audio_output_mode", 0); // Capture audio only
            obs_data_set_bool(s, "use_custom_audio_device", useCustomAudio);
            if (useCustomAudio) {
                obs_data_set_string(s, "audio_device_id", target.deviceAudioId.toUtf8().constData());
            }

            obs_source_t *src = obs_source_create("dshow_input", "obscam_device_0", s, nullptr);
            if (src) {
                obs_source_set_audio_mixers(src, 0x1u);
                obs_sceneitem_t *item = obs_scene_add(m_scene, src);
                m_baseSources.push_back(src);
                m_baseItems.push_back(item);
                Log::info(kLogCategory, QStringLiteral("Created dshow_input (%1)").arg(target.deviceName));
            }
            m_activeDeviceId = target.deviceId;
            m_activeDeviceKey = deviceKey;
            if (m_fpsTextItem) {
                obs_sceneitem_set_order(m_fpsTextItem, OBS_ORDER_MOVE_TOP);
            }
        }

        m_activeMode = mode;
        if (!m_baseSources.isEmpty()) {
            obs_source_set_deinterlace_mode(m_baseSources.first(), deinterlaceModeFromIndex(target.deviceDeinterlace));
        }

        QSize native = target.deviceUseCustomFormat ? parseResolutionString(target.deviceResolution) : QSize();
        if (!native.isValid() && !m_baseSources.isEmpty()) {
            const uint32_t sw = obs_source_get_width(m_baseSources.first());
            const uint32_t sh = obs_source_get_height(m_baseSources.first());
            if (sw >= 16 && sh >= 16) {
                native = QSize(static_cast<int>(sw), static_cast<int>(sh));
            }
        }
        if (!native.isValid()) {
            native = {1280, 720};
        }

        m_deviceRotateDeg = ((target.deviceRotateDeg % 360) + 360) % 360;
        m_deviceFlipH = target.deviceFlipH;
        m_deviceFlipV = target.deviceFlipV;
        const bool swapped = (m_deviceRotateDeg == 90 || m_deviceRotateDeg == 270);
        const int cw = alignWidth(swapped ? native.height() : native.width(), requireEven);
        const int ch = alignHeight(swapped ? native.width() : native.height(), requireEven);
        m_deviceCanvasSize = {cw, ch};
        applyDeviceTransform();

        if (outBaseSize) {
            *outBaseSize = m_deviceCanvasSize;
        }
        return;
    }

    if (mode == CaptureMode::SpecificWindow) {
        if ((target.windowState != TargetWindowState::Selected && target.windowState != TargetWindowState::Minimized)
            || target.executableName.isEmpty()) {
            clearBaseSources();
            m_activeMode = mode;
            if (outBaseSize) {
                *outBaseSize = {640, 360};
            }
            return;
        }

        const int method = windowMethodFromSettings(rec);
        const QString obsWin = platform::WindowTracker::encodeObsWindowString(
            target.windowTitle, target.windowClass, target.executableName);

        const bool canReuse = (m_baseSources.size() == 1 && m_baseItems.size() == 1
                               && m_activeMode == CaptureMode::SpecificWindow
                               && m_activeWindowString == obsWin
                               && m_activeMethod == method);
        const bool baseCursor = rec.showCursor && !shouldMouseFxOwnCursor(mode, rec);
        if (!canReuse) {
            clearBaseSources();
            OBSDataAutoRelease s = obs_data_create();
            obs_data_set_string(s, "window", obsWin.toUtf8().constData());
            obs_data_set_int(s, "method", method);
            obs_data_set_int(s, "priority", 0); // match title first, then class/exe
            obs_data_set_bool(s, "cursor", baseCursor);
            obs_data_set_bool(s, "client_area", false);

            obs_source_t *src = obs_source_create("window_capture", "obscam_window_0", s, nullptr);
            if (src) {
                obs_sceneitem_t *item = obs_scene_add(m_scene, src);
                vec2 pos{0.0f, 0.0f};
                obs_sceneitem_set_pos(item, &pos);
                obs_sceneitem_crop crop{0, 0, 0, 0};
                obs_sceneitem_set_crop(item, &crop);
                // wc_create() leaves check_window_timer at 0 (delaying window lookup
                // by 1.0 s); wc_update() calls force_reset() so lookup runs on the
                // very next video tick.
                obs_source_update(src, s);
                m_baseSources.push_back(src);
                m_baseItems.push_back(item);
                Log::info(kLogCategory, QStringLiteral("Created window_capture (method=%1, window=%2)")
                                            .arg(method)
                                            .arg(obsWin));
            }
            m_activeWindowString = obsWin;
            m_activeMethod = method;
            updateOverlayOrder();
        } else {
            updateCursorVisibility(baseCursor);
        }

        if (!m_baseItems.isEmpty()) {
            vec2 one{1.0f, 1.0f};
            obs_sceneitem_set_scale(m_baseItems.first(), &one);
            vec2 pos{0.0f, 0.0f};
            obs_sceneitem_set_pos(m_baseItems.first(), &pos);
        }
        m_activeMode = mode;
        const int w = qMax(16, target.windowRect.width());
        const int h = qMax(16, target.windowRect.height());
        const QSize aligned(alignWidth(w, requireEven), alignHeight(h, requireEven));
        if (m_mouseFxSource) {
            MouseFxSource::setOrigin(m_mouseFxSource, target.windowRect.left(), target.windowRect.top());
            MouseFxSource::setCanvasSize(m_mouseFxSource, aligned.width(), aligned.height());
        }
        if (outBaseSize) {
            *outBaseSize = aligned;
        }
        return;
    }

    const int method = monitorMethodFromSettings(rec);
    const bool baseCursor = rec.showCursor && !shouldMouseFxOwnCursor(mode, rec);
    const QVector<platform::DisplayDescriptor> displays = platform::DisplayInfo::enumerate();
    const QVector<MonitorEntry> monitors = enumerateMonitors();

    // Match each DisplayDescriptor to OBS monitor_capture's "monitor_id" by
    // Win32 device interface ID (or GDI deviceName fallback) rather than array
    // index, because DisplayInfo sorts primary-first whereas OBS enumerates in
    // raw EnumDisplayMonitors order.
    auto resolveMonitorIdForDisplay = [&](const platform::DisplayDescriptor &d) -> QString {
        if (!d.monitorDeviceId.isEmpty()) {
            for (const MonitorEntry &m : monitors) {
                if (m.id.compare(d.monitorDeviceId, Qt::CaseInsensitive) == 0) {
                    return m.id;
                }
            }
            return d.monitorDeviceId;
        }
        if (!d.deviceName.isEmpty()) {
            for (const MonitorEntry &m : monitors) {
                if (m.id.compare(d.deviceName, Qt::CaseInsensitive) == 0) {
                    return m.id;
                }
            }
            return d.deviceName;
        }
        if (d.index >= 0 && d.index < monitors.size()) {
            return monitors[d.index].id;
        }
        if (!monitors.isEmpty()) {
            return monitors.first().id;
        }
        return {};
    };

    if (mode == CaptureMode::Fullscreen && target.displayId == QLatin1String("all") && displays.size() > 1) {
        const QRect virtualBounds = platform::DisplayInfo::virtualPhysicalBounds();
        QStringList desiredIds;
        QVector<QRect> desiredRects;
        desiredIds.reserve(displays.size());
        desiredRects.reserve(displays.size());
        for (const auto &d : displays) {
            const QString monId = resolveMonitorIdForDisplay(d);
            if (!monId.isEmpty()) {
                desiredIds.push_back(monId);
                desiredRects.push_back(d.physicalRect);
            }
        }
        const bool canReuse = (m_activeMode == CaptureMode::Fullscreen
                               && m_activeMonitorId == QLatin1String("all")
                               && m_activeMethod == method
                               && m_activeMonitorRect == virtualBounds
                               && m_baseSources.size() == desiredIds.size()
                               && m_allMonitorIds == desiredIds
                               && m_allDisplayRects == desiredRects);
        if (!canReuse) {
            clearBaseSources();
            for (int i = 0; i < desiredIds.size(); ++i) {
                OBSDataAutoRelease s = obs_data_create();
                obs_data_set_string(s, "monitor_id", desiredIds[i].toUtf8().constData());
                obs_data_set_int(s, "method", method);
                obs_data_set_bool(s, "capture_cursor", baseCursor);
                const QByteArray srcName = QStringLiteral("obscam_display_%1").arg(i).toUtf8();
                obs_source_t *src = obs_source_create("monitor_capture", srcName.constData(), s, nullptr);
                if (!src) {
                    continue;
                }
                obs_sceneitem_t *item = obs_scene_add(m_scene, src);
                const QRect sr = desiredRects[i];
                vec2 pos{static_cast<float>(sr.x() - virtualBounds.x()),
                         static_cast<float>(sr.y() - virtualBounds.y())};
                obs_sceneitem_set_pos(item, &pos);
                m_baseSources.push_back(src);
                m_baseItems.push_back(item);
                m_allMonitorIds.push_back(desiredIds[i]);
                m_allDisplayRects.push_back(sr);
            }
            m_activeMonitorId = QStringLiteral("all");
            m_activeMonitorRect = virtualBounds;
            m_activeMethod = method;
            Log::info(kLogCategory, QStringLiteral("Created all-displays composition (%1 monitor(s), %2x%3)")
                                        .arg(m_baseSources.size())
                                        .arg(virtualBounds.width())
                                        .arg(virtualBounds.height()));
            updateOverlayOrder();
        } else {
            updateCursorVisibility(baseCursor);
        }
        m_activeMode = mode;
        resetBaseTransforms();
        const QSize aligned(alignWidth(virtualBounds.width(), requireEven),
                            alignHeight(virtualBounds.height(), requireEven));
        if (m_mouseFxSource) {
            MouseFxSource::setOrigin(m_mouseFxSource, virtualBounds.left(), virtualBounds.top());
            MouseFxSource::setCanvasSize(m_mouseFxSource, aligned.width(), aligned.height());
        }
        if (outBaseSize) {
            *outBaseSize = aligned;
        }
        return;
    }

    if (mode == CaptureMode::Fullscreen || mode == CaptureMode::Rectangle || mode == CaptureMode::AroundMouse) {
        const platform::DisplayDescriptor chosen =
            (mode == CaptureMode::Fullscreen)
                ? platform::DisplayInfo::findByDeviceName(target.displayId)
                : platform::DisplayInfo::displayContaining(target.regionRect.center());
        const QRect monRect = chosen.physicalRect;

        const QString monitorId = resolveMonitorIdForDisplay(chosen);
        const bool canReuse = (m_baseSources.size() == 1 && m_baseItems.size() == 1
                               && (m_activeMode == CaptureMode::Fullscreen || m_activeMode == CaptureMode::Rectangle
                                   || m_activeMode == CaptureMode::AroundMouse)
                               && m_activeMonitorId == monitorId && m_activeMethod == method);

        if (!canReuse) {
            clearBaseSources();
            OBSDataAutoRelease s = obs_data_create();
            if (!monitorId.isEmpty()) {
                obs_data_set_string(s, "monitor_id", monitorId.toUtf8().constData());
            }
            obs_data_set_int(s, "method", method);
            obs_data_set_bool(s, "capture_cursor", baseCursor);
            obs_source_t *src = obs_source_create("monitor_capture", "obscam_display_0", s, nullptr);
            if (src) {
                obs_sceneitem_t *item = obs_scene_add(m_scene, src);
                m_baseSources.push_back(src);
                m_baseItems.push_back(item);
                Log::info(kLogCategory, QStringLiteral("Created monitor_capture (display=%1 [%2 %3x%4 @ %5,%6], method=%7, id=%8)")
                                            .arg(chosen.index + 1)
                                            .arg(chosen.deviceName)
                                            .arg(monRect.width())
                                            .arg(monRect.height())
                                            .arg(monRect.left())
                                            .arg(monRect.top())
                                            .arg(method)
                                            .arg(monitorId));
            }
            m_activeMonitorId = monitorId;
            m_activeMethod = method;
            updateOverlayOrder();
        } else {
            updateCursorVisibility(baseCursor);
        }

        if (!m_baseItems.isEmpty()) {
            vec2 one{1.0f, 1.0f};
            obs_sceneitem_set_scale(m_baseItems.first(), &one);
            vec2 pos{0.0f, 0.0f};
            obs_sceneitem_set_pos(m_baseItems.first(), &pos);
        }
        m_activeMode = mode;
        m_activeMonitorRect = monRect;

        if (!m_baseItems.isEmpty()) {
            if (mode == CaptureMode::Fullscreen) {
                obs_sceneitem_t *item = m_baseItems.first();
                vec2 one{1.0f, 1.0f};
                obs_sceneitem_set_scale(item, &one);
                obs_sceneitem_crop crop{0, 0, 0, 0};
                obs_sceneitem_set_crop(item, &crop);
                vec2 pos{0.0f, 0.0f};
                obs_sceneitem_set_pos(item, &pos);
                const QSize aligned(alignWidth(monRect.width(), requireEven),
                                    alignHeight(monRect.height(), requireEven));
                if (m_mouseFxSource) {
                    MouseFxSource::setOrigin(m_mouseFxSource, monRect.left(), monRect.top());
                    MouseFxSource::setCanvasSize(m_mouseFxSource, aligned.width(), aligned.height());
                }
                if (outBaseSize) {
                    *outBaseSize = aligned;
                }
            } else {
                updateRegionCrop(target.regionRect);
                const QSize aligned(alignWidth(qMax(16, target.regionRect.width()), requireEven),
                                    alignHeight(qMax(16, target.regionRect.height()), requireEven));
                if (m_mouseFxSource) {
                    MouseFxSource::setCanvasSize(m_mouseFxSource, aligned.width(), aligned.height());
                }
                if (outBaseSize) {
                    *outBaseSize = aligned;
                }
            }
        }
        return;
    }

    // AudioOnly, None, or modes implemented in M5.
    clearBaseSources();
    m_activeMode = mode;
    if (outBaseSize) {
        *outBaseSize = {640, 360};
    }
}

bool SceneGraph::updateRegionCrop(const QRect &regionRect)
{
    if (m_baseItems.isEmpty() || !m_activeMonitorRect.isValid()) {
        return false;
    }
    if (m_activeMode != CaptureMode::Rectangle && m_activeMode != CaptureMode::AroundMouse) {
        return false;
    }
    if (!m_activeMonitorRect.contains(regionRect.center())
        && platform::DisplayInfo::enumerate().size() > 1) {
        return false;
    }
    m_activeRegionRect = regionRect;
    obs_sceneitem_t *item = m_baseItems.first();
    vec2 one{1.0f, 1.0f};
    obs_sceneitem_set_scale(item, &one);
    const QRect &mr = m_activeMonitorRect;
    const int left = qMax(0, regionRect.left() - mr.left());
    const int top = qMax(0, regionRect.top() - mr.top());
    const int right = qMax(0, mr.right() - regionRect.right());
    const int bottom = qMax(0, mr.bottom() - regionRect.bottom());
    obs_sceneitem_crop crop{left, top, right, bottom};
    obs_sceneitem_set_crop(item, &crop);
    vec2 pos{static_cast<float>(qMin(0, regionRect.left() - mr.left()) * -1),
             static_cast<float>(qMin(0, regionRect.top() - mr.top()) * -1)};
    obs_sceneitem_set_pos(item, &pos);
    if (m_mouseFxSource) {
        MouseFxSource::setOrigin(m_mouseFxSource, regionRect.left(), regionRect.top());
    }
    return true;
}

void SceneGraph::applyDeviceTransform()
{
    if (m_activeMode != CaptureMode::Device || m_baseItems.isEmpty() || !m_baseItems.first()) {
        return;
    }
    obs_sceneitem_t *item = m_baseItems.first();
    obs_sceneitem_set_alignment(item, OBS_ALIGN_CENTER);
    vec2 pos{static_cast<float>(m_deviceCanvasSize.width()) * 0.5f,
             static_cast<float>(m_deviceCanvasSize.height()) * 0.5f};
    obs_sceneitem_set_pos(item, &pos);
    obs_sceneitem_set_rot(item, static_cast<float>(m_deviceRotateDeg));
    vec2 scale{m_deviceFlipH ? -1.0f : 1.0f, m_deviceFlipV ? -1.0f : 1.0f};
    obs_sceneitem_set_scale(item, &scale);
}

void SceneGraph::resetBaseTransforms()
{
    vec2 one{1.0f, 1.0f};
    if (m_fpsTextItem) {
        obs_sceneitem_set_scale(m_fpsTextItem, &one);
    }
    if (m_mouseFxItem) {
        vec2 zero{0.0f, 0.0f};
        obs_sceneitem_set_alignment(m_mouseFxItem, OBS_ALIGN_TOP | OBS_ALIGN_LEFT);
        obs_sceneitem_set_scale(m_mouseFxItem, &one);
        obs_sceneitem_set_pos(m_mouseFxItem, &zero);
    }
    for (const auto &slot : m_overlays) {
        if (slot.item) {
            obs_sceneitem_set_scale(slot.item, &one);
            vec2 p{static_cast<float>(slot.pos.x()), static_cast<float>(slot.pos.y())};
            obs_sceneitem_set_pos(slot.item, &p);
        }
    }
    if (obs_initialized()) {
        obs_video_info ovi{};
        if (obs_get_video_info(&ovi) && ovi.base_width >= 16 && ovi.base_height >= 16) {
            if (m_mouseFxSource) {
                MouseFxSource::setCanvasSize(m_mouseFxSource,
                                             static_cast<int>(ovi.base_width),
                                             static_cast<int>(ovi.base_height));
            }
            refreshWebcamTransform(QSize(static_cast<int>(ovi.base_width), static_cast<int>(ovi.base_height)));
        }
    }
    updateOverlayOrder();
    if (m_baseItems.isEmpty()) {
        return;
    }
    if (m_activeMode == CaptureMode::Device) {
        applyDeviceTransform();
        return;
    }
    if (m_activeMode == CaptureMode::Fullscreen && m_activeMonitorId == QLatin1String("all")) {
        const QRect virtualBounds = m_activeMonitorRect.isValid()
                                        ? m_activeMonitorRect
                                        : platform::DisplayInfo::virtualPhysicalBounds();
        for (int i = 0; i < m_baseItems.size() && i < m_allDisplayRects.size(); ++i) {
            obs_sceneitem_set_scale(m_baseItems[i], &one);
            const QRect sr = m_allDisplayRects[i];
            vec2 pos{static_cast<float>(sr.x() - virtualBounds.x()),
                     static_cast<float>(sr.y() - virtualBounds.y())};
            obs_sceneitem_set_pos(m_baseItems[i], &pos);
        }
        return;
    }
    if ((m_activeMode == CaptureMode::Rectangle || m_activeMode == CaptureMode::AroundMouse)
        && m_activeRegionRect.isValid()) {
        updateRegionCrop(m_activeRegionRect);
        return;
    }
    for (obs_sceneitem_t *item : m_baseItems) {
        if (!item) {
            continue;
        }
        obs_sceneitem_set_scale(item, &one);
        vec2 pos{0.0f, 0.0f};
        obs_sceneitem_set_pos(item, &pos);
    }
}

void SceneGraph::updateCursorVisibility(bool visible)
{
    for (obs_source_t *src : m_baseSources) {
        if (!src) {
            continue;
        }
        const char *id = obs_source_get_id(src);
        if (!id) {
            continue;
        }
        const char *key = nullptr;
        if (std::strcmp(id, "window_capture") == 0) {
            key = "cursor";
        } else if (std::strcmp(id, "monitor_capture") == 0 || std::strcmp(id, "game_capture") == 0) {
            key = "capture_cursor";
        } else {
            continue;
        }
        OBSDataAutoRelease s = obs_source_get_settings(src);
        if (obs_data_get_bool(s, key) == visible) {
            continue;
        }
        obs_data_set_bool(s, key, visible);
        obs_source_update(src, s);
    }
}

void SceneGraph::setRegionBlurEnabled(bool enabled)
{
    if (m_blurEnabled == enabled) {
        return;
    }
    m_blurEnabled = enabled;
    if (!m_scene || !obs_initialized()) {
        return;
    }
    if (!m_blurFilter && enabled) {
        m_blurFilter = obs_source_create_private(BlurRegionFilter::kFilterId, "obscam_region_blur", nullptr);
        if (!m_blurFilter) {
            Log::warning(kLogCategory, QStringLiteral("Failed to create region blur filter"));
            m_blurEnabled = false;
            return;
        }
        obs_source_filter_add(obs_scene_get_source(m_scene), m_blurFilter);
    }
    if (m_blurFilter) {
        obs_source_set_enabled(m_blurFilter, enabled);
        Log::info(kLogCategory, QStringLiteral("Region blur filter %1").arg(enabled ? QStringLiteral("enabled") : QStringLiteral("disabled")));
    }
}

void SceneGraph::setGameCaptureTargetWindow(const QString &obsWindowString)
{
    if (m_activeMode != CaptureMode::Game || m_baseSources.isEmpty() || !m_baseSources.first()) {
        return;
    }
    if (obsWindowString == m_activeGameWindowString) {
        return;
    }
    m_activeGameWindowString = obsWindowString;
    obs_source_t *src = m_baseSources.first();
    OBSDataAutoRelease s = obs_source_get_settings(src);
    obs_data_set_string(s, "capture_mode", "window");
    obs_data_set_string(s, "window", obsWindowString.toUtf8().constData());
    obs_source_update(src, s);
}

void SceneGraph::syncDeviceAudioState(uint32_t mixerMask, bool muted)
{
    if (m_activeMode != CaptureMode::Device || m_baseSources.isEmpty() || !m_baseSources.first()) {
        return;
    }
    obs_source_t *src = m_baseSources.first();
    obs_source_set_audio_mixers(src, mixerMask);
    obs_source_set_muted(src, muted);
}

void SceneGraph::destroyFpsTextSource()
{
    if (m_fpsTextItem) {
        obs_sceneitem_remove(m_fpsTextItem);
        m_fpsTextItem = nullptr;
    }
    if (m_fpsTextSource) {
        if (obs_initialized()) {
            obs_source_remove(m_fpsTextSource);
        }
        obs_source_release(m_fpsTextSource);
        m_fpsTextSource = nullptr;
        m_pendingTeardown = true;
    }
    m_lastFpsText.clear();
    m_lastFpsColor = 0;
}

void SceneGraph::updateFpsTextOverlay(bool visible, int anchorIndex, const QString &text,
                                      bool recording, bool paused, const QSize &canvasSize)
{
    if (!m_scene || !obs_initialized()) {
        return;
    }
    if (!visible || text.isEmpty() || canvasSize.width() < 16 || canvasSize.height() < 16) {
        if (m_fpsTextItem) {
            obs_sceneitem_set_visible(m_fpsTextItem, false);
        }
        return;
    }

    if (!m_fpsTextSource) {
        m_fpsTextSource = obs_source_create(RgbaImageSource::kSourceId, "obscam_fps_overlay", nullptr, nullptr);
        if (!m_fpsTextSource) {
            return;
        }
        m_fpsTextItem = obs_scene_add(m_scene, m_fpsTextSource);
        obs_sceneitem_set_scale_filter(m_fpsTextItem, OBS_SCALE_POINT);
        m_lastFpsText.clear();
        m_lastFpsColor = 0;
    }

    const QColor fill = pixel_fps::statusColor(recording, paused);
    const uint32_t color = static_cast<uint32_t>(fill.rgba());
    if (text != m_lastFpsText || color != m_lastFpsColor) {
        const QImage img = pixel_fps::renderImage(text, fill);
        RgbaImageSource::submitImage(m_fpsTextSource, img);
        m_lastFpsText = text;
        m_lastFpsColor = color;
    }

    if (m_fpsTextItem) {
        const int idx = qBound(0, anchorIndex, 5);
        const int col = idx % 3;
        const int row = idx / 3;
        const uint32_t align = (col == 0 ? OBS_ALIGN_LEFT : (col == 1 ? OBS_ALIGN_CENTER : OBS_ALIGN_RIGHT))
                               | (row == 0 ? OBS_ALIGN_TOP : OBS_ALIGN_BOTTOM);
        constexpr float kMarginX = 16.0f;
        constexpr float kMarginY = 4.0f;
        const float px = (col == 0) ? kMarginX
                                    : (col == 1 ? canvasSize.width() * 0.5f : canvasSize.width() - kMarginX);
        const float py = (row == 0) ? kMarginY : (canvasSize.height() - kMarginY);
        vec2 one{1.0f, 1.0f};
        vec2 pos{px, py};
        obs_sceneitem_set_alignment(m_fpsTextItem, align);
        obs_sceneitem_set_scale(m_fpsTextItem, &one);
        obs_sceneitem_set_pos(m_fpsTextItem, &pos);
        obs_sceneitem_set_order(m_fpsTextItem, OBS_ORDER_MOVE_TOP);
        obs_sceneitem_set_visible(m_fpsTextItem, true);
    }
}

void SceneGraph::destroyOverlayLayers()
{
    for (auto &slot : m_overlays) {
        if (slot.item) {
            obs_sceneitem_remove(slot.item);
            slot.item = nullptr;
        }
        if (slot.source) {
            if (obs_initialized()) {
                obs_source_remove(slot.source);
            }
            obs_source_release(slot.source);
            slot.source = nullptr;
            m_pendingTeardown = true;
        }
        slot.pos = {0.0, 0.0};
        slot.visible = false;
    }
}

void SceneGraph::destroyWebcamSources()
{
    if (m_webcamItem) {
        obs_sceneitem_remove(m_webcamItem);
        m_webcamItem = nullptr;
    }
    obs_source_t *oldMirror = nullptr;
    {
        std::lock_guard<std::mutex> lock(m_webcamRefMutex);
        oldMirror = m_webcamMirrorSource;
        m_webcamMirrorSource = nullptr;
    }
    if (oldMirror && m_webcamMaskFilter) {
        if (obs_initialized()) {
            obs_source_filter_remove(oldMirror, m_webcamMaskFilter);
        }
    }
    if (m_webcamMaskFilter) {
        obs_source_release(m_webcamMaskFilter);
        m_webcamMaskFilter = nullptr;
    }
    if (oldMirror) {
        SourceMirror::setTarget(oldMirror, nullptr);
        if (obs_initialized()) {
            obs_source_remove(oldMirror);
        }
        obs_source_release(oldMirror);
        m_pendingTeardown = true;
    }
    if (m_webcamRawSource) {
        if (obs_initialized()) {
            obs_source_remove(m_webcamRawSource);
        }
        obs_source_release(m_webcamRawSource);
        m_webcamRawSource = nullptr;
        m_pendingTeardown = true;
    }
    m_activeWebcamDeviceId.clear();
    m_activeWebcamKey.clear();
    m_webcamVisible = false;
}

void SceneGraph::destroyMouseFxSource()
{
    if (m_mouseFxItem) {
        obs_sceneitem_remove(m_mouseFxItem);
        m_mouseFxItem = nullptr;
    }
    if (m_mouseFxSource) {
        if (obs_initialized()) {
            obs_source_remove(m_mouseFxSource);
        }
        obs_source_release(m_mouseFxSource);
        m_mouseFxSource = nullptr;
        m_pendingTeardown = true;
    }
    m_mouseFxVisible = false;
}

void SceneGraph::configureMouseFx(const MouseFxConfig &cfg)
{
    if (!m_scene || !obs_initialized()) {
        return;
    }
    if (!cfg.active) {
        if (m_mouseFxSource) {
            MouseFxSource::applyConfig(m_mouseFxSource, cfg);
            MouseFxSource::clearRipples(m_mouseFxSource);
        }
        if (m_mouseFxItem && m_mouseFxVisible) {
            obs_sceneitem_set_visible(m_mouseFxItem, false);
            m_mouseFxVisible = false;
        }
        return;
    }
    if (!m_mouseFxSource) {
        m_mouseFxSource = obs_source_create(MouseFxSource::kSourceId, "obscam_ov_mousefx", nullptr, nullptr);
        if (!m_mouseFxSource) {
            return;
        }
        m_mouseFxItem = obs_scene_add(m_scene, m_mouseFxSource);
        updateOverlayOrder();
    }
    MouseFxConfig effective = cfg;
    // Preserve live region origin updated by AroundMouseTracker / Rectangle drags.
    if ((m_activeMode == CaptureMode::Rectangle || m_activeMode == CaptureMode::AroundMouse)
        && m_activeRegionRect.isValid()) {
        effective.origin = m_activeRegionRect.topLeft();
    }
    MouseFxSource::applyConfig(m_mouseFxSource, effective);
    if (m_mouseFxItem) {
        vec2 one{1.0f, 1.0f};
        vec2 zero{0.0f, 0.0f};
        obs_sceneitem_set_alignment(m_mouseFxItem, OBS_ALIGN_TOP | OBS_ALIGN_LEFT);
        obs_sceneitem_set_scale(m_mouseFxItem, &one);
        obs_sceneitem_set_pos(m_mouseFxItem, &zero);
        if (!m_mouseFxVisible) {
            obs_sceneitem_set_visible(m_mouseFxItem, true);
            m_mouseFxVisible = true;
        }
    }
}

void SceneGraph::clearMouseFxRipples()
{
    MouseFxSource::clearRipples(m_mouseFxSource);
}

void SceneGraph::updateOverlayOrder()
{
    if (!m_scene || !obs_initialized()) {
        return;
    }
    auto raiseItem = [](obs_sceneitem_t *item) {
        if (item) {
            obs_sceneitem_set_order(item, OBS_ORDER_MOVE_TOP);
        }
    };
    raiseItem(m_overlays[static_cast<size_t>(OverlayLayer::Annotation)].item);
    raiseItem(m_mouseFxItem);
    raiseItem(m_webcamItem);
    raiseItem(m_overlays[static_cast<size_t>(OverlayLayer::Logo)].item);
    raiseItem(m_overlays[static_cast<size_t>(OverlayLayer::Keystroke)].item);
    raiseItem(m_overlays[static_cast<size_t>(OverlayLayer::Text)].item);
    raiseItem(m_fpsTextItem);
}

void SceneGraph::setOverlayImage(OverlayLayer layer, const QImage &image, const QPointF &pos)
{
    if (!m_scene || !obs_initialized()) {
        return;
    }
    const size_t idx = static_cast<size_t>(layer);
    if (idx >= m_overlays.size()) {
        return;
    }
    OverlaySlot &slot = m_overlays[idx];
    if (image.isNull() || image.width() <= 0 || image.height() <= 0) {
        clearOverlay(layer);
        return;
    }
    if (!slot.source) {
        static const char *kNames[static_cast<size_t>(OverlayLayer::Count)] = {
            "obscam_ov_annotation",
            "obscam_ov_logo",
            "obscam_ov_keystroke",
            "obscam_ov_text",
        };
        slot.source = obs_source_create(RgbaImageSource::kSourceId, kNames[idx], nullptr, nullptr);
        if (!slot.source) {
            return;
        }
        slot.item = obs_scene_add(m_scene, slot.source);
        updateOverlayOrder();
    }
    RgbaImageSource::submitImage(slot.source, image);
    slot.pos = pos;
    if (slot.item) {
        vec2 one{1.0f, 1.0f};
        vec2 p{static_cast<float>(pos.x()), static_cast<float>(pos.y())};
        obs_sceneitem_set_alignment(slot.item, OBS_ALIGN_TOP | OBS_ALIGN_LEFT);
        obs_sceneitem_set_scale(slot.item, &one);
        obs_sceneitem_set_pos(slot.item, &p);
        if (!slot.visible) {
            obs_sceneitem_set_visible(slot.item, true);
            slot.visible = true;
        }
    }
}

void SceneGraph::clearOverlay(OverlayLayer layer)
{
    const size_t idx = static_cast<size_t>(layer);
    if (idx >= m_overlays.size()) {
        return;
    }
    OverlaySlot &slot = m_overlays[idx];
    if (slot.source) {
        RgbaImageSource::submitImage(slot.source, QImage());
    }
    if (slot.item && slot.visible) {
        obs_sceneitem_set_visible(slot.item, false);
        slot.visible = false;
    }
}

void SceneGraph::clearAllOverlays()
{
    for (int i = 0; i < static_cast<int>(OverlayLayer::Count); ++i) {
        clearOverlay(static_cast<OverlayLayer>(i));
    }
    configureMouseFx(MouseFxConfig{});
}

void SceneGraph::configureWebcamOverlay(bool visibleInScene, bool keepRawAlive, const WebcamOverlaySettings &cfg,
                                        const QSize &canvasSize, bool suppressForDeviceMode)
{
    if (!m_scene || !obs_initialized()) {
        return;
    }
    if (canvasSize.width() >= 16 && canvasSize.height() >= 16) {
        m_lastCanvasSize = canvasSize;
    }
    m_webcamCfg = cfg;
    m_webcamVisible = visibleInScene && !suppressForDeviceMode;

    if ((!visibleInScene && !keepRawAlive) || suppressForDeviceMode) {
        if (m_webcamRawSource || m_webcamMirrorSource || m_webcamItem) {
            destroyWebcamSources();
        }
        return;
    }

    QString devId = cfg.deviceId;
    QString devName = cfg.deviceName;
    if (devId.isEmpty()) {
        const auto devs = enumerateVideoDevices();
        if (devs.isEmpty()) {
            destroyWebcamSources();
            return;
        }
        devId = devs.first().id;
        devName = devs.first().name;
    }

    const QString key = QStringLiteral("%1|%2|%3|%4|%5")
                            .arg(devId)
                            .arg(cfg.useCustomFormat ? 1 : 0)
                            .arg(cfg.resolution)
                            .arg(cfg.frameInterval)
                            .arg(cfg.videoFormat);

    if (!m_webcamRawSource || m_activeWebcamKey != key) {
        destroyWebcamSources();
        m_webcamCfg = cfg;
        m_webcamVisible = visibleInScene;

        OBSDataAutoRelease s = obs_data_create();
        obs_data_set_string(s, "video_device_id", devId.toUtf8().constData());
        obs_data_set_int(s, "res_type", cfg.useCustomFormat ? 1 : 0);
        if (cfg.useCustomFormat && !cfg.resolution.isEmpty()) {
            obs_data_set_string(s, "resolution", cfg.resolution.toUtf8().constData());
            if (cfg.frameInterval != 0) obs_data_set_int(s, "frame_interval", cfg.frameInterval);
            if (cfg.videoFormat != 0) obs_data_set_int(s, "video_format", cfg.videoFormat);
        }
        obs_data_set_bool(s, "flip_vertically", false);
        obs_data_set_bool(s, "deactivate_when_not_showing", false);
        obs_data_set_int(s, "audio_output_mode", 0);

        m_webcamRawSource = obs_source_create("dshow_input", "obscam_webcam_0", s, nullptr);
        if (!m_webcamRawSource) {
            return;
        }
        obs_source_set_audio_mixers(m_webcamRawSource, 0u);
        obs_source_set_muted(m_webcamRawSource, true);

        obs_source_t *newMirror = obs_source_create(SourceMirror::kSourceId, "obscam_webcam_overlay", nullptr, nullptr);
        if (newMirror) {
            SourceMirror::setTarget(newMirror, m_webcamRawSource);
            m_webcamMaskFilter = obs_source_create_private(WebcamMaskFilter::kFilterId, "obscam_webcam_mask", nullptr);
            if (m_webcamMaskFilter) {
                obs_source_filter_add(newMirror, m_webcamMaskFilter);
            }
            m_webcamItem = obs_scene_add(m_scene, newMirror);
        }
        {
            std::lock_guard<std::mutex> lock(m_webcamRefMutex);
            m_webcamMirrorSource = newMirror;
        }
        m_activeWebcamDeviceId = devId;
        m_activeWebcamKey = key;
        Log::info(kLogCategory, QStringLiteral("Created webcam overlay source (%1)").arg(devName.isEmpty() ? devId : devName));
        updateOverlayOrder();
    }

    if (m_webcamMaskFilter) {
        WebcamMaskFilter::applySettings(m_webcamMaskFilter, cfg);
    }
    if (m_webcamItem) {
        obs_sceneitem_set_visible(m_webcamItem, m_webcamVisible);
    }
    refreshWebcamTransform(m_lastCanvasSize);
}

void SceneGraph::refreshWebcamTransform(const QSize &canvasSize)
{
    if (!m_webcamItem || !m_webcamMirrorSource || !obs_initialized()) {
        return;
    }
    if (canvasSize.width() < 16 || canvasSize.height() < 16) {
        return;
    }
    m_lastCanvasSize = canvasSize;

    const uint32_t rawW = m_webcamRawSource ? obs_source_get_width(m_webcamRawSource) : 0u;
    const uint32_t rawH = m_webcamRawSource ? obs_source_get_height(m_webcamRawSource) : 0u;
    const double nativeAspect = (rawW >= 16 && rawH >= 16) ? (static_cast<double>(rawW) / rawH) : (16.0 / 9.0);
    const double shapeAsp = WebcamMaskFilter::shapeAspect(m_webcamCfg.shapeIndex, nativeAspect);

    double srcW = static_cast<double>(obs_source_get_width(m_webcamMirrorSource));
    double srcH = static_cast<double>(obs_source_get_height(m_webcamMirrorSource));
    if (srcW < 16.0 || srcH < 16.0) {
        srcH = 720.0;
        srcW = srcH * shapeAsp;
    }

    const int rot = ((m_webcamCfg.rotateDeg % 360) + 360) % 360;
    const bool swapped = (rot == 90 || rot == 270);
    const double effAspect = swapped ? (1.0 / shapeAsp) : shapeAsp;

    const double cw = static_cast<double>(canvasSize.width());
    const double ch = static_cast<double>(canvasSize.height());
    double targetH = ch * (qBound(10.0, m_webcamCfg.sizePct, 100.0) / 100.0);
    double targetW = targetH * effAspect;
    if (targetW > cw) {
        targetW = cw;
        targetH = targetW / effAspect;
    }

    const double scaleX = (swapped ? targetH : targetW) / srcW;
    const double scaleY = (swapped ? targetW : targetH) / srcH;
    const double left = (cw - targetW) * (qBound(0.0, m_webcamCfg.posXPct, 100.0) / 100.0);
    const double top = (ch - targetH) * (qBound(0.0, m_webcamCfg.posYPct, 100.0) / 100.0);

    obs_sceneitem_set_alignment(m_webcamItem, OBS_ALIGN_CENTER);
    vec2 pos{static_cast<float>(left + targetW * 0.5), static_cast<float>(top + targetH * 0.5)};
    vec2 scale{static_cast<float>(scaleX), static_cast<float>(scaleY)};
    obs_sceneitem_set_pos(m_webcamItem, &pos);
    obs_sceneitem_set_scale(m_webcamItem, &scale);
    obs_sceneitem_set_rot(m_webcamItem, static_cast<float>(rot));
}

} // namespace obscam
