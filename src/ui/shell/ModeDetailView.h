#pragma once

#include "core/AppTypes.h"

#include <QMap>
#include <QWidget>

class QCheckBox;
class QComboBox;
class QLabel;
class QPushButton;
class QStackedWidget;
class QToolButton;

namespace obscam {
class AppState;
}

namespace obscam::ui {

class HotkeyField;

// Mode detail view shown inside Home -> Get Started when a mode is selected.
// Houses the 8-button mode strip, 7 mode-specific left panes, and the shared
// right hotkey/action column.
class ModeDetailView final : public QWidget {
    Q_OBJECT

public:
    explicit ModeDetailView(AppState *state, QWidget *parent = nullptr);

signals:
    void startStopRequested();
    void selectAreaRequested();
    void pickWindowRequested();
    void windowSelectedByHandle(quintptr hwnd);
    void showRegionFrameRequested();
    void showRegionToolbarRequested();
    void openRecordSettingsRequested();
    void openFormatSettingsRequested();

private:
    QWidget *buildRectanglePage();
    QWidget *buildFullscreenPage();
    QWidget *buildSpecificWindowPage();
    QWidget *buildAroundMousePage();
    QWidget *buildDevicePage();
    QWidget *buildGamePage();
    QWidget *buildAudioOnlyPage();

    void refreshDisplayCombo();
    void refreshRectSizeCombo();
    void refreshWindowComboPopup();
    void refreshFromState();

    AppState *m_state = nullptr;
    QMap<CaptureMode, QToolButton *> m_stripButtons;
    QStackedWidget *m_leftStack = nullptr;

    // Rectangle controls
    QComboBox *m_rectSizeCombo = nullptr;
    QCheckBox *m_rectCountdownCheck = nullptr;
    QComboBox *m_rectCountdownCombo = nullptr;
    QPushButton *m_rectRestoreFrameBtn = nullptr;

    // Fullscreen controls
    QComboBox *m_displayCombo = nullptr;
    QCheckBox *m_fsBarCheck = nullptr;

    // Specific window controls
    QComboBox *m_windowCombo = nullptr;
    QCheckBox *m_windowProcAudioCheck = nullptr;

    // Around mouse controls
    QComboBox *m_aroundSizeCombo = nullptr;
    QCheckBox *m_aroundCursorCheck = nullptr;

    // Game controls
    QLabel *m_gameTargetLabel = nullptr;
    QCheckBox *m_gameFpsCheck = nullptr;

    // Audio-only controls
    QLabel *m_audioSourceLabel = nullptr;
    QCheckBox *m_audioSpeakerCheck = nullptr;
    QCheckBox *m_audioMicCheck = nullptr;

    // Right column
    QCheckBox *m_recHotkeyCheck = nullptr;
    HotkeyField *m_recHotkeyField = nullptr;
    QWidget *m_imgHotkeyGroup = nullptr;
    QCheckBox *m_imgHotkeyCheck = nullptr;
    HotkeyField *m_imgHotkeyField = nullptr;
    QWidget *m_hotkeyWarnRow = nullptr;
    QLabel *m_hotkeyWarnLabel = nullptr;
    QPushButton *m_startRecBtn = nullptr;
    bool m_syncing = false;
};

} // namespace obscam::ui
