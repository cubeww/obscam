#pragma once

#include <QDateTime>
#include <QDialog>

class QLabel;
class QProgressBar;
class QTimer;

namespace obscam::ui {

// Native light 406x183 waiting dialog for Timer Recording (B207-B209).
class TimerWaitingDialog final : public QDialog {
    Q_OBJECT

public:
    TimerWaitingDialog(const QDateTime &startAt, bool minimizeToTray, QWidget *parent = nullptr);
    ~TimerWaitingDialog() override;

    bool minimizeToTray() const { return m_minimizeToTray; }
    QDateTime targetTime() const { return m_targetAt; }

signals:
    void timerExpired(bool minimizeToTray);
    void timerCancelled();

protected:
    void closeEvent(QCloseEvent *event) override;

private:
    void onTick();
    static QString formatHms(qint64 seconds);

    QDateTime m_armedAt;
    QDateTime m_targetAt;
    bool m_minimizeToTray = false;
    bool m_finished = false;
    QProgressBar *m_bar = nullptr;
    QLabel *m_elapsedLbl = nullptr;
    QLabel *m_remainingLbl = nullptr;
    QTimer *m_timer = nullptr;
};

} // namespace obscam::ui
