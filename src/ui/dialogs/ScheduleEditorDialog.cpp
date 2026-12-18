#include "ui/dialogs/ScheduleEditorDialog.h"

#include "platform/DisplayInfo.h"
#include "platform/SystemPower.h"
#include "platform/WindowUtils.h"

#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QDateEdit>
#include <QFrame>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMessageBox>
#include <QPushButton>
#include <QRadioButton>
#include <QSpinBox>
#include <QStandardItemModel>
#include <QTimeEdit>
#include <QVBoxLayout>
#include <QWindow>

namespace obscam::ui {

ScheduleEditorDialog::ScheduleEditorDialog(const ScheduleEntry &initial, bool selectNameOnOpen, QWidget *parent)
    : QDialog(nullptr)
    , m_draft(initial)
{
    setWindowTitle(QStringLiteral("Scheduled Recording"));
    setWindowIcon(QIcon(QStringLiteral(":/icons/obscam.svg")));
    setWindowModality(Qt::ApplicationModal);
    setWindowFlags(windowFlags() & ~Qt::WindowContextHelpButtonHint);
    if (parent && platform::isWindowAlwaysOnTop(parent)) {
        setWindowFlag(Qt::WindowStaysOnTopHint, true);
    }
    setFixedSize(503, 528);

    if (!m_draft.startDateTime.isValid()) {
        m_draft.startDateTime = QDateTime::currentDateTime();
    }
    if (!m_draft.endDateTime.isValid()) {
        m_draft.endDateTime = m_draft.startDateTime.addSecs(3600);
    }

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(14, 14, 14, 12);
    root->setSpacing(12);

    // Name + Active
    auto *topGrid = new QGridLayout();
    topGrid->setHorizontalSpacing(10);
    topGrid->setVerticalSpacing(8);
    auto *nameLbl = new QLabel(QStringLiteral("Name:"), this);
    nameLbl->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    nameLbl->setFixedWidth(104);
    m_nameEdit = new QLineEdit(m_draft.name, this);
    m_nameEdit->setFixedHeight(26);
    m_activeCheck = new QCheckBox(QStringLiteral("Active"), this);
    m_activeCheck->setChecked(m_draft.active);
    topGrid->addWidget(nameLbl, 0, 0);
    topGrid->addWidget(m_nameEdit, 0, 1);
    topGrid->addWidget(m_activeCheck, 1, 1);
    root->addLayout(topGrid);

    // Scheduling group
    auto *schedBox = new QGroupBox(QStringLiteral("Scheduling"), this);
    auto *sg = new QGridLayout(schedBox);
    sg->setContentsMargins(14, 14, 14, 12);
    sg->setHorizontalSpacing(8);
    sg->setVerticalSpacing(8);
    sg->setColumnMinimumWidth(0, 96);
    sg->setColumnStretch(1, 1);
    sg->setColumnStretch(2, 1);

    auto *recRow = new QHBoxLayout();
    auto *recGrp = new QButtonGroup(schedBox);
    m_onceRadio = new QRadioButton(QStringLiteral("One time"), schedBox);
    m_dailyRadio = new QRadioButton(QStringLiteral("Daily"), schedBox);
    m_weeklyRadio = new QRadioButton(QStringLiteral("Weekly"), schedBox);
    recGrp->addButton(m_onceRadio, 0);
    recGrp->addButton(m_dailyRadio, 1);
    recGrp->addButton(m_weeklyRadio, 2);
    recRow->addWidget(m_onceRadio);
    recRow->addSpacing(24);
    recRow->addWidget(m_dailyRadio);
    recRow->addSpacing(24);
    recRow->addWidget(m_weeklyRadio);
    recRow->addStretch();
    sg->addLayout(recRow, 0, 1, 1, 2);

    const QLocale enLocale(QLocale::English, QLocale::UnitedStates);
    auto *stLbl = new QLabel(QStringLiteral("Start time:"), schedBox);
    stLbl->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    m_startDate = new QDateEdit(m_draft.startDateTime.date(), schedBox);
    m_startDate->setCalendarPopup(true);
    m_startDate->setLocale(enLocale);
    m_startDate->setFixedHeight(26);
    m_startTime = new QTimeEdit(m_draft.startDateTime.time(), schedBox);
    m_startTime->setDisplayFormat(QStringLiteral("HH:mm:ss"));
    m_startTime->setFixedHeight(26);
    sg->addWidget(stLbl, 1, 0);
    sg->addWidget(m_startDate, 1, 1);
    sg->addWidget(m_startTime, 1, 2);

    auto *etLbl = new QLabel(QStringLiteral("End time:"), schedBox);
    etLbl->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    m_endDate = new QDateEdit(m_draft.endDateTime.date(), schedBox);
    m_endDate->setCalendarPopup(true);
    m_endDate->setLocale(enLocale);
    m_endDate->setFixedHeight(26);
    m_endTime = new QTimeEdit(m_draft.endDateTime.time(), schedBox);
    m_endTime->setDisplayFormat(QStringLiteral("HH:mm:ss"));
    m_endTime->setFixedHeight(26);
    sg->addWidget(etLbl, 2, 0);
    sg->addWidget(m_endDate, 2, 1);
    sg->addWidget(m_endTime, 2, 2);

    m_durationCheck = new QCheckBox(QStringLiteral("Duration"), schedBox);
    m_durationCheck->setChecked(m_draft.useDuration);
    const int ds = qBound(1, m_draft.durationSeconds, 86399);
    m_durationTime = new QTimeEdit(QTime(ds / 3600, (ds % 3600) / 60, ds % 60), schedBox);
    m_durationTime->setDisplayFormat(QStringLiteral("HH:mm:ss"));
    m_durationTime->setFixedHeight(26);
    sg->addWidget(m_durationCheck, 3, 1);
    sg->addWidget(m_durationTime, 3, 2);

    auto *sep = new QFrame(schedBox);
    sep->setFrameShape(QFrame::HLine);
    sep->setFrameShadow(QFrame::Sunken);
    sg->addWidget(sep, 4, 1, 1, 2);

    static const char *kDays[7] = {
        "Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday",
    };
    auto *dayGrid = new QGridLayout();
    dayGrid->setHorizontalSpacing(14);
    dayGrid->setVerticalSpacing(6);
    for (int i = 0; i < 7; ++i) {
        auto *cb = new QCheckBox(QString::fromLatin1(kDays[i]), schedBox);
        cb->setMinimumHeight(20);
        cb->setChecked((m_draft.weekdayMask & (1 << i)) != 0);
        dayGrid->addWidget(cb, i / 3, i % 3);
        m_weekdayChecks[static_cast<size_t>(i)] = cb;
    }
    sg->addLayout(dayGrid, 5, 1, 1, 2);
    root->addWidget(schedBox);

    // Recording group
    auto *recBox = new QGroupBox(QStringLiteral("Recording"), this);
    auto *rg = new QGridLayout(recBox);
    rg->setContentsMargins(14, 14, 14, 12);
    rg->setHorizontalSpacing(8);
    rg->setVerticalSpacing(8);
    rg->setColumnMinimumWidth(0, 108);
    rg->setColumnStretch(1, 3);
    rg->setColumnStretch(2, 2);

    auto *tgtLbl = new QLabel(QStringLiteral("Recording Target:"), recBox);
    tgtLbl->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    m_targetCombo = new QComboBox(recBox);
    m_targetCombo->setFixedHeight(26);
    m_targetCombo->addItem(QStringLiteral("Current mode"), static_cast<int>(ScheduleTargetType::KeepCurrent));
    m_targetCombo->addItem(QStringLiteral("Fullscreen"), static_cast<int>(ScheduleTargetType::Fullscreen));
    m_targetCombo->addItem(QStringLiteral("Rectangle on a screen"), static_cast<int>(ScheduleTargetType::Rectangle));
    const int tidx = m_targetCombo->findData(static_cast<int>(m_draft.targetType));
    m_targetCombo->setCurrentIndex(tidx >= 0 ? tidx : 1);

    m_displayCombo = new QComboBox(recBox);
    m_displayCombo->setFixedHeight(26);
    const auto displays = platform::DisplayInfo::enumerate();
    if (displays.isEmpty()) {
        m_displayCombo->addItem(QStringLiteral("Display 1"), 0);
    } else {
        for (int i = 0; i < displays.size(); ++i) {
            m_displayCombo->addItem(QStringLiteral("Display %1").arg(i + 1), i);
        }
    }
    m_displayCombo->setCurrentIndex(qBound(0, m_draft.displayIndex, m_displayCombo->count() - 1));

    m_rectEditBtn = new QPushButton(QStringLiteral("Select area..."), recBox);
    m_rectEditBtn->setFixedHeight(26);
    connect(m_rectEditBtn, &QPushButton::clicked, this, &ScheduleEditorDialog::onEditRectangle);

    m_targetReadout = new QLineEdit(recBox);
    m_targetReadout->setReadOnly(true);
    m_targetReadout->setFixedHeight(26);

    auto *aftLbl = new QLabel(QStringLiteral("After recording:"), recBox);
    aftLbl->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    m_afterCombo = new QComboBox(recBox);
    m_afterCombo->setFixedHeight(26);
    m_afterCombo->addItem(QStringLiteral("(Do nothing)"), static_cast<int>(PostRecordAction::DoNothing));
    m_afterCombo->addItem(QStringLiteral("Exit Obscam"), static_cast<int>(PostRecordAction::ExitApp));
    m_afterCombo->addItem(QStringLiteral("Shutdown"), static_cast<int>(PostRecordAction::ShutDown));
    m_afterCombo->addItem(QStringLiteral("Hibernate"), static_cast<int>(PostRecordAction::Hibernate));
    if (!platform::SystemPower::canHibernate()) {
        if (auto *model = qobject_cast<QStandardItemModel *>(m_afterCombo->model())) {
            if (QStandardItem *item = model->item(3)) {
                item->setEnabled(false);
            }
        }
    }
    const int aidx = m_afterCombo->findData(static_cast<int>(m_draft.afterAction));
    m_afterCombo->setCurrentIndex(aidx >= 0 ? aidx : 0);

    rg->addWidget(tgtLbl, 0, 0);
    rg->addWidget(m_targetCombo, 0, 1);
    auto *auxStack = new QHBoxLayout();
    auxStack->setContentsMargins(0, 0, 0, 0);
    auxStack->setSpacing(0);
    auxStack->addWidget(m_displayCombo, 1);
    auxStack->addWidget(m_rectEditBtn, 1);
    rg->addLayout(auxStack, 0, 2);
    rg->addWidget(m_targetReadout, 1, 1, 1, 2);
    rg->addWidget(aftLbl, 2, 0);
    rg->addWidget(m_afterCombo, 2, 1, 1, 2);
    root->addWidget(recBox);

    root->addStretch();

    // OK / Cancel (no [Help] link per scope rules)
    auto *btnRow = new QHBoxLayout();
    btnRow->addStretch();
    auto *okBtn = new QPushButton(QStringLiteral("OK"), this);
    okBtn->setFixedSize(92, 28);
    okBtn->setDefault(true);
    connect(okBtn, &QPushButton::clicked, this, &ScheduleEditorDialog::onAccept);
    auto *cancelBtn = new QPushButton(QStringLiteral("Cancel"), this);
    cancelBtn->setFixedSize(92, 28);
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);
    btnRow->addWidget(okBtn);
    btnRow->addSpacing(8);
    btnRow->addWidget(cancelBtn);
    root->addLayout(btnRow);

