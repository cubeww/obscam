#pragma once

#include "core/Settings.h"

#include <QString>

namespace obscam {

class SettingsStore {
public:
    explicit SettingsStore(QString filePath);

    QString filePath() const { return m_filePath; }

    Settings load() const;
    bool save(const Settings &settings) const;

private:
    QString m_filePath;
};

} // namespace obscam
