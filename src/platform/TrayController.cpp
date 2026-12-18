#include "platform/TrayController.h"

#include <QAction>
#include <QMenu>

namespace obscam::platform {

TrayController::TrayController(QObject *parent)
    : QObject(parent)
    , m_idleIcon(QStringLiteral(":/icons/tray-idle.svg"))
    , m_recIcon(QStringLiteral(":/icons/obscam.svg"))
    , m_pauseIcon(QStringLiteral(":/icons/tray-paused.svg"))
{
    m_menu = std::make_unique<QMenu>();
    m_showAct = m_menu->addAction(tr("Show / Hide Obscam"), this, &TrayController::toggleShowRequested);
    m_menu->setDefaultAction(m_showAct);
    m_menu->addSeparator();
    m_recAct = m_menu->addAction(tr("Start Recording"), this, &TrayController::startStopRequested);
    m_pauseAct = m_menu->addAction(tr("Pause"), this, &TrayController::pauseResumeRequested);
    m_captureAct = m_menu->addAction(tr("Capture Image"), this, &TrayController::captureImageRequested);
    m_menu->addSeparator();
    m_menu->addAction(tr("Scheduled Recording..."), this, &TrayController::scheduleRequested);
    m_menu->addAction(tr("Auto Complete Recording..."), this, &TrayController::autoCompleteRequested);
    m_menu->addAction(tr("Repair Video File..."), this, &TrayController::recoveryRequested);
    m_menu->addSeparator();
    m_menu->addAction(tr("Open Output Folder"), this, &TrayController::openOutputFolderRequested);
    m_menu->addAction(tr("Exit"), this, &TrayController::exitRequested);

    if (QSystemTrayIcon::isSystemTrayAvailable()) {
        m_tray = new QSystemTrayIcon(m_idleIcon, this);
        m_tray->setToolTip(QStringLiteral("Obscam"));
        m_tray->setContextMenu(m_menu.get());
        connect(m_tray, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason reason) {
            if (reason == QSystemTrayIcon::Trigger || reason == QSystemTrayIcon::DoubleClick) {
                emit toggleShowRequested();
            }
        });
    }
}

TrayController::~TrayController()
{
    hide();
}

void TrayController::show()
{
    if (m_tray && !m_tray->isVisible()) {
        m_tray->show();
    }
}

void TrayController::hide()
{
    if (m_tray && m_tray->isVisible()) {
        m_tray->hide();
    }
}

void TrayController::updateState(RecorderPhase phase, bool targetReady, bool windowVisible, const QString &statusHint)
{
    if (m_showAct) {
        m_showAct->setText(windowVisible ? tr("Hide to Tray") : tr("Show Obscam"));
    }

    const bool recording = (phase == RecorderPhase::Recording);
    const bool paused = (phase == RecorderPhase::Paused);
    const bool countdown = (phase == RecorderPhase::Countdown);
    const bool active = (recording || paused || countdown || phase == RecorderPhase::Starting);

    if (m_recAct) {
        if (countdown) m_recAct->setText(tr("Cancel Countdown"));
        else if (active) m_recAct->setText(tr("Stop Recording"));
        else m_recAct->setText(tr("Start Recording"));
        m_recAct->setEnabled(active || targetReady);
    }
    if (m_pauseAct) {
        m_pauseAct->setText(paused ? tr("Resume") : tr("Pause"));
        m_pauseAct->setEnabled(recording || paused);
    }
    if (m_captureAct) {
        m_captureAct->setEnabled(targetReady);
    }

    if (m_tray) {
        if (phase != m_lastPhase) {
            m_lastPhase = phase;
            if (recording) m_tray->setIcon(m_recIcon);
            else if (paused) m_tray->setIcon(m_pauseIcon);
            else m_tray->setIcon(m_idleIcon);
        }
        QString tip = QStringLiteral("Obscam");
        if (recording) tip = tr("Obscam - Recording");
        else if (paused) tip = tr("Obscam - Paused");
        else if (countdown) tip = tr("Obscam - Countdown");
        if (!statusHint.isEmpty()) {
            tip += QStringLiteral("\n") + statusHint;
        }
        m_tray->setToolTip(tip);
    }
}

void TrayController::showBalloon(const QString &title, const QString &message, bool suppressed)
{
    if (suppressed || !m_tray || !m_tray->isVisible() || !m_tray->supportsMessages()) {
        return;
    }
    m_tray->showMessage(title, message, m_tray->icon(), 3000);
}

} // namespace obscam::platform
