#include "platform/AutoStart.h"

#include "core/Log.h"

#include <QCoreApplication>
#include <QDir>

#ifdef _WIN32
#include <windows.h>
#endif

namespace obscam::platform {
namespace {

constexpr const char *kLogCategory = "autostart";
#ifdef _WIN32
constexpr const wchar_t *kRunKeyPath = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr const wchar_t *kValueName = L"Obscam";
#endif

} // namespace

QString AutoStart::commandLine()
{
    const QString exe = QDir::toNativeSeparators(QCoreApplication::applicationFilePath());
    return QStringLiteral("\"%1\" --startup").arg(exe);
}

bool AutoStart::isEnabled()
{
#ifdef _WIN32
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKeyPath, 0, KEY_READ, &key) != ERROR_SUCCESS) {
        return false;
    }
    DWORD type = 0;
    DWORD size = 0;
    const LONG rc = RegQueryValueExW(key, kValueName, nullptr, &type, nullptr, &size);
    RegCloseKey(key);
    return rc == ERROR_SUCCESS && (type == REG_SZ || type == REG_EXPAND_SZ) && size > sizeof(wchar_t);
#else
    return false;
#endif
}

bool AutoStart::setEnabled(bool enabled, QString *errorOut)
{
#ifdef _WIN32
    HKEY key = nullptr;
    LONG rc = RegCreateKeyExW(HKEY_CURRENT_USER, kRunKeyPath, 0, nullptr, 0,
                              KEY_SET_VALUE | KEY_QUERY_VALUE, nullptr, &key, nullptr);
    if (rc != ERROR_SUCCESS) {
        Log::warning(kLogCategory, QStringLiteral("Unable to open Windows Run registry key (err=%1).").arg(rc));
        if (errorOut) *errorOut = QCoreApplication::translate("Obscam", "Unable to open Windows Run registry key (err=%1).").arg(rc);
        return false;
    }

    bool ok = false;
    if (enabled) {
        const std::wstring cmd = commandLine().toStdWString();
        const DWORD bytes = static_cast<DWORD>((cmd.size() + 1) * sizeof(wchar_t));
        rc = RegSetValueExW(key, kValueName, 0, REG_SZ,
                            reinterpret_cast<const BYTE *>(cmd.c_str()), bytes);
        ok = (rc == ERROR_SUCCESS);
        if (ok) {
            Log::info(kLogCategory, QStringLiteral("Enabled Windows startup entry: %1").arg(commandLine()));
        } else {
            Log::warning(kLogCategory, QStringLiteral("Failed to write Windows Run registry entry (err=%1).").arg(rc));
            if (errorOut) *errorOut = QCoreApplication::translate("Obscam", "Failed to write Windows Run registry entry (err=%1).").arg(rc);
        }
    } else {
        rc = RegDeleteValueW(key, kValueName);
        ok = (rc == ERROR_SUCCESS || rc == ERROR_FILE_NOT_FOUND);
        if (ok) {
            if (rc == ERROR_SUCCESS) {
                Log::info(kLogCategory, QStringLiteral("Removed Windows startup entry."));
            }
        } else {
            Log::warning(kLogCategory, QStringLiteral("Failed to remove Windows Run registry entry (err=%1).").arg(rc));
            if (errorOut) *errorOut = QCoreApplication::translate("Obscam", "Failed to remove Windows Run registry entry (err=%1).").arg(rc);
        }
    }

    RegCloseKey(key);
    return ok;
#else
    Q_UNUSED(enabled)
    if (errorOut) *errorOut = QStringLiteral("Auto-start is only supported on Windows.");
    return false;
#endif
}

} // namespace obscam::platform
