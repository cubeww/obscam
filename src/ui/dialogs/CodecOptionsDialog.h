#pragma once

#include "core/Settings.h"

#include <QDialog>
#include <QStringList>

class QComboBox;
class QPushButton;
class QRadioButton;
class QStackedWidget;
class QVBoxLayout;
class QWidget;

namespace obscam::ui {

class ObsPropertiesWidget;

// Dual-layer codec tuning dialog supporting both Bandicam-style Simple options
// and dynamic native libobs encoder properties (obs_get_encoder_properties).
class CodecOptionsDialog final : public QDialog {
    Q_OBJECT

public:
    CodecOptionsDialog(const VideoCodecProfile &profile,
                       const QStringList &gpuAdapters,
                       double fps = 30.0,
                       bool allowObsNative = true,
                       QWidget *centerOver = nullptr);

    const VideoCodecProfile &resultProfile() const { return m_draft; }

private:
    void ensureObsPageBuilt();
    void applyModeLayout(bool obsMode, bool initial);
    VideoCodecProfile buildSimpleSeed() const;

    VideoCodecProfile m_draft;
    double m_fps = 30.0;
    bool m_isNativeObs = false;
    bool m_allowObsNative = false;

    QRadioButton *m_simpleModeRadio = nullptr;
    QRadioButton *m_obsModeRadio = nullptr;
    QStackedWidget *m_stack = nullptr;
    QWidget *m_simplePage = nullptr;
    QWidget *m_obsPage = nullptr;
    QVBoxLayout *m_obsHostLayout = nullptr;
    ObsPropertiesWidget *m_obsWidget = nullptr;

    QRadioButton *m_vbrRadio = nullptr;
    QRadioButton *m_cbrRadio = nullptr;
    QComboBox *m_gpuCombo = nullptr;
    QRadioButton *m_optFaster = nullptr;
    QRadioButton *m_optBalanced = nullptr;
    QRadioButton *m_optSmaller = nullptr;
    QComboBox *m_keyframeCombo = nullptr;
    QComboBox *m_colorCombo = nullptr;
    QComboBox *m_advColorCombo = nullptr;
    QComboBox *m_fourccCombo = nullptr;
    QPushButton *m_resetObsBtn = nullptr;
    bool m_syncingColor = false;
};

} // namespace obscam::ui
