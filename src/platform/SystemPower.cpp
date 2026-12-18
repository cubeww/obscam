#include "platform/SystemPower.h"

#include "core/Log.h"

#include <QCoreApplication>

#ifdef _WIN32
#include <windows.h>
#include <powrprof.h>
#endif

namespace obscam::platform {
namespace {

constexpr const char *kLogCategory = "system-power";

#ifdef _WIN32
bool acquireShutdownPrivilege(QString *errorOut)
{
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &token)) {
        if (errorOut) {
            *errorOut = QStringLiteral("OpenProcessToken failed (err=%1).").arg(GetLastError());
        }
        return false;
    }
    TOKEN_PRIVILEGES tp{};
    bool ok = false;
    if (LookupPrivilegeValueW(nullptr, SE_SHUTDOWN_NAME, &tp.Privileges[0].Luid)) {
        tp.PrivilegeCount = 1;
        tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
        AdjustTokenPrivileges(token, FALSE, &tp, 0, nullptr, nullptr);
        const DWORD err = GetLastError();
        ok = (err == ERROR_SUCCESS);
        if (!ok && errorOut) {
            *errorOut = QStringLiteral("Failed to enable SE_SHUTDOWN_NAME privilege (err=%1).").arg(err);
        }
    } else if (errorOut) {
        *errorOut = QStringLiteral("LookupPrivilegeValueW(SE_SHUTDOWN_NAME) failed (err=%1).").arg(GetLastError());
    }
    CloseHandle(token);
    return ok;
}
#endif

} // namespace

bool SystemPower::canHibernate()
{
#ifdef _WIN32
    return IsPwrHibernateAllowed() != FALSE;
#else
    return false;
#endif
}

bool SystemPower::shutdown(QString *errorOut)
{
#ifdef _WIN32
    if (!acquireShutdownPrivilege(errorOut)) {
        if (errorOut) Log::error(kLogCategory, *errorOut);
        return false;
    }
    const DWORD reason = SHTDN_REASON_MAJOR_APPLICATION | SHTDN_REASON_MINOR_OTHER | SHTDN_REASON_FLAG_PLANNED;
    if (!ExitWindowsEx(EWX_SHUTDOWN | EWX_POWEROFF | EWX_FORCEIFHUNG, reason)) {
        const QString msg = QStringLiteral("ExitWindowsEx(shutdown) failed (err=%1).").arg(GetLastError());
        Log::error(kLogCategory, msg);
        if (errorOut) *errorOut = msg;
        return false;
    }
    Log::info(kLogCategory, QStringLiteral("Initiated system shutdown."));
    return true;
#else
    if (errorOut) *errorOut = QStringLiteral("Shutdown is only supported on Windows.");
    return false;
#endif
}

bool SystemPower::hibernate(QString *errorOut)
{
#ifdef _WIN32
    if (!canHibernate()) {
        Log::warning(kLogCategory, QStringLiteral("Hibernation is disabled on this system."));
        if (errorOut) *errorOut = QCoreApplication::translate("Obscam", "Hibernation is disabled on this system.");
        return false;
    }
    if (!acquireShutdownPrivilege(errorOut)) {
        if (errorOut) Log::error(kLogCategory, *errorOut);
        return false;
    }
    if (!SetSuspendState(TRUE, FALSE, FALSE)) {
        const QString msg = QStringLiteral("SetSuspendState(hibernate) failed (err=%1).").arg(GetLastError());
        Log::error(kLogCategory, msg);
        if (errorOut) *errorOut = msg;
        return false;
    }
    Log::info(kLogCategory, QStringLiteral("Initiated system hibernation."));
    return true;
#else
    if (errorOut) *errorOut = QStringLiteral("Hibernate is only supported on Windows.");
    return false;
#endif
}

} // namespace obscam::platform
