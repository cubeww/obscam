#include "ui/dialogs/TimerWaitingDialog.h"

#include <QCloseEvent>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>
#include <QtMath>

namespace obscam::ui {

QString TimerWaitingDialog::formatHms(qint64 seconds)
{
    const qint64 s = qMax<qint64>(0, seconds);
    return QStringLiteral("%1:%2:%3")
        .arg(s / 3600, 2, 10, QLatin1Char('0'))
        .arg((s % 3600) / 60, 2, 10, QLatin1Char('0'))
        .arg(s % 60, 2, 10, QLatin1Char('0'));
}

TimerWaitingDialog::TimerWaitingDialog(const QDateTime &startAt, bool minimizeToTray, QWidget *parent)
    : QDialog(parent)
    , m_armedAt(QDateTime::currentDateTime())
    , m_targetAt(startAt)
    , m_minimizeToTray(minimizeToTray)
{
    setWindowTitle(QStringLiteral("Timer Recording - Waiting to start"));
    setWindowIcon(QIcon(QStringLiteral(":/icons/obscam.svg")));
    setWindowFlags(Qt::Dialog | Qt::WindowTitleHint | Qt::WindowCloseButtonHint);
    setWindowModality(Qt::NonModal);
    setFixedSize(406, 172);

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(16, 14, 16, 12);
    root->setSpacing(10);

    auto *info = new QLabel(
        QStringLiteral("Waiting to start recording at %1.")
            .arg(m_targetAt.toString(QStringLiteral("yyyy/MM/dd HH:mm:ss"))),
        this);
    root->addWidget(info);

    m_bar = new QProgressBar(this);
    m_bar->setRange(0, 1000);
    m_bar->setValue(0);
    m_bar->setTextVisible(false);
    m_bar->setFixedHeight(20);
    m_bar->setStyleSheet(QStringLiteral(
        "QProgressBar { border: 1px solid #bdbdbd; background: #e6e6e6; }"
        "QProgressBar::chunk { background: #06b025; }"));
    root->addWidget(m_bar);

    m_elapsedLbl = new QLabel(this);
    m_elapsedLbl->setAlignment(Qt::AlignCenter);
    m_remainingLbl = new QLabel(this);
    m_remainingLbl->setAlignment(Qt::AlignCenter);
    root->addWidget(m_elapsedLbl);
    root->addWidget(m_remainingLbl);

    auto *row = new QHBoxLayout();
    row->addStretch();
    auto *cancelBtn = new QPushButton(QStringLiteral("Cancel"), this);
    cancelBtn->setFixedSize(86, 27);
    cancelBtn->setDefault(true);
    connect(cancelBtn, &QPushButton::clicked, this, [this]() {
        if (!m_finished) {
            m_finished = true;
            m_timer->stop();
            hide();
            emit timerCancelled();
        }
    });
    row->addWidget(cancelBtn);
    root->addLayout(row);

    m_timer = new QTimer(this);
    m_timer->setInterval(200);
    connect(m_timer, &QTimer::timeout, this, &TimerWaitingDialog::onTick);
    m_timer->start();
    onTick();
}

TimerWaitingDialog::~TimerWaitingDialog()
{
    if (m_timer) m_timer->stop();
}

void TimerWaitingDialog::onTick()
{
    if (m_finished) return;
    const QDateTime now = QDateTime::currentDateTime();
    const qint64 totalMs = qMax<qint64>(1, m_armedAt.msecsTo(m_targetAt));
    const qint64 elapsedMs = qMax<qint64>(0, m_armedAt.msecsTo(now));
    const qint64 remMs = qMax<qint64>(0, now.msecsTo(m_targetAt));

    const int pct = static_cast<int>(qBound(qint64{0}, (elapsedMs * 1000) / totalMs, qint64{1000}));
    m_bar->setValue(pct);
    m_elapsedLbl->setText(QStringLiteral("Elapsed Time:  %1").arg(formatHms(elapsedMs / 1000)));
    m_remainingLbl->setText(QStringLiteral("Remaining Time:  %1").arg(formatHms((remMs + 999) / 1000)));

    if (now >= m_targetAt) {
        m_finished = true;
        m_timer->stop();
        hide();
        emit timerExpired(m_minimizeToTray);
    }
}

void TimerWaitingDialog::closeEvent(QCloseEvent *event)
{
    if (!m_finished) {
        m_finished = true;
        if (m_timer) m_timer->stop();
        emit timerCancelled();
    }
    QDialog::closeEvent(event);
}

} // namespace obscam::ui
