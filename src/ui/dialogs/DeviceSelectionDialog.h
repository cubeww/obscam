#pragma once

#include "core/AppTypes.h"
#include "obs/SceneGraph.h"

#include <QDialog>
#include <QVector>

class QCheckBox;
class QComboBox;
class QPushButton;

namespace obscam {
class ObsEngine;
}

namespace obscam::ui {

// Native light-chrome dialog for picking a DirectShow video capture device,
// output format, optional custom audio device, deinterlacing, rotation, and flip.
class DeviceSelectionDialog final : public QDialog {
    Q_OBJECT

public:
    DeviceSelectionDialog(const CaptureTarget &current, ObsEngine *obsEngine, QWidget *centerOver = nullptr);

    CaptureTarget resultTarget() const { return m_draft; }

private:
    void populateDevices();
    void reloadFormatsForSelectedDevice(bool matchInitial);
    void openDriverSettings(const char *buttonProp, const QString &friendlyName);
    void commitAndAccept();

    CaptureTarget m_draft;
    ObsEngine *m_obs = nullptr;
    QVector<VideoDeviceInfo> m_devices;
    QVector<VideoDeviceFormat> m_formats;
    QVector<DShowAudioDevice> m_audioDevices;

    QComboBox *m_deviceCombo = nullptr;
    QPushButton *m_deviceSettingsBtn = nullptr;
    QComboBox *m_formatCombo = nullptr;
    QComboBox *m_videoInputCombo = nullptr;
    QPushButton *m_videoInputSettingsBtn = nullptr;
    QComboBox *m_audioCombo = nullptr;
    QCheckBox *m_customAudioCheck = nullptr;
    QComboBox *m_deinterlaceCombo = nullptr;
    QComboBox *m_rotateCombo = nullptr;
    QCheckBox *m_flipHCheck = nullptr;
    QCheckBox *m_flipVCheck = nullptr;
    QPushButton *m_okBtn = nullptr;
};

} // namespace obscam::ui
