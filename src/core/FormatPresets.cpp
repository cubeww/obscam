#include "core/FormatPresets.h"

#include <QCoreApplication>

namespace obscam {
namespace {

void pickPreferredH264(VideoCodecProfile &p, const QStringList &avail)
{
    if (avail.contains(QStringLiteral("obs_nvenc_h264_tex"))) {
        p.videoCodec = QStringLiteral("obs_nvenc_h264_tex");
        p.videoCodecLabel = QStringLiteral("H264 - NVIDIA NVENC");
        p.profile = QStringLiteral("Auto");
    } else if (avail.contains(QStringLiteral("obs_qsv11_v2"))) {
        p.videoCodec = QStringLiteral("obs_qsv11_v2");
        p.videoCodecLabel = QStringLiteral("H264 - Intel QSV");
        p.profile = QStringLiteral("Auto");
    } else if (avail.contains(QStringLiteral("obs_qsv11"))) {
        p.videoCodec = QStringLiteral("obs_qsv11");
        p.videoCodecLabel = QStringLiteral("H264 - Intel QSV");
        p.profile = QStringLiteral("Auto");
    } else if (avail.contains(QStringLiteral("h264_texture_amf"))) {
        p.videoCodec = QStringLiteral("h264_texture_amf");
        p.videoCodecLabel = QStringLiteral("H264 - AMD AMF");
        p.profile = QStringLiteral("Auto");
    } else {
        p.videoCodec = QStringLiteral("obs_x264");
        p.videoCodecLabel = QStringLiteral("H264 - CPU");
        p.profile.clear();
    }
}

void pickPreferredHevc(VideoCodecProfile &p, const QStringList &avail)
{
    if (avail.contains(QStringLiteral("obs_nvenc_hevc_tex"))) {
        p.videoCodec = QStringLiteral("obs_nvenc_hevc_tex");
        p.videoCodecLabel = QStringLiteral("HEVC - NVIDIA NVENC");
        p.profile = QStringLiteral("Auto");
    } else if (avail.contains(QStringLiteral("obs_qsv11_hevc"))) {
        p.videoCodec = QStringLiteral("obs_qsv11_hevc");
        p.videoCodecLabel = QStringLiteral("HEVC - Intel QSV");
        p.profile = QStringLiteral("Auto");
    } else if (avail.contains(QStringLiteral("h265_texture_amf"))) {
        p.videoCodec = QStringLiteral("h265_texture_amf");
        p.videoCodecLabel = QStringLiteral("HEVC - AMD AMF");
        p.profile = QStringLiteral("Auto");
    } else {
        pickPreferredH264(p, avail);
    }
}

void setFps(VideoFormatSettings &vf, const QString &label, int num, int den = 1)
{
    vf.fpsLabel = label;
    vf.fpsNum = num;
    vf.fpsDen = den;
}

VideoFormatSettings makeBaseMp4(const QStringList &avail)
{
    VideoFormatSettings vf = Settings::createDefaults().videoFormat;
    vf.container = VideoContainer::Mp4;
    vf.sizeMode = QStringLiteral("Full Size");
    vf.preferCfr = true;
    setFps(vf, QStringLiteral("30"), 30);
    pickPreferredH264(vf.mp4Profile, avail);
    vf.mp4Profile.rateControl = RateControl::Vbr;
    vf.mp4Profile.quality = 80;
    vf.mp4Profile.keyframeInterval = 60;
    vf.mp4Profile.audioCodec = QStringLiteral("AAC");
    vf.mp4Profile.audioBitrateKbps = 256;
    vf.mp4Profile.audioChannels = 2;
    vf.mp4Profile.audioSampleRate = 48000;
    vf.mkvProfile = vf.mp4Profile;
    return vf;
}

VideoFormatSettings makeBaseAvi(const QStringList &avail)
{
    VideoFormatSettings vf = makeBaseMp4(avail);
    vf.container = VideoContainer::Avi;
    vf.aviProfile.audioCodec = QStringLiteral("MP3");
    vf.aviProfile.audioBitrateKbps = 192;
    vf.aviProfile.audioChannels = 2;
    vf.aviProfile.audioSampleRate = 48000;
    return vf;
}

} // namespace

QVector<BuiltInPreset> FormatPresets::builtIn(const QStringList &availableVideoEncoders)
{
    QVector<BuiltInPreset> list;

    // Group 0: Default / Half Size
    {
        list.push_back({QStringLiteral("default"), QCoreApplication::translate("Obscam", "Default"), 0,
                        makeBaseMp4(availableVideoEncoders)});
    }
    {
        VideoFormatSettings vf = makeBaseMp4(availableVideoEncoders);
        vf.sizeMode = QStringLiteral("Half Size");
        list.push_back({QStringLiteral("half_size"), QCoreApplication::translate("Obscam", "Half Size"), 0, vf});
    }

    // Group 1: Hardware / Performance
    if (availableVideoEncoders.contains(QStringLiteral("obs_nvenc_av1_tex"))) {
        VideoFormatSettings vf = makeBaseMp4(availableVideoEncoders);
        setFps(vf, QStringLiteral("60"), 60);
        vf.mp4Profile.videoCodec = QStringLiteral("obs_nvenc_av1_tex");
        vf.mp4Profile.videoCodecLabel = QStringLiteral("AV1 - NVIDIA NVENC");
        vf.mp4Profile.profile.clear();
        vf.mp4Profile.quality = 80;
        list.push_back({QStringLiteral("av1_60_nvenc"), QStringLiteral("AV1, 60 FPS (NVIDIA NVENC)"), 1, vf});
    }
    if (availableVideoEncoders.contains(QStringLiteral("obs_nvenc_hevc_tex"))) {
        VideoFormatSettings vf = makeBaseMp4(availableVideoEncoders);
        setFps(vf, QStringLiteral("60"), 60);
        pickPreferredHevc(vf.mp4Profile, availableVideoEncoders);
        vf.mp4Profile.quality = 80;
        list.push_back({QStringLiteral("hevc_60_nvenc"), QStringLiteral("HEVC, 60 FPS (NVIDIA NVENC)"), 1, vf});
    }
    if (availableVideoEncoders.contains(QStringLiteral("obs_nvenc_h264_tex"))) {
        VideoFormatSettings vf = makeBaseMp4(availableVideoEncoders);
        setFps(vf, QStringLiteral("60"), 60);
        pickPreferredH264(vf.mp4Profile, availableVideoEncoders);
        vf.mp4Profile.quality = 80;
        list.push_back({QStringLiteral("h264_60_nvenc"), QStringLiteral("H264, 60 FPS (NVIDIA NVENC)"), 1, vf});
    }
    if (availableVideoEncoders.contains(QStringLiteral("obs_qsv11_hevc"))) {
        VideoFormatSettings vf = makeBaseMp4(availableVideoEncoders);
        setFps(vf, QStringLiteral("60"), 60);
        vf.mp4Profile.videoCodec = QStringLiteral("obs_qsv11_hevc");
        vf.mp4Profile.videoCodecLabel = QStringLiteral("HEVC - Intel QSV");
        vf.mp4Profile.profile = QStringLiteral("Auto");
        vf.mp4Profile.quality = 80;
        list.push_back({QStringLiteral("hevc_60_qsv"), QStringLiteral("HEVC, 60 FPS (Intel QSV)"), 1, vf});
    }
    if (availableVideoEncoders.contains(QStringLiteral("obs_qsv11_v2"))
        || availableVideoEncoders.contains(QStringLiteral("obs_qsv11"))) {
        VideoFormatSettings vf = makeBaseMp4(availableVideoEncoders);
        setFps(vf, QStringLiteral("60"), 60);
        vf.mp4Profile.videoCodec = availableVideoEncoders.contains(QStringLiteral("obs_qsv11_v2"))
                                       ? QStringLiteral("obs_qsv11_v2")
                                       : QStringLiteral("obs_qsv11");
        vf.mp4Profile.videoCodecLabel = QStringLiteral("H264 - Intel QSV");
        vf.mp4Profile.profile = QStringLiteral("Auto");
        vf.mp4Profile.quality = 80;
        list.push_back({QStringLiteral("h264_60_qsv"), QStringLiteral("H264, 60 FPS (Intel QSV)"), 1, vf});
    }
    if (availableVideoEncoders.contains(QStringLiteral("h265_texture_amf"))) {
        VideoFormatSettings vf = makeBaseMp4(availableVideoEncoders);
        setFps(vf, QStringLiteral("60"), 60);
        vf.mp4Profile.videoCodec = QStringLiteral("h265_texture_amf");
        vf.mp4Profile.videoCodecLabel = QStringLiteral("HEVC - AMD AMF");
        vf.mp4Profile.profile = QStringLiteral("Auto");
        vf.mp4Profile.quality = 80;
        list.push_back({QStringLiteral("hevc_60_amf"), QStringLiteral("HEVC, 60 FPS (AMD AMF)"), 1, vf});
    }
    if (availableVideoEncoders.contains(QStringLiteral("h264_texture_amf"))) {
        VideoFormatSettings vf = makeBaseMp4(availableVideoEncoders);
        setFps(vf, QStringLiteral("60"), 60);
        vf.mp4Profile.videoCodec = QStringLiteral("h264_texture_amf");
        vf.mp4Profile.videoCodecLabel = QStringLiteral("H264 - AMD AMF");
        vf.mp4Profile.profile = QStringLiteral("Auto");
        vf.mp4Profile.quality = 80;
        list.push_back({QStringLiteral("h264_60_amf"), QStringLiteral("H264, 60 FPS (AMD AMF)"), 1, vf});
    }
    {
        VideoFormatSettings vf = makeBaseMp4(availableVideoEncoders);
        setFps(vf, QStringLiteral("60"), 60);
        pickPreferredH264(vf.mp4Profile, availableVideoEncoders);
        vf.mp4Profile.cpuPreset = QStringLiteral("faster");
        vf.mp4Profile.quality = 80;
        list.push_back({QStringLiteral("ultrafast_60"),
                        QCoreApplication::translate("Obscam", "Ultrafast setting for 60 FPS"), 1, vf});
    }
    {
        VideoFormatSettings vf = makeBaseMp4(availableVideoEncoders);
        vf.sizeMode = QStringLiteral("Half Size");
        setFps(vf, QStringLiteral("24"), 24);
        vf.mp4Profile.videoCodec = QStringLiteral("mpeg4");
        vf.mp4Profile.videoCodecLabel = QStringLiteral("MPEG-4");
        vf.mp4Profile.profile.clear();
        vf.mp4Profile.quality = 70;
        vf.mp4Profile.audioCodec = QStringLiteral("AAC");
        vf.mp4Profile.audioBitrateKbps = 128;
        list.push_back({QStringLiteral("low_end_pc"),
                        QCoreApplication::translate("Obscam", "Low-end PC"), 1, vf});
    }

    // Group 2: Web targets
    auto addWeb = [&](const char *id, const char *label, int w, int h, int abr) {
        VideoFormatSettings vf = makeBaseMp4(availableVideoEncoders);
        vf.sizeMode = QStringLiteral("%1x%2").arg(w).arg(h);
        vf.customWidth = w;
        vf.customHeight = h;
        vf.preferCfr = true;
        setFps(vf, QStringLiteral("30"), 30);
        pickPreferredH264(vf.mp4Profile, availableVideoEncoders);
        vf.mp4Profile.quality = 80;
        vf.mp4Profile.audioBitrateKbps = abr;
        list.push_back({QString::fromLatin1(id), QString::fromLatin1(label), 2, vf});
    };
    addWeb("web_480p", "YouTube / Twitter (480p)", 848, 480, 128);
    addWeb("web_720p", "YouTube / Twitter (720p)", 1280, 720, 192);
    addWeb("web_1080p", "YouTube / Twitter (1080p)", 1920, 1080, 256);

    // Group 3: Editing / Compatibility
    {
        VideoFormatSettings vf = makeBaseAvi(availableVideoEncoders);
        vf.sizeMode = QStringLiteral("1280x720");
        vf.customWidth = 1280;
        vf.customHeight = 720;
        setFps(vf, QStringLiteral("30"), 30);
        vf.aviProfile.videoCodec = QStringLiteral("xvid");
        vf.aviProfile.videoCodecLabel = QStringLiteral("Xvid");
        vf.aviProfile.profile.clear();
        vf.aviProfile.quality = 80;
        vf.aviProfile.audioCodec = QStringLiteral("MP3");
        vf.aviProfile.audioBitrateKbps = 192;
        list.push_back({QStringLiteral("divx_mobile"), QStringLiteral("Divx/Galaxy Smartphone"), 3, vf});
    }
    {
        VideoFormatSettings vf = makeBaseAvi(availableVideoEncoders);
        vf.sizeMode = QStringLiteral("Full Size");
        vf.preferCfr = true;
        setFps(vf, QStringLiteral("30"), 30);
        vf.aviProfile.videoCodec = QStringLiteral("mjpeg");
        vf.aviProfile.videoCodecLabel = QStringLiteral("Motion JPEG");
        vf.aviProfile.profile.clear();
        vf.aviProfile.quality = 80;
        vf.aviProfile.keyframeInterval = 1;
        vf.aviProfile.audioCodec = QStringLiteral("PCM");
        vf.aviProfile.pcmPreserveOriginal = false;
        list.push_back({QStringLiteral("nle_edit"), QStringLiteral("Sony Vegas/Premiere/Pinnacle"), 3, vf});
    }
    {
        VideoFormatSettings vf = makeBaseAvi(availableVideoEncoders);
        vf.sizeMode = QStringLiteral("1280x720");
        vf.customWidth = 1280;
        vf.customHeight = 720;
        setFps(vf, QStringLiteral("30"), 30);
        vf.aviProfile.videoCodec = QStringLiteral("mjpeg");
        vf.aviProfile.videoCodecLabel = QStringLiteral("Motion JPEG");
        vf.aviProfile.profile.clear();
        vf.aviProfile.quality = 80;
        vf.aviProfile.audioCodec = QStringLiteral("MP2");
        vf.aviProfile.audioBitrateKbps = 192;
        list.push_back({QStringLiteral("powerpoint"), QStringLiteral("PowerPoint"), 3, vf});
    }

    // Group 4: Fit Width
    for (int w : {640, 800, 1280}) {
        VideoFormatSettings vf = makeBaseMp4(availableVideoEncoders);
        vf.sizeMode = QStringLiteral("Fit Width");
        vf.customWidth = w;
        list.push_back({QStringLiteral("fit_w_%1").arg(w),
                        QCoreApplication::translate("Obscam", "Fit Width, %1x0").arg(w),
                        4, vf});
    }

    return list;
}

QString FormatPresets::normalizeName(const QString &raw)
{
    return raw.trimmed();
}

bool FormatPresets::hasDuplicateName(const QVector<UserFormatPreset> &presets,
                                     const QString &candidate,
                                     int ignoreIndex)
{
    const QString norm = normalizeName(candidate);
    if (norm.isEmpty()) {
        return false;
    }
    for (int i = 0; i < presets.size(); ++i) {
        if (i == ignoreIndex) {
            continue;
        }
        if (presets[i].name.trimmed().compare(norm, Qt::CaseInsensitive) == 0) {
            return true;
        }
    }
    return false;
}

} // namespace obscam
