#pragma once

#include "core/Settings.h"

#include <QDialog>

class QCheckBox;
class QGroupBox;
class QLabel;
class QPushButton;
class QRadioButton;
class QSpinBox;

namespace obscam::ui {

// Native light 422x419 Auto Complete Recording dialog (B053-B056).
class AutoCompleteDialog final : public QDialog {
    Q_OBJECT

public:
    explicit AutoCompleteDialog(const AutoCompleteSettings &current, QWidget *parent = nullptr);

    const AutoCompleteSettings &resultSettings() const { return m_draft; }

private:
    void refreshDisplay();
    void refreshEnabledStates();
    static QString formatHms(int totalSeconds);

    AutoCompleteSettings m_draft;
    QRadioButton *m_disableRadio = nullptr;
    QRadioButton *m_timeRadio = nullptr;
    QRadioButton *m_sizeRadio = nullptr;
    QRadioButton *m_silenceRadio = nullptr;
    QLabel *m_timeMaxLbl = nullptr;
    QLabel *m_sizeMaxLbl = nullptr;
    QPushButton *m_timeBtn = nullptr;
    QPushButton *m_sizeBtn = nullptr;
    QSpinBox *m_silenceSpin = nullptr;
    QCheckBox *m_silenceWarnCheck = nullptr;

    QGroupBox *m_afterBox = nullptr;
    QRadioButton *m_actNothing = nullptr;
    QRadioButton *m_actNew = nullptr;
    QRadioButton *m_actExit = nullptr;
    QRadioButton *m_actShutdown = nullptr;
    QRadioButton *m_actHibernate = nullptr;
};

} // namespace obscam::ui
