#include "core/OutputNaming.h"

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>

namespace obscam {

QString OutputNaming::sanitizeFileName(const QString &name)
{
    QString clean = name;
    clean.replace(QRegularExpression(QStringLiteral(R"([<>:"/\\|?*\x00-\x1F])")), QStringLiteral("_"));
    clean = clean.trimmed();
    while (clean.endsWith(QLatin1Char('.')) || clean.endsWith(QLatin1Char(' '))) {
        clean.chop(1);
    }
    if (clean.isEmpty()) {
        return QStringLiteral("obscam");
    }
    if (clean.size() > 80) {
        clean.truncate(80);
    }
    return clean;
}

QString OutputNaming::targetLabelFor(CaptureMode mode, const CaptureTarget &target)
{
    switch (mode) {
    case CaptureMode::SpecificWindow:
        if (!target.executableName.isEmpty())
            return sanitizeFileName(QFileInfo(target.executableName).completeBaseName());
        if (!target.windowTitle.isEmpty())
            return sanitizeFileName(target.windowTitle);
        break;
    case CaptureMode::Game:
        if (!target.gameProcess.isEmpty())
            return sanitizeFileName(QFileInfo(target.gameProcess).completeBaseName());
        break;
    case CaptureMode::Device:
        if (!target.deviceName.isEmpty())
            return sanitizeFileName(target.deviceName);
        break;
    case CaptureMode::AudioOnly:
        return QStringLiteral("obscam-audio");
    default:
        break;
    }
    return QStringLiteral("obscam");
}

QString OutputNaming::previewFileName(const GeneralSettings &general, const QString &extension, const QString &sampleTarget)
{
    QString prefix;
    if (general.prefixMode == QStringLiteral("target")) {
        prefix = sanitizeFileName(sampleTarget);
    } else if (general.prefixMode == QStringLiteral("custom")) {
        prefix = sanitizeFileName(general.customPrefix);
    }

    QString suffix;
    if (general.suffixMode == QStringLiteral("sequence")) {
        suffix = QStringLiteral("%1").arg(qMax(1, general.sequenceNumber), 4, 10, QLatin1Char('0'));
    } else {
        suffix = QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH-mm-ss-zzz"));
    }

    const QString stem = prefix.isEmpty() ? suffix : (prefix + QLatin1Char(' ') + suffix);
    const QString ext = extension.startsWith(QLatin1Char('.')) ? extension.mid(1) : extension;
    return stem + QLatin1Char('.') + ext;
}

OutputNamingResult OutputNaming::resolveNextPath(const GeneralSettings &general,
                                                 OutputMediaType mediaType,
                                                 const QString &extension,
                                                 const QString &targetLabel)
{
    QString baseDir = general.outputFolder;
    if (baseDir.isEmpty()) {
        baseDir = Settings::createDefaults().general.outputFolder;
    }

    QDir dir(baseDir);
    if (general.createSubfolder) {
        QString sub;
        if (general.subfolderMode == QStringLiteral("type")) {
            if (mediaType == OutputMediaType::Video)
                sub = QStringLiteral("Videos");
            else if (mediaType == OutputMediaType::Audio)
                sub = QStringLiteral("Audios");
            else
                sub = QStringLiteral("Images");
        } else if (general.subfolderMode == QStringLiteral("date")) {
            sub = QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd"));
        } else {
            sub = sanitizeFileName(targetLabel);
        }
        dir = QDir(dir.filePath(sub));
    }
    if (!dir.exists()) {
        dir.mkpath(QStringLiteral("."));
    }

    QString prefix;
    if (general.prefixMode == QStringLiteral("target")) {
        prefix = sanitizeFileName(targetLabel);
    } else if (general.prefixMode == QStringLiteral("custom")) {
        prefix = sanitizeFileName(general.customPrefix);
    }

    const QString ext = extension.startsWith(QLatin1Char('.')) ? extension.mid(1) : extension;

    OutputNamingResult result;
    result.nextSequenceNumber = qMax(1, general.sequenceNumber);

    if (general.suffixMode == QStringLiteral("sequence")) {
        result.usedSequence = true;
        int seq = result.nextSequenceNumber;
        for (int tries = 0; tries < 100000; ++tries, ++seq) {
            const QString suffix = QStringLiteral("%1").arg(seq, 4, 10, QLatin1Char('0'));
            const QString stem = prefix.isEmpty() ? suffix : (prefix + QLatin1Char(' ') + suffix);
            const QString candidate = dir.filePath(stem + QLatin1Char('.') + ext);
            if (!QFileInfo::exists(candidate)) {
                result.fullPath = QDir::toNativeSeparators(candidate);
                result.nextSequenceNumber = seq + 1;
                return result;
            }
        }
    }

    const QString ts = QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH-mm-ss-zzz"));
    const QString baseStem = prefix.isEmpty() ? ts : (prefix + QLatin1Char(' ') + ts);
    QString candidate = dir.filePath(baseStem + QLatin1Char('.') + ext);
    int collision = 2;
    while (QFileInfo::exists(candidate) && collision < 10000) {
        candidate = dir.filePath(QStringLiteral("%1 (%2).%3").arg(baseStem).arg(collision).arg(ext));
        ++collision;
    }
    result.fullPath = QDir::toNativeSeparators(candidate);
    return result;
}

} // namespace obscam
