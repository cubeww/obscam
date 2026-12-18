#pragma once

#include <QString>

namespace obscam {

enum class LogLevel {
    Debug,
    Info,
    Warning,
    Error,
};

class Log {
public:
    static void initialize(const QString &logDirectory);
    static void shutdown();

    static QString logFilePath();

    static void write(LogLevel level, const QString &category, const QString &message);
    static void debug(const QString &category, const QString &message);
    static void info(const QString &category, const QString &message);
    static void warning(const QString &category, const QString &message);
    static void error(const QString &category, const QString &message);
};

} // namespace obscam
