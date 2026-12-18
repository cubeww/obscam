#include "platform/UacHelper.h"

#include "platform/WindowUtils.h"

namespace obscam::platform::UacHelper {

bool shouldElevateForGameMode(UacPolicy policy, bool isElevated)
{
    if (isElevated) {
        return false;
    }
    return policy == UacPolicy::AdminForGameOnly || policy == UacPolicy::AlwaysAdmin;
}

bool relaunchForGameMode()
{
    return relaunchSelf(true, {QStringLiteral("--mode=game"), QStringLiteral("--no-elevate")});
}

bool parseInitialModeArg(const QStringList &args, CaptureMode *outMode)
{
    const QString prefix = QStringLiteral("--mode=");
    for (const QString &arg : args) {
        if (arg.startsWith(prefix, Qt::CaseInsensitive)) {
            const CaptureMode parsed = captureModeFromString(arg.mid(prefix.size()).trimmed().toLower());
            if (parsed != CaptureMode::None) {
                if (outMode) {
                    *outMode = parsed;
                }
                return true;
            }
        }
    }
    return false;
}

bool hasNoElevateArg(const QStringList &args)
{
    for (const QString &arg : args) {
        if (arg.compare(QStringLiteral("--no-elevate"), Qt::CaseInsensitive) == 0) {
            return true;
        }
    }
    return false;
}

} // namespace obscam::platform::UacHelper
