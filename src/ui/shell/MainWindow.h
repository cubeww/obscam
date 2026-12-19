#pragma once

#include "core/AppTypes.h"
#include "core/Settings.h"
#include "platform/WindowTracker.h"

#include <QList>
#include <QPointer>
#include <QWidget>
#include <memory>

class QStackedWidget;
class QTimer;

namespace obscam {
class AppState;
class AutoCompleteMonitor;
class AutoPauseMonitor;
class GameMonitor;
class LibraryIndex;
class ObsEngine;
class OverlayController;
class RecorderController;
class ScheduleManager;
namespace platform {
class TrayController;
}
}

namespace obscam::ui {

class AroundMouseTracker;
class CountdownOverlay;
class DevicePreviewWindow;
class DrawingOverlay;
class DrawingToolbar;
class FpsHudOverlay;
class FullscreenControlBar;
class HomeView;
class NavStrip;
class PlayerWindow;
class RecButton;
class RegionFrameWindow;
class SavedToast;
class SettingsView;
class SourceToolbar;
class TimerWaitingDialog;
class TitleBar;
class WebcamPreviewWindow;
class WindowPickerOverlay;

// Frameless dark main shell (650x564 expanded, 650x130 collapsed with fixed top edge)
// styled with native Windows 11 DWM rounded corners.
class MainWindow final : public QWidget {
    Q_OBJECT

public:
    MainWindow(AppState *state, ObsEngine *obsEngine, RecorderController *recorder, QWidget *parent = nullptr);
    ~MainWindow() override;

    void setAllowUacPrompt(bool allow) { m_allowUacPrompt = allow; }
    void minimizeToTray(bool silent = false);
    void restoreFromTray();
    void toggleTrayVisibility();
    void openRecoveryDialog(const QString &initialFile = {});
    void openPlayerWindow(const QString &initialFile = {}, bool enterEditMode = false);
    void startFullscreenOnStartup();

public slots:
    void toggleRegionVisible();
    void startAreaSelection();
    void startWindowPicker();
    void toggleDrawingMode();
    void setDrawingModeActive(bool active);
    void toggleWebcamPreview();
    void toggleWebcamMaximize();
    void handleDrawingHotkey(int hotkeyActionId);

signals:
    void drawingActiveChanged(bool active);
    void webcamPreviewVisibilityChanged(bool visible);

protected:
    bool nativeEvent(const QByteArray &eventType, void *message, qintptr *result) override;
    void closeEvent(QCloseEvent *event) override;
    void showEvent(QShowEvent *event) override;

private:
    void applyCollapseState(bool collapsed);
    void refreshRecButton();
    void refreshSection();
    void applyWindowAttributes(bool force = false);
    void restoreWindowPosition();
    void openRecordingSettings(int initialTab = -1, bool forceAudioOnly = false);
    void openFormatSettings(bool forceAudioOnly = false);
    void openAdvancedSettings();
    void openPresetsMenu();
    void openImageLogoSettings();
    void openAutoCompleteDialog();
    void openScheduleListDialog();
    void armTimer(const TimerSettings &ts);
    void cancelTimer();
    void onScheduleStartRequested(const ScheduleEntry &entry, int durationSeconds, const QDateTime &endAt);
    void onScheduleStopRequested(PostRecordAction action, const QString &scheduleName);
    void executePostRecordAction(PostRecordAction action);
    void refreshTrayState();
    void refreshScheduleSummary();
    void syncAutoStartRegistry();
    void openCustomRegionSizeDialog();
    void openDeviceSelectionDialog();
    void maybeSyncDeviceNativeSize();
    QSize currentCaptureBaseSize() const;
    QRect currentCaptureBoundsPhysical() const;
    void syncOverlaysForMode(bool allowAutoPicker = false);
    void syncOverlayGeometry();
    void bindTargetWindow(const platform::WindowInfo &info);
    void onTrackedWindowUpdated(const platform::WindowInfo &info);
    void onTrackedWindowLost();
    void onMeterTick();
    QRect activeDisplayGeometry() const;
    QRect countdownTargetGeometry() const;

    static constexpr int kWindowWidth = 650;
    static constexpr int kExpandedHeight = 564;
    static constexpr int kCollapsedHeight = 130;
    static constexpr int kTitleBarHeight = 35;

    AppState *m_state = nullptr;
    ObsEngine *m_obs = nullptr;
    RecorderController *m_recorder = nullptr;

    TitleBar *m_titleBar = nullptr;
    SourceToolbar *m_toolbar = nullptr;
    NavStrip *m_navStrip = nullptr;
    RecButton *m_recButton = nullptr;
    QStackedWidget *m_bodyStack = nullptr;
    HomeView *m_homeView = nullptr;
    SettingsView *m_settingsView = nullptr;

    std::unique_ptr<CountdownOverlay> m_countdown;
    std::unique_ptr<SavedToast> m_savedToast;
    std::unique_ptr<RegionFrameWindow> m_regionFrame;
    std::unique_ptr<FullscreenControlBar> m_fullscreenBar;
    std::unique_ptr<WindowPickerOverlay> m_picker;
    std::unique_ptr<FpsHudOverlay> m_fpsHud;
    std::unique_ptr<DevicePreviewWindow> m_devicePreview;
    std::unique_ptr<WebcamPreviewWindow> m_webcamPreview;
    std::unique_ptr<DrawingOverlay> m_drawingOverlay;
    std::unique_ptr<DrawingToolbar> m_drawingToolbar;
    std::unique_ptr<TimerWaitingDialog> m_timerWaiting;
    QList<QPointer<PlayerWindow>> m_players;
    AroundMouseTracker *m_aroundMouse = nullptr;
    platform::WindowTracker *m_windowTracker = nullptr;
    platform::TrayController *m_tray = nullptr;
    GameMonitor *m_gameMonitor = nullptr;
    LibraryIndex *m_libraryIndex = nullptr;
    OverlayController *m_overlayController = nullptr;
    AutoCompleteMonitor *m_autoComplete = nullptr;
    AutoPauseMonitor *m_autoPause = nullptr;
    ScheduleManager *m_scheduleManager = nullptr;
    QTimer *m_meterTimer = nullptr;

    CaptureMode m_lastOverlayMode = CaptureMode::None;
    bool m_lastTopmost = false;
    bool m_lastExcluded = false;
    bool m_lastWebcamPreviewSetting = false;
    bool m_lastRunOnStartup = false;
    bool m_pickerActive = false;
    bool m_allowUacPrompt = true;
    bool m_closing = false;
    int m_deviceSizeCheckTick = 0;
};

} // namespace obscam::ui
