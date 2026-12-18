#pragma once

#include "core/Settings.h"

#include <QDialog>
#include <QStringList>

class QComboBox;
class QRadioButton;

namespace obscam::ui {

// Native light codec-specific tuning dialog covering H.264/HEVC NVENC,
// H.264 (CPU), and Xvid (B118, B176, B180, B185).
class CodecOptionsDialog final : public QDialog {
    Q_OBJECT

public:
    CodecOptionsDialog(const VideoCodecProfile &profile,
                       const QStringList &gpuAdapters,
                       QWidget *centerOver = nullptr);

    const VideoCodecProfile &resultProfile() const { return m_draft; }

private:
    VideoCodecProfile m_draft;
    QRadioButton *m_vbrRadio = nullptr;
    QRadioButton *m_cbrRadio = nullptr;
    QComboBox *m_gpuCombo = nullptr;
    QRadioButton *m_optFaster = nullptr;
    QRadioButton *m_optBalanced = nullptr;
    QRadioButton *m_optSmaller = nullptr;
    QComboBox *m_keyframeCombo = nullptr;
    QComboBox *m_colorCombo = nullptr;
    QComboBox *m_fourccCombo = nullptr;
};

} // namespace obscam::ui
