#pragma once

#include <QString>

namespace obscam::platform {

// Thin Win32 power-action wrapper for post-recording shutdown and hibernate.
class SystemPower final {
public:
    static bool canHibernate();
    static bool shutdown(QString *errorOut = nullptr);
    static bool hibernate(QString *errorOut = nullptr);
};

} // namespace obscam::platform