    if (m_draft.recurrence == ScheduleRecurrence::Daily) m_dailyRadio->setChecked(true);
    else if (m_draft.recurrence == ScheduleRecurrence::Weekly) m_weeklyRadio->setChecked(true);
    else m_onceRadio->setChecked(true);

    connect(recGrp, &QButtonGroup::idClicked, this, [this](int) { refreshEnabledStates(); });
    connect(m_durationCheck, &QCheckBox::toggled, this, [this](bool) { refreshEnabledStates(); });
    connect(m_targetCombo, &QComboBox::currentIndexChanged, this, [this](int) {
        refreshEnabledStates();
        refreshTargetSummary();
    });
    connect(m_displayCombo, &QComboBox::currentIndexChanged, this, [this](int) {
        m_draft.displayIndex = m_displayCombo->currentData().toInt();
        refreshTargetSummary();
    });

    refreshEnabledStates();
    refreshTargetSummary();

    if (selectNameOnOpen) {
        m_nameEdit->setFocus();
        m_nameEdit->selectAll();
    }
    if (parent) {
        if (!windowHandle()) winId();
        if (windowHandle() && parent->windowHandle()) {
            windowHandle()->setTransientParent(parent->windowHandle());
        }
        move(parent->frameGeometry().center().x() - width() / 2,
             parent->frameGeometry().center().y() - height() / 2);
    }
}

