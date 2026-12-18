#pragma once

#include "core/Settings.h"

#include <QDialog>
#include <QSize>

class QCheckBox;
class QComboBox;
class QGroupBox;
class QLineEdit;
class QListWidget;
class QPushButton;
class QSlider;
class QSpinBox;
class QTabWidget;

namespace obscam {
class ObsEngine;
}

namespace obscam::ui {

class HotkeyField;
class MousePreviewWidget;
class TextListPreviewWidget;

// Native light Windows property sheet for Recording settings (499x541, B073-B106).
// Operates on an isolated Settings draft; Cancel/Esc rolls back all tabs atomically.
// Construct with parent=nullptr to avoid inheriting MainWindow's dark QSS.
class RecordingSettingsDialog final : public QDialog {
    Q_OBJECT

public:
    enum TabIndex {
        TabSound = 0,
        TabWebcam = 1,
        TabMouse = 2,
        TabKeystroke = 3,
        TabLogo = 4,
        TabText = 5,
        TabOptions = 6,
    };

    explicit RecordingSettingsDialog(const Settings &current, bool audioOnly, int initialTab = -1,
                                     QWidget *centerOver = nullptr, ObsEngine *obsEngine = nullptr,
                                     const QSize &videoSize = QSize(1920, 1080));

    const Settings &resultSettings() const { return m_draft; }

private:
    QWidget *buildSoundTab(bool audioOnly);
    QWidget *buildWebcamTab();
    QWidget *buildMouseTab();
    QWidget *buildKeystrokeTab();
    QWidget *buildLogoTab();
    QWidget *buildTextTab();
    QWidget *buildOptionsTab();
    void openDeviceVolumeDialog(const QString &title, int *volumePct, bool *mono);
    void refreshSoundEnabledStates();
    void refreshWebcamEnabledStates();
    void refreshMouseEnabledStates();
    void refreshTextList();
    void refreshOptionsEnabledStates();

    Settings m_draft;
    ObsEngine *m_obs = nullptr;
    QSize m_videoSize{1920, 1080};
    QTabWidget *m_tabs = nullptr;

    // Sound controls
    QCheckBox *m_recordSoundCheck = nullptr;
    QCheckBox *m_saveSidecarCheck = nullptr;
    QComboBox *m_sidecarFormatCombo = nullptr;
    QComboBox *m_speakerCombo = nullptr;
    QComboBox *m_micCombo = nullptr;
    QComboBox *m_secondaryCombo = nullptr;
    QCheckBox *m_mixCheck = nullptr;
    QCheckBox *m_pttCheck = nullptr;
    QComboBox *m_pttModeCombo = nullptr;
    HotkeyField *m_pttKeyField = nullptr;
    QWidget *m_soundBody = nullptr;
    QWidget *m_speakerSetBtn = nullptr;
    QWidget *m_micSetBtn = nullptr;
    QWidget *m_secondarySetBtn = nullptr;
    bool m_audioOnly = false;

    // Webcam controls
    QCheckBox *m_addWebcamCheck = nullptr;
    QCheckBox *m_saveWebcamMp4Check = nullptr;
    QCheckBox *m_webcamPreviewCheck = nullptr;
    QCheckBox *m_webcamPreviewKeyCheck = nullptr;
    HotkeyField *m_webcamPreviewKeyField = nullptr;

    // Mouse controls
    QCheckBox *m_showCursorCheck = nullptr;
    QComboBox *m_cursorSizeCombo = nullptr;
    QCheckBox *m_clickFxCheck = nullptr;
    QComboBox *m_clickSizeCombo = nullptr;
    QPushButton *m_leftClickColorBtn = nullptr;
    QPushButton *m_rightClickColorBtn = nullptr;
    QCheckBox *m_highlightCheck = nullptr;
    QComboBox *m_highlightSizeCombo = nullptr;
    QPushButton *m_highlightColorBtn = nullptr;
    QSpinBox *m_highlightOpacitySpin = nullptr;
    QSlider *m_highlightOpacitySlider = nullptr;
    MousePreviewWidget *m_mousePreview = nullptr;

    // Logo controls
    QCheckBox *m_addLogoCheck = nullptr;
    QGroupBox *m_logoBox = nullptr;
    QLineEdit *m_logoPathEdit = nullptr;

    // Text controls
    QCheckBox *m_addTextCheck = nullptr;
    QListWidget *m_textList = nullptr;
    QPushButton *m_textAddBtn = nullptr;
    QPushButton *m_textEditBtn = nullptr;
    QPushButton *m_textDelBtn = nullptr;
    QPushButton *m_textUpBtn = nullptr;
    QPushButton *m_textDownBtn = nullptr;
    TextListPreviewWidget *m_textPreview = nullptr;
    bool m_syncingText = false;

    // Options controls
    QComboBox *m_priorityCombo = nullptr;
    QCheckBox *m_eventSoundsCheck = nullptr;
    QCheckBox *m_openPlayerCheck = nullptr;
    QCheckBox *m_enhancedCheck = nullptr;
    QComboBox *m_methodCombo = nullptr;
    QCheckBox *m_excludeCheck = nullptr;
    QCheckBox *m_hideMainCheck = nullptr;
    QCheckBox *m_countdownCheck = nullptr;
    QComboBox *m_countdownCombo = nullptr;
    QCheckBox *m_autoPauseCheck = nullptr;
    QComboBox *m_autoPauseCombo = nullptr;
    QCheckBox *m_skipUnchangedCheck = nullptr;

    static int s_lastTabIndex;
};

} // namespace obscam::ui
