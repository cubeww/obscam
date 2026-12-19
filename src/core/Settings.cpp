#include "core/Settings.h"

#include <QCoreApplication>
#include <QDir>
#include <QStandardPaths>

namespace obscam {

QString AutoCompleteSettings::summaryText() const
{
    switch (mode) {
    case AutoCompleteMode::Disabled:
        return QCoreApplication::translate("Obscam", "Disable");
    case AutoCompleteMode::ByTime: {
        const int h = maxSeconds / 3600;
        const int m = (maxSeconds % 3600) / 60;
        const int s = maxSeconds % 60;
        return QCoreApplication::translate("Obscam", "By recording time: %1:%2:%3")
            .arg(h, 2, 10, QLatin1Char('0'))
            .arg(m, 2, 10, QLatin1Char('0'))
            .arg(s, 2, 10, QLatin1Char('0'));
    }
    case AutoCompleteMode::ByFileSize:
        return QCoreApplication::translate("Obscam", "By recorded file size: %1 %2").arg(maxSizeValue).arg(maxSizeUnit);
    case AutoCompleteMode::BySilence:
        return QCoreApplication::translate("Obscam", "By silent duration: %1 sec").arg(maxSilenceSeconds);
    }
    return QCoreApplication::translate("Obscam", "Disable");
}

namespace {

bool isNativeObsCodecId(const QString &id)
{
    return id == QLatin1String("obs_x264")
           || id == QLatin1String("ffmpeg_svt_av1")
           || id == QLatin1String("ffmpeg_aom_av1")
           || id.startsWith(QLatin1String("obs_nvenc_"))
           || id.startsWith(QLatin1String("obs_qsv11"))
           || id.endsWith(QLatin1String("_texture_amf"))
           || id.endsWith(QLatin1String("_fallback_amf"));
}

bool obsModeApplies(VideoContainer container, const VideoCodecProfile &p)
{
    if (!isNativeObsCodecId(p.videoCodec) || !p.isObsModeEnabled(p.videoCodec)) {
        return false;
    }
    if (container == VideoContainer::Avi) {
        return false;
    }
    if (container == VideoContainer::Mp4 && p.audioCodec == QLatin1String("MP3")) {
        return false;
    }
    return true;
}

QString simpleQualityRcTag(const QString &codecId)
{
    if (codecId == QLatin1String("obs_x264")) {
        return QStringLiteral("CRF");
    }
    if (isNativeObsCodecId(codecId)) {
        return QStringLiteral("CQP");
    }
    return QStringLiteral("VBR");
}

QString formatObsRateDetail(const QJsonObject &obj)
{
    const QString rc = obj.value(QStringLiteral("rate_control")).toString().trimmed().toUpper();
    QStringList parts;
    if (rc == QLatin1String("CQP")) {
        if (obj.contains(QStringLiteral("cqp"))) {
            parts << QStringLiteral("CQP %1").arg(obj.value(QStringLiteral("cqp")).toInt());
        } else if (obj.contains(QStringLiteral("qpi"))) {
            parts << QStringLiteral("CQP %1").arg(obj.value(QStringLiteral("qpi")).toInt());
        }
    } else if (rc == QLatin1String("CRF") && obj.contains(QStringLiteral("crf"))) {
        parts << QStringLiteral("CRF %1").arg(obj.value(QStringLiteral("crf")).toInt());
    } else if (rc == QLatin1String("ICQ") && obj.contains(QStringLiteral("icq_quality"))) {
        parts << QStringLiteral("ICQ %1").arg(obj.value(QStringLiteral("icq_quality")).toInt());
    } else if (rc == QLatin1String("CQVBR") && obj.contains(QStringLiteral("target_quality"))) {
        parts << QStringLiteral("CQVBR %1").arg(obj.value(QStringLiteral("target_quality")).toInt());
    } else if (rc == QLatin1String("LOSSLESS")) {
        parts << QCoreApplication::translate("Obscam", "Lossless");
    } else if (obj.contains(QStringLiteral("bitrate"))) {
        parts << QStringLiteral("%1kbps").arg(obj.value(QStringLiteral("bitrate")).toInt());
    }
    const QJsonValue presetVal = obj.contains(QStringLiteral("target_usage"))
                                     ? obj.value(QStringLiteral("target_usage"))
                                     : obj.value(QStringLiteral("preset"));
    if (presetVal.isString() && !presetVal.toString().isEmpty()) {
        parts << presetVal.toString();
    } else if (presetVal.isDouble()) {
        parts << QStringLiteral("P%1").arg(presetVal.toInt());
    }
    return parts.isEmpty() ? QStringLiteral("OBS") : parts.join(QStringLiteral(", "));
}

} // namespace

QString VideoFormatSettings::videoSummaryLine1() const
{
    const VideoCodecProfile &p = activeProfile();
    if (p.videoCodec == QStringLiteral("rawvideo_yv12") || p.videoCodec == QStringLiteral("rawvideo_rgb24")
        || p.videoCodec == QStringLiteral("mjpeg")) {
        return p.videoCodecLabel;
    }
    if (obsModeApplies(container, p)) {
        const QJsonObject obj = p.obsSettingsFor(p.videoCodec);
        const QString rc = obj.value(QStringLiteral("rate_control")).toString().trimmed().toUpper();
        const QString rcTag = rc.isEmpty() ? QStringLiteral("OBS") : QStringLiteral("OBS %1").arg(rc);
        const QString prof = obj.value(QStringLiteral("profile")).toString().trimmed();
        if (!prof.isEmpty()) {
            return QStringLiteral("%1 (%2) (%3)").arg(p.videoCodecLabel, rcTag, prof);
        }
        return QStringLiteral("%1 (%2)").arg(p.videoCodecLabel, rcTag);
    }
    const QString rc = (p.rateControl == RateControl::Cbr) ? QStringLiteral("CBR")
                                                           : simpleQualityRcTag(p.videoCodec);
    const bool hasProfile = !p.profile.isEmpty();
    if (hasProfile) {
        const QString profLabel = (p.profile == QLatin1String("Auto"))
                                      ? QCoreApplication::translate("Obscam", "Auto")
                                      : p.profile;
        return QStringLiteral("%1 (%2) (%3)").arg(p.videoCodecLabel, rc, profLabel);
    }
    return QStringLiteral("%1 (%2)").arg(p.videoCodecLabel, rc);
}

QString VideoFormatSettings::videoSummaryLine2() const
{
    const VideoCodecProfile &p = activeProfile();
    auto formatAlignedDim = [](int v, int mult) -> QString {
        const int c = qMax(16, v);
        const int rem = c % mult;
        const int a = (rem == 0) ? c : (c + (mult - rem));
        return (a == c) ? QString::number(c) : QStringLiteral("%1->%2").arg(c).arg(a);
    };
    QString sizeText = sizeMode;
    if (sizeMode == QLatin1String("Full Size")) {
        sizeText = QCoreApplication::translate("Obscam", "Full Size");
    } else if (sizeMode == QLatin1String("Half Size")) {
        sizeText = QCoreApplication::translate("Obscam", "Half Size");
    } else if (sizeMode == QStringLiteral("Custom")) {
        const int cw = qMax(16, customWidth);
        const int ch = qMax(16, customHeight);
        const int aw = (cw + 3) & ~3;
        const int ah = (ch + 1) & ~1;
        sizeText = (aw == cw && ah == ch)
                       ? QStringLiteral("%1x%2").arg(cw).arg(ch)
                       : QStringLiteral("%1x%2 (%3x%4)").arg(cw).arg(ch).arg(aw).arg(ah);
    } else if (sizeMode == QStringLiteral("Fit Width")) {
        sizeText = QCoreApplication::translate("Obscam", "Fit Width (%1)").arg(formatAlignedDim(customWidth, 4));
    } else if (sizeMode == QStringLiteral("Fit Height")) {
        sizeText = QCoreApplication::translate("Obscam", "Fit Height (%1)").arg(formatAlignedDim(customHeight, 2));
    }
    const double fps = (fpsDen > 0) ? (static_cast<double>(fpsNum) / static_cast<double>(fpsDen)) : 30.0;
    const QString fpsText = QString::number(fps, 'f', 2) + QStringLiteral("fps");
    if (p.videoCodec == QStringLiteral("rawvideo_yv12") || p.videoCodec == QStringLiteral("rawvideo_rgb24")) {
        return QStringLiteral("%1, %2").arg(sizeText, fpsText);
    }
    if (obsModeApplies(container, p)) {
        return QStringLiteral("%1, %2, %3").arg(sizeText, fpsText, formatObsRateDetail(p.obsSettingsFor(p.videoCodec)));
    }
    if (p.rateControl == RateControl::Cbr && p.videoCodec != QStringLiteral("mjpeg")) {
        return QStringLiteral("%1, %2, %3kbps").arg(sizeText, fpsText).arg(p.bitrateKbps);
    }
    return QStringLiteral("%1, %2, %3q").arg(sizeText, fpsText).arg(p.quality);
}

QString VideoFormatSettings::audioSummaryLine1() const
{
    const VideoCodecProfile &p = activeProfile();
    if (p.audioCodec == QStringLiteral("AAC")) {
        return QCoreApplication::translate("Obscam", "AAC - Advanced Audio Coding");
    }
    if (p.audioCodec == QStringLiteral("Opus")) {
        return QStringLiteral("Opus");
    }
    if (p.audioCodec == QStringLiteral("FLAC")) {
        return QCoreApplication::translate("Obscam", "FLAC - Lossless");
    }
    if (p.audioCodec == QStringLiteral("MP3")) {
        return QCoreApplication::translate("Obscam", "MP3 - MPEG-1 Layer 3");
    }
    if (p.audioCodec == QStringLiteral("MP2")) {
        return QCoreApplication::translate("Obscam", "MP2 - MPEG-1 Layer 2");
    }
    if (p.audioCodec == QStringLiteral("PCM")) {
        return QCoreApplication::translate("Obscam", "PCM - Uncompressed");
    }
    return p.audioCodec;
}

QString VideoFormatSettings::audioSummaryLine2() const
{
    const VideoCodecProfile &p = activeProfile();
    if (p.audioCodec == QStringLiteral("PCM") && p.pcmPreserveOriginal) {
        return QCoreApplication::translate("Obscam", "Original format");
    }
    const QString khz = QString::number(static_cast<double>(p.audioSampleRate) / 1000.0, 'f', 1) + QStringLiteral("KHz");
    const QString ch = (p.audioChannels == 1) ? QCoreApplication::translate("Obscam", "mono")
                                              : QCoreApplication::translate("Obscam", "stereo");
    if (p.audioCodec == QStringLiteral("PCM") || p.audioCodec == QStringLiteral("FLAC")) {
        return QStringLiteral("%1, %2").arg(khz, ch);
    }
    return QStringLiteral("%1, %2, %3kbps").arg(khz, ch).arg(p.audioBitrateKbps);
}

QString AudioFormatSettings::summaryLine1() const
{
    if (container == AudioContainer::Wav) {
        return QCoreApplication::translate("Obscam", "WAV - PCM Uncompressed");
    }
    return QCoreApplication::translate("Obscam", "MP3 - MPEG-1 Layer 3");
}

QString AudioFormatSettings::summaryLine2() const
{
    const QString khz = QString::number(static_cast<double>(sampleRate) / 1000.0, 'f', 1) + QStringLiteral("KHz");
    const QString ch = (channels == 1) ? QCoreApplication::translate("Obscam", "mono")
                                       : QCoreApplication::translate("Obscam", "stereo");
    if (container == AudioContainer::Wav) {
        return QStringLiteral("%1, %2").arg(khz, ch);
    }
    return QStringLiteral("%1, %2, %3kbps").arg(khz, ch).arg(bitrateKbps);
}

Settings Settings::createDefaults()
{
    Settings s;
    const QString docs = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    s.general.outputFolder = QDir::toNativeSeparators(QDir(docs).filePath(QStringLiteral("Obscam")));

    s.videoFormat.mkvProfile = s.videoFormat.mp4Profile;
    s.videoFormat.aviProfile.audioCodec = QStringLiteral("MP3");
    s.videoFormat.aviProfile.audioBitrateKbps = 192;
    return s;
}

} // namespace obscam