void ScheduleEditorDialog::refreshEnabledStates()
{
    const bool isOnce = m_onceRadio->isChecked();
    const bool isWeekly = m_weeklyRadio->isChecked();
    const bool useDur = m_durationCheck->isChecked();

    const QString dateFmt = isOnce ? QStringLiteral("yyyy-MM-dd (ddd)") : QStringLiteral("'----'");
    m_startDate->setDisplayFormat(dateFmt);
    m_endDate->setDisplayFormat(dateFmt);
    m_startDate->setEnabled(isOnce);
    m_endDate->setEnabled(isOnce && !useDur);
    m_endTime->setEnabled(!useDur);
    m_durationTime->setEnabled(useDur);

    for (QCheckBox *cb : m_weekdayChecks) {
        cb->setEnabled(isWeekly);
    }

    const auto tgt = static_cast<ScheduleTargetType>(m_targetCombo->currentData().toInt());
    m_displayCombo->setVisible(tgt != ScheduleTargetType::Rectangle);
    m_displayCombo->setEnabled(tgt == ScheduleTargetType::Fullscreen);
    m_rectEditBtn->setVisible(tgt == ScheduleTargetType::Rectangle);
}

void ScheduleEditorDialog::refreshTargetSummary()
{
    const auto tgt = static_cast<ScheduleTargetType>(m_targetCombo->currentData().toInt());
    if (tgt == ScheduleTargetType::KeepCurrent) {
        m_targetReadout->setText(QStringLiteral("Uses whichever recording mode is active when started."));
        return;
    }
    if (tgt == ScheduleTargetType::Rectangle) {
        const QRect r = m_draft.regionRect;
        m_targetReadout->setText(QStringLiteral("%1x%2 - (%3, %4), (%5, %6)")
                                     .arg(r.width()).arg(r.height())
                                     .arg(r.left()).arg(r.top())
                                     .arg(r.left() + r.width()).arg(r.top() + r.height()));
        return;
    }
    const auto displays = platform::DisplayInfo::enumerate();
    const int idx = m_displayCombo->currentData().toInt();
    QRect r = platform::DisplayInfo::primaryDisplay().physicalRect;
    if (idx >= 0 && idx < displays.size()) {
        r = displays[idx].physicalRect;
    }
    m_targetReadout->setText(QStringLiteral("%1x%2 - (%3, %4), (%5, %6)")
                                 .arg(r.width()).arg(r.height())
                                 .arg(r.left()).arg(r.top())
                                 .arg(r.left() + r.width()).arg(r.top() + r.height()));
}

