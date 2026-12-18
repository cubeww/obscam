#include "ui/dialogs/AutoCompleteDialog.h"

#include "platform/SystemPower.h"
#include "platform/WindowUtils.h"
#include "ui/dialogs/ThresholdDialogs.h"

#include <QButtonGroup>
#include <QCheckBox>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QPushButton>
#include <QRadioButton>
#include <QSpinBox>
#include <QVBoxLayout>
#include <QWindow>

namespace obscam::ui {

QString AutoCompleteDialog::formatHms(int totalSeconds)
{
    const int s = qMax(1, totalSeconds);
    return QStringLiteral("%1:%2:%3")
        .arg(s / 3600, 2, 10, QLatin1Char('0'))
        .arg((s % 3600) / 60, 2, 10, QLatin1Char('0'))
        .arg(s % 60, 2, 10, QLatin1Char('0'));
}

AutoCompleteDialog::AutoCompleteDialog(const AutoCompleteSettings &current, QWidget *parent)
    : QDialog(nullptr)
    , m_draft(current)
{
    setWindowTitle(QStringLiteral("Auto Complete Recording"));
    setWindowIcon(QIcon(QStringLiteral(":/icons/obscam.svg")));
    setWindowModality(Qt::ApplicationModal);
    setWindowFlags(windowFlags() & ~Qt::WindowContextHelpButtonHint);
    if (parent && platform::isWindowAlwaysOnTop(parent)) {
        setWindowFlag(Qt::WindowStaysOnTopHint, true);
    }
    setFixedSize(422, 392);

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(12, 10, 12, 12);
    root->setSpacing(12);

    // Top group: Auto Complete Recording condition
    auto *condBox = new QGroupBox(QStringLiteral("Auto Complete Recording"), this);
    auto *cg = new QGridLayout(condBox);
    cg->setContentsMargins(14, 14, 14, 12);
    cg->setHorizontalSpacing(8);
    cg->setVerticalSpacing(8);
    cg->setColumnStretch(0, 1);

    auto *modeGrp = new QButtonGroup(condBox);
    m_disableRadio = new QRadioButton(QStringLiteral("Disable"), condBox);
    m_timeRadio = new QRadioButton(QStringLiteral("By recording time"), condBox);
    m_sizeRadio = new QRadioButton(QStringLiteral("By recorded file size"), condBox);
    m_silenceRadio = new QRadioButton(QStringLiteral("By silent duration (sec)"), condBox);
    modeGrp->addButton(m_disableRadio, 0);
    modeGrp->addButton(m_timeRadio, 1);
    modeGrp->addButton(m_sizeRadio, 2);
    modeGrp->addButton(m_silenceRadio, 3);

    cg->addWidget(m_disableRadio, 0, 0, 1, 3);

    cg->addWidget(m_timeRadio, 1, 0);
    m_timeMaxLbl = new QLabel(QStringLiteral("Max"), condBox);
    m_timeMaxLbl->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    cg->addWidget(m_timeMaxLbl, 1, 1);
    m_timeBtn = new QPushButton(condBox);
    m_timeBtn->setFixedSize(96, 26);
    m_timeBtn->setStyleSheet(QStringLiteral("QPushButton { text-align: right; padding-right: 8px; }"));
    connect(m_timeBtn, &QPushButton::clicked, this, [this]() {
        MaxTimeDialog dlg(m_draft.maxSeconds, this);
        if (dlg.exec() == QDialog::Accepted) {
            m_draft.maxSeconds = dlg.totalSeconds();
            refreshDisplay();
        }
    });
    cg->addWidget(m_timeBtn, 1, 2);

    cg->addWidget(m_sizeRadio, 2, 0);
    m_sizeMaxLbl = new QLabel(QStringLiteral("Max"), condBox);
    m_sizeMaxLbl->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    cg->addWidget(m_sizeMaxLbl, 2, 1);
    m_sizeBtn = new QPushButton(condBox);
    m_sizeBtn->setFixedSize(96, 26);
    m_sizeBtn->setStyleSheet(QStringLiteral("QPushButton { text-align: right; padding-right: 8px; }"));
    connect(m_sizeBtn, &QPushButton::clicked, this, [this]() {
        MaxFileSizeDialog dlg(m_draft.maxSizeValue, m_draft.maxSizeUnit, this);
        if (dlg.exec() == QDialog::Accepted) {
            m_draft.maxSizeValue = dlg.value();
            m_draft.maxSizeUnit = dlg.unit();
            refreshDisplay();
        }
    });
    cg->addWidget(m_sizeBtn, 2, 2);

    cg->addWidget(m_silenceRadio, 3, 0, 1, 2);
    m_silenceSpin = new QSpinBox(condBox);
    m_silenceSpin->setRange(1, 86400);
    m_silenceSpin->setValue(qBound(1, m_draft.maxSilenceSeconds, 86400));
    m_silenceSpin->setFixedSize(96, 26);
    m_silenceSpin->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    connect(m_silenceSpin, &QSpinBox::valueChanged, this, [this](int v) {
        m_draft.maxSilenceSeconds = v;
    });
    cg->addWidget(m_silenceSpin, 3, 2);

    m_silenceWarnCheck = new QCheckBox(QStringLiteral("Show a silent pop-up before stopping recording"), condBox);
    m_silenceWarnCheck->setChecked(m_draft.warnBeforeSilenceStop);
    connect(m_silenceWarnCheck, &QCheckBox::toggled, this, [this](bool on) {
        m_draft.warnBeforeSilenceStop = on;
    });
    auto *warnWrap = new QHBoxLayout();
    warnWrap->setContentsMargins(20, 0, 0, 0);
    warnWrap->addWidget(m_silenceWarnCheck);
    cg->addLayout(warnWrap, 4, 0, 1, 3);
    root->addWidget(condBox);

    // Bottom group: After Recording
    m_afterBox = new QGroupBox(QStringLiteral("After Recording"), this);
    auto *al = new QVBoxLayout(m_afterBox);
    al->setContentsMargins(14, 14, 14, 12);
    al->setSpacing(6);

    auto *actGrp = new QButtonGroup(m_afterBox);
    m_actNothing = new QRadioButton(QStringLiteral("Do nothing"), m_afterBox);
    m_actNew = new QRadioButton(QStringLiteral("Start new recording"), m_afterBox);
    m_actExit = new QRadioButton(QStringLiteral("Stop recording and exit Obscam"), m_afterBox);
    m_actShutdown = new QRadioButton(QStringLiteral("Shutdown your computer"), m_afterBox);
    m_actHibernate = new QRadioButton(QStringLiteral("Hibernate your computer"), m_afterBox);
    actGrp->addButton(m_actNothing, 0);
    actGrp->addButton(m_actNew, 1);
    actGrp->addButton(m_actExit, 2);
    actGrp->addButton(m_actShutdown, 3);
    actGrp->addButton(m_actHibernate, 4);
    for (QRadioButton *r : {m_actNothing, m_actNew, m_actExit, m_actShutdown, m_actHibernate}) {
        al->addWidget(r);
    }
    if (!platform::SystemPower::canHibernate()) {
        m_actHibernate->setToolTip(QStringLiteral("Hibernation is disabled on this Windows system."));
    }
    root->addWidget(m_afterBox, 1);

    // Buttons
    auto *btnRow = new QHBoxLayout();
    btnRow->addStretch();
    auto *okBtn = new QPushButton(QStringLiteral("OK"), this);
    okBtn->setFixedSize(88, 28);
    okBtn->setDefault(true);
    connect(okBtn, &QPushButton::clicked, this, &QDialog::accept);
    auto *cancelBtn = new QPushButton(QStringLiteral("Cancel"), this);
    cancelBtn->setFixedSize(88, 28);
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);
    btnRow->addWidget(okBtn);
    btnRow->addSpacing(8);
    btnRow->addWidget(cancelBtn);
    root->addLayout(btnRow);

