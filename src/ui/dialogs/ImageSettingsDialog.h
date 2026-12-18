#pragma once

#include "core/Settings.h"

#include <QDialog>
#include <array>

class QCheckBox;
class QGroupBox;
class QLineEdit;
class QRadioButton;
class QSpinBox;

namespace obscam::ui {

// Native light Image capture settings dialog (single Logo tab, B071).
class ImageSettingsDialog final : public QDialog {
    Q_OBJECT

public:
    explicit ImageSettingsDialog(const ImageSettings &current, QWidget *centerOver = nullptr);

    const ImageSettings &resultImageSettings() const { return m_draft; }

private:
    ImageSettings m_draft;
    QCheckBox *m_enableCheck = nullptr;
    QGroupBox *m_settingsBox = nullptr;
    QLineEdit *m_pathEdit = nullptr;
    QSpinBox *m_opacitySpin = nullptr;
    std::array<QRadioButton *, 9> m_posRadios{};
    QSpinBox *m_marginXSpin = nullptr;
    QSpinBox *m_marginYSpin = nullptr;
};

} // namespace obscam::ui
