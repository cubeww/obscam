#pragma once

#include "core/AppTypes.h"
#include "core/Settings.h"

#include <QString>

namespace obscam {

enum class OutputMediaType {
    Video,
    Audio,
    Image,
};

struct OutputNamingResult {
    QString fullPath;
    int nextSequenceNumber = 1;
    bool usedSequence = false;
};

class OutputNaming {
public:
    static QString sanitizeFileName(const QString &name);
    static QString targetLabelFor(CaptureMode mode, const CaptureTarget &target);
    static QString previewFileName(const GeneralSettings &general, const QString &extension,
                                   const QString &sampleTarget = QStringLiteral("obscam"));
    static OutputNamingResult resolveNextPath(const GeneralSettings &general,
                                              OutputMediaType mediaType,
                                              const QString &extension,
                                              const QString &targetLabel);
};

} // namespace obscam