    // Initial selection
    switch (m_draft.mode) {
    case AutoCompleteMode::ByTime: m_timeRadio->setChecked(true); break;
    case AutoCompleteMode::ByFileSize: m_sizeRadio->setChecked(true); break;
    case AutoCompleteMode::BySilence: m_silenceRadio->setChecked(true); break;
    case AutoCompleteMode::Disabled: m_disableRadio->setChecked(true); break;
    }
    switch (m_draft.action) {
    case PostRecordAction::StartNewRecording: m_actNew->setChecked(true); break;
    case PostRecordAction::ExitApp: m_actExit->setChecked(true); break;
    case PostRecordAction::ShutDown: m_actShutdown->setChecked(true); break;
    case PostRecordAction::Hibernate: m_actHibernate->setChecked(true); break;
    case PostRecordAction::DoNothing: m_actNothing->setChecked(true); break;
    }

    connect(modeGrp, &QButtonGroup::idClicked, this, [this](int id) {
        if (id == 1) m_draft.mode = AutoCompleteMode::ByTime;
        else if (id == 2) m_draft.mode = AutoCompleteMode::ByFileSize;
        else if (id == 3) m_draft.mode = AutoCompleteMode::BySilence;
        else m_draft.mode = AutoCompleteMode::Disabled;
        refreshEnabledStates();
    });
    connect(actGrp, &QButtonGroup::idClicked, this, [this](int id) {
        if (id == 1) m_draft.action = PostRecordAction::StartNewRecording;
        else if (id == 2) m_draft.action = PostRecordAction::ExitApp;
        else if (id == 3) m_draft.action = PostRecordAction::ShutDown;
        else if (id == 4) m_draft.action = PostRecordAction::Hibernate;
        else m_draft.action = PostRecordAction::DoNothing;
    });

    refreshDisplay();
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

void AutoCompleteDialog::refreshDisplay()
{
    m_timeBtn->setText(formatHms(m_draft.maxSeconds));
    m_sizeBtn->setText(QStringLiteral("%1 %2").arg(m_draft.maxSizeValue).arg(m_draft.maxSizeUnit));
}

void AutoCompleteDialog::refreshEnabledStates()
{
    const bool isTime = m_timeRadio->isChecked();
    const bool isSize = m_sizeRadio->isChecked();
    const bool isSil = m_silenceRadio->isChecked();
    const bool active = isTime || isSize || isSil;

    m_timeMaxLbl->setEnabled(isTime);
    m_timeBtn->setEnabled(isTime);
    m_sizeMaxLbl->setEnabled(isSize);
    m_sizeBtn->setEnabled(isSize);
    m_silenceSpin->setEnabled(isSil);
    m_silenceWarnCheck->setEnabled(isSil);
    m_afterBox->setEnabled(active);
    if (active && !platform::SystemPower::canHibernate()) {
        m_actHibernate->setEnabled(false);
    }
}

} // namespace obscam::ui
