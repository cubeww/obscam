#include "ui/dialogs/DeviceSelectionDialog.h"

#include "obs/ObsEngine.h"
#include "platform/WindowUtils.h"

#include <QCheckBox>
#include <QComboBox>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QSignalBlocker>
#include <QVBoxLayout>
#include <QWindow>

namespace obscam::ui {
namespace {

QLabel *makeRightLabel(const QString &text, QWidget *parent)
{
    auto *l = new QLabel(text, parent);
    l->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    return l;
}

} // namespace

DeviceSelectionDialog::DeviceSelectionDialog(const CaptureTarget &current, ObsEngine *obsEngine, QWidget *centerOver)
    : QDialog(nullptr)
    , m_draft(current)
    , m_obs(obsEngine)
{
    setWindowTitle(QStringLiteral("Device Selection"));
    setWindowIcon(QIcon(QStringLiteral(":/icons/obscam.svg")));
    setWindowModality(Qt::ApplicationModal);
    setWindowFlags((windowFlags() & ~Qt::WindowContextHelpButtonHint) | Qt::MSWindowsFixedSizeDialogHint);
    if (centerOver && platform::isWindowAlwaysOnTop(centerOver)) {
        setWindowFlag(Qt::WindowStaysOnTopHint, true);
    }

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(12, 12, 12, 12);
    root->setSpacing(10);

    // Selection group
    auto *selBox = new QGroupBox(QStringLiteral("Selection"), this);
    auto *sg = new QGridLayout(selBox);
    sg->setContentsMargins(12, 12, 12, 12);
    sg->setHorizontalSpacing(8);
    sg->setVerticalSpacing(8);
    sg->setColumnMinimumWidth(0, 88);
    sg->setColumnMinimumWidth(1, 236);
    sg->setColumnStretch(1, 1);

    sg->addWidget(makeRightLabel(QStringLiteral("Device:"), selBox), 0, 0);
    m_deviceCombo = new QComboBox(selBox);
    m_deviceCombo->setObjectName(QStringLiteral("DeviceCombo"));
    m_deviceCombo->setMinimumWidth(236);
    connect(m_deviceCombo, &QComboBox::currentIndexChanged, this, [this](int) {
        reloadFormatsForSelectedDevice(false);
    });
    sg->addWidget(m_deviceCombo, 0, 1);

    m_deviceSettingsBtn = new QPushButton(QStringLiteral("Settings"), selBox);
    m_deviceSettingsBtn->setFixedSize(78, 26);
    connect(m_deviceSettingsBtn, &QPushButton::clicked, this, [this]() {
        openDriverSettings("video_config", QStringLiteral("video device"));
    });
    sg->addWidget(m_deviceSettingsBtn, 0, 2);

    sg->addWidget(makeRightLabel(QStringLiteral("Format:"), selBox), 1, 0);
    m_formatCombo = new QComboBox(selBox);
    m_formatCombo->setObjectName(QStringLiteral("FormatCombo"));
    sg->addWidget(m_formatCombo, 1, 1, 1, 2);

    sg->addWidget(makeRightLabel(QStringLiteral("Video Input:"), selBox), 2, 0);
    m_videoInputCombo = new QComboBox(selBox);
    m_videoInputCombo->setObjectName(QStringLiteral("VideoInputCombo"));
    m_videoInputCombo->addItem(QStringLiteral("Auto (Default)"));
    sg->addWidget(m_videoInputCombo, 2, 1);

    m_videoInputSettingsBtn = new QPushButton(QStringLiteral("Settings"), selBox);
    m_videoInputSettingsBtn->setFixedSize(78, 26);
    connect(m_videoInputSettingsBtn, &QPushButton::clicked, this, [this]() {
        openDriverSettings("xbar_config", QStringLiteral("video crossbar"));
    });
    sg->addWidget(m_videoInputSettingsBtn, 2, 2);

    sg->addWidget(makeRightLabel(QStringLiteral("Audio Input:"), selBox), 3, 0);
    m_audioCombo = new QComboBox(selBox);
    m_audioCombo->setObjectName(QStringLiteral("AudioInputCombo"));
    sg->addWidget(m_audioCombo, 3, 1, 1, 2);

    m_customAudioCheck = new QCheckBox(QStringLiteral("Use custom audio device"), selBox);
    m_customAudioCheck->setChecked(m_draft.deviceUseCustomAudio);
    connect(m_customAudioCheck, &QCheckBox::toggled, this, [this](bool on) {
        m_audioCombo->setEnabled(on && !m_audioDevices.isEmpty());
    });
    sg->addWidget(m_customAudioCheck, 4, 1, 1, 2);
    root->addWidget(selBox);

    // Options group
    auto *optBox = new QGroupBox(QStringLiteral("Options"), this);
    auto *og = new QGridLayout(optBox);
    og->setContentsMargins(12, 12, 12, 12);
    og->setHorizontalSpacing(8);
    og->setVerticalSpacing(8);
    og->setColumnMinimumWidth(0, 88);
    og->setColumnStretch(1, 1);

    og->addWidget(makeRightLabel(QStringLiteral("Deinterlacing:"), optBox), 0, 0);
    m_deinterlaceCombo = new QComboBox(optBox);
    m_deinterlaceCombo->setObjectName(QStringLiteral("DeinterlaceCombo"));
    m_deinterlaceCombo->addItem(QStringLiteral("None"), 0);
    m_deinterlaceCombo->addItem(QStringLiteral("Discard"), 1);
    m_deinterlaceCombo->addItem(QStringLiteral("Retro"), 2);
    m_deinterlaceCombo->addItem(QStringLiteral("Blend"), 3);
    m_deinterlaceCombo->addItem(QStringLiteral("Linear"), 4);
    m_deinterlaceCombo->addItem(QStringLiteral("YADIF"), 5);
    const int dIdx = m_deinterlaceCombo->findData(m_draft.deviceDeinterlace);
    m_deinterlaceCombo->setCurrentIndex(dIdx >= 0 ? dIdx : 0);
    og->addWidget(m_deinterlaceCombo, 0, 1);

    og->addWidget(makeRightLabel(QStringLiteral("Rotate:"), optBox), 1, 0);
    m_rotateCombo = new QComboBox(optBox);
    m_rotateCombo->setObjectName(QStringLiteral("RotateCombo"));
    m_rotateCombo->addItem(QStringLiteral("0\u00B0 (None)"), 0);
    m_rotateCombo->addItem(QStringLiteral("90\u00B0"), 90);
    m_rotateCombo->addItem(QStringLiteral("180\u00B0"), 180);
    m_rotateCombo->addItem(QStringLiteral("270\u00B0"), 270);
    const int rIdx = m_rotateCombo->findData(m_draft.deviceRotateDeg);
    m_rotateCombo->setCurrentIndex(rIdx >= 0 ? rIdx : 0);
    og->addWidget(m_rotateCombo, 1, 1);

    og->addWidget(makeRightLabel(QStringLiteral("Flip screen:"), optBox), 2, 0);
    auto *flipRow = new QHBoxLayout();
    flipRow->setContentsMargins(0, 0, 0, 0);
    flipRow->setSpacing(18);
    m_flipHCheck = new QCheckBox(QStringLiteral("Horizontal"), optBox);
    m_flipHCheck->setChecked(m_draft.deviceFlipH);
    m_flipVCheck = new QCheckBox(QStringLiteral("Vertical"), optBox);
    m_flipVCheck->setChecked(m_draft.deviceFlipV);
    flipRow->addWidget(m_flipHCheck);
    flipRow->addWidget(m_flipVCheck);
    flipRow->addStretch();
    og->addLayout(flipRow, 2, 1);
    root->addWidget(optBox);

    // Action buttons
    auto *btnRow = new QHBoxLayout();
    btnRow->setContentsMargins(0, 2, 0, 0);
    btnRow->setSpacing(8);
    btnRow->addStretch();

    m_okBtn = new QPushButton(QStringLiteral("OK"), this);
    m_okBtn->setFixedSize(78, 26);
    m_okBtn->setDefault(true);
    connect(m_okBtn, &QPushButton::clicked, this, &DeviceSelectionDialog::commitAndAccept);
    btnRow->addWidget(m_okBtn);

    auto *cancelBtn = new QPushButton(QStringLiteral("Cancel"), this);
    cancelBtn->setFixedSize(78, 26);
    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);
    btnRow->addWidget(cancelBtn);
    root->addLayout(btnRow);

