#pragma once

#include "core/Settings.h"

#include <QDialog>
#include <array>

class QCheckBox;
class QComboBox;
class QDateEdit;
class QLineEdit;
class QPushButton;
class QRadioButton;
class QTimeEdit;

namespace obscam::ui {

// Native light 503x559 Scheduled Recording editor dialog (B058-B063).
class ScheduleEditorDialog final : public QDialog {
    Q_OBJECT

public:
    ScheduleEditorDialog(const ScheduleEntry &initial, bool selectNameOnOpen, QWidget *parent = nullptr);

    const ScheduleEntry &resultEntry() const { return m_draft; }

private:
    void refreshEnabledStates();
    void refreshTargetSummary();
    void onEditRectangle();
    void onAccept();

    ScheduleEntry m_draft;

    QLineEdit *m_nameEdit = nullptr;
    QCheckBox *m_activeCheck = nullptr;
    QRadioButton *m_onceRadio = nullptr;
    QRadioButton *m_dailyRadio = nullptr;
    QRadioButton *m_weeklyRadio = nullptr;

    QDateEdit *m_startDate = nullptr;
    QTimeEdit *m_startTime = nullptr;
    QDateEdit *m_endDate = nullptr;
    QTimeEdit *m_endTime = nullptr;
    QCheckBox *m_durationCheck = nullptr;
    QTimeEdit *m_durationTime = nullptr;
    std::array<QCheckBox *, 7> m_weekdayChecks{};

    QComboBox *m_targetCombo = nullptr;
    QComboBox *m_displayCombo = nullptr;
    QPushButton *m_rectEditBtn = nullptr;
    QLineEdit *m_targetReadout = nullptr;
    QComboBox *m_afterCombo = nullptr;
};

} // namespace obscam::ui
