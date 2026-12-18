#include "obs/EncoderFactory.h"

#include "core/Log.h"
#include "obs/AudioOnlyOutput.h"
#include "obs/FfmpegMediaOutput.h"

#include <QCoreApplication>
#include <QDir>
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

} // namespace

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
    supportsPause = false;
    usesRawFfmpeg = false;
    usesCustomAudioOutput = false;
}

int EncoderFactory::qualityToQp(int quality)
{
    // Calibrated linear map: 100 -> 10, 80 -> 18, 50 -> 30, 10 -> 46.
    const int q = qBound(10, quality, 100);
    return qBound(10, qRound(50.0 - static_cast<double>(q) * 0.40), 46);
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

QString EncoderFactory::defaultLabelForCodec(const QString &codecId)
{
    if (codecId == QLatin1String("obs_nvenc_hevc_tex")) return QStringLiteral("HEVC - NVIDIA NVENC");
    if (codecId == QLatin1String("obs_nvenc_h264_tex")) return QStringLiteral("H264 - NVIDIA NVENC");
    if (codecId == QLatin1String("obs_x264")) return QStringLiteral("H264 - CPU");
    if (codecId == QLatin1String("mpeg4")) return QStringLiteral("MPEG-4");
    if (codecId == QLatin1String("xvid")) return QStringLiteral("Xvid");
    if (codecId == QLatin1String("mjpeg")) return QStringLiteral("Motion JPEG");
    if (codecId == QLatin1String("rawvideo_yv12")) return QStringLiteral("YV12");
    if (codecId == QLatin1String("rawvideo_rgb24")) return QStringLiteral("RGB24");
    return codecId;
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
                                        QString *errorMessage)
{
    out->releaseAll();
    const VideoFormatSettings &vf = settings.videoFormat;
    const VideoCodecProfile &p = vf.activeProfile();
    const QString nativePath = QDir::fromNativeSeparators(outputPath);

    const double fps = (vf.fpsDen > 0) ? (static_cast<double>(vf.fpsNum) / vf.fpsDen) : 30.0;
    const int keyintSec = qMax(1, qRound(static_cast<double>(qMax(1, p.keyframeInterval)) / fps));

    // Use OBS's crash-safe Hybrid MP4 muxer (mp4_output) when recording MP4 + AAC
    // with an OBS native encoder (NVENC/x264) and at least one active audio track
    // (mp4_output enforces audio_valid() when OBS_OUTPUT_AUDIO is set, so silent
    // MP4, MP4+MP3, MP4+MPEG-4, and all AVI clips use ffmpeg_output below).
    const bool isNativeObsCodec = (p.videoCodec == QLatin1String("obs_nvenc_h264_tex")
                                   || p.videoCodec == QLatin1String("obs_nvenc_hevc_tex")
                                   || p.videoCodec == QLatin1String("obs_x264"));
    const bool useHybridMp4 = (vf.container == VideoContainer::Mp4)
                              && isNativeObsCodec
                              && (activeMixerMask != 0)
                              && (p.audioCodec == QLatin1String("AAC"));

    if (useHybridMp4) {
        QString encId = p.videoCodec;
        if (!availableVideoEncoders.contains(encId)) {
            if (availableVideoEncoders.contains(QStringLiteral("obs_x264"))) {
                Log::warning(kLogCategory, QStringLiteral("Encoder '%1' unavailable; falling back to obs_x264").arg(encId));
                encId = QStringLiteral("obs_x264");
            } else {
                if (errorMessage)
                    *errorMessage = QCoreApplication::translate("Obscam", "No compatible video encoder available.");
                return false;
            }
        }

        OBSDataAutoRelease vSettings = obs_data_create();
        const bool isNvenc = encId.contains(QStringLiteral("nvenc"));
        const int qp = qualityToQp(p.quality);

        if (isNvenc) {
            if (p.rateControl == RateControl::Cbr) {
                obs_data_set_string(vSettings, "rate_control", "CBR");
                obs_data_set_int(vSettings, "bitrate", qMax(500, p.bitrateKbps));
            } else {
                obs_data_set_string(vSettings, "rate_control", "CQP");
                obs_data_set_int(vSettings, "cqp", qp);
            }
            obs_data_set_string(vSettings, "preset", "p4");
            obs_data_set_int(vSettings, "keyint_sec", keyintSec);
            if (p.gpuIndex >= 0) {
                obs_data_set_int(vSettings, "gpu", p.gpuIndex);
            }
            if (p.profile.compare(QLatin1String("Auto"), Qt::CaseInsensitive) != 0 && !p.profile.isEmpty()) {
                obs_data_set_string(vSettings, "profile", p.profile.toLower().toUtf8().constData());
            }
        } else {
            if (p.rateControl == RateControl::Cbr) {
                obs_data_set_string(vSettings, "rate_control", "CBR");
                obs_data_set_int(vSettings, "bitrate", qMax(500, p.bitrateKbps));
            } else {
                obs_data_set_string(vSettings, "rate_control", "CRF");
                obs_data_set_int(vSettings, "crf", qp);
            }
            QString preset = QStringLiteral("veryfast");
            if (p.cpuPreset == QLatin1String("balanced"))
                preset = QStringLiteral("fast");
            else if (p.cpuPreset == QLatin1String("smaller"))
                preset = QStringLiteral("medium");
            obs_data_set_string(vSettings, "preset", preset.toUtf8().constData());
            obs_data_set_int(vSettings, "keyint_sec", keyintSec);
            if (p.profile.compare(QLatin1String("Auto"), Qt::CaseInsensitive) != 0 && !p.profile.isEmpty()) {
                obs_data_set_string(vSettings, "profile", p.profile.toLower().toUtf8().constData());
            }
        }

        out->videoEncoder = obs_video_encoder_create(encId.toUtf8().constData(), "obscam_venc", vSettings, nullptr);
        if (!out->videoEncoder) {
            if (errorMessage)
                *errorMessage = QCoreApplication::translate("Obscam", "Failed to create video encoder '%1'.").arg(encId);
            out->releaseAll();
            return false;
        }
        obs_encoder_set_video(out->videoEncoder, obs_get_video());

        OBSDataAutoRelease oSettings = obs_data_create();
        obs_data_set_string(oSettings, "path", nativePath.toUtf8().constData());
        out->output = obs_output_create("mp4_output", "obscam_mp4_out", oSettings, nullptr);
        if (!out->output) {
            if (errorMessage)
                *errorMessage = QCoreApplication::translate("Obscam", "Failed to create mp4_output.");
            out->releaseAll();
            return false;
        }

        obs_output_set_video_encoder(out->output, out->videoEncoder);

        size_t slotIdx = 0;
        for (size_t track = 0; track < MAX_AUDIO_MIXES; ++track) {
            if ((activeMixerMask & (1u << track)) == 0) {
                continue;
            }
            OBSDataAutoRelease aSettings = obs_data_create();
            obs_data_set_int(aSettings, "bitrate", qBound(48, p.audioBitrateKbps, 448));
            const QByteArray aName = QStringLiteral("obscam_aenc_%1").arg(track).toUtf8();
            obs_encoder_t *aenc = obs_audio_encoder_create("ffmpeg_aac", aName.constData(), aSettings, track, nullptr);
            if (!aenc) {
                if (errorMessage)
                    *errorMessage = QCoreApplication::translate("Obscam", "Failed to create AAC audio encoder for track %1.").arg(track + 1);
                out->releaseAll();
                return false;
            }
            obs_encoder_set_audio(aenc, obs_get_audio());
            obs_output_set_audio_encoder(out->output, aenc, slotIdx++);
            out->audioEncoders.push_back(aenc);
        }

        out->supportsPause = obs_output_can_pause(out->output);
        out->usesRawFfmpeg = false;
        Log::info(kLogCategory, QStringLiteral("Prepared mp4_output (%1, %2 audio track(s), canPause=%3)")
                                    .arg(encId)
                                    .arg(out->audioEncoders.size())
                                    .arg(out->supportsPause));
        return true;
    }

    // Use our custom draining FFmpeg output for AVI, MP4 MPEG-4, MP4+MP3, or silent MP4
    // (OBS's built-in ffmpeg_output drops delayed encoder frames on stop).
    OBSDataAutoRelease oSettings = obs_data_create();
    obs_data_set_string(oSettings, "url", nativePath.toUtf8().constData());
    obs_data_set_string(oSettings, "format_name", vf.container == VideoContainer::Avi ? "avi" : "mp4");

    const char *ffVCodec = "libx264";
    QStringList ffOpts;
    int gopSize = qMax(1, p.keyframeInterval);
    int vBitrate = (p.rateControl == RateControl::Cbr) ? qMax(500, p.bitrateKbps) : 8000;
    const QString x264Preset = (p.cpuPreset == QLatin1String("balanced"))
                                   ? QStringLiteral("fast")
                                   : ((p.cpuPreset == QLatin1String("smaller")) ? QStringLiteral("medium")
                                                                                : QStringLiteral("veryfast"));

    if (p.videoCodec == QLatin1String("obs_nvenc_h264_tex")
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
            // NVENC rejects gop_length <= b_frames + 1; disable B-frames and keep GOP >= 2.
            ffOpts << QStringLiteral("bf=0");
            gopSize = qMax(2, gopSize);
        }
        if (p.gpuIndex >= 0) {
            ffOpts << QStringLiteral("gpu=%1").arg(p.gpuIndex);
        }
        // Note: obs-ffmpeg-output applies video_settings via av_opt_set(AVCodecContext, ...),
        // which resolves "profile" against AVCodecContext instead of h264_nvenc's priv_data enum.
        // Native obs_nvenc_h264_tex (mp4_output) receives the explicit profile; ffmpeg_output uses Main.
    } else if (p.videoCodec == QLatin1String("obs_nvenc_hevc_tex")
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
            // NVENC rejects gop_length <= b_frames + 1; disable B-frames and keep GOP >= 2.
            ffOpts << QStringLiteral("bf=0");
            gopSize = qMax(2, gopSize);
        }
        if (p.gpuIndex >= 0) {
            ffOpts << QStringLiteral("gpu=%1").arg(p.gpuIndex);
        }
    } else if (p.videoCodec == QLatin1String("mpeg4") || p.videoCodec == QLatin1String("xvid")) {
        // obs-deps FFmpeg omits libxvid; MPEG-4 Part 2 handles both MPEG-4 and Xvid profiles.
        ffVCodec = "mpeg4";
        if (p.rateControl == RateControl::Vbr) {
            const int qs = qualityToMpegQscale(p.quality);
            ffOpts << QStringLiteral("flags=+qscale") << QStringLiteral("global_quality=%1").arg(qs * 118);
            vBitrate = 0;
        }
        if (p.videoCodec == QLatin1String("xvid") && p.cpuPreset == QLatin1String("smaller")) {
            ffOpts << QStringLiteral("mbd=rd") << QStringLiteral("trellis=1");
        }
    } else if (p.videoCodec == QLatin1String("mjpeg")) {
        ffVCodec = "mjpeg";
        const int qs = qualityToMpegQscale(p.quality);
        ffOpts << QStringLiteral("flags=+qscale") << QStringLiteral("global_quality=%1").arg(qs * 118)
               << QStringLiteral("strict=unofficial");
        gopSize = 1;
        vBitrate = 0;
    } else if (p.videoCodec == QLatin1String("rawvideo_yv12") || p.videoCodec == QLatin1String("rawvideo_rgb24")) {
        // FfmpegMediaOutput converts BGRA -> packed BGR24 (RGB24) and I420 -> Y-V-U planar tagged YV12.
        ffVCodec = "rawvideo";
        obs_data_set_string(oSettings, "raw_format",
                            p.videoCodec == QLatin1String("rawvideo_rgb24") ? "rgb24" : "yv12");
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
    Log::info(kLogCategory, QStringLiteral("Prepared obscam_audio_output (%1, %2 Hz, %3 ch, %4 kbps)")
                                .arg(af.containerLabel())
                                .arg(af.sampleRate)
                                .arg(af.channels)
                                .arg(af.bitrateKbps));
    return true;
}

} // namespace obscam