    populateDevices();

    setMinimumWidth(446);
    adjustSize();
    setFixedSize(sizeHint().expandedTo(QSize(446, 0)));

    if (centerOver) {
        if (!windowHandle()) {
            winId();
        }
        if (windowHandle() && centerOver->windowHandle()) {
            windowHandle()->setTransientParent(centerOver->windowHandle());
        }
        move(centerOver->frameGeometry().center().x() - width() / 2,
             centerOver->frameGeometry().center().y() - height() / 2);
    }
}

void DeviceSelectionDialog::populateDevices()
{
    m_devices = SceneGraph::enumerateVideoDevices();
    m_audioDevices = SceneGraph::enumerateDeviceAudioInputs();

    {
        const QSignalBlocker b(m_deviceCombo);
        m_deviceCombo->clear();
        if (m_devices.isEmpty()) {
            m_deviceCombo->addItem(QStringLiteral("(No video capture device found)"));
            m_deviceCombo->setEnabled(false);
            m_formatCombo->clear();
            m_formatCombo->addItem(QStringLiteral("Auto (Device Default)"));
            m_formatCombo->setEnabled(false);
            m_videoInputCombo->setEnabled(false);
            m_deviceSettingsBtn->setEnabled(false);
            m_videoInputSettingsBtn->setEnabled(false);
            m_okBtn->setEnabled(false);
        } else {
            int sel = 0;
            for (int i = 0; i < m_devices.size(); ++i) {
                m_deviceCombo->addItem(m_devices[i].name, m_devices[i].id);
                if (m_devices[i].id == m_draft.deviceId) {
                    sel = i;
                }
            }
            m_deviceCombo->setEnabled(true);
            m_formatCombo->setEnabled(true);
            m_videoInputCombo->setEnabled(true);
            m_deviceSettingsBtn->setEnabled(true);
            m_videoInputSettingsBtn->setEnabled(true);
            m_okBtn->setEnabled(true);
            m_deviceCombo->setCurrentIndex(sel);
        }
    }

    if (!m_devices.isEmpty()) {
        reloadFormatsForSelectedDevice(true);
    }

    {
        const QSignalBlocker b(m_audioCombo);
        m_audioCombo->clear();
        if (m_audioDevices.isEmpty()) {
            m_audioCombo->addItem(QStringLiteral("(No audio input device found)"));
            m_customAudioCheck->setChecked(false);
            m_customAudioCheck->setEnabled(false);
            m_audioCombo->setEnabled(false);
        } else {
            int sel = 0;
            for (int i = 0; i < m_audioDevices.size(); ++i) {
                m_audioCombo->addItem(m_audioDevices[i].name, m_audioDevices[i].id);
                if (m_audioDevices[i].id == m_draft.deviceAudioId) {
                    sel = i;
                }
            }
            m_customAudioCheck->setEnabled(true);
            m_audioCombo->setCurrentIndex(sel);
            m_audioCombo->setEnabled(m_customAudioCheck->isChecked());
        }
    }
}