void ScheduleEditorDialog::onEditRectangle()
{
    QDialog dlg(this);
    dlg.setWindowTitle(QStringLiteral("Rectangle area"));
    dlg.setWindowFlags(dlg.windowFlags() & ~Qt::WindowContextHelpButtonHint);
    dlg.setFixedSize(290, 170);

    auto *l = new QVBoxLayout(&dlg);
    auto *g = new QGridLayout();
    auto makeSpin = [&](int lo, int hi, int val) {
        auto *s = new QSpinBox(&dlg);
        s->setRange(lo, hi);
        s->setValue(val);
        s->setFixedWidth(96);
        return s;
    };
    const QRect cur = m_draft.regionRect;
    auto *xSpin = makeSpin(-16384, 16384, cur.x());
    auto *ySpin = makeSpin(-16384, 16384, cur.y());
    auto *wSpin = makeSpin(16, 16384, cur.width());
    auto *hSpin = makeSpin(16, 16384, cur.height());
    g->addWidget(new QLabel(QStringLiteral("X:"), &dlg), 0, 0);
    g->addWidget(xSpin, 0, 1);
    g->addWidget(new QLabel(QStringLiteral("Y:"), &dlg), 0, 2);
    g->addWidget(ySpin, 0, 3);
    g->addWidget(new QLabel(QStringLiteral("Width:"), &dlg), 1, 0);
    g->addWidget(wSpin, 1, 1);
    g->addWidget(new QLabel(QStringLiteral("Height:"), &dlg), 1, 2);
    g->addWidget(hSpin, 1, 3);
    l->addLayout(g);
    l->addStretch();

    auto *row = new QHBoxLayout();
    row->addStretch();
    auto *ok = new QPushButton(QStringLiteral("OK"), &dlg);
    ok->setFixedSize(80, 26);
    ok->setDefault(true);
    connect(ok, &QPushButton::clicked, &dlg, &QDialog::accept);
    auto *cancel = new QPushButton(QStringLiteral("Cancel"), &dlg);
    cancel->setFixedSize(80, 26);
    connect(cancel, &QPushButton::clicked, &dlg, &QDialog::reject);
    row->addWidget(ok);
    row->addWidget(cancel);
    l->addLayout(row);

    if (dlg.exec() == QDialog::Accepted) {
        m_draft.regionRect = QRect(xSpin->value(), ySpin->value(), wSpin->value(), hSpin->value());
        refreshTargetSummary();
    }
}

