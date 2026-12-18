#pragma once

#include "core/AppTypes.h"

#include <QStringList>

namespace obscam::platform::UacHelper {

bool shouldElevateForGameMode(UacPolicy policy, bool isElevated);
bool relaunchForGameMode();
bool parseInitialModeArg(const QStringList &args, CaptureMode *outMode);
bool hasNoElevateArg(const QStringList &args);

} // namespace obscam::platform::UacHelper
