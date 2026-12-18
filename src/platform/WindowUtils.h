#pragma once

#include <QPixmap>
#include <QString>
#include <QStringList>
#include <QtGlobal>

class QWidget;

namespace obscam::platform {

bool isRunningAsAdmin();
bool relaunchSelf(bool elevated, const QStringList &arguments = {});
QStringList enumerateGpuAdapters();
QPixmap extractWindowIcon(quintptr hwnd, int logicalSizePx = 16, qreal dpr = 1.0);
void applyWindows11RoundedCorners(QWidget *widget, bool withBorder = true);
bool isWindowAlwaysOnTop(const QWidget *widget);
void setWindowAlwaysOnTop(QWidget *widget, bool alwaysOnTop);
void setWindowClickThrough(QWidget *widget, bool clickThrough);
void setWindowExcludeFromCapture(QWidget *widget, bool exclude);
void openFolderInExplorer(const QString &path);
void revealFileInExplorer(const QString &filePath);
void editFileWithShell(const QString &filePath);
bool renameFileExclusive(const QString &oldPath, const QString &newPath, QString *errorMessage = nullptr);
bool moveFileToRecycleBin(const QString &filePath, QString *errorMessage = nullptr);
QString formatByteSize(qint64 bytes);
QString formatDurationHms(qint64 milliseconds);

} // namespace obscam::platform
