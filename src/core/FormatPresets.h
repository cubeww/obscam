#pragma once

#include "core/Settings.h"

#include <QString>
#include <QStringList>
#include <QVector>

namespace obscam {

struct BuiltInPreset {
    QString id;
    QString label;
    int group = 0; // 0..4 (matching Bandicam's Presets menu separators)
    VideoFormatSettings format;
};

class FormatPresets {
public:
    static QVector<BuiltInPreset> builtIn(const QStringList &availableVideoEncoders);
    static QString normalizeName(const QString &raw);
    static bool hasDuplicateName(const QVector<UserFormatPreset> &presets,
                                 const QString &candidate,
                                 int ignoreIndex = -1);
};

} // namespace obscam
