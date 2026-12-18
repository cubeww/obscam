#include "platform/WindowUtils.h"

#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QUrl>
#include <QWidget>

#ifdef _WIN32
#include <windows.h>
#include <dwmapi.h>
#include <dxgi.h>
#include <shellapi.h>
#include <iterator>
#ifndef WDA_EXCLUDEFROMCAPTURE
#define WDA_EXCLUDEFROMCAPTURE 0x00000011
#endif
#ifndef DWMWA_WINDOW_CORNER_PREFERENCE
#define DWMWA_WINDOW_CORNER_PREFERENCE 33
#endif
#ifndef DWMWA_BORDER_COLOR
#define DWMWA_BORDER_COLOR 34
#endif
#endif

namespace obscam::platform {

bool isRunningAsAdmin()
{
#ifdef _WIN32
    BOOL isAdmin = FALSE;
    PSID adminGroup = nullptr;
    SID_IDENTIFIER_AUTHORITY ntAuthority = SECURITY_NT_AUTHORITY;
    if (AllocateAndInitializeSid(&ntAuthority, 2, SECURITY_BUILTIN_DOMAIN_RID,
                                 DOMAIN_ALIAS_RID_ADMINS, 0, 0, 0, 0, 0, 0, &adminGroup)) {
        CheckTokenMembership(nullptr, adminGroup, &isAdmin);
        FreeSid(adminGroup);
    }
    return isAdmin != FALSE;
#else
    return false;
#endif
}

bool relaunchSelf(bool elevated, const QStringList &arguments)
{
#ifdef _WIN32
    const QString exePath = QDir::toNativeSeparators(QCoreApplication::applicationFilePath());
    const QString workDir = QDir::toNativeSeparators(QFileInfo(exePath).absolutePath());
    QStringList quoted;
    for (const QString &arg : arguments) {
        if (arg.contains(QLatin1Char(' ')) || arg.contains(QLatin1Char('"'))) {
            QString escaped = arg;
            escaped.replace(QLatin1Char('"'), QStringLiteral("\\\""));
            quoted.append(QLatin1Char('"') + escaped + QLatin1Char('"'));
        } else {
            quoted.append(arg);
        }
    }
    const QString params = quoted.join(QLatin1Char(' '));
    const std::wstring exeW = exePath.toStdWString();
    const std::wstring dirW = workDir.toStdWString();
    const std::wstring paramsW = params.toStdWString();
    const wchar_t *verb = elevated ? L"runas" : L"open";

    SHELLEXECUTEINFOW sei{};
    sei.cbSize = sizeof(sei);
    sei.lpVerb = verb;
    sei.lpFile = exeW.c_str();
    sei.lpParameters = paramsW.empty() ? nullptr : paramsW.c_str();
    sei.lpDirectory = dirW.c_str();
    sei.nShow = SW_SHOWNORMAL;
    return ShellExecuteExW(&sei) != FALSE;
#else
    Q_UNUSED(elevated)
    Q_UNUSED(arguments)
    return false;
#endif
}

QStringList enumerateGpuAdapters()
{
    QStringList names;
#ifdef _WIN32
    QList<quint64> seenLuids;
    IDXGIFactory1 *factory = nullptr;
    if (SUCCEEDED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void **>(&factory))) && factory) {
        for (UINT i = 0;; ++i) {
            IDXGIAdapter1 *adapter = nullptr;
            if (factory->EnumAdapters1(i, &adapter) == DXGI_ERROR_NOT_FOUND || !adapter) {
                break;
            }
            DXGI_ADAPTER_DESC1 desc{};
            if (SUCCEEDED(adapter->GetDesc1(&desc))) {
                const quint64 luid = (static_cast<quint64>(static_cast<quint32>(desc.AdapterLuid.HighPart)) << 32)
                                     | static_cast<quint64>(desc.AdapterLuid.LowPart);
                if ((desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) == 0 && !seenLuids.contains(luid)) {
                    const QString name = QString::fromWCharArray(desc.Description).trimmed();
                    if (!name.isEmpty() && !names.contains(name, Qt::CaseInsensitive)) {
                        seenLuids.append(luid);
                        names.append(name);
                    }
                }
            }
            adapter->Release();
        }
        factory->Release();
    }