void DeviceSelectionDialog::reloadFormatsForSelectedDevice(bool matchInitial)
{
    const QSignalBlocker b(m_formatCombo);
    m_formatCombo->clear();
    m_formats.clear();

    const int devIdx = m_deviceCombo->currentIndex();
    if (devIdx < 0 || devIdx >= m_devices.size()) {
        m_formatCombo->addItem(QStringLiteral("Auto (Device Default)"));
        return;
    }

    m_formats = SceneGraph::enumerateDeviceFormats(m_devices[devIdx].id);
    int sel = 0;
    for (int i = 0; i < m_formats.size(); ++i) {
        const auto &f = m_formats[i];
        m_formatCombo->addItem(f.label);
        if (matchInitial && m_draft.deviceUseCustomFormat && !f.isDefault
            && f.resolution == m_draft.deviceResolution
            && f.frameInterval == m_draft.deviceFrameInterval
            && f.videoFormat == m_draft.deviceVideoFormat) {
            sel = i;
        }
    }
    m_formatCombo->setCurrentIndex(sel);
}

void DeviceSelectionDialog::openDriverSettings(const char *buttonProp, const QString &friendlyName)
{
    const int devIdx = m_deviceCombo->currentIndex();
    if (devIdx < 0 || devIdx >= m_devices.size()) {
        return;
    }
    const QString selectedId = m_devices[devIdx].id;
    obs_source_t *activeSrc = nullptr;
    if (m_obs && m_obs->isInitialized() && m_obs->sceneGraph().activeDeviceId() == selectedId) {
        activeSrc = m_obs->sceneGraph().primarySource();
    }
    if (!activeSrc) {
        QMessageBox::information(this, QStringLiteral("Device Selection"),
                                 QStringLiteral("Click OK to activate the selected device first before opening its %1 settings.")
                                     .arg(friendlyName));
        return;
    }
    if (!SceneGraph::openDeviceConfigDialog(activeSrc, buttonProp)) {
        QMessageBox::information(this, QStringLiteral("Device Selection"),
                                 QStringLiteral("This device does not expose a %1 configuration dialog.")
                                     .arg(friendlyName));
    }
}

