#pragma once

#include "core/Settings.h"

#include <QDialog>

class QCheckBox;
class QLineEdit;
class QRadioButton;
class QSpinBox;
class QTimeEdit;

namespace obscam::ui {

// Native light 427x302 Timer Recording settings dialog (B052).
class TimerSettingsDialog final : public QDialog {
    Q_OBJECT

public:
    explicit TimerSettingsDialog(const AutoCompleteSettings &autoComplete, QWidget *parent = nullptr);

    const TimerSettings &timerSettings() const { return m_timer; }
    const AutoCompleteSettings &autoCompleteSettings() const { return m_autoComplete; }

private:
    void refreshEnabledStates();

    TimerSettings m_timer;
    AutoCompleteSettings m_autoComplete;

    QRadioButton *m_delayRadio = nullptr;
    QRadioButton *m_clockRadio = nullptr;
    QSpinBox *m_delaySpin = nullptr;
    QTimeEdit *m_clockEdit = nullptr;
    QCheckBox *m_minimizeCheck = nullptr;
    QLineEdit *m_acSummary = nullptr;
};

} // namespace obscam::ui
