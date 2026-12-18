#pragma once

#include "core/AppTypes.h"

#include <QPointer>
#include <QWidget>

class QLabel;
class QMenu;
class QStackedWidget;
class QToolButton;

namespace obscam {
class AppState;
}

namespace obscam::ui {

class DropdownIconButton;
class LevelMeter;
class MeteredVolumeSlider;

// 60px dark tool strip (y 35..94). The overhanging circular RecButton is owned
// by MainWindow and floats over x 544..610.
class SourceToolbar final : public QWidget {
    Q_OBJECT

public:
    explicit SourceToolbar(AppState *state, QWidget *parent = nullptr);
    ~SourceToolbar() override;

    void setSpeakerLevels(float left, float right);
    void setMicLevels(float left, float right);

signals:
    void selectAreaRequested();
    void pickWindowRequested();
    void windowSelectedByHandle(quintptr hwnd);
    void customRegionSizeRequested(bool aroundMouse);
    void openSoundSettingsRequested();
    void openWebcamSettingsRequested();
    void openWebcamPreviewRequested();
    void openMouseSettingsRequested();
    void openTextSettingsRequested();
    void pauseClicked();
    void captureImageClicked();

private:
    void showScreenMenu();
    void showWebcamMenu();
    void showAudioMenu(bool isSpeaker, DropdownIconButton *anchor);
    void refreshFromState();
    void setButtonActive(QToolButton *btn, bool active);

    AppState *m_state = nullptr;

    QToolButton *m_screenTile = nullptr;
    QToolButton *m_screenSplit = nullptr;

    QStackedWidget *m_leftSlot = nullptr; // page 0: audio+game tiles, page 1: live timer+size
    QToolButton *m_audioTile = nullptr;
    QToolButton *m_gameTile = nullptr;
    QLabel *m_liveTimer = nullptr;
    QLabel *m_liveSize = nullptr;

    QStackedWidget *m_centerSlot = nullptr; // page 0: standard overlays, page 1: wide audio meters
    QWidget *m_webcamSlot = nullptr;
    DropdownIconButton *m_wcPersonBtn = nullptr;
    DropdownIconButton *m_wcDocBtn = nullptr;
    DropdownIconButton *m_webcamBtn = nullptr;
    DropdownIconButton *m_speakerBtn = nullptr;
    LevelMeter *m_speakerMeterV = nullptr;
    DropdownIconButton *m_micBtn = nullptr;
    LevelMeter *m_micMeterV = nullptr;
    QToolButton *m_mouseFxBtn = nullptr;
    QToolButton *m_textBtn = nullptr;

    DropdownIconButton *m_audioSpeakerBtn = nullptr;
    LevelMeter *m_speakerMeterH = nullptr;
    DropdownIconButton *m_audioMicBtn = nullptr;
    LevelMeter *m_micMeterH = nullptr;

    QPointer<QWidget> m_activeSpeakerSlider;
    QPointer<QWidget> m_activeMicSlider;
    float m_lastSpeakerLevel = 0.0f;
    float m_lastMicLevel = 0.0f;

    QToolButton *m_pauseBtn = nullptr;
    QToolButton *m_cameraBtn = nullptr;
};

} // namespace obscam::ui
