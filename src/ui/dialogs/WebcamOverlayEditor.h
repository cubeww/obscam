#pragma once

#include "core/Settings.h"
#include "obs/SceneGraph.h"

#include <QDialog>
#include <QVector>
#include <array>
#include <obs.h>

class QButtonGroup;
class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QRadioButton;
class QSlider;
class QStackedWidget;
class QToolButton;

namespace obscam {
class ObsEngine;
}

namespace obscam::ui {

class WebcamEditorCanvas;

// Dark 900x600 frameless modal editor for webcam overlay placement, device,
// flip/rotate, border, background blur/chroma key, and 16 unlocked shapes
// (matching B232-B242 without lock badges or bundled vendor photos).
class WebcamOverlayEditor final : public QDialog {
    Q_OBJECT

public:
    WebcamOverlayEditor(const WebcamOverlaySettings &current, ObsEngine *obsEngine, QWidget *centerOver = nullptr);
    ~WebcamOverlayEditor() override;

    const WebcamOverlaySettings &resultSettings() const { return m_draft; }

protected:
    bool nativeEvent(const QByteArray &eventType, void *message, qintptr *result) override;
    void showEvent(QShowEvent *event) override;
    void done(int r) override;

private:
    QWidget *buildBackgroundTab();
    QWidget *buildShapeTab();
    void populateDevices();
    void reloadFormats(bool matchInitial);
    void rebuildPreviewSource();
    void destroyPreviewSource();
    void syncPreviewFilter();
    void applyPreset(int presetIndex);
    void updatePresetHighlights();
    void updateShapeHighlights();
    void updateBorderSwatch();
    void updateBackgroundUiState();

    WebcamOverlaySettings m_draft;
    ObsEngine *m_obs = nullptr;
    QVector<VideoDeviceInfo> m_devices;
    QVector<VideoDeviceFormat> m_formats;

    // Preview pipeline owned strictly by this dialog (mirrors active camera when possible).
    obs_source_t *m_tempRawSource = nullptr;
    obs_source_t *m_mirrorSource = nullptr;
    obs_source_t *m_maskFilter = nullptr;
    QString m_activePreviewKey;
    QString m_activePreviewDevId;

    WebcamEditorCanvas *m_canvas = nullptr;
    std::array<QToolButton *, 6> m_presetBtns{};
    QSlider *m_sizeSlider = nullptr;
    QSlider *m_xSlider = nullptr;
    QSlider *m_ySlider = nullptr;
    QLabel *m_sizeVal = nullptr;
    QLabel *m_xVal = nullptr;
    QLabel *m_yVal = nullptr;

    QComboBox *m_deviceCombo = nullptr;
    QToolButton *m_deviceGearBtn = nullptr;
    QComboBox *m_formatCombo = nullptr;
    QComboBox *m_flipCombo = nullptr;
    QComboBox *m_rotateCombo = nullptr;
    QComboBox *m_borderCombo = nullptr;
    QPushButton *m_borderColorBtn = nullptr;

    QPushButton *m_bgTabBtn = nullptr;
    QPushButton *m_shapeTabBtn = nullptr;
    QStackedWidget *m_rightStack = nullptr;

    QButtonGroup *m_bgModeGroup = nullptr;
    QRadioButton *m_bgNoneRadio = nullptr;
    QRadioButton *m_bgBlurRadio = nullptr;
    QRadioButton *m_bgChromaTransRadio = nullptr;
    QRadioButton *m_bgChromaColorRadio = nullptr;
    QRadioButton *m_bgChromaImageRadio = nullptr;
    QSlider *m_blurSlider = nullptr;
    QLabel *m_blurVal = nullptr;
    QPushButton *m_keyColorBtn = nullptr;
    QSlider *m_simSlider = nullptr;
    QLabel *m_simVal = nullptr;
    QSlider *m_blendSlider = nullptr;
    QLabel *m_blendVal = nullptr;
    QPushButton *m_bgColorBtn = nullptr;
    QLineEdit *m_bgImageEdit = nullptr;
    QWidget *m_blurGroup = nullptr;
    QWidget *m_chromaGroup = nullptr;
    QWidget *m_bgColorRow = nullptr;
    QWidget *m_bgImageRow = nullptr;

    QVector<QToolButton *> m_shapeBtns;
    bool m_syncing = false;
};

} // namespace obscam::ui
