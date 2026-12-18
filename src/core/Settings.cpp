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

QString VideoFormatSettings::videoSummaryLine1() const
{
    const VideoCodecProfile &p = activeProfile();
    if (p.videoCodec == QStringLiteral("rawvideo_yv12") || p.videoCodec == QStringLiteral("rawvideo_rgb24")
        || p.videoCodec == QStringLiteral("mjpeg")) {
        return p.videoCodecLabel;
    }
    const QString rc = (p.rateControl == RateControl::Vbr) ? QStringLiteral("VBR") : QStringLiteral("CBR");
    const bool hasProfile = p.videoCodec.contains(QStringLiteral("nvenc")) && !p.profile.isEmpty();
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
    if (p.audioCodec == QStringLiteral("PCM")) {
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

    s.videoFormat.aviProfile.audioCodec = QStringLiteral("MP3");
    s.videoFormat.aviProfile.audioBitrateKbps = 192;
    return s;
}

} // namespace obscam