#endif
    return names;
}

QPixmap extractWindowIcon(quintptr hwndVal, int logicalSizePx, qreal dpr)
{
    if (hwndVal == 0 || logicalSizePx <= 0) {
        return {};
    }
#ifdef _WIN32
    auto *hwnd = reinterpret_cast<HWND>(hwndVal);
    if (!IsWindow(hwnd)) {
        return {};
    }
    const qreal scale = qMax<qreal>(1.0, dpr);
    const int physPx = qMax(1, qRound(logicalSizePx * scale));
    const bool wantLarge = (physPx > 20);

    HICON hicon = nullptr;
    bool owned = false;
    DWORD_PTR res = 0;
    auto queryMsg = [&](WPARAM kind) {
        if (!hicon && SendMessageTimeoutW(hwnd, WM_GETICON, kind, 0, SMTO_ABORTIFHUNG, 50, &res) && res) {
            hicon = reinterpret_cast<HICON>(res);
        }
    };
    if (wantLarge) {
        queryMsg(ICON_BIG);
        if (!hicon) {
            hicon = reinterpret_cast<HICON>(GetClassLongPtrW(hwnd, GCLP_HICON));
        }
        queryMsg(ICON_SMALL2);
        queryMsg(ICON_SMALL);
        if (!hicon) {
            hicon = reinterpret_cast<HICON>(GetClassLongPtrW(hwnd, GCLP_HICONSM));
        }
    } else {
        queryMsg(ICON_SMALL2);
        queryMsg(ICON_SMALL);
        if (!hicon) {
            hicon = reinterpret_cast<HICON>(GetClassLongPtrW(hwnd, GCLP_HICONSM));
        }
        queryMsg(ICON_BIG);
        if (!hicon) {
            hicon = reinterpret_cast<HICON>(GetClassLongPtrW(hwnd, GCLP_HICON));
        }
    }
    if (!hicon) {
        DWORD pid = 0;
        GetWindowThreadProcessId(hwnd, &pid);
        if (pid != 0) {
            if (HANDLE hp = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)) {
                wchar_t path[MAX_PATH * 4]{};
                DWORD len = static_cast<DWORD>(std::size(path));
                if (QueryFullProcessImageNameW(hp, 0, path, &len) && len > 0) {
                    SHFILEINFOW sfi{};
                    const UINT flags = SHGFI_ICON | (wantLarge ? SHGFI_LARGEICON : SHGFI_SMALLICON);
                    if (SHGetFileInfoW(path, 0, &sfi, sizeof(sfi), flags) && sfi.hIcon) {
                        hicon = sfi.hIcon;
                        owned = true;
                    }
                }
                CloseHandle(hp);
            }
        }
    }
    if (!hicon) {
        return {};
    }
    const QImage img = QImage::fromHICON(hicon);
    if (owned) {
        DestroyIcon(hicon);
    }
    if (!img.isNull()) {
        QPixmap pm = QPixmap::fromImage(img.scaled(physPx, physPx, Qt::KeepAspectRatio, Qt::SmoothTransformation));
        pm.setDevicePixelRatio(scale);
        return pm;
    }
#else
    Q_UNUSED(dpr)
#endif
    return {};
}

void applyWindows11RoundedCorners(QWidget *widget, bool withBorder)
{
    if (!widget) {
        return;
    }
#ifdef _WIN32
    if (auto *hwnd = reinterpret_cast<HWND>(widget->winId())) {
        // DWM_WINDOW_CORNER_PREFERENCE::DWMWCP_ROUND == 2
        const DWORD preference = 2;
        DwmSetWindowAttribute(hwnd, DWMWA_WINDOW_CORNER_PREFERENCE, &preference, sizeof(preference));
        if (withBorder) {
            const COLORREF borderColor = RGB(0x3a, 0x48, 0x5c);
            DwmSetWindowAttribute(hwnd, DWMWA_BORDER_COLOR, &borderColor, sizeof(borderColor));
        } else {
            // DWMWA_COLOR_NONE == 0xFFFFFFFE
            const COLORREF noBorder = 0xFFFFFFFEu;
            DwmSetWindowAttribute(hwnd, DWMWA_BORDER_COLOR, &noBorder, sizeof(noBorder));
        }
        // Extending 1px into the bottom frame enables native Windows 11 drop shadow
        // on frameless windows without introducing a visible caption bar.
        const MARGINS margins{0, 0, 0, 1};
        DwmExtendFrameIntoClientArea(hwnd, &margins);
    }
#else
    Q_UNUSED(withBorder)
#endif
}

