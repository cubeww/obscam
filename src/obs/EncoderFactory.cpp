#include "obs/EncoderFactory.h"

#include "core/Log.h"
#include "obs/AudioOnlyOutput.h"
#include "obs/EncodedMuxOutput.h"
#include "obs/FfmpegMediaOutput.h"

#include <QCoreApplication>
#include <QDir>
#include <QJsonDocument>
#include <QtMath>
#include <obs.hpp>

namespace obscam {
namespace {

constexpr const char *kLogCategory = "encoder-factory";

// libobs 32.2.2's obs_reset_video() masks output_width to a multiple of 4 and
// output_height to a multiple of 2 (rounding down). Round up before configuring
// so Full Size captures stay 1:1 with zero horizontal shrinking or clipping.
int alignUp(int v, int multiple)
{
    const int clamped = qMax(16, v);
    const int rem = clamped % multiple;
    return (rem == 0) ? clamped : (clamped + (multiple - rem));
}

QString firstAvailable(const QStringList &available, std::initializer_list<const char *> candidates)
{
    for (const char *id : candidates) {
        const QString qid = QString::fromLatin1(id);
        if (available.contains(qid)) {
            return qid;
        }
    }
    return {};
}

const char *obsAudioEncoderIdFor(const QString &audioCodec)
{
    if (audioCodec == QLatin1String("Opus")) return "ffmpeg_opus";
    if (audioCodec == QLatin1String("FLAC")) return "ffmpeg_flac";
    if (audioCodec == QLatin1String("PCM")) return "ffmpeg_pcm_s16le";
    if (audioCodec == QLatin1String("AAC")) return "ffmpeg_aac";
    return nullptr;
}

bool mp4OutputSupportsAudio(const QString &audioCodec)
{
    return audioCodec == QLatin1String("AAC")
           || audioCodec == QLatin1String("Opus")
           || audioCodec == QLatin1String("FLAC");
}

} // namespace

void EncoderFactory::populateSimpleEncoderSettings(const QString &encId,
                                                   const VideoCodecProfile &p,
                                                   int keyintSec,
                                                   obs_data_t *vSettings)
{
    const bool isAv1 = EncoderFactory::isAv1Codec(encId);
    const int qp = isAv1 ? EncoderFactory::qualityToAv1Qp(p.quality) : EncoderFactory::qualityToQp(p.quality);
    const bool isCbr = (p.rateControl == RateControl::Cbr);
    const int bitrate = qMax(500, p.bitrateKbps);
    const bool hasCustomProfile = !p.profile.isEmpty()
                                  && p.profile.compare(QLatin1String("Auto"), Qt::CaseInsensitive) != 0;

    if (EncoderFactory::isNvencCodec(encId)) {
        if (isCbr) {
            obs_data_set_string(vSettings, "rate_control", "CBR");
            obs_data_set_int(vSettings, "bitrate", bitrate);
        } else {
            obs_data_set_string(vSettings, "rate_control", "CQP");
            obs_data_set_int(vSettings, "cqp", qp);
        }
        const char *preset = "p4";
        if (p.cpuPreset == QLatin1String("faster")) {
            preset = "p3";
        } else if (p.cpuPreset == QLatin1String("smaller")) {
            preset = "p6";
        }
        obs_data_set_string(vSettings, "preset", preset);
        obs_data_set_int(vSettings, "keyint_sec", keyintSec);
        if (p.gpuIndex >= 0) {
            obs_data_set_int(vSettings, "device", p.gpuIndex);
        }
        if (isAv1) {
            obs_data_set_string(vSettings, "profile", "main");
        } else if (hasCustomProfile) {
            obs_data_set_string(vSettings, "profile", p.profile.toLower().toUtf8().constData());
        }
    } else if (EncoderFactory::isQsvCodec(encId)) {
        if (isCbr) {
            obs_data_set_string(vSettings, "rate_control", "CBR");
            obs_data_set_int(vSettings, "bitrate", bitrate);
        } else {
            obs_data_set_string(vSettings, "rate_control", "CQP");
            obs_data_set_int(vSettings, "cqp", qp);
            if (!isAv1) {
                obs_data_set_int(vSettings, "qpi", qp);
                obs_data_set_int(vSettings, "qpp", qp);
                obs_data_set_int(vSettings, "qpb", qp);
            }
        }
        const char *usage = "TU4";
        if (p.cpuPreset == QLatin1String("faster")) {
            usage = "TU6";
        } else if (p.cpuPreset == QLatin1String("smaller")) {
            usage = "TU2";
        }
        obs_data_set_string(vSettings, "target_usage", usage);
        obs_data_set_int(vSettings, "keyint_sec", keyintSec);
        if (isAv1) {
            obs_data_set_string(vSettings, "profile", "main");
        } else if (hasCustomProfile) {
            obs_data_set_string(vSettings, "profile", p.profile.toLower().toUtf8().constData());
        }
    } else if (EncoderFactory::isAmfCodec(encId)) {
        if (isCbr) {
            obs_data_set_string(vSettings, "rate_control", "CBR");
            obs_data_set_int(vSettings, "bitrate", bitrate);
        } else {
            obs_data_set_string(vSettings, "rate_control", "CQP");
            obs_data_set_int(vSettings, "cqp", qp);
        }
        const char *preset = "balanced";
        if (p.cpuPreset == QLatin1String("faster")) {
            preset = "speed";
        } else if (p.cpuPreset == QLatin1String("smaller")) {
            preset = "quality";
        }
        obs_data_set_string(vSettings, "preset", preset);
        // OBS texture-amf restricts keyint_sec to 0..10 seconds.
        obs_data_set_int(vSettings, "keyint_sec", qBound(1, keyintSec, 10));
        if (isAv1) {
            obs_data_set_string(vSettings, "profile", "main");
        } else if (hasCustomProfile) {
            obs_data_set_string(vSettings, "profile", p.profile.toLower().toUtf8().constData());
        }
    } else if (encId == QLatin1String("ffmpeg_svt_av1") || encId == QLatin1String("ffmpeg_aom_av1")) {
        if (isCbr) {
            obs_data_set_string(vSettings, "rate_control", "CBR");
            obs_data_set_int(vSettings, "bitrate", bitrate);
        } else {
            obs_data_set_string(vSettings, "rate_control", "CQP");
            obs_data_set_int(vSettings, "cqp", qp);
        }
        int preset = 8;
        if (p.cpuPreset == QLatin1String("faster")) {
            preset = 10;
        } else if (p.cpuPreset == QLatin1String("smaller")) {
            preset = 6;
        }
        obs_data_set_int(vSettings, "preset", preset);
        obs_data_set_int(vSettings, "keyint_sec", keyintSec);
    } else {
        // obs_x264
        if (isCbr) {
            obs_data_set_string(vSettings, "rate_control", "CBR");
            obs_data_set_int(vSettings, "bitrate", bitrate);
        } else {
            obs_data_set_string(vSettings, "rate_control", "CRF");
            obs_data_set_int(vSettings, "crf", qp);
        }
        const char *preset = "veryfast";
        if (p.cpuPreset == QLatin1String("balanced")) {
            preset = "fast";
        } else if (p.cpuPreset == QLatin1String("smaller")) {
            preset = "medium";
        }
        obs_data_set_string(vSettings, "preset", preset);
        obs_data_set_int(vSettings, "keyint_sec", keyintSec);
        if (hasCustomProfile) {
            obs_data_set_string(vSettings, "profile", p.profile.toLower().toUtf8().constData());
        }
    }
}

void ActiveSessionObjects::releaseAll()
{
    if (output) {
        obs_output_release(output);
        output = nullptr;
    }
    if (videoEncoder) {
        obs_encoder_release(videoEncoder);
        videoEncoder = nullptr;
    }
    for (obs_encoder_t *enc : audioEncoders) {
        if (enc) {
            obs_encoder_release(enc);
        }
    }
    audioEncoders.clear();
    resolvedVideoCodec.clear();
    supportsPause = false;
    usesRawFfmpeg = false;
    usesCustomAudioOutput = false;
}

int EncoderFactory::qualityToQp(int quality)
{
    // Calibrated linear map for H.264/HEVC: 100 -> 10, 80 -> 18, 50 -> 30, 10 -> 46.
    const int q = qBound(10, quality, 100);
    return qBound(10, qRound(50.0 - static_cast<double>(q) * 0.40), 46);
}

int EncoderFactory::qualityToAv1Qp(int quality)
{
    // AV1 uses a 1..63 quantizer scale: 100 -> 13, 80 -> 24, 50 -> 41, 10 -> 63.
    const int q = qBound(10, quality, 100);
    return qBound(13, qRound(63.0 - static_cast<double>(q - 10) * (50.0 / 90.0)), 63);
}

int EncoderFactory::qualityToMpegQscale(int quality)
{
    // FFmpeg qscale for mpeg4/mjpeg: 2 (best) to 31 (lowest). 80 -> ~8, 100 -> 2, 10 -> 31.
    const int q = qBound(10, quality, 100);
    return qBound(2, qRound(31.0 - static_cast<double>(q - 10) * (29.0 / 90.0)), 31);
}

int EncoderFactory::alignOutputWidth(int width)
{
    return alignUp(width, kOutputWidthAlign);
}

int EncoderFactory::alignOutputHeight(int height)
{
    return alignUp(height, kOutputHeightAlign);
}

QSize EncoderFactory::alignVideoSize(const QSize &size, bool align)
{
    if (!align) {
        return {qMax(16, size.width()), qMax(16, size.height())};
    }
    return {alignOutputWidth(size.width()), alignOutputHeight(size.height())};
}

bool EncoderFactory::codecRequiresEven(const QString & /*codecId*/)
{
    // libobs enforces 4x2 output alignment in obs_reset_video for all formats.
    return true;
}

bool EncoderFactory::isNvencCodec(const QString &codecId)
{
    return codecId == QLatin1String("obs_nvenc_h264_tex")
           || codecId == QLatin1String("obs_nvenc_hevc_tex")
           || codecId == QLatin1String("obs_nvenc_av1_tex")
           || codecId == QLatin1String("obs_nvenc_h264_soft")
           || codecId == QLatin1String("obs_nvenc_hevc_soft")
           || codecId == QLatin1String("obs_nvenc_av1_soft");
}

bool EncoderFactory::isQsvCodec(const QString &codecId)
{
    return codecId == QLatin1String("obs_qsv11_v2")
           || codecId == QLatin1String("obs_qsv11")
           || codecId == QLatin1String("obs_qsv11_hevc")
           || codecId == QLatin1String("obs_qsv11_av1")
           || codecId == QLatin1String("obs_qsv11_soft_v2")
           || codecId == QLatin1String("obs_qsv11_soft")
           || codecId == QLatin1String("obs_qsv11_hevc_soft")
           || codecId == QLatin1String("obs_qsv11_av1_soft");
}

bool EncoderFactory::isAmfCodec(const QString &codecId)
{
    return codecId == QLatin1String("h264_texture_amf")
           || codecId == QLatin1String("h265_texture_amf")
           || codecId == QLatin1String("av1_texture_amf")
           || codecId == QLatin1String("h264_fallback_amf")
           || codecId == QLatin1String("h265_fallback_amf")
           || codecId == QLatin1String("av1_fallback_amf");
}

bool EncoderFactory::isHardwareCodec(const QString &codecId)
{
    return isNvencCodec(codecId) || isQsvCodec(codecId) || isAmfCodec(codecId);
}

bool EncoderFactory::isH264Codec(const QString &codecId)
{
    return codecId == QLatin1String("obs_x264")
           || codecId == QLatin1String("obs_nvenc_h264_tex")
           || codecId == QLatin1String("obs_nvenc_h264_soft")
           || codecId == QLatin1String("obs_qsv11_v2")
           || codecId == QLatin1String("obs_qsv11")
           || codecId == QLatin1String("obs_qsv11_soft_v2")
           || codecId == QLatin1String("obs_qsv11_soft")
           || codecId == QLatin1String("h264_texture_amf")
           || codecId == QLatin1String("h264_fallback_amf");
}

bool EncoderFactory::isHevcCodec(const QString &codecId)
{
    return codecId == QLatin1String("obs_nvenc_hevc_tex")
           || codecId == QLatin1String("obs_nvenc_hevc_soft")
           || codecId == QLatin1String("obs_qsv11_hevc")
           || codecId == QLatin1String("obs_qsv11_hevc_soft")
           || codecId == QLatin1String("h265_texture_amf")
           || codecId == QLatin1String("h265_fallback_amf");
}

bool EncoderFactory::isAv1Codec(const QString &codecId)
{
    return codecId == QLatin1String("obs_nvenc_av1_tex")
           || codecId == QLatin1String("obs_nvenc_av1_soft")
           || codecId == QLatin1String("obs_qsv11_av1")
           || codecId == QLatin1String("obs_qsv11_av1_soft")
           || codecId == QLatin1String("av1_texture_amf")
           || codecId == QLatin1String("av1_fallback_amf")
           || codecId == QLatin1String("ffmpeg_svt_av1")
           || codecId == QLatin1String("ffmpeg_aom_av1");
}

bool EncoderFactory::isNativeObsCodec(const QString &codecId)
{
    return isHardwareCodec(codecId)
           || codecId == QLatin1String("obs_x264")
           || codecId == QLatin1String("ffmpeg_svt_av1")
           || codecId == QLatin1String("ffmpeg_aom_av1");
}

bool EncoderFactory::supportsMp3InMp4(const QString &codecId)
{
    // MP4 + MP3 routes through FfmpegMediaOutput, so restrict it to codecs
    // backed by bundled libavcodec encoders (obs-deps omits *_qsv).
    return codecId == QLatin1String("obs_x264")
           || codecId == QLatin1String("mpeg4")
           || codecId == QLatin1String("obs_nvenc_h264_tex")
           || codecId == QLatin1String("obs_nvenc_hevc_tex")
           || codecId == QLatin1String("h264_texture_amf")
           || codecId == QLatin1String("h265_texture_amf");
}

bool EncoderFactory::supportsNativeObsSettings(VideoContainer container,
                                               const QString &videoCodec,
                                               const QString &audioCodec)
{
    if (!isNativeObsCodec(videoCodec) || container == VideoContainer::Avi) {
        return false;
    }
    if (container == VideoContainer::Mp4 && audioCodec == QLatin1String("MP3")) {
        return false;
    }
    return true;
}

QString EncoderFactory::simpleQualityRateControlTag(const QString &codecId)
{
    if (codecId == QLatin1String("obs_x264")) {
        return QStringLiteral("CRF");
    }
    if (isNativeObsCodec(codecId)) {
        return QStringLiteral("CQP");
    }
    return QStringLiteral("VBR");
}

QString EncoderFactory::formatSimpleQualityItem(const QString &codecId, int quality)
{
    if (codecId == QLatin1String("obs_x264")) {
        return QStringLiteral("%1 (CRF %2)").arg(quality).arg(qualityToQp(quality));
    }
    if (isNativeObsCodec(codecId)) {
        const int qp = isAv1Codec(codecId) ? qualityToAv1Qp(quality) : qualityToQp(quality);
        return QStringLiteral("%1 (CQP %2)").arg(quality).arg(qp);
    }
    if (codecId == QLatin1String("mpeg4") || codecId == QLatin1String("xvid")
        || codecId == QLatin1String("mjpeg")) {
        return QStringLiteral("%1 (Q %2)").arg(quality).arg(qualityToMpegQscale(quality));
    }
    return QString::number(quality);
}

void EncoderFactory::applyObsSettingsObject(const QString &encId,
                                            const QJsonObject &obj,
                                            obs_data_t *vSettings)
{
    if (!vSettings) {
        return;
    }
    if (!obj.isEmpty()) {
        const QByteArray json = QJsonDocument(obj).toJson(QJsonDocument::Compact);
        OBSDataAutoRelease parsed = obs_data_create_from_json(json.constData());
        if (parsed) {
            obs_data_apply(vSettings, parsed);
        }
    }
    // obs-nvenc sets default rate_control to lowercase "cbr", while nvenc.c and
    // nvenc-properties.c use case-sensitive strcmp against uppercase values.
    if (isNvencCodec(encId)) {
        const char *rcRaw = obs_data_get_string(vSettings, "rate_control");
        const QString rc = rcRaw ? QString::fromUtf8(rcRaw).trimmed() : QString();
        if (rc.compare(QLatin1String("lossless"), Qt::CaseInsensitive) == 0) {
            if (rc != QLatin1String("lossless")) {
                obs_data_set_string(vSettings, "rate_control", "lossless");
            }
        } else if (!rc.isEmpty() && rc != rc.toUpper()) {
            const QByteArray upper = rc.toUpper().toUtf8();
            obs_data_set_string(vSettings, "rate_control", upper.constData());
        }
    }
    if (isAmfCodec(encId) && obs_data_get_int(vSettings, "keyint_sec") > 10) {
        obs_data_set_int(vSettings, "keyint_sec", 10);
    }
}

QString EncoderFactory::summarizeObsEncoderSettings(const QString &encId, const QJsonObject &obj)
{
    OBSDataAutoRelease merged = obs_initialized()
                                    ? obs_encoder_defaults(encId.toUtf8().constData())
                                    : nullptr;
    if (!merged) {
        merged = obs_data_create();
    }
    applyObsSettingsObject(encId, obj, merged);

    const char *rcRaw = obs_data_get_string(merged, "rate_control");
    const QString rc = rcRaw ? QString::fromUtf8(rcRaw).trimmed().toUpper() : QString();
    QStringList parts;
    if (rc == QLatin1String("CQP")) {
        const bool isLegacyQsvV1 = (encId == QLatin1String("obs_qsv11")
                                    || encId == QLatin1String("obs_qsv11_soft"));
        const long long qp = isLegacyQsvV1 ? obs_data_get_int(merged, "qpi")
                                           : obs_data_get_int(merged, "cqp");
        parts << QStringLiteral("CQP %1").arg(qp);
    } else if (rc == QLatin1String("CRF")) {
        parts << QStringLiteral("CRF %1").arg(obs_data_get_int(merged, "crf"));
    } else if (rc == QLatin1String("ICQ")) {
        parts << QStringLiteral("ICQ %1").arg(obs_data_get_int(merged, "icq_quality"));
    } else if (rc == QLatin1String("CQVBR")) {
        parts << QStringLiteral("CQVBR %1").arg(obs_data_get_int(merged, "target_quality"));
    } else if (rc == QLatin1String("LOSSLESS")) {
        parts << QCoreApplication::translate("Obscam", "Lossless");
    } else {
        const long long br = obs_data_get_int(merged, "bitrate");
        if (!rc.isEmpty() && br > 0) {
            parts << QStringLiteral("%1 %2 kbps").arg(rc).arg(br);
        } else if (br > 0) {
            parts << QStringLiteral("%1 kbps").arg(br);
        } else if (!rc.isEmpty()) {
            parts << rc;
        }
    }

    if (isQsvCodec(encId)) {
        const char *tu = obs_data_get_string(merged, "target_usage");
        if (tu && *tu) {
            parts << QString::fromUtf8(tu);
        }
    } else if (encId == QLatin1String("ffmpeg_svt_av1") || encId == QLatin1String("ffmpeg_aom_av1")) {
        parts << QStringLiteral("preset %1").arg(obs_data_get_int(merged, "preset"));
    } else {
        const char *preset = obs_data_get_string(merged, "preset");
        if (preset && *preset) {
            parts << QString::fromUtf8(preset);
        }
    }
    return parts.isEmpty() ? QStringLiteral("OBS") : parts.join(QStringLiteral(" · "));
}

QString EncoderFactory::preferredH264Codec(const QStringList &available)
{
    const QString found = firstAvailable(available, {
        "obs_nvenc_h264_tex",
        "obs_qsv11_v2",
        "obs_qsv11",
        "h264_texture_amf",
        "obs_nvenc_h264_soft",
        "obs_qsv11_soft_v2",
        "obs_qsv11_soft",
        "h264_fallback_amf",
        "obs_x264",
    });
    return found.isEmpty() ? QStringLiteral("obs_x264") : found;
}

QString EncoderFactory::preferredHevcCodec(const QStringList &available)
{
    return firstAvailable(available, {
        "obs_nvenc_hevc_tex",
        "obs_qsv11_hevc",
        "h265_texture_amf",
        "obs_nvenc_hevc_soft",
        "obs_qsv11_hevc_soft",
        "h265_fallback_amf",
    });
}

QString EncoderFactory::preferredAv1Codec(const QStringList &available)
{
    return firstAvailable(available, {
        "obs_nvenc_av1_tex",
        "obs_qsv11_av1",
        "av1_texture_amf",
        "obs_nvenc_av1_soft",
        "obs_qsv11_av1_soft",
        "av1_fallback_amf",
        "ffmpeg_svt_av1",
        "ffmpeg_aom_av1",
    });
}

QString EncoderFactory::softwareFallbackForCodec(const QString &codecId)
{
    if (codecId == QLatin1String("obs_qsv11_v2")) return QStringLiteral("obs_qsv11_soft_v2");
    if (codecId == QLatin1String("obs_qsv11")) return QStringLiteral("obs_qsv11_soft");
    if (codecId == QLatin1String("obs_qsv11_hevc")) return QStringLiteral("obs_qsv11_hevc_soft");
    if (codecId == QLatin1String("obs_qsv11_av1")) return QStringLiteral("obs_qsv11_av1_soft");
    if (codecId == QLatin1String("h264_texture_amf")) return QStringLiteral("h264_fallback_amf");
    if (codecId == QLatin1String("h265_texture_amf")) return QStringLiteral("h265_fallback_amf");
    if (codecId == QLatin1String("av1_texture_amf")) return QStringLiteral("av1_fallback_amf");
    if (codecId == QLatin1String("obs_nvenc_h264_tex")) return QStringLiteral("obs_nvenc_h264_soft");
    if (codecId == QLatin1String("obs_nvenc_hevc_tex")) return QStringLiteral("obs_nvenc_hevc_soft");
    if (codecId == QLatin1String("obs_nvenc_av1_tex")) return QStringLiteral("obs_nvenc_av1_soft");
    return {};
}

QString EncoderFactory::defaultLabelForCodec(const QString &codecId)
{
    if (codecId == QLatin1String("obs_nvenc_av1_tex") || codecId == QLatin1String("obs_nvenc_av1_soft"))
        return QStringLiteral("AV1 - NVIDIA NVENC");
    if (codecId == QLatin1String("obs_nvenc_hevc_tex") || codecId == QLatin1String("obs_nvenc_hevc_soft"))
        return QStringLiteral("HEVC - NVIDIA NVENC");
    if (codecId == QLatin1String("obs_nvenc_h264_tex") || codecId == QLatin1String("obs_nvenc_h264_soft"))
        return QStringLiteral("H264 - NVIDIA NVENC");
    if (codecId == QLatin1String("obs_qsv11_av1") || codecId == QLatin1String("obs_qsv11_av1_soft"))
        return QStringLiteral("AV1 - Intel QSV");
    if (codecId == QLatin1String("obs_qsv11_hevc") || codecId == QLatin1String("obs_qsv11_hevc_soft"))
        return QStringLiteral("HEVC - Intel QSV");
    if (codecId == QLatin1String("obs_qsv11_v2") || codecId == QLatin1String("obs_qsv11")
        || codecId == QLatin1String("obs_qsv11_soft_v2") || codecId == QLatin1String("obs_qsv11_soft"))
        return QStringLiteral("H264 - Intel QSV");
    if (codecId == QLatin1String("av1_texture_amf") || codecId == QLatin1String("av1_fallback_amf"))
        return QStringLiteral("AV1 - AMD AMF");
    if (codecId == QLatin1String("h265_texture_amf") || codecId == QLatin1String("h265_fallback_amf"))
        return QStringLiteral("HEVC - AMD AMF");
    if (codecId == QLatin1String("h264_texture_amf") || codecId == QLatin1String("h264_fallback_amf"))
        return QStringLiteral("H264 - AMD AMF");
    if (codecId == QLatin1String("obs_x264")) return QStringLiteral("H264 - CPU");
    if (codecId == QLatin1String("ffmpeg_svt_av1")) return QStringLiteral("AV1 - CPU (SVT-AV1)");
    if (codecId == QLatin1String("ffmpeg_aom_av1")) return QStringLiteral("AV1 - CPU (AOM-AV1)");
    if (codecId == QLatin1String("mpeg4")) return QStringLiteral("MPEG-4");
    if (codecId == QLatin1String("xvid")) return QStringLiteral("Xvid");
    if (codecId == QLatin1String("mjpeg")) return QStringLiteral("Motion JPEG");
    if (codecId == QLatin1String("rawvideo_yv12")) return QStringLiteral("YV12");
    if (codecId == QLatin1String("rawvideo_rgb24")) return QStringLiteral("RGB24");
    return codecId;
}

QString EncoderFactory::displayLabelForCodec(const QString &codecId)
{
    if (codecId == QLatin1String("obs_nvenc_av1_tex") || codecId == QLatin1String("obs_nvenc_av1_soft"))
        return QStringLiteral("AV1 (NVIDIA NVENC)");
    if (codecId == QLatin1String("obs_nvenc_hevc_tex") || codecId == QLatin1String("obs_nvenc_hevc_soft"))
        return QStringLiteral("HEVC (NVIDIA NVENC)");
    if (codecId == QLatin1String("obs_nvenc_h264_tex") || codecId == QLatin1String("obs_nvenc_h264_soft"))
        return QStringLiteral("H264 (NVIDIA NVENC)");
    if (codecId == QLatin1String("obs_qsv11_av1") || codecId == QLatin1String("obs_qsv11_av1_soft"))
        return QStringLiteral("AV1 (Intel QSV)");
    if (codecId == QLatin1String("obs_qsv11_hevc") || codecId == QLatin1String("obs_qsv11_hevc_soft"))
        return QStringLiteral("HEVC (Intel QSV)");
    if (codecId == QLatin1String("obs_qsv11_v2") || codecId == QLatin1String("obs_qsv11")
        || codecId == QLatin1String("obs_qsv11_soft_v2") || codecId == QLatin1String("obs_qsv11_soft"))
        return QStringLiteral("H264 (Intel QSV)");
    if (codecId == QLatin1String("av1_texture_amf") || codecId == QLatin1String("av1_fallback_amf"))
        return QStringLiteral("AV1 (AMD AMF)");
    if (codecId == QLatin1String("h265_texture_amf") || codecId == QLatin1String("h265_fallback_amf"))
        return QStringLiteral("HEVC (AMD AMF)");
    if (codecId == QLatin1String("h264_texture_amf") || codecId == QLatin1String("h264_fallback_amf"))
        return QStringLiteral("H264 (AMD AMF)");
    if (codecId == QLatin1String("obs_x264")) return QStringLiteral("H264 (CPU)");
    if (codecId == QLatin1String("ffmpeg_svt_av1")) return QStringLiteral("AV1 (CPU - SVT-AV1)");
    if (codecId == QLatin1String("ffmpeg_aom_av1")) return QStringLiteral("AV1 (CPU - AOM-AV1)");
    return defaultLabelForCodec(codecId);
}

bool EncoderFactory::parseFps(const QString &label, int *num, int *den)
{
    if (label == QLatin1String("23.976")) {
        *num = 24000;
        *den = 1001;
        return true;
    }
    if (label == QLatin1String("29.970") || label == QLatin1String("29.97")) {
        *num = 30000;
        *den = 1001;
        return true;
    }
    if (label == QLatin1String("59.940") || label == QLatin1String("59.94")) {
        *num = 60000;
        *den = 1001;
        return true;
    }
    bool ok = false;
    const int v = label.toInt(&ok);
    if (ok && v > 0) {
        *num = v;
        *den = 1;
        return true;
    }
    *num = 30;
    *den = 1;
    return false;
}

QSize EncoderFactory::resolveOutputSize(const VideoFormatSettings &vf, const QSize &baseSize, bool align)
{
    const int bw = qMax(16, baseSize.width());
    const int bh = qMax(16, baseSize.height());

    if (vf.sizeMode == QLatin1String("Full Size") || vf.sizeMode.isEmpty()) {
        return alignVideoSize({bw, bh}, align);
    }
    if (vf.sizeMode == QLatin1String("Half Size")) {
        return alignVideoSize({bw / 2, bh / 2}, align);
    }
    if (vf.sizeMode == QLatin1String("Custom")) {
        return alignVideoSize({vf.customWidth, vf.customHeight}, align);
    }
    if (vf.sizeMode == QLatin1String("Fit Width") && vf.customWidth > 0) {
        const int h = qRound(static_cast<double>(bh) * vf.customWidth / bw);
        return alignVideoSize({vf.customWidth, h}, align);
    }
    if (vf.sizeMode == QLatin1String("Fit Height") && vf.customHeight > 0) {
        const int w = qRound(static_cast<double>(bw) * vf.customHeight / bh);
        return alignVideoSize({w, vf.customHeight}, align);
    }

    const QStringList parts = vf.sizeMode.split(QLatin1Char('x'), Qt::SkipEmptyParts);
    if (parts.size() == 2) {
        bool okW = false;
        bool okH = false;
        const int w = parts[0].toInt(&okW);
        const int h = parts[1].toInt(&okH);
        if (okW && okH && w >= 16 && h >= 16) {
            return alignVideoSize({w, h}, align);
        }
    }
    return alignVideoSize({bw, bh}, align);
}

bool EncoderFactory::createVideoSession(const Settings &settings,
                                        const QStringList &availableVideoEncoders,
                                        uint32_t activeMixerMask,
                                        const QString &outputPath,
                                        ActiveSessionObjects *out,
                                        QString *errorMessage,
                                        const QString &videoCodecOverride)
{
    out->releaseAll();
    const VideoFormatSettings &vf = settings.videoFormat;
    const VideoCodecProfile &p = vf.activeProfile();
    const QString nativePath = QDir::fromNativeSeparators(outputPath);

    const double fps = (vf.fpsDen > 0) ? (static_cast<double>(vf.fpsNum) / vf.fpsDen) : 30.0;
    const int keyintSec = qMax(1, qRound(static_cast<double>(qMax(1, p.keyframeInterval)) / fps));

    const QString requestedCodec = videoCodecOverride.isEmpty() ? p.videoCodec : videoCodecOverride;
    const bool isNative = isNativeObsCodec(requestedCodec);
    const char *obsAudioId = obsAudioEncoderIdFor(p.audioCodec);
    const bool canUseNativeAudio = (activeMixerMask == 0)
                                   || (obsAudioId != nullptr
                                       && (vf.container == VideoContainer::Mkv
                                           || mp4OutputSupportsAudio(p.audioCodec)));
    const bool useNativePipeline = isNative && (vf.container != VideoContainer::Avi) && canUseNativeAudio;

    if (useNativePipeline) {
        QString encId = requestedCodec;
        if (!availableVideoEncoders.contains(encId)) {
            const QString softFb = softwareFallbackForCodec(encId);
            if (!softFb.isEmpty() && availableVideoEncoders.contains(softFb)) {
                Log::warning(kLogCategory, QStringLiteral("Encoder '%1' unavailable; using fallback '%2'").arg(encId, softFb));
                encId = softFb;
            } else {
                const QString pref = preferredH264Codec(availableVideoEncoders);
                if (availableVideoEncoders.contains(pref)) {
                    Log::warning(kLogCategory, QStringLiteral("Encoder '%1' unavailable; falling back to '%2'").arg(encId, pref));
                    encId = pref;
                } else {
                    if (errorMessage)
                        *errorMessage = QCoreApplication::translate("Obscam", "No compatible video encoder available.");
                    return false;
                }
            }
        }

        const bool useObsCustom = supportsNativeObsSettings(vf.container, p.videoCodec, p.audioCodec)
                                  && (p.isObsModeEnabled(p.videoCodec) || p.isObsModeEnabled(encId));
        OBSDataAutoRelease vSettings = obs_encoder_defaults(encId.toUtf8().constData());
        if (!vSettings) {
            vSettings = obs_data_create();
        }
        QString obsCustomSummary;
        if (useObsCustom) {
            const QJsonObject saved = p.hasObsSettingsFor(p.videoCodec)
                                          ? p.obsSettingsFor(p.videoCodec)
                                          : p.obsSettingsFor(encId);
            applyObsSettingsObject(encId, saved, vSettings);
            obsCustomSummary = summarizeObsEncoderSettings(encId, saved);
        } else {
            populateSimpleEncoderSettings(encId, p, keyintSec, vSettings);
        }

        out->videoEncoder = obs_video_encoder_create(encId.toUtf8().constData(), "obscam_venc", vSettings, nullptr);
        if (!out->videoEncoder) {
            if (errorMessage)
                *errorMessage = QCoreApplication::translate("Obscam", "Failed to create video encoder '%1'.").arg(encId);
            out->releaseAll();
            return false;
        }
        obs_encoder_set_video(out->videoEncoder, obs_get_video());
        out->resolvedVideoCodec = encId;

        const char *outputId = nullptr;
        const char *outputName = nullptr;
        if (activeMixerMask == 0) {
            // Silent video-only recording: avoid mp4_output/ffmpeg_muxer's OBS_OUTPUT_AV audio requirement.
            outputId = EncodedMuxOutput::kOutputId;
            outputName = "obscam_encoded_vmux";
        } else if (vf.container == VideoContainer::Mp4 && mp4OutputSupportsAudio(p.audioCodec)) {
            outputId = "mp4_output";
            outputName = "obscam_mp4_out";
        } else {
            outputId = "ffmpeg_muxer";
            outputName = "obscam_mkv_out";
        }

        OBSDataAutoRelease oSettings = obs_data_create();
        obs_data_set_string(oSettings, "path", nativePath.toUtf8().constData());
        out->output = obs_output_create(outputId, outputName, oSettings, nullptr);
        if (!out->output) {
            if (errorMessage)
                *errorMessage = QCoreApplication::translate("Obscam", "Failed to create output muxer '%1'.")
                                    .arg(QString::fromLatin1(outputId));
            out->releaseAll();
            return false;
        }

        obs_output_set_video_encoder(out->output, out->videoEncoder);

        if (activeMixerMask != 0 && obsAudioId != nullptr) {
            size_t slotIdx = 0;
            for (size_t track = 0; track < MAX_AUDIO_MIXES; ++track) {
                if ((activeMixerMask & (1u << track)) == 0) {
                    continue;
                }
                OBSDataAutoRelease aSettings = obs_data_create();
                if (p.audioCodec == QLatin1String("AAC")) {
                    obs_data_set_int(aSettings, "bitrate", qBound(48, p.audioBitrateKbps, 448));
                } else if (p.audioCodec == QLatin1String("Opus")) {
                    obs_data_set_int(aSettings, "bitrate", qBound(64, p.audioBitrateKbps, 510));
                }
                const QByteArray aName = QStringLiteral("obscam_aenc_%1").arg(track).toUtf8();
                obs_encoder_t *aenc = obs_audio_encoder_create(obsAudioId, aName.constData(), aSettings, track, nullptr);
                if (!aenc) {
                    if (errorMessage)
                        *errorMessage = QCoreApplication::translate("Obscam", "Failed to create %1 audio encoder for track %2.")
                                            .arg(p.audioCodec)
                                            .arg(track + 1);
                    out->releaseAll();
                    return false;
                }
                obs_encoder_set_audio(aenc, obs_get_audio());
                obs_output_set_audio_encoder(out->output, aenc, slotIdx++);
                out->audioEncoders.push_back(aenc);
            }
        }

        out->supportsPause = obs_output_can_pause(out->output);
        out->usesRawFfmpeg = false;
        const QString encDesc = useObsCustom
                                    ? QStringLiteral("%1 [OBS custom: %2]").arg(encId, obsCustomSummary)
                                    : encId;
        Log::info(kLogCategory, QStringLiteral("Prepared %1 (%2, audio=%3, %4 track(s), canPause=%5)")
                                    .arg(QString::fromLatin1(outputId),
                                         encDesc,
                                         activeMixerMask ? p.audioCodec : QStringLiteral("none"))
                                    .arg(out->audioEncoders.size())
                                    .arg(out->supportsPause));
        return true;
    }

    // Use our custom draining FFmpeg output for AVI, MP4 MPEG-4, and legacy MP4+MP3.
    OBSDataAutoRelease oSettings = obs_data_create();
    obs_data_set_string(oSettings, "url", nativePath.toUtf8().constData());
    const char *fmtName = "mp4";
    if (vf.container == VideoContainer::Avi) {
        fmtName = "avi";
    } else if (vf.container == VideoContainer::Mkv) {
        fmtName = "matroska";
    }
    obs_data_set_string(oSettings, "format_name", fmtName);

    const char *ffVCodec = "libx264";
    QStringList ffOpts;
    int gopSize = qMax(1, p.keyframeInterval);
    int vBitrate = (p.rateControl == RateControl::Cbr) ? qMax(500, p.bitrateKbps) : 8000;
    const QString x264Preset = (p.cpuPreset == QLatin1String("balanced"))
                                   ? QStringLiteral("fast")
                                   : ((p.cpuPreset == QLatin1String("smaller")) ? QStringLiteral("medium")
                                                                                : QStringLiteral("veryfast"));

    if (isNvencCodec(requestedCodec) && isH264Codec(requestedCodec)
        && (availableVideoEncoders.contains(QStringLiteral("ffmpeg_nvenc"))
            || availableVideoEncoders.contains(QStringLiteral("obs_nvenc_h264_tex")))) {
        ffVCodec = "h264_nvenc";
        if (p.rateControl == RateControl::Vbr) {
            ffOpts << QStringLiteral("rc=constqp") << QStringLiteral("qp=%1").arg(qualityToQp(p.quality));
        } else {
            ffOpts << QStringLiteral("rc=cbr");
        }
        ffOpts << QStringLiteral("preset=p4");
        if (gopSize <= 3) {
            ffOpts << QStringLiteral("bf=0");
            gopSize = qMax(2, gopSize);
        }
        if (p.gpuIndex >= 0) {
            ffOpts << QStringLiteral("gpu=%1").arg(p.gpuIndex);
        }
    } else if (isNvencCodec(requestedCodec) && isHevcCodec(requestedCodec)
               && (availableVideoEncoders.contains(QStringLiteral("ffmpeg_hevc_nvenc"))
                   || availableVideoEncoders.contains(QStringLiteral("obs_nvenc_hevc_tex")))) {
        ffVCodec = "hevc_nvenc";
        if (p.rateControl == RateControl::Vbr) {
            ffOpts << QStringLiteral("rc=constqp") << QStringLiteral("qp=%1").arg(qualityToQp(p.quality));
        } else {
            ffOpts << QStringLiteral("rc=cbr");
        }
        ffOpts << QStringLiteral("preset=p4");
        if (gopSize <= 3) {
            ffOpts << QStringLiteral("bf=0");
            gopSize = qMax(2, gopSize);
        }
        if (p.gpuIndex >= 0) {
            ffOpts << QStringLiteral("gpu=%1").arg(p.gpuIndex);
        }
    } else if (isAmfCodec(requestedCodec) && isH264Codec(requestedCodec)
               && (availableVideoEncoders.contains(QStringLiteral("h264_texture_amf"))
                   || availableVideoEncoders.contains(QStringLiteral("h264_fallback_amf")))) {
        ffVCodec = "h264_amf";
        if (p.rateControl == RateControl::Vbr) {
            const int qp = qualityToQp(p.quality);
            ffOpts << QStringLiteral("rc=cqp") << QStringLiteral("qp_i=%1").arg(qp) << QStringLiteral("qp_p=%1").arg(qp);
        } else {
            ffOpts << QStringLiteral("rc=cbr");
        }
        ffOpts << QStringLiteral("quality=%1")
                      .arg(p.cpuPreset == QLatin1String("faster")
                               ? QStringLiteral("speed")
                               : (p.cpuPreset == QLatin1String("smaller") ? QStringLiteral("quality")
                                                                          : QStringLiteral("balanced")));
    } else if (isAmfCodec(requestedCodec) && isHevcCodec(requestedCodec)
               && (availableVideoEncoders.contains(QStringLiteral("h265_texture_amf"))
                   || availableVideoEncoders.contains(QStringLiteral("h265_fallback_amf")))) {
        ffVCodec = "hevc_amf";
        if (p.rateControl == RateControl::Vbr) {
            const int qp = qualityToQp(p.quality);
            ffOpts << QStringLiteral("rc=cqp") << QStringLiteral("qp_i=%1").arg(qp) << QStringLiteral("qp_p=%1").arg(qp);
        } else {
            ffOpts << QStringLiteral("rc=cbr");
        }
    } else if (requestedCodec == QLatin1String("mpeg4") || requestedCodec == QLatin1String("xvid")) {
        ffVCodec = "mpeg4";
        if (p.rateControl == RateControl::Vbr) {
            const int qs = qualityToMpegQscale(p.quality);
            ffOpts << QStringLiteral("flags=+qscale") << QStringLiteral("global_quality=%1").arg(qs * 118);
            vBitrate = 0;
        }
        if (requestedCodec == QLatin1String("xvid") && p.cpuPreset == QLatin1String("smaller")) {
            ffOpts << QStringLiteral("mbd=rd") << QStringLiteral("trellis=1");
        }
    } else if (requestedCodec == QLatin1String("mjpeg")) {
        ffVCodec = "mjpeg";
        const int qs = qualityToMpegQscale(p.quality);
        ffOpts << QStringLiteral("flags=+qscale") << QStringLiteral("global_quality=%1").arg(qs * 118)
               << QStringLiteral("strict=unofficial");
        gopSize = 1;
        vBitrate = 0;
    } else if (requestedCodec == QLatin1String("rawvideo_yv12") || requestedCodec == QLatin1String("rawvideo_rgb24")) {
        ffVCodec = "rawvideo";
        obs_data_set_string(oSettings, "raw_format",
                            requestedCodec == QLatin1String("rawvideo_rgb24") ? "rgb24" : "yv12");
        gopSize = 1;
        vBitrate = 0;
    } else {
        ffVCodec = "libx264";
        if (p.rateControl == RateControl::Vbr) {
            ffOpts << QStringLiteral("crf=%1").arg(qualityToQp(p.quality));
        }
        ffOpts << QStringLiteral("preset=%1").arg(x264Preset);
    }

    const QString ffVOpts = ffOpts.join(QLatin1Char(' '));
    obs_data_set_string(oSettings, "video_encoder", ffVCodec);
    obs_data_set_int(oSettings, "video_bitrate", vBitrate);
    obs_data_set_int(oSettings, "gop_size", gopSize);
    obs_data_set_string(oSettings, "video_settings", ffVOpts.toUtf8().constData());

    if (activeMixerMask != 0) {
        const char *acodec = "aac";
        int aBitrate = qBound(48, p.audioBitrateKbps, 320);
        if (p.audioCodec == QLatin1String("MP3")) {
            acodec = "libmp3lame";
            aBitrate = qBound(64, p.audioBitrateKbps, 320);
        } else if (p.audioCodec == QLatin1String("MP2")) {
            acodec = "mp2";
            const int maxMp2 = (p.audioSampleRate < 32000) ? 160 : 384;
            aBitrate = qBound(64, p.audioBitrateKbps, maxMp2);
        } else if (p.audioCodec == QLatin1String("PCM")) {
            acodec = "pcm_s16le";
            aBitrate = 0;
        }
        obs_data_set_string(oSettings, "audio_encoder", acodec);
        obs_data_set_int(oSettings, "audio_bitrate", aBitrate);
    }

    out->output = obs_output_create(FfmpegMediaOutput::kOutputId, "obscam_ff_out", oSettings, nullptr);
    if (!out->output) {
        if (errorMessage)
            *errorMessage = QCoreApplication::translate("Obscam", "Failed to create FFmpeg media output.");
        return false;
    }
    obs_output_set_media(out->output, obs_get_video(), obs_get_audio());
    obs_output_set_mixers(out->output, activeMixerMask);
    out->resolvedVideoCodec = QString::fromLatin1(ffVCodec);
    out->supportsPause = obs_output_can_pause(out->output);
    out->usesRawFfmpeg = true;
    Log::info(kLogCategory, QStringLiteral("Prepared obscam_ffmpeg_output (format=%1, vcodec=%2, acodec=%3, mixerMask=0x%4, canPause=%5)")
                                .arg(vf.containerLabel())
                                .arg(QString::fromLatin1(ffVCodec))
                                .arg(activeMixerMask ? p.audioCodec : QStringLiteral("none"))
                                .arg(activeMixerMask, 0, 16)
                                .arg(out->supportsPause));
    return true;
}

bool EncoderFactory::createAudioOnlySession(const Settings &settings,
                                            uint32_t activeMixerMask,
                                            const QString &outputPath,
                                            ActiveSessionObjects *out,
                                            QString *errorMessage)
{
    out->releaseAll();
    if (activeMixerMask == 0) {
        if (errorMessage)
            *errorMessage = QCoreApplication::translate("Obscam", "No active audio source selected.");
        return false;
    }

    const AudioFormatSettings &af = settings.audioFormat;
    const QString nativePath = QDir::fromNativeSeparators(outputPath);

    OBSDataAutoRelease oSettings = obs_data_create();
    obs_data_set_string(oSettings, "path", nativePath.toUtf8().constData());
    obs_data_set_string(oSettings, "format", af.container == AudioContainer::Wav ? "wav" : "mp3");
    obs_data_set_int(oSettings, "bitrate", qBound(64, af.bitrateKbps, 320));
    obs_data_set_int(oSettings, "sample_rate", af.sampleRate);
    obs_data_set_int(oSettings, "channels", af.channels);

    out->output = obs_output_create(AudioOnlyOutput::kOutputId, "obscam_audio_out", oSettings, nullptr);
    if (!out->output) {
        if (errorMessage)
            *errorMessage = QCoreApplication::translate("Obscam", "Failed to create audio-only output.");
        return false;
    }
    obs_output_set_media(out->output, nullptr, obs_get_audio());
    size_t mixerIdx = 0;
    for (size_t i = 0; i < MAX_AUDIO_MIXES; ++i) {
        if (activeMixerMask & (1u << i)) {
            mixerIdx = i;
            break;
        }
    }
    obs_output_set_mixer(out->output, mixerIdx);
    out->supportsPause = true;
    out->usesRawFfmpeg = false;
    out->usesCustomAudioOutput = true;
    Log::info(kLogCategory, QStringLiteral("Prepared obscam_audio_only_output (format=%1, %2kbps, %3Hz, %4ch)")
                                .arg(af.containerLabel())
                                .arg(af.bitrateKbps)
                                .arg(af.sampleRate)
                                .arg(af.channels));
    return true;
}

} // namespace obscam
