#pragma once

#include <QString>

namespace obscam::platform {

// Manages the current-user Windows startup registry entry
// (HKCU\Software\Microsoft\Windows\CurrentVersion\Run\Obscam).
class AutoStart final {
public:
    static bool isEnabled();
    static bool setEnabled(bool enabled, QString *errorOut = nullptr);
    static QString commandLine();
};

} // namespace obscam::platform