bool isWindowAlwaysOnTop(const QWidget *widget)
{
    if (!widget) {
        return false;
    }
#ifdef _WIN32
    if (auto *hwnd = reinterpret_cast<HWND>(widget->effectiveWinId())) {
        return (GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0;
    }
#endif
    return (widget->windowFlags() & Qt::WindowStaysOnTopHint) != 0;
}

void setWindowAlwaysOnTop(QWidget *widget, bool alwaysOnTop)
{
    if (!widget) {
        return;
    }
#ifdef _WIN32
    if (auto *hwnd = reinterpret_cast<HWND>(widget->winId())) {
        SetWindowPos(hwnd, alwaysOnTop ? HWND_TOPMOST : HWND_NOTOPMOST,
                     0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }
#else
    widget->setWindowFlag(Qt::WindowStaysOnTopHint, alwaysOnTop);
#endif
}

void setWindowClickThrough(QWidget *widget, bool clickThrough)
{
    if (!widget) {
        return;
    }
#ifdef _WIN32
    if (auto *hwnd = reinterpret_cast<HWND>(widget->winId())) {
        LONG_PTR ex = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
        if (clickThrough) {
            ex |= (WS_EX_TRANSPARENT | WS_EX_NOACTIVATE);
        } else {
            ex &= ~static_cast<LONG_PTR>(WS_EX_TRANSPARENT | WS_EX_NOACTIVATE);
        }
        SetWindowLongPtrW(hwnd, GWL_EXSTYLE, ex);
        SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    }
#else
    widget->setWindowFlag(Qt::WindowTransparentForInput, clickThrough);
#endif
}

void setWindowExcludeFromCapture(QWidget *widget, bool exclude)
{
    if (!widget) {
        return;
    }
#ifdef _WIN32
    if (auto *hwnd = reinterpret_cast<HWND>(widget->winId())) {
        SetWindowDisplayAffinity(hwnd, exclude ? WDA_EXCLUDEFROMCAPTURE : WDA_NONE);
    }
#else
    Q_UNUSED(exclude)
#endif
}

void openFolderInExplorer(const QString &path)
{
    if (path.isEmpty()) {
        return;
    }
    QDir dir(path);
    if (!dir.exists()) {
        dir.mkpath(QStringLiteral("."));
    }
    QDesktopServices::openUrl(QUrl::fromLocalFile(dir.absolutePath()));
}

void revealFileInExplorer(const QString &filePath)
{
    if (filePath.isEmpty()) {
        return;
    }
    const QFileInfo fi(filePath);
#ifdef _WIN32
    if (fi.exists()) {
        const QString arg = QStringLiteral("/select,\"%1\"").arg(QDir::toNativeSeparators(fi.absoluteFilePath()));
        ShellExecuteW(nullptr, L"open", L"explorer.exe", arg.toStdWString().c_str(), nullptr, SW_SHOWNORMAL);
        return;
    }
#endif
    openFolderInExplorer(fi.absolutePath());
}

void editFileWithShell(const QString &filePath)
{
    if (filePath.isEmpty()) {
        return;
    }
    const QFileInfo fi(filePath);
    if (!fi.exists()) {
        return;
    }
#ifdef _WIN32
    const std::wstring pathW = QDir::toNativeSeparators(fi.absoluteFilePath()).toStdWString();
    const HINSTANCE res = ShellExecuteW(nullptr, L"edit", pathW.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    if (reinterpret_cast<INT_PTR>(res) > 32) {
        return;
    }
#endif
    QDesktopServices::openUrl(QUrl::fromLocalFile(fi.absoluteFilePath()));
}

bool renameFileExclusive(const QString &oldPath, const QString &newPath, QString *errorMessage)
{
    if (oldPath.isEmpty() || newPath.isEmpty()) {
        if (errorMessage) {
            *errorMessage = QCoreApplication::translate("Obscam", "The file path is empty.");
        }
        return false;
    }
    const QString oldNative = QDir::toNativeSeparators(QFileInfo(oldPath).absoluteFilePath());
    const QString newNative = QDir::toNativeSeparators(QFileInfo(newPath).absoluteFilePath());
    if (QString::compare(oldNative, newNative, Qt::CaseSensitive) == 0) {
        return true;
    }
#ifdef _WIN32
    const std::wstring oldW = oldNative.toStdWString();
    const std::wstring newW = newNative.toStdWString();
    if (MoveFileExW(oldW.c_str(), newW.c_str(), 0) != FALSE) {
        return true;
    }
    const DWORD err = GetLastError();
    if (errorMessage) {
        if (err == ERROR_ALREADY_EXISTS || err == ERROR_FILE_EXISTS) {
            *errorMessage = QCoreApplication::translate("Obscam", "Cannot create a file when that file already exists.");
        } else if (err == ERROR_SHARING_VIOLATION || err == ERROR_LOCK_VIOLATION) {
            *errorMessage = QCoreApplication::translate("Obscam", "The file is currently in use by another program.");
        } else if (err == ERROR_ACCESS_DENIED) {
            *errorMessage = QCoreApplication::translate("Obscam", "Access is denied.");
        } else if (err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND) {
            *errorMessage = QCoreApplication::translate("Obscam", "The original file could not be found.");
        } else if (err == ERROR_INVALID_NAME || err == ERROR_BAD_PATHNAME) {
            *errorMessage = QCoreApplication::translate("Obscam", "The file name is invalid.");
        } else {
            *errorMessage = QCoreApplication::translate("Obscam", "Unable to rename file (Windows error %1).")
                                .arg(static_cast<unsigned long>(err));
        }
    }
    return false;
#else
    if (QFileInfo::exists(newNative)) {
        if (errorMessage) {
            *errorMessage = QCoreApplication::translate("Obscam", "Cannot create a file when that file already exists.");
        }
        return false;
    }
    QFile f(oldNative);
    if (f.rename(newNative)) {
        return true;
    }
    if (errorMessage) {
        *errorMessage = f.errorString();
    }
    return false;
#endif
}

bool moveFileToRecycleBin(const QString &filePath, QString *errorMessage)
{
    if (filePath.isEmpty()) {
        return false;
    }
    QFile f(filePath);
    if (!f.exists()) {
        return true;
    }
    if (f.moveToTrash()) {
        return true;
    }
    if (errorMessage) {
        *errorMessage = f.errorString().isEmpty()
                            ? QCoreApplication::translate("Obscam", "Unable to move file to the Recycle Bin.")
                            : f.errorString();
    }
    return false;
}

QString formatByteSize(qint64 bytes)
{
    if (bytes < 0) {
        return QStringLiteral("0.0KB");
    }
    const double kb = static_cast<double>(bytes) / 1024.0;
    if (kb < 1024.0) {
        return QString::number(kb, 'f', 1) + QStringLiteral("KB");
    }
    const double mb = kb / 1024.0;
    if (mb < 1024.0) {
        return QString::number(mb, 'f', 1) + QStringLiteral("MB");
    }
    const double gb = mb / 1024.0;
    return QString::number(gb, 'f', 1) + QStringLiteral("GB");
}

QString formatDurationHms(qint64 milliseconds)
{
    const qint64 totalSec = qMax<qint64>(0, milliseconds / 1000);
    const qint64 h = totalSec / 3600;
    const qint64 m = (totalSec % 3600) / 60;
    const qint64 s = totalSec % 60;
    return QStringLiteral("%1:%2:%3")
        .arg(h, 2, 10, QLatin1Char('0'))
        .arg(m, 2, 10, QLatin1Char('0'))
        .arg(s, 2, 10, QLatin1Char('0'));
}

} // namespace obscam::platform