void DeviceSelectionDialog::commitAndAccept()
{
    const int devIdx = m_deviceCombo->currentIndex();
    if (devIdx < 0 || devIdx >= m_devices.size()) {
        return;
    }
    m_draft.deviceId = m_devices[devIdx].id;
    m_draft.deviceName = m_devices[devIdx].name;

    const int fmtIdx = m_formatCombo->currentIndex();
    if (fmtIdx >= 0 && fmtIdx < m_formats.size() && !m_formats[fmtIdx].isDefault) {
        const auto &f = m_formats[fmtIdx];
        m_draft.deviceUseCustomFormat = true;
        m_draft.deviceResolution = f.resolution;
        m_draft.deviceFrameInterval = f.frameInterval;
        m_draft.deviceVideoFormat = f.videoFormat;
        m_draft.deviceFormat = f.label;
    } else {
        m_draft.deviceUseCustomFormat = false;
        m_draft.deviceResolution.clear();
        m_draft.deviceFrameInterval = 0;
        m_draft.deviceVideoFormat = 0;
        m_draft.deviceFormat = QStringLiteral("Auto");
    }

    const int audIdx = m_audioCombo->currentIndex();
    if (m_customAudioCheck->isChecked() && audIdx >= 0 && audIdx < m_audioDevices.size()) {
        m_draft.deviceUseCustomAudio = true;
        m_draft.deviceAudioId = m_audioDevices[audIdx].id;
        m_draft.deviceAudioName = m_audioDevices[audIdx].name;
    } else {
        m_draft.deviceUseCustomAudio = false;
        m_draft.deviceAudioId.clear();
        m_draft.deviceAudioName.clear();
    }

    m_draft.deviceDeinterlace = m_deinterlaceCombo->currentData().toInt();
    m_draft.deviceRotateDeg = m_rotateCombo->currentData().toInt();
    m_draft.deviceFlipH = m_flipHCheck->isChecked();
    m_draft.deviceFlipV = m_flipVCheck->isChecked();
    accept();
}

} // namespace obscam::ui
