#pragma once

#include <QDialog>

class QRadioButton;

namespace obscam::ui {

// Native light FPS Settings dialog (VFR vs Prefer CFR, B110).
class FpsModeDialog final : public QDialog {
    Q_OBJECT

public:
    explicit FpsModeDialog(bool preferCfr, QWidget *centerOver = nullptr);

    bool preferCfr() const { return m_preferCfr; }

private:
    bool m_preferCfr = true;
    QRadioButton *m_vfrRadio = nullptr;
    QRadioButton *m_cfrRadio = nullptr;
};

} // namespace obscam::ui
