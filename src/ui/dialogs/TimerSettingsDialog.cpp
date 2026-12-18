#include "ui/dialogs/TimerSettingsDialog.h"

#include "platform/WindowUtils.h"
#include "ui/dialogs/AutoCompleteDialog.h"

#include <QButtonGroup>
#include <QCheckBox>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QRadioButton>
#include <QSpinBox>
#include <QTime>
#include <QTimeEdit>
#include <QVBoxLayout>
#include <QWindow>

namespace obscam::ui {

TimerSettingsDialog::TimerSettingsDialog(const AutoCompleteSettings &autoComplete, QWidget *parent)
    : QDialog(nullptr)
    , m_autoComplete(autoComplete)
{
    m_timer.startByDelay = true;
    m_timer.delayMinutes = 30;
    m_timer.startAtTime = QTime::currentTime().addSecs(60);
    m_timer.minimizeToTray = false;

    setWindowTitle(QStringLiteral("Timer Recording"));
    setWindowIcon(QIcon(QStringLiteral(":/icons/obscam.svg")));
    setWindowModality(Qt::ApplicationModal);
    setWindowFlags(windowFlags() & ~Qt::WindowContextHelpButtonHint);
    if (parent && platform::isWindowAlwaysOnTop(parent)) {
        setWindowFlag(Qt::WindowStaysOnTopHint, true);
    }
    setFixedSize(427, 276);

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(12, 10, 12, 12);
    root->setSpacing(12);

    auto *setBox = new QGroupBox(QStringLiteral("Settings"), this);
    auto *g = new QGridLayout(setBox);
    g->setContentsMargins(14, 14, 14, 12);
    g->setHorizontalSpacing(10);
    g->setVerticalSpacing(10);
    g->setColumnMinimumWidth(0, 110);
    g->setColumnStretch(2, 1);

    auto *grp = new QButtonGroup(setBox);
    m_delayRadio = new QRadioButton(QStringLiteral("Start in"), setBox);
    m_clockRadio = new QRadioButton(QStringLiteral("Start at"), setBox);
    grp->addButton(m_delayRadio, 0);
    grp->addButton(m_clockRadio, 1);
    m_delayRadio->setChecked(true);

    m_delaySpin = new QSpinBox(setBox);
    m_delaySpin->setRange(1, 1440);
    m_delaySpin->setValue(30);
    m_delaySpin->setFixedSize(96, 26);

    m_clockEdit = new QTimeEdit(m_timer.startAtTime, setBox);
    m_clockEdit->setDisplayFormat(QStringLiteral("HH:mm:ss"));
    m_clockEdit->setFixedSize(132, 26);

    g->addWidget(m_delayRadio, 0, 0);
    g->addWidget(m_delaySpin, 0, 1);
    g->addWidget(new QLabel(QStringLiteral("minutes"), setBox), 0, 2);

    g->addWidget(m_clockRadio, 1, 0);
    g->addWidget(m_clockEdit, 1, 1, 1, 2, Qt::AlignLeft);

    m_minimizeCheck = new QCheckBox(QStringLiteral("Minimize Obscam to tray when recording starts."), setBox);
    g->addWidget(m_minimizeCheck, 2, 0, 1, 3);
    root->addWidget(setBox);

    auto *acBox = new QGroupBox(QStringLiteral("Auto Complete Recording"), this);
    auto *acl = new QHBoxLayout(acBox);
    acl->setContentsMargins(14, 14, 14, 12);
    acl->setSpacing(8);
    m_acSummary = new QLineEdit(m_autoComplete.summaryText(), acBox);
    m_acSummary->setReadOnly(true);
    m_acSummary->setFixedHeight(26);
    acl->addWidget(m_acSummary, 1);
    auto *acBtn = new QPushButton(QStringLiteral("Setting"), acBox);
    acBtn->setFixedSize(82, 26);
    connect(acBtn, &QPushButton::clicked, this, [this]() {
        AutoCompleteDialog dlg(m_autoComplete, this);
        if (dlg.exec() == QDialog::Accepted) {
            m_autoComplete = dlg.resultSettings();
            m_acSummary->setText(m_autoComplete.summaryText());
        }
    });
    acl->addWidget(acBtn);
    root->addWidget(acBox);

    auto *btnRow = new QHBoxLayout();
    btnRow->addStretch();
    auto *okBtn = new QPushButton(QStringLiteral("OK"), this);
    okBtn->setFixedSize(86, 28);
    okBtn->setDefault(true);
    connect(okBtn, &QPushButton::clicked, this, [this]() {
        m_timer.startByDelay = m_delayRadio->isChecked();
        m_timer.delayMinutes = m_delaySpin->value();
        m_timer.startAtTime = m_clockEdit->time();
        m_timer.minimizeToTray = m_minimizeCheck->isChecked();
        accept();
    });
    auto *cancelBtn = new QPushButton(QStringLiteral("Cancel"), this);
    cancelBtn->setFixedSize(86, 28);
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);
    btnRow->addWidget(okBtn);
    btnRow->addSpacing(8);
    btnRow->addWidget(cancelBtn);
    root->addLayout(btnRow);

    connect(grp, &QButtonGroup::idClicked, this, [this](int) { refreshEnabledStates(); });
    refreshEnabledStates();

    if (parent) {
        if (!windowHandle()) winId();
        if (windowHandle() && parent->windowHandle()) {
            windowHandle()->setTransientParent(parent->windowHandle());
        }
        move(parent->frameGeometry().center().x() - width() / 2,
             parent->frameGeometry().center().y() - height() / 2);
    }
}

void TimerSettingsDialog::refreshEnabledStates()
{
    const bool byDelay = m_delayRadio->isChecked();
    m_delaySpin->setEnabled(byDelay);
    m_clockEdit->setEnabled(!byDelay);
}

} // namespace obscam::ui
