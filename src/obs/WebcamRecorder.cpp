#include "obs/WebcamRecorder.h"

#include "core/Log.h"
#include "obs/FfmpegMediaOutput.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <obs.hpp>

namespace obscam {
namespace {

constexpr const char *kLogCategory = "webcam-rec";

} // namespace

WebcamRecorder::~WebcamRecorder()
{
    stop(true);
    release();
}

bool WebcamRecorder::start(obs_source_t *rawWebcamSource, const QStringList &availableEncoders,
                           int fpsNum, int fpsDen, const QString &outputPath, QString *errorMessage)
{
    stop(true);
    release();

    if (!rawWebcamSource || !obs_initialized() || outputPath.isEmpty()) {
        if (errorMessage) *errorMessage = QCoreApplication::translate("Obscam", "Webcam source is not ready.");
        return false;
    }

    uint32_t w = obs_source_get_width(rawWebcamSource);
    uint32_t h = obs_source_get_height(rawWebcamSource);
    if (w < 16 || h < 16) {
        w = 1280;
        h = 720;
    }
    w = (w + 1u) & ~1u;
    h = (h + 1u) & ~1u;

    m_view = obs_view_create();
    if (!m_view) {
        if (errorMessage) *errorMessage = QCoreApplication::translate("Obscam", "Failed to create offscreen webcam view.");
        return false;
    }
    obs_view_set_source(m_view, 0, rawWebcamSource);

    obs_video_info ovi{};
    ovi.graphics_module = "libobs-d3d11";
    ovi.fps_num = static_cast<uint32_t>(qMax(1, fpsNum));
    ovi.fps_den = static_cast<uint32_t>(qMax(1, fpsDen));
    ovi.base_width = w;
    ovi.base_height = h;
    ovi.output_width = w;
    ovi.output_height = h;
    ovi.output_format = VIDEO_FORMAT_NV12;
    ovi.gpu_conversion = true;
    ovi.colorspace = VIDEO_CS_709;
    ovi.range = VIDEO_RANGE_PARTIAL;
    ovi.scale_type = OBS_SCALE_BICUBIC;

    video_t *viewVideo = obs_view_add2(m_view, &ovi);
    if (!viewVideo) {
        release();
        if (errorMessage) *errorMessage = QCoreApplication::translate("Obscam", "Failed to attach video output to webcam view.");
        return false;
    }

    const bool useNvenc = availableEncoders.contains(QStringLiteral("obs_nvenc_h264_tex"));
    OBSDataAutoRelease s = obs_data_create();
    obs_data_set_string(s, "url", outputPath.toUtf8().constData());
    obs_data_set_string(s, "format_name", "mp4");
    obs_data_set_string(s, "format_mime_type", "video/mp4");
    obs_data_set_string(s, "video_encoder", useNvenc ? "h264_nvenc" : "libx264");
    obs_data_set_int(s, "video_bitrate", 6000);
    obs_data_set_int(s, "gop_size", qMax(2, qRound(static_cast<double>(ovi.fps_num) / ovi.fps_den * 2.0)));
    obs_data_set_string(s, "video_settings", useNvenc ? "rc=constqp qp=18 preset=p4" : "crf=20 preset=veryfast");
    obs_data_set_int(s, "scale_width", 0);
    obs_data_set_int(s, "scale_height", 0);
    obs_data_set_bool(s, "allow_overwrite", true);

    m_output = obs_output_create(FfmpegMediaOutput::kOutputId, "obscam_webcam_mp4", s, nullptr);
    if (!m_output) {
        release();
        if (errorMessage) *errorMessage = QCoreApplication::translate("Obscam", "Failed to create separate webcam MP4 output.");
        return false;
    }

    obs_output_set_media(m_output, viewVideo, obs_get_audio());
    obs_output_set_mixers(m_output, 0u);
    if (!obs_output_start(m_output)) {
        const char *last = obs_output_get_last_error(m_output);
        if (errorMessage) {
            *errorMessage = (last && *last) ? QString::fromUtf8(last)
                                            : QCoreApplication::translate("Obscam", "Failed to start separate webcam MP4 recording.");
        }
        release();
        return false;
    }

    m_outputPath = outputPath;
    Log::info(kLogCategory, QStringLiteral("Started separate webcam MP4 (%1x%2, %3) -> %4")
                                .arg(w).arg(h)
                                .arg(useNvenc ? QStringLiteral("h264_nvenc") : QStringLiteral("libx264"))
                                .arg(outputPath));
    return true;
}

void WebcamRecorder::setPaused(bool paused)
{
    if (m_output && obs_output_active(m_output) && obs_output_can_pause(m_output)) {
        obs_output_pause(m_output, paused);
    }
}

void WebcamRecorder::stop(bool wait)
{
    if (!m_output) {
        return;
    }
    if (obs_output_active(m_output)) {
        obs_output_stop(m_output);
        if (wait) {
            QElapsedTimer t;
            t.start();
            while (obs_output_active(m_output) && t.elapsed() < 2500) {
                QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents, 30);
            }
            if (obs_output_active(m_output)) {
                obs_output_force_stop(m_output);
            }
        }
    }
}

void WebcamRecorder::release()
{
    if (m_output) {
        if (obs_output_active(m_output)) {
            obs_output_force_stop(m_output);
        }
        obs_output_release(m_output);
        m_output = nullptr;
    }
    if (m_view) {
        if (obs_initialized()) {
            obs_view_set_source(m_view, 0, nullptr);
            obs_view_remove(m_view);
        }
        obs_view_destroy(m_view);
        m_view = nullptr;
    }
    m_outputPath.clear();
}

} // namespace obscam
