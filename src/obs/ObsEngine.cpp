#include "obs/ObsEngine.h"

#include "core/Log.h"
#include "obs/AudioOnlyOutput.h"
#include "obs/BlurRegionFilter.h"
#include "obs/EncodedMuxOutput.h"
#include "obs/FfmpegMediaOutput.h"
#include "obs/MouseFxSource.h"
#include "obs/RgbaImageSource.h"
#include "obs/WebcamMaskFilter.h"
#include "platform/WindowUtils.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>

#include <obs.h>
#include <util/bmem.h>

namespace obscam {
namespace {

constexpr const char *kLogCategory = "obs-engine";

const QStringList kCuratedModules = {
    QStringLiteral("win-capture"),
    QStringLiteral("win-dshow"),
    QStringLiteral("win-wasapi"),
    QStringLiteral("image-source"),
    QStringLiteral("obs-text"),
    QStringLiteral("text-freetype2"),
    QStringLiteral("obs-filters"),
    QStringLiteral("obs-transitions"),
    QStringLiteral("obs-ffmpeg"),
    QStringLiteral("obs-nvenc"),
    QStringLiteral("obs-qsv11"),
    QStringLiteral("obs-x264"),
    QStringLiteral("obs-outputs"),
};

QString videoResetErrorString(int code)
{
    switch (code) {
    case OBS_VIDEO_SUCCESS:
        return QCoreApplication::translate("Obscam", "Success");
    case OBS_VIDEO_FAIL:
        return QCoreApplication::translate("Obscam", "Generic video initialization failure");
    case OBS_VIDEO_NOT_SUPPORTED:
        return QCoreApplication::translate("Obscam", "Adapter lacks required graphics support");
    case OBS_VIDEO_INVALID_PARAM:
        return QCoreApplication::translate("Obscam", "Invalid video parameters");
    case OBS_VIDEO_CURRENTLY_ACTIVE:
        return QCoreApplication::translate("Obscam", "Video output is currently active");
    case OBS_VIDEO_MODULE_NOT_FOUND:
        return QCoreApplication::translate("Obscam", "Graphics module (libobs-d3d11) not found");
    default:
        return QCoreApplication::translate("Obscam", "Unknown error (%1)").arg(code);
    }
}

QString moduleOpenErrorString(int code)
{
    switch (code) {
    case MODULE_SUCCESS:
        return QStringLiteral("MODULE_SUCCESS");
    case MODULE_FAILED_TO_OPEN:
        return QStringLiteral("MODULE_FAILED_TO_OPEN");
    case MODULE_MISSING_EXPORTS:
        return QStringLiteral("MODULE_MISSING_EXPORTS");
    case MODULE_INCOMPATIBLE_VER:
        return QStringLiteral("MODULE_INCOMPATIBLE_VER");
    case MODULE_HARDCODED_SKIP:
        return QStringLiteral("MODULE_HARDCODED_SKIP");
    case MODULE_ERROR:
    default:
        return QStringLiteral("MODULE_ERROR (%1)").arg(code);
    }
}

void flushDeferredObsTasks()
{
    if (!obs_initialized() || !obs_get_video() || !obs_get_audio() || obs_video_active()) {
        return;
    }
    // libobs 32.2.2's obs_reset_video() calls stop_video() + obs_free_video(),
    // which runs deque_free(&obs->video.tasks) without executing queued
    // OBS_TASK_GRAPHICS tasks (such as window_capture::wc_actual_destroy).
    // Two wait+fence passes ensure any graphics-thread ref release and the
    // resulting deferred destructor's queued graphics task both finish.
    for (int pass = 0; pass < 2; ++pass) {
        obs_wait_for_destroy_queue();
        obs_queue_task(OBS_TASK_GRAPHICS, [](void *) {}, nullptr, true);
    }
}

} // namespace

ObsEngine::~ObsEngine()
{
    shutdown();
}

bool ObsEngine::initialize(const ObsInitOptions &options, QString *errorMessage)
{
    if (m_initialized) {
        return true;
    }

    m_summary = {};

    QDir configDir(options.moduleConfigDir);
    if (!configDir.exists()) {
        configDir.mkpath(QStringLiteral("."));
    }

    const QString versionStr = QString::fromUtf8(obs_get_version_string());
    m_summary.version = versionStr;
    const QString obsLocale = options.locale.trimmed().isEmpty() ? QStringLiteral("en-US") : options.locale.trimmed();
    Log::info(kLogCategory, QStringLiteral("Starting libobs %1 (locale: %2, baseDir: %3)")
                                .arg(versionStr, obsLocale, options.baseDir));

    const QByteArray localeUtf8 = obsLocale.toUtf8();
    const QByteArray configPathUtf8 = QDir::toNativeSeparators(options.moduleConfigDir).toUtf8();
    if (!obs_startup(localeUtf8.constData(), configPathUtf8.constData(), nullptr)) {
        Log::error(kLogCategory, QStringLiteral("obs_startup() failed"));
        if (errorMessage) {
            *errorMessage = QCoreApplication::translate("Obscam", "obs_startup() failed");
        }
        return false;
    }

    m_initialized = true;

    if (!resetVideoInternal(options.baseWidth, options.baseHeight, options.baseWidth, options.baseHeight,
                            options.fpsNum, options.fpsDen, false, OutputPixelFormat::Nv12, errorMessage)) {
        shutdown();
        return false;
    }

    if (!resetAudioInternal(options.sampleRate, 2, errorMessage)) {
        shutdown();
        return false;
    }

    loadCuratedModules(options.baseDir);
    obs_post_load_modules();
    AudioOnlyOutput::registerOutput();
    EncodedMuxOutput::registerOutput();
    FfmpegMediaOutput::registerOutput();
    BlurRegionFilter::registerFilter();
    MouseFxSource::registerSource();
    RgbaImageSource::registerSource();
    SourceMirror::registerSource();
    WebcamMaskFilter::registerFilter();
    obs_log_loaded_modules();

    if (!m_sceneGraph.initialize()) {
        if (errorMessage) {
            *errorMessage = QCoreApplication::translate("Obscam", "Failed to create primary OBS scene.");
        }
        shutdown();
        return false;
    }

    m_renderedFrames.store(0, std::memory_order_release);
    obs_add_main_rendered_callback(onMainRendered, this);
    m_renderCallbackRegistered = true;

    collectRegisteredTypes();
    Log::info(kLogCategory, QStringLiteral("libobs initialization complete"));
    return true;
}

void ObsEngine::shutdown()
{
    if (!m_initialized) {
        return;
    }

    Log::info(kLogCategory, QStringLiteral("Shutting down libobs"));
    if (m_renderCallbackRegistered) {
        if (obs_initialized()) {
            obs_remove_main_rendered_callback(onMainRendered, this);
        }
        m_renderCallbackRegistered = false;
    }
    m_audioRouter.shutdown();
    m_sceneGraph.shutdown();
    m_sceneGraph.consumePendingTeardown();
    flushDeferredObsTasks();
    obs_shutdown();
    m_initialized = false;
    m_curBaseW = m_curBaseH = m_curOutW = m_curOutH = 0;
    m_curFpsNum = m_curFpsDen = 0;
    m_curSampleRate = 0;
    m_curChannels = 0;

    const long leaks = bnum_allocs();
    if (leaks > 0) {
        Log::warning(kLogCategory, QStringLiteral("Remaining libobs memory allocations after shutdown: %1").arg(leaks));
    } else {
        Log::info(kLogCategory, QStringLiteral("Number of memory leaks: 0"));
    }
}

bool ObsEngine::reconfigureVideo(const QSize &baseSize, const QSize &outputSize,
                                 uint32_t fpsNum, uint32_t fpsDen, bool useRec601,
                                 QString *errorMessage, OutputPixelFormat pixelFormat)
{
    if (!m_initialized) {
        return false;
    }
    const uint32_t reqBw = static_cast<uint32_t>(qMax(16, baseSize.width()));
    const uint32_t reqBh = static_cast<uint32_t>(qMax(16, baseSize.height()));
    const uint32_t reqOw = static_cast<uint32_t>(qMax(16, outputSize.width()));
    const uint32_t reqOh = static_cast<uint32_t>(qMax(16, outputSize.height()));
    // libobs 32.2.2 masks output_width &= ~3 and output_height &= ~1 inside
    // obs_reset_video(). Align upward beforehand so no selected pixel is shrunk
    // or clipped, and keep base == output when 1:1 capture was requested.
    const uint32_t ow = (reqOw + 3u) & ~3u;
    const uint32_t oh = (reqOh + 1u) & ~1u;
    const bool oneToOne = (reqBw == reqOw && reqBh == reqOh);
    const uint32_t bw = oneToOne ? ow : reqBw;
    const uint32_t bh = oneToOne ? oh : reqBh;
    const uint32_t fn = qMax<uint32_t>(1, fpsNum);
    const uint32_t fd = qMax<uint32_t>(1, fpsDen);

    if (bw == m_curBaseW && bh == m_curBaseH && ow == m_curOutW && oh == m_curOutH
        && fn == m_curFpsNum && fd == m_curFpsDen && useRec601 == m_curRec601
        && pixelFormat == m_curPixelFormat) {
        return true;
    }
    return resetVideoInternal(bw, bh, ow, oh, fn, fd, useRec601, pixelFormat, errorMessage);
}

bool ObsEngine::reconfigureAudio(uint32_t sampleRate, int channels, QString *errorMessage)
{
    if (!m_initialized) {
        return false;
    }
    const uint32_t sr = (sampleRate == 44100 || sampleRate == 48000 || sampleRate == 32000
                         || sampleRate == 24000 || sampleRate == 22050)
                            ? sampleRate
                            : 48000;
    const int ch = (channels == 1) ? 1 : 2;
    if (sr == m_curSampleRate && ch == m_curChannels) {
        return true;
    }
    return resetAudioInternal(sr, ch, errorMessage);
}

bool ObsEngine::resetVideoInternal(uint32_t baseW, uint32_t baseH, uint32_t outW, uint32_t outH,
                                   uint32_t fpsNum, uint32_t fpsDen, bool useRec601,
                                   OutputPixelFormat pixelFormat, QString *errorMessage)
{
    obs_video_info ovi{};
    ovi.graphics_module = "libobs-d3d11";
    ovi.fps_num = fpsNum;
    ovi.fps_den = fpsDen;
    const uint32_t alignedOutW = (qMax<uint32_t>(16, outW) + 3u) & ~3u;
    const uint32_t alignedOutH = (qMax<uint32_t>(16, outH) + 1u) & ~1u;
    const bool oneToOne = (baseW == outW && baseH == outH);
    ovi.base_width = oneToOne ? alignedOutW : qMax<uint32_t>(16, baseW);
    ovi.base_height = oneToOne ? alignedOutH : qMax<uint32_t>(16, baseH);
    ovi.output_width = alignedOutW;
    ovi.output_height = alignedOutH;
    ovi.adapter = 0;
    ovi.scale_type = OBS_SCALE_BICUBIC;

    const char *fmtLabel = "NV12";
    if (pixelFormat == OutputPixelFormat::I420) {
        ovi.output_format = VIDEO_FORMAT_I420;
        ovi.gpu_conversion = true;
        ovi.colorspace = useRec601 ? VIDEO_CS_601 : VIDEO_CS_709;
        ovi.range = VIDEO_RANGE_PARTIAL;
        fmtLabel = "I420";
    } else if (pixelFormat == OutputPixelFormat::Bgra) {
        // libobs's copy_rgbx_frame assumes 4 bytes/pixel when gpu_conversion is false,
        // so uncompressed RGB rawvideo must use 32-bit BGRA rather than 24-bit BGR3.
        ovi.output_format = VIDEO_FORMAT_BGRA;
        ovi.gpu_conversion = false;
        ovi.colorspace = VIDEO_CS_SRGB;
        ovi.range = VIDEO_RANGE_FULL;
        fmtLabel = "BGRA";
    } else {
        ovi.output_format = VIDEO_FORMAT_NV12;
        ovi.gpu_conversion = true;
        ovi.colorspace = useRec601 ? VIDEO_CS_601 : VIDEO_CS_709;
        ovi.range = VIDEO_RANGE_PARTIAL;
    }

    if (m_sceneGraph.consumePendingTeardown()) {
        flushDeferredObsTasks();
    }
    const int rc = obs_reset_video(&ovi);
    if (rc != OBS_VIDEO_SUCCESS) {
        const QString reason = videoResetErrorString(rc);
        Log::error(kLogCategory, QStringLiteral("obs_reset_video() failed: %1").arg(reason));
        if (errorMessage) {
            *errorMessage = QCoreApplication::translate("Obscam", "obs_reset_video() failed: %1").arg(reason);
        }
        return false;
    }

    obs_video_info effective{};
    if (obs_get_video_info(&effective)) {
        m_curBaseW = effective.base_width;
        m_curBaseH = effective.base_height;
        m_curOutW = effective.output_width;
        m_curOutH = effective.output_height;
    } else {
        m_curBaseW = ovi.base_width;
        m_curBaseH = ovi.base_height;
        m_curOutW = ovi.output_width;
        m_curOutH = ovi.output_height;
    }
    m_curFpsNum = fpsNum;
    m_curFpsDen = fpsDen;
    m_curRec601 = useRec601;
    m_curPixelFormat = pixelFormat;

    // libobs 32 automatically rescales existing scene items on main canvas resize;
    // restore exact 1:1 physical pixel scale and crop/position immediately.
    m_sceneGraph.resetBaseTransforms();

    Log::info(kLogCategory,
              QStringLiteral("Video configured: base %1x%2, out %3x%4 @ %5/%6 fps (%7, %8)")
                  .arg(m_curBaseW).arg(m_curBaseH).arg(m_curOutW).arg(m_curOutH).arg(fpsNum).arg(fpsDen)
                  .arg(QString::fromLatin1(fmtLabel))
                  .arg(useRec601 ? QStringLiteral("BT.601") : QStringLiteral("BT.709")));
    return true;
}

bool ObsEngine::resetAudioInternal(uint32_t sampleRate, int channels, QString *errorMessage)
{
    obs_audio_info oai{};
    oai.samples_per_sec = sampleRate;
    oai.speakers = (channels == 1) ? SPEAKERS_MONO : SPEAKERS_STEREO;

    if (!obs_reset_audio(&oai)) {
        Log::error(kLogCategory, QStringLiteral("obs_reset_audio() failed"));
        if (errorMessage) {
            *errorMessage = QCoreApplication::translate("Obscam", "obs_reset_audio() failed");
        }
        return false;
    }

    m_curSampleRate = sampleRate;
    m_curChannels = channels;
    Log::info(kLogCategory, QStringLiteral("Audio configured: %1 Hz, %2")
                                .arg(sampleRate)
                                .arg(channels == 1 ? QStringLiteral("mono") : QStringLiteral("stereo")));
    return true;
}

void ObsEngine::onMainRendered(void *param)
{
    if (auto *self = static_cast<ObsEngine *>(param)) {
        self->m_renderedFrames.fetch_add(1, std::memory_order_release);
    }
}

void ObsEngine::loadCuratedModules(const QString &baseDir)
{
    const QDir pluginDir(QDir(baseDir).filePath(QStringLiteral("obs-plugins/64bit")));
    const QDir dataRoot(QDir(baseDir).filePath(QStringLiteral("data/obs-plugins")));

    for (const QString &name : kCuratedModules) {
        const QString dllPath = pluginDir.filePath(name + QStringLiteral(".dll"));
        const QString dataPath = dataRoot.filePath(name);

        if (!QFileInfo::exists(dllPath)) {
            Log::warning(kLogCategory, QStringLiteral("Module missing: %1").arg(dllPath));
            m_summary.missingModules.append(name);
            continue;
        }

        obs_module_t *mod = nullptr;
        const QByteArray dllUtf8 = dllPath.toUtf8();
        const QByteArray dataUtf8 = dataPath.toUtf8();
        const int openRc = obs_open_module(&mod, dllUtf8.constData(), dataUtf8.constData());
        if (openRc != MODULE_SUCCESS || !mod) {
            Log::warning(kLogCategory,
                         QStringLiteral("Failed to open module %1: %2").arg(name, moduleOpenErrorString(openRc)));
            m_summary.failedModules.append(name);
            continue;
        }

        if (!obs_init_module(mod)) {
            Log::warning(kLogCategory, QStringLiteral("Failed to initialize module: %1").arg(name));
            m_summary.failedModules.append(name);
            continue;
        }

        m_summary.loadedModules.append(name);
    }

    Log::info(kLogCategory,
              QStringLiteral("Modules loaded (%1): %2")
                  .arg(m_summary.loadedModules.size())
                  .arg(m_summary.loadedModules.join(QStringLiteral(", "))));
}

void ObsEngine::collectRegisteredTypes()
{
    const char *id = nullptr;
    for (size_t i = 0; obs_enum_input_types(i, &id); ++i) {
        if (id) m_summary.inputTypes.append(QString::fromUtf8(id));
    }
    for (size_t i = 0; obs_enum_filter_types(i, &id); ++i) {
        if (id) m_summary.filterTypes.append(QString::fromUtf8(id));
    }
    for (size_t i = 0; obs_enum_output_types(i, &id); ++i) {
        if (id) m_summary.outputTypes.append(QString::fromUtf8(id));
    }
    for (size_t i = 0; obs_enum_encoder_types(i, &id); ++i) {
        if (!id) continue;
        const obs_encoder_type type = obs_get_encoder_type(id);
        if (type == OBS_ENCODER_VIDEO) {
            m_summary.videoEncoders.append(QString::fromUtf8(id));
        } else if (type == OBS_ENCODER_AUDIO) {
            m_summary.audioEncoders.append(QString::fromUtf8(id));
        }
    }

    m_summary.gpuAdapters = platform::enumerateGpuAdapters();
    Log::info(kLogCategory, QStringLiteral("Inputs (%1): %2").arg(m_summary.inputTypes.size()).arg(m_summary.inputTypes.join(QStringLiteral(", "))));
    Log::info(kLogCategory, QStringLiteral("Outputs (%1): %2").arg(m_summary.outputTypes.size()).arg(m_summary.outputTypes.join(QStringLiteral(", "))));
    Log::info(kLogCategory, QStringLiteral("Video encoders (%1): %2").arg(m_summary.videoEncoders.size()).arg(m_summary.videoEncoders.join(QStringLiteral(", "))));
    Log::info(kLogCategory, QStringLiteral("Audio encoders (%1): %2").arg(m_summary.audioEncoders.size()).arg(m_summary.audioEncoders.join(QStringLiteral(", "))));
    Log::info(kLogCategory, QStringLiteral("GPU adapters (%1): %2").arg(m_summary.gpuAdapters.size()).arg(m_summary.gpuAdapters.join(QStringLiteral(", "))));
}

} // namespace obscam