void ScheduleEditorDialog::onAccept()
{
    const QString name = m_nameEdit->text().trimmed();
    if (name.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("Scheduled Recording"),
                             QStringLiteral("Please enter a schedule name."));
        m_nameEdit->setFocus();
        return;
    }

    ScheduleRecurrence rec = ScheduleRecurrence::OneTime;
    if (m_dailyRadio->isChecked()) rec = ScheduleRecurrence::Daily;
    else if (m_weeklyRadio->isChecked()) rec = ScheduleRecurrence::Weekly;

    int mask = 0;
    for (int i = 0; i < 7; ++i) {
        if (m_weekdayChecks[static_cast<size_t>(i)]->isChecked()) {
            mask |= (1 << i);
        }
    }
    if (rec == ScheduleRecurrence::Weekly && mask == 0) {
        QMessageBox::warning(this, QStringLiteral("Scheduled Recording"),
                             QStringLiteral("Please select at least one day of the week."));
        return;
    }

    const QDateTime startDt(m_startDate->date(), m_startTime->time());
    const QDateTime endDt(m_endDate->date(), m_endTime->time());
    const bool useDur = m_durationCheck->isChecked();
    const QTime dt = m_durationTime->time();
    const int durSec = dt.hour() * 3600 + dt.minute() * 60 + dt.second();

    if (useDur && durSec < 1) {
        QMessageBox::warning(this, QStringLiteral("Scheduled Recording"),
                             QStringLiteral("Duration must be at least 1 second."));
        return;
    }
    if (!useDur && rec == ScheduleRecurrence::OneTime && endDt <= startDt) {
        QMessageBox::warning(this, QStringLiteral("Scheduled Recording"),
                             QStringLiteral("End time must be after start time."));
        return;
    }

    m_draft.name = name;
    m_draft.active = m_activeCheck->isChecked();
    m_draft.recurrence = rec;
    m_draft.startDateTime = startDt;
    m_draft.endDateTime = useDur ? startDt.addSecs(durSec) : endDt;
    m_draft.useDuration = useDur;
    m_draft.durationSeconds = qMax(1, durSec);
    m_draft.weekdayMask = mask;
    m_draft.targetType = static_cast<ScheduleTargetType>(m_targetCombo->currentData().toInt());
    m_draft.displayIndex = m_displayCombo->currentData().toInt();
    m_draft.afterAction = static_cast<PostRecordAction>(m_afterCombo->currentData().toInt());
    accept();
}

} // namespace obscam::ui
