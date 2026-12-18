#pragma once

#include "core/AppTypes.h"

#include <QIcon>
#include <QObject>
#include <QString>
#include <QSystemTrayIcon>
#include <memory>

class QAction;
class QMenu;

namespace obscam::platform {

// Manages the recording status icon, context menu and optional balloon
// messages in the Windows notification area.
class TrayController final : public QObject {
    Q_OBJECT

public:
    explicit TrayController(QObject *parent = nullptr);
    ~TrayController() override;

    bool isAvailable() const { return QSystemTrayIcon::isSystemTrayAvailable(); }
    void show();
    void hide();

    void updateState(RecorderPhase phase, bool targetReady, bool windowVisible, const QString &statusHint = {});
    void showBalloon(const QString &title, const QString &message, bool suppressed);

signals:
    void toggleShowRequested();
    void startStopRequested();
    void pauseResumeRequested();
    void captureImageRequested();
    void scheduleRequested();
    void autoCompleteRequested();
    void recoveryRequested();
    void openOutputFolderRequested();
    void exitRequested();

private:
    QSystemTrayIcon *m_tray = nullptr;
    std::unique_ptr<QMenu> m_menu;
    QIcon m_idleIcon;
    QIcon m_recIcon;
    QIcon m_pauseIcon;

    QAction *m_showAct = nullptr;
    QAction *m_recAct = nullptr;
    QAction *m_pauseAct = nullptr;
    QAction *m_captureAct = nullptr;
    RecorderPhase m_lastPhase = RecorderPhase::Error;
};

} // namespace obscam::platform
