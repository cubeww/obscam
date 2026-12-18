#include "core/Log.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QMutex>
#include <QMutexLocker>
#include <QTextStream>

#include <cstdarg>
#include <cstdio>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

#include <util/base.h>

namespace obscam {
namespace {

QMutex g_logMutex;
QFile g_logFile;
QString g_logPath;
QtMessageHandler g_prevQtHandler = nullptr;
bool g_initialized = false;

const char *levelTag(LogLevel level)
{
    switch (level) {
    case LogLevel::Debug:
        return "DEBUG";
    case LogLevel::Info:
        return "INFO ";
    case LogLevel::Warning:
        return "WARN ";
    case LogLevel::Error:
        return "ERROR";
    }
    return "INFO ";
}

void writeUnlocked(LogLevel level, const QString &category, const QString &message)
{
    const QString timestamp = QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss.zzz"));
    const QString trimmed = message.trimmed();
    const QString line = QStringLiteral("[%1] [%2] [%3] %4")
                             .arg(timestamp, QString::fromLatin1(levelTag(level)), category, trimmed);

    if (g_logFile.isOpen()) {
        QTextStream stream(&g_logFile);
        stream << line << '\n';
        stream.flush();
    }

#ifdef _WIN32
    const QString debugLine = line + QLatin1Char('\n');
    OutputDebugStringW(reinterpret_cast<const wchar_t *>(debugLine.utf16()));
#endif
}

void obsLogCallback(int logLevel, const char *format, va_list args, void * /*param*/)
{
    va_list copy;
    va_copy(copy, args);
    const int needed = std::vsnprintf(nullptr, 0, format, copy);
    va_end(copy);
    if (needed <= 0) {
        return;
    }

    std::vector<char> buffer(static_cast<size_t>(needed) + 1);
    std::vsnprintf(buffer.data(), buffer.size(), format, args);

    LogLevel level = LogLevel::Info;
    switch (logLevel) {
    case LOG_ERROR:
        level = LogLevel::Error;
        break;
    case LOG_WARNING:
        level = LogLevel::Warning;
        break;
    case LOG_DEBUG:
        level = LogLevel::Debug;
        break;
    default:
        level = LogLevel::Info;
        break;
    }

    Log::write(level, QStringLiteral("libobs"), QString::fromUtf8(buffer.data(), needed));
}

void qtLogCallback(QtMsgType type, const QMessageLogContext &context, const QString &msg)
{
    LogLevel level = LogLevel::Info;
    switch (type) {
    case QtDebugMsg:
        level = LogLevel::Debug;
        break;
    case QtInfoMsg:
        level = LogLevel::Info;
        break;
    case QtWarningMsg:
        level = LogLevel::Warning;
        break;
    case QtCriticalMsg:
    case QtFatalMsg:
        level = LogLevel::Error;
        break;
    }

    const QString category = (context.category && context.category[0] != '\0')
                                 ? QString::fromUtf8(context.category)
                                 : QStringLiteral("qt");
    Log::write(level, category, msg);

    if (type == QtFatalMsg) {
        std::abort();
    }
}

} // namespace

void Log::initialize(const QString &logDirectory)
{
    QMutexLocker locker(&g_logMutex);
    if (g_initialized) {
        return;
    }

    QDir dir(logDirectory);
    if (!dir.exists()) {
        dir.mkpath(QStringLiteral("."));
    }

    g_logPath = dir.filePath(QStringLiteral("obscam.log"));
    g_logFile.setFileName(g_logPath);
    if (!g_logFile.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
        g_logPath.clear();
    }

    g_prevQtHandler = qInstallMessageHandler(qtLogCallback);
    base_set_log_handler(obsLogCallback, nullptr);
    g_initialized = true;

    writeUnlocked(LogLevel::Info, QStringLiteral("app"), QStringLiteral("Logger initialized: %1").arg(g_logPath));
}

void Log::shutdown()
{
    QMutexLocker locker(&g_logMutex);
    if (!g_initialized) {
        return;
    }

    writeUnlocked(LogLevel::Info, QStringLiteral("app"), QStringLiteral("Logger shutting down"));
    base_set_log_handler(nullptr, nullptr);
    qInstallMessageHandler(g_prevQtHandler);
    g_prevQtHandler = nullptr;

    if (g_logFile.isOpen()) {
        g_logFile.close();
    }
    g_initialized = false;
}

QString Log::logFilePath()
{
    QMutexLocker locker(&g_logMutex);
    return g_logPath;
}

void Log::write(LogLevel level, const QString &category, const QString &message)
{
    QMutexLocker locker(&g_logMutex);
    writeUnlocked(level, category, message);
}

void Log::debug(const QString &category, const QString &message)
{
    write(LogLevel::Debug, category, message);
}

void Log::info(const QString &category, const QString &message)
{
    write(LogLevel::Info, category, message);
}

void Log::warning(const QString &category, const QString &message)
{
    write(LogLevel::Warning, category, message);
}

void Log::error(const QString &category, const QString &message)
{
    write(LogLevel::Error, category, message);
}

} // namespace obscam
