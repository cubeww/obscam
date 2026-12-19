#include "ui/shell/MainWindow.h"

#include "core/AppState.h"
#include "core/I18n.h"
#include "core/FormatPresets.h"
#include "core/Log.h"
#include "obs/ObsEngine.h"
#include "platform/AutoStart.h"
#include "platform/DisplayInfo.h"
#include "platform/HotkeyManager.h"
#include "platform/SystemPower.h"
#include "platform/TrayController.h"
#include "platform/UacHelper.h"
#include "platform/WindowUtils.h"
#include "services/AutoCompleteMonitor.h"
#include "services/AutoPauseMonitor.h"
#include "services/GameMonitor.h"
#include "services/LibraryIndex.h"
#include "services/OverlayController.h"
#include "services/RecorderController.h"
#include "services/ScheduleManager.h"
#include "ui/dialogs/AdvancedDialog.h"
#include "ui/dialogs/AudioFormatDialog.h"
#include "ui/dialogs/AutoCompleteDialog.h"
#include "ui/dialogs/CustomSizeDialog.h"
#include "ui/dialogs/DeviceSelectionDialog.h"
#include "ui/dialogs/ImageSettingsDialog.h"
#include "ui/dialogs/PresetManagerDialog.h"
#include "ui/dialogs/RecordingSettingsDialog.h"
#include "ui/dialogs/RecoveryDialog.h"
#include "ui/dialogs/ScheduleListDialog.h"
#include "ui/dialogs/ThresholdDialogs.h"
#include "ui/dialogs/TimerWaitingDialog.h"
#include "ui/dialogs/VideoFormatDialog.h"
#include "ui/overlays/AroundMouseTracker.h"
#include "ui/overlays/CountdownOverlay.h"
#include "ui/overlays/DevicePreviewWindow.h"
#include "ui/overlays/DrawingOverlay.h"
#include "ui/overlays/DrawingToolbar.h"
#include "ui/overlays/FpsHudOverlay.h"
#include "ui/overlays/FullscreenControlBar.h"
#include "ui/overlays/RegionFrameWindow.h"
#include "ui/overlays/SavedToast.h"
#include "ui/overlays/WebcamPreviewWindow.h"
#include "ui/overlays/WindowPickerOverlay.h"
#include "ui/player/PlayerWindow.h"
#include "ui/shell/HomeView.h"
#include "ui/shell/NavStrip.h"
#include "ui/shell/SettingsView.h"
#include "ui/shell/SourceToolbar.h"
#include "ui/shell/TitleBar.h"
#include "ui/theme/IconProvider.h"
#include "ui/widgets/RecButton.h"

#include <QCloseEvent>
#include <QCoreApplication>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QIcon>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QScreen>
#include <QShowEvent>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>
#include <QWindow>

#ifdef _WIN32
#include <windows.h>
#include <windowsx.h>
#endif

namespace obscam::ui {

MainWindow::MainWindow(AppState *state, ObsEngine *obsEngine, RecorderController *recorder, QWidget *parent)
    : QWidget(parent)
    , m_state(state)
    , m_obs(obsEngine)
    , m_recorder(recorder)
    , m_countdown(std::make_unique<CountdownOverlay>(nullptr))
    , m_savedToast(std::make_unique<SavedToast>(nullptr))
    , m_regionFrame(std::make_unique<RegionFrameWindow>(state, nullptr))
    , m_fullscreenBar(std::make_unique<FullscreenControlBar>(state, nullptr))
    , m_picker(std::make_unique<WindowPickerOverlay>(nullptr))
    , m_fpsHud(std::make_unique<FpsHudOverlay>(nullptr))
    , m_devicePreview(std::make_unique<DevicePreviewWindow>(state, obsEngine, nullptr))
    , m_webcamPreview(std::make_unique<WebcamPreviewWindow>(state, obsEngine, nullptr))
    , m_drawingOverlay(std::make_unique<DrawingOverlay>(obsEngine, nullptr))
{
    setObjectName(QStringLiteral("MainWindow"));
    setWindowTitle(QStringLiteral("Obscam"));
    setWindowIcon(QIcon(QStringLiteral(":/icons/obscam.svg")));
    setWindowFlags(Qt::Window | Qt::FramelessWindowHint | Qt::WindowMinimizeButtonHint | Qt::WindowSystemMenuHint);
    setAttribute(Qt::WA_StyledBackground, true);
    setStyleSheet(loadDarkThemeStyleSheet());

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    m_titleBar = new TitleBar(m_state->isElevated(), this);
    connect(m_titleBar, &TitleBar::openOutputFolderRequested, this, [this]() {
        platform::openFolderInExplorer(m_state->settings().general.outputFolder);
    });
    connect(m_titleBar, &TitleBar::scheduleRequested, this, &MainWindow::openScheduleListDialog);
    connect(m_titleBar, &TitleBar::minimizeToTrayRequested, this, [this]() { minimizeToTray(false); });
    connect(m_titleBar, &TitleBar::minimizeRequested, this, &QWidget::showMinimized);
    connect(m_titleBar, &TitleBar::closeRequested, this, &QWidget::close);
    root->addWidget(m_titleBar);

    m_toolbar = new SourceToolbar(m_state, this);
    connect(m_toolbar, &SourceToolbar::selectAreaRequested, this, &MainWindow::startAreaSelection);
    connect(m_toolbar, &SourceToolbar::pickWindowRequested, this, &MainWindow::startWindowPicker);
    connect(m_toolbar, &SourceToolbar::windowSelectedByHandle, this, [this](quintptr hwnd) {
        const platform::WindowInfo info = platform::WindowTracker::inspectWindow(hwnd);
        if (info.isValid()) {
            m_state->setModeIfIdle(CaptureMode::SpecificWindow);
            m_state->setSection(MainSection::Home);
            m_state->setHomeTab(HomeTab::GetStarted);
            bindTargetWindow(info);
        }
    });
    connect(m_toolbar, &SourceToolbar::customRegionSizeRequested, this, [this](bool aroundMouse) {
        if (m_state->isSessionActive()) {
            return;
        }
        const QSize initial = aroundMouse ? m_state->settings().ui.aroundMouseSize
                                          : m_state->target().regionRect.size();
        CustomSizeDialog dlg(initial, tr("Custom size"), this);
        if (dlg.exec() != QDialog::Accepted) {
            return;
        }
        const QSize sz = dlg.resultSize();
        m_state->setSection(MainSection::Home);
        m_state->setHomeTab(HomeTab::GetStarted);
        if (aroundMouse) {
            m_state->updateSettings([sz](Settings &s) { s.ui.aroundMouseSize = sz; });
            m_state->setModeIfIdle(CaptureMode::AroundMouse);
            CaptureTarget t = m_state->target();
            t.regionRect.setSize(sz);
            t.regionVisible = true;
            m_state->setTarget(t);
        } else {
            const QRect bounds = platform::DisplayInfo::primaryDisplay().physicalRect;
            const QRect rect(bounds.x() + (bounds.width() - sz.width()) / 2,
                             bounds.y() + (bounds.height() - sz.height()) / 2,
                             sz.width(), sz.height());
            m_state->updateSettings([rect](Settings &s) { s.ui.lastRegionRect = rect; });
            m_state->recordRecentRegion(rect);
            m_state->setModeIfIdle(CaptureMode::Rectangle);
            CaptureTarget t = m_state->target();
            t.regionRect = rect;
            t.regionVisible = true;
            m_state->setTarget(t);
        }
    });
    connect(m_toolbar, &SourceToolbar::openWebcamSettingsRequested, this, [this]() {
        openRecordingSettings(RecordingSettingsDialog::TabWebcam);
    });
    connect(m_toolbar, &SourceToolbar::openSoundSettingsRequested, this, [this]() {
        openRecordingSettings(RecordingSettingsDialog::TabSound);
    });
    connect(m_toolbar, &SourceToolbar::openWebcamPreviewRequested, this, &MainWindow::toggleWebcamPreview);
    connect(m_toolbar, &SourceToolbar::openMouseSettingsRequested, this, [this]() {
        openRecordingSettings(RecordingSettingsDialog::TabMouse);
    });
    connect(m_toolbar, &SourceToolbar::openTextSettingsRequested, this, [this]() {
        openRecordingSettings(RecordingSettingsDialog::TabText);
    });
    connect(m_toolbar, &SourceToolbar::pauseClicked, m_recorder, &RecorderController::togglePause);
    connect(m_toolbar, &SourceToolbar::captureImageClicked, m_recorder, &RecorderController::captureImage);
    root->addWidget(m_toolbar);

    m_navStrip = new NavStrip(m_state, this);
    connect(m_navStrip, &NavStrip::openPlayerRequested, this, [this]() {
        openPlayerWindow();
    });
    root->addWidget(m_navStrip);

    m_bodyStack = new QStackedWidget(this);
    m_bodyStack->setFixedHeight(kExpandedHeight - kCollapsedHeight);

    m_libraryIndex = new LibraryIndex(this);
    m_libraryIndex->setRootFolder(m_state->settings().general.outputFolder);

    m_homeView = new HomeView(m_state, m_libraryIndex, this);
    connect(m_homeView, &HomeView::startStopRequested, m_recorder, &RecorderController::toggleRecord);
    connect(m_homeView, &HomeView::selectAreaRequested, this, &MainWindow::startAreaSelection);
    connect(m_homeView, &HomeView::pickWindowRequested, this, &MainWindow::startWindowPicker);
    connect(m_homeView, &HomeView::windowSelectedByHandle, this, [this](quintptr hwnd) {
        const platform::WindowInfo info = platform::WindowTracker::inspectWindow(hwnd);
        if (info.isValid()) {
            bindTargetWindow(info);
        }
    });
    connect(m_homeView, &HomeView::showRegionFrameRequested, this, [this]() {
        CaptureTarget t = m_state->target();
        t.regionVisible = true;
        m_state->setTarget(t);
        syncOverlaysForMode(false);
    });
    connect(m_homeView, &HomeView::showRegionToolbarRequested, this, [this]() {
        m_regionFrame->setToolbarFolded(false, true);
    });
    connect(m_homeView, &HomeView::openPlayerRequested, this, [this]() {
        openPlayerWindow();
    });
    connect(m_homeView, &HomeView::openAdvancedRequested, this, &MainWindow::openAdvancedSettings);
    connect(m_homeView, &HomeView::openRecordSettingsRequested, this, [this]() {
        openRecordingSettings(-1);
    });
    connect(m_homeView, &HomeView::openFormatSettingsRequested, this, [this]() {
        openFormatSettings();
    });
    connect(m_homeView, &HomeView::openScheduleRequested, this, &MainWindow::openScheduleListDialog);
    connect(m_homeView, &HomeView::playMediaRequested, this, [this](const QString &filePath, MediaKind kind) {
        if (filePath.isEmpty()) {
            return;
        }
        if (kind == MediaKind::Image) {
            QDesktopServices::openUrl(QUrl::fromLocalFile(filePath));
        } else {
            openPlayerWindow(filePath, false);
        }
    });
    connect(m_homeView, &HomeView::editMediaRequested, this, [this](const QString &filePath, MediaKind kind) {
        if (filePath.isEmpty()) {
            return;
        }
        if (kind == MediaKind::Image) {
            platform::editFileWithShell(filePath);
        } else {
            openPlayerWindow(filePath, true);
        }
    });

    m_settingsView = new SettingsView(m_state, m_obs->summary(), this);
    connect(m_settingsView, &SettingsView::openAdvancedRequested, this, &MainWindow::openAdvancedSettings);
    connect(m_settingsView, &SettingsView::openScheduleRequested, this, &MainWindow::openScheduleListDialog);
    connect(m_settingsView, &SettingsView::openAutoCompleteRequested, this, &MainWindow::openAutoCompleteDialog);
    connect(m_settingsView, &SettingsView::openRecordSettingsRequested, this, [this]() {
        openRecordingSettings(-1, false);
    });
    connect(m_settingsView, &SettingsView::openFormatSettingsRequested, this, [this]() {
        openFormatSettings(false);
    });
    connect(m_settingsView, &SettingsView::openPresetsRequested, this, &MainWindow::openPresetsMenu);
    connect(m_settingsView, &SettingsView::openAudioRecordSettingsRequested, this, [this]() {
        openRecordingSettings(RecordingSettingsDialog::TabSound, true);
    });
    connect(m_settingsView, &SettingsView::openAudioFormatSettingsRequested, this, [this]() {
        openFormatSettings(true);
    });
    connect(m_settingsView, &SettingsView::openImageLogoSettingsRequested, this, &MainWindow::openImageLogoSettings);

    m_bodyStack->addWidget(m_homeView);
    m_bodyStack->addWidget(m_settingsView);
    root->addWidget(m_bodyStack);

    // Overhanging 62px circular REC disc (66x66 widget centered at (577, 65)).
    m_recButton = new RecButton(this);
    m_recButton->setAccessibleName(tr("REC"));
    m_recButton->move(544, 32);
    m_recButton->raise();
    connect(m_recButton, &RecButton::clicked, this, [this]() {
        if (!m_state->isSessionActive() && m_state->mode() == CaptureMode::None) {
            startAreaSelection();
            return;
        }
        m_recorder->toggleRecord();
    });

    connect(m_recorder, &RecorderController::countdownUpdated, this,
            [this](bool visible, int sec, qreal progress) {
                m_countdown->updateState(visible, sec, progress,
                                         visible ? countdownTargetGeometry() : QRect());
                refreshRecButton();
            });
    connect(m_recorder, &RecorderController::recordingSaved, this, [this](const QString &path) {
        const auto &r = m_state->settings().recording;
        platform::setWindowExcludeFromCapture(m_savedToast.get(), r.enhancedCapture && r.excludeFromCapture);
        m_savedToast->showSaved(path);
        if (m_libraryIndex) {
            m_libraryIndex->notifyFileSaved(path);
        }
    });
    connect(m_recorder, &RecorderController::stillSaved, this, [this](const QString &path) {
        if (m_regionFrame && m_regionFrame->isVisible()) {
            m_regionFrame->flashCaptureBorder();
        }
        if (m_libraryIndex) {
            m_libraryIndex->notifyFileSaved(path);
        }
    });
    connect(m_recorder, &RecorderController::clipboardSaved, this, [this]() {
        if (m_regionFrame && m_regionFrame->isVisible()) {
            m_regionFrame->flashCaptureBorder();
        }
    });
    connect(m_recorder, &RecorderController::hideMainWindowRequested, this, [this](bool hide) {
        if (hide) {
            this->hide();
        } else {
            this->show();
            this->raise();
        }
    });

    m_aroundMouse = new AroundMouseTracker(m_state, this);
    connect(m_aroundMouse, &AroundMouseTracker::regionMoved, this, [this](const QRect &rect) {
        m_regionFrame->setInnerRect(rect);
        m_recorder->updateLiveRegionCrop(rect);
        if (m_drawingOverlay && m_drawingOverlay->isActive()) {
            m_drawingOverlay->setBoundsPhysical(rect);
            if (m_drawingToolbar && m_drawingToolbar->isVisible()) {
                m_drawingToolbar->raise();
            }
        }
    });

    m_windowTracker = new platform::WindowTracker(this);
    connect(m_windowTracker, &platform::WindowTracker::targetUpdated, this, &MainWindow::onTrackedWindowUpdated);
    connect(m_windowTracker, &platform::WindowTracker::targetLost, this, &MainWindow::onTrackedWindowLost);

    m_gameMonitor = new GameMonitor(m_state, m_obs, m_fpsHud.get(), this);
    connect(m_gameMonitor, &GameMonitor::gameLost, m_recorder, &RecorderController::onGameTargetLost);

    m_overlayController = new OverlayController(m_state, m_obs, this);
    m_autoComplete = new AutoCompleteMonitor(m_state, m_obs, m_recorder, this);
    m_autoPause = new AutoPauseMonitor(m_state, m_recorder, this);

    const QString appDataDir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    m_scheduleManager = new ScheduleManager(QDir(appDataDir).filePath(QStringLiteral("schedules.json")), this);
    connect(m_scheduleManager, &ScheduleManager::schedulesChanged, this, &MainWindow::refreshScheduleSummary);
    connect(m_scheduleManager, &ScheduleManager::scheduleStartRequested, this, &MainWindow::onScheduleStartRequested);
    connect(m_scheduleManager, &ScheduleManager::scheduleStopRequested, this, &MainWindow::onScheduleStopRequested);
    m_scheduleManager->start();

    m_tray = new platform::TrayController(this);
    connect(m_tray, &platform::TrayController::toggleShowRequested, this, &MainWindow::toggleTrayVisibility);
    connect(m_tray, &platform::TrayController::startStopRequested, m_recorder, &RecorderController::toggleRecord);
    connect(m_tray, &platform::TrayController::pauseResumeRequested, m_recorder, &RecorderController::togglePause);
    connect(m_tray, &platform::TrayController::captureImageRequested, m_recorder, &RecorderController::captureImage);
    connect(m_tray, &platform::TrayController::scheduleRequested, this, &MainWindow::openScheduleListDialog);
    connect(m_tray, &platform::TrayController::autoCompleteRequested, this, &MainWindow::openAutoCompleteDialog);
    connect(m_tray, &platform::TrayController::recoveryRequested, this, [this]() { openRecoveryDialog(); });
    connect(m_tray, &platform::TrayController::openOutputFolderRequested, this, [this]() {
        platform::openFolderInExplorer(m_state->settings().general.outputFolder);
    });
    connect(m_tray, &platform::TrayController::exitRequested, this, &QWidget::close);
    m_tray->show();

    connect(m_recorder, &RecorderController::recordingCompleted, this,
            [this](const QString &filePath, bool automatic, PostRecordAction action) {
                if (m_scheduleManager) {
                    m_scheduleManager->clearActiveRecordingSchedule();
                }
                if (m_tray && !isVisible()) {
                    m_tray->showBalloon(QStringLiteral("Obscam"),
                                        tr("Saved: %1").arg(QFileInfo(filePath).fileName()),
                                        m_state->settings().general.suppressTrayBalloons);
                }
                if (automatic && !m_closing) {
                    executePostRecordAction(action);
                } else if (!m_closing && !filePath.isEmpty()
                           && m_state->settings().recording.openPlayerAfterRecording
                           && m_state->mode() != CaptureMode::Game) {
                    openPlayerWindow(filePath, false);
                }
            });
    m_drawingToolbar = std::make_unique<DrawingToolbar>(m_drawingOverlay.get(), nullptr);
    connect(m_drawingOverlay.get(), &DrawingOverlay::closeRequested, this, [this]() { setDrawingModeActive(false); });
    connect(m_drawingToolbar.get(), &DrawingToolbar::closeRequested, this, [this]() { setDrawingModeActive(false); });
    connect(m_webcamPreview.get(), &WebcamPreviewWindow::visibilityChanged, this, [this](bool vis) {
        if (m_overlayController) m_overlayController->setWebcamPreviewVisible(vis);
        emit webcamPreviewVisibilityChanged(vis);
    });

    connect(m_devicePreview.get(), &DevicePreviewWindow::selectDeviceRequested, this, &MainWindow::openDeviceSelectionDialog);
    connect(m_devicePreview.get(), &DevicePreviewWindow::startStopRequested, m_recorder, &RecorderController::toggleRecord);
    connect(m_devicePreview.get(), &DevicePreviewWindow::pauseRequested, m_recorder, &RecorderController::togglePause);
    connect(m_devicePreview.get(), &DevicePreviewWindow::captureImageRequested, m_recorder, &RecorderController::captureImage);
    connect(m_devicePreview.get(), &DevicePreviewWindow::openOutputFolderRequested, this, [this]() {
        platform::openFolderInExplorer(m_state->settings().general.outputFolder);
    });
    connect(m_devicePreview.get(), &DevicePreviewWindow::closedByUser, this, [this]() {
        if (m_state->isSessionActive() && m_state->mode() == CaptureMode::Device) {
            m_recorder->stop();
        }
        if (m_state->mode() == CaptureMode::Device) {
            CaptureTarget t = m_state->target();
            t.devicePreviewOpen = false;
            m_state->setTarget(t);
            m_state->setMode(CaptureMode::None);
        }
    });

    connect(m_regionFrame.get(), &RegionFrameWindow::regionChanged, this,
            [this](const QRect &rect, bool finished, bool persist) {
                if (finished) {
                    CaptureTarget t = m_state->target();
                    t.regionRect = rect;
                    if (persist) {
                        m_state->updateSettings([rect](Settings &s) { s.ui.lastRegionRect = rect; });
                        m_state->recordRecentRegion(rect);
                    }
                    m_state->setTarget(t);
                    m_recorder->updateLiveRegionCrop(rect);
                } else if (m_state->isSessionActive()) {
                    m_recorder->updateLiveRegionCrop(rect);
                }
            });
    connect(m_regionFrame.get(), &RegionFrameWindow::selectAreaRequested, this, &MainWindow::startAreaSelection);
    connect(m_regionFrame.get(), &RegionFrameWindow::pickWindowRequested, this, &MainWindow::startWindowPicker);
    connect(m_regionFrame.get(), &RegionFrameWindow::fullscreenRequested, this, [this]() {
        m_state->setModeIfIdle(CaptureMode::Fullscreen);
    });
    connect(m_regionFrame.get(), &RegionFrameWindow::customSizeRequested, this, &MainWindow::openCustomRegionSizeDialog);
    connect(m_regionFrame.get(), &RegionFrameWindow::startStopRequested, m_recorder, &RecorderController::toggleRecord);
    connect(m_regionFrame.get(), &RegionFrameWindow::pauseRequested, m_recorder, &RecorderController::togglePause);
    connect(m_regionFrame.get(), &RegionFrameWindow::captureImageRequested, m_recorder, &RecorderController::captureImage);
    connect(m_regionFrame.get(), &RegionFrameWindow::copyClipboardRequested, m_recorder, &RecorderController::captureToClipboard);
    connect(m_regionFrame.get(), &RegionFrameWindow::blurToggled, this, [this](bool enabled) {
        CaptureTarget t = m_state->target();
        t.regionBlur = enabled;
        m_state->setTarget(t);
        m_recorder->setRegionBlur(enabled);
    });
    connect(m_regionFrame.get(), &RegionFrameWindow::hideFrameRequested, this, &MainWindow::toggleRegionVisible);
    connect(m_regionFrame.get(), &RegionFrameWindow::openOutputFolderRequested, this, [this]() {
        platform::openFolderInExplorer(m_state->settings().general.outputFolder);
    });
    connect(m_regionFrame.get(), &RegionFrameWindow::openFileListRequested, this, [this]() {
        m_state->setSection(MainSection::Home);
        m_state->setHomeTab(HomeTab::Videos);
        m_state->setCollapsed(false);
        showNormal();
        raise();
        activateWindow();
    });
    connect(m_regionFrame.get(), &RegionFrameWindow::exitModeRequested, this, [this]() {
        m_state->setModeIfIdle(CaptureMode::None);
    });
    connect(m_regionFrame.get(), &RegionFrameWindow::exitAppRequested, this, &QWidget::close);
    connect(m_regionFrame.get(), &RegionFrameWindow::drawingPendingRequested, this, &MainWindow::toggleDrawingMode);
    connect(m_regionFrame.get(), &RegionFrameWindow::webcamPreviewPendingRequested, this, &MainWindow::toggleWebcamPreview);

    connect(m_fullscreenBar.get(), &FullscreenControlBar::startStopRequested, m_recorder, &RecorderController::toggleRecord);
    connect(m_fullscreenBar.get(), &FullscreenControlBar::pauseRequested, m_recorder, &RecorderController::togglePause);
    connect(m_fullscreenBar.get(), &FullscreenControlBar::captureImageRequested, m_recorder, &RecorderController::captureImage);
    connect(m_fullscreenBar.get(), &FullscreenControlBar::copyClipboardRequested, m_recorder, &RecorderController::captureToClipboard);
    connect(m_fullscreenBar.get(), &FullscreenControlBar::blurToggled, this, [this](bool enabled) {
        CaptureTarget t = m_state->target();
        t.regionBlur = enabled;
        m_state->setTarget(t);
        m_recorder->setRegionBlur(enabled);
    });
    connect(m_fullscreenBar.get(), &FullscreenControlBar::openOutputFolderRequested, this, [this]() {
        platform::openFolderInExplorer(m_state->settings().general.outputFolder);
    });
    connect(m_fullscreenBar.get(), &FullscreenControlBar::openFileListRequested, this, [this]() {
        m_state->setSection(MainSection::Home);
        m_state->setHomeTab(HomeTab::Videos);
        m_state->setCollapsed(false);
        showNormal();
        raise();
        activateWindow();
    });
    connect(m_fullscreenBar.get(), &FullscreenControlBar::exitModeRequested, this, [this]() {
        m_state->setModeIfIdle(CaptureMode::None);
    });
    connect(m_fullscreenBar.get(), &FullscreenControlBar::exitAppRequested, this, &QWidget::close);
    connect(m_fullscreenBar.get(), &FullscreenControlBar::drawingPendingRequested, this, &MainWindow::toggleDrawingMode);
    connect(m_fullscreenBar.get(), &FullscreenControlBar::webcamPreviewPendingRequested, this, &MainWindow::toggleWebcamPreview);

    connect(m_picker.get(), &WindowPickerOverlay::windowPicked, this, [this](const platform::WindowInfo &info) {
        m_pickerActive = false;
        if (m_state->mode() != CaptureMode::SpecificWindow) {
            m_state->setModeIfIdle(CaptureMode::SpecificWindow);
        }
        bindTargetWindow(info);
    });
    connect(m_picker.get(), &WindowPickerOverlay::areaPicked, this, [this](const QRect &rect) {
        m_pickerActive = false;
        m_state->updateSettings([rect](Settings &s) { s.ui.lastRegionRect = rect; });
        m_state->recordRecentRegion(rect);
        if (m_state->mode() != CaptureMode::Rectangle) {
            m_state->setModeIfIdle(CaptureMode::Rectangle);
        }
        CaptureTarget t = m_state->target();
        t.regionRect = rect;
        t.regionVisible = true;
        m_state->setTarget(t);
        syncOverlaysForMode(false);
    });
    connect(m_picker.get(), &WindowPickerOverlay::displayPicked, this, [this](const platform::DisplayDescriptor &disp) {
        m_pickerActive = false;
        if (m_state->mode() != CaptureMode::Fullscreen) {
            m_state->setModeIfIdle(CaptureMode::Fullscreen);
        }
        CaptureTarget t = m_state->target();
        t.displayId = disp.deviceName;
        t.displayName = disp.label;
        m_state->setTarget(t);
        syncOverlaysForMode(false);
    });
    connect(m_picker.get(), &WindowPickerOverlay::cancelled, this, [this]() {
        m_pickerActive = false;
        syncOverlaysForMode(false);
    });

    connect(m_state, &AppState::collapsedChanged, this, &MainWindow::applyCollapseState);
    connect(m_state, &AppState::sectionChanged, this, &MainWindow::refreshSection);
    connect(m_state, &AppState::readinessChanged, this, [this]() {
        refreshRecButton();
        refreshTrayState();
    });
    connect(m_state, &AppState::phaseChanged, this, [this](RecorderPhase phase) {
        refreshRecButton();
        refreshTrayState();
        if (phase != RecorderPhase::Idle && m_timerWaiting) {
            cancelTimer();
        }
        if ((phase == RecorderPhase::Idle || phase == RecorderPhase::Error) && m_scheduleManager) {
            m_scheduleManager->clearActiveRecordingSchedule();
        }
    });
    connect(m_state, &AppState::modeChanged, this, [this](CaptureMode) {
        refreshRecButton();
        syncOverlaysForMode(true);
    });
    connect(m_state, &AppState::targetChanged, this, &MainWindow::syncOverlayGeometry);
    connect(m_state, &AppState::settingsChanged, this, [this]() {
        applyWindowAttributes(false);
        syncAutoStartRegistry();
        if (m_libraryIndex) {
            m_libraryIndex->setRootFolder(m_state->settings().general.outputFolder);
        }
        if (m_aroundMouse && m_aroundMouse->isActive()) {
            m_aroundMouse->recenterNow();
        }
        const bool wantPrev = m_state->settings().recording.webcamPreviewOnScreen;
        if (wantPrev != m_lastWebcamPreviewSetting) {
            m_lastWebcamPreviewSetting = wantPrev;
            if (wantPrev && m_state->mode() != CaptureMode::Device) {
                m_webcamPreview->showPreview();
            } else if (!wantPrev) {
                m_webcamPreview->hidePreview();
            }
        }
    });

    m_meterTimer = new QTimer(this);
    m_meterTimer->setInterval(33);
    connect(m_meterTimer, &QTimer::timeout, this, &MainWindow::onMeterTick);
    m_meterTimer->start();

    m_lastWebcamPreviewSetting = m_state->settings().recording.webcamPreviewOnScreen;
    m_lastRunOnStartup = m_state->settings().general.runOnStartup;
    applyCollapseState(m_state->isCollapsed());
    refreshSection();
    refreshRecButton();
    refreshScheduleSummary();
    refreshTrayState();
    restoreWindowPosition();
}

MainWindow::~MainWindow() = default;

void MainWindow::applyCollapseState(bool collapsed)
{
    const bool wasVisible = isVisible();
    const QPoint topLeft = pos();
    m_bodyStack->setVisible(!collapsed);
    setFixedSize(kWindowWidth, collapsed ? kCollapsedHeight : kExpandedHeight);
    if (wasVisible) {
        move(topLeft);
        platform::applyWindows11RoundedCorners(this, true);
    }
    m_recButton->raise();
    refreshTrayState();
}

void MainWindow::refreshSection()
{
    m_bodyStack->setCurrentWidget(m_state->section() == MainSection::Settings
                                      ? static_cast<QWidget *>(m_settingsView)
                                      : static_cast<QWidget *>(m_homeView));
    if (m_state->section() == MainSection::Home && m_state->homeTab() != HomeTab::GetStarted && m_libraryIndex) {
        m_libraryIndex->refreshNow(false);
    }
}

void MainWindow::refreshRecButton()
{
    const RecorderPhase phase = m_state->phase();
    if (phase == RecorderPhase::Recording || phase == RecorderPhase::Paused || phase == RecorderPhase::Stopping) {
        m_recButton->setVisualState(RecButton::VisualState::Recording);
        m_recButton->setEnabled(phase != RecorderPhase::Stopping);
        m_recButton->setToolTip(tr("Stop recording"));
    } else if (phase == RecorderPhase::Countdown) {
        m_recButton->setVisualState(RecButton::VisualState::Recording);
        m_recButton->setEnabled(true);
        m_recButton->setToolTip(tr("Cancel countdown"));
    } else if (phase == RecorderPhase::Starting) {
        m_recButton->setVisualState(RecButton::VisualState::Ready);
        m_recButton->setEnabled(false);
        m_recButton->setToolTip(tr("Starting recording..."));
    } else if (m_state->targetReady() || m_state->mode() == CaptureMode::None) {
        m_recButton->setVisualState(RecButton::VisualState::Ready);
        m_recButton->setEnabled(true);
        m_recButton->setToolTip(m_state->mode() == CaptureMode::None
                                    ? tr("Select a recording area")
                                    : tr("Start recording"));
    } else {
        m_recButton->setVisualState(RecButton::VisualState::Waiting);
        m_recButton->setEnabled(false);
        m_recButton->setToolTip(m_state->notReadyReason());
    }
}

void MainWindow::applyWindowAttributes(bool force)
{
    if (!isVisible() && !force) {
        return;
    }
    const Settings &s = m_state->settings();
    const bool topmost = s.general.alwaysOnTop;
    if (force || topmost != m_lastTopmost) {
        m_lastTopmost = topmost;
        platform::setWindowAlwaysOnTop(this, topmost);
    }
    const bool exclude = s.recording.enhancedCapture && s.recording.excludeFromCapture;
    if (force || exclude != m_lastExcluded) {
        m_lastExcluded = exclude;
        platform::setWindowExcludeFromCapture(this, exclude);
        if (m_regionFrame) {
            m_regionFrame->applyExclusion(exclude);
        }
        if (m_fullscreenBar) {
            m_fullscreenBar->applyExclusion(exclude);
        }
    }
}

void MainWindow::restoreWindowPosition()
{
    const UiSettings &ui = m_state->settings().ui;
    if (ui.hasWindowPosition) {
        const QRect savedRect(ui.windowPosition, size());
        for (QScreen *scr : QGuiApplication::screens()) {
            if (scr->availableGeometry().intersects(savedRect.adjusted(40, 20, -40, -20))) {
                move(ui.windowPosition);
                return;
            }
        }
    }
    if (QScreen *primary = QGuiApplication::primaryScreen()) {
        const QRect avail = primary->availableGeometry();
        move(avail.center().x() - width() / 2, avail.center().y() - height() / 2);
    }
}

void MainWindow::openRecordingSettings(int initialTab, bool forceAudioOnly)
{
    const bool audioOnly = forceAudioOnly || (m_state->mode() == CaptureMode::AudioOnly);
    RecordingSettingsDialog dlg(m_state->settings(), audioOnly, initialTab, this, m_obs, currentCaptureBaseSize());
    if (dlg.exec() == QDialog::Accepted) {
        const Settings updated = dlg.resultSettings();
        m_state->updateSettings([updated](Settings &s) {
            s.audio = updated.audio;
            s.recording = updated.recording;
        });
    }
}

QSize MainWindow::currentCaptureBaseSize() const
{
    if (m_state->mode() == CaptureMode::Rectangle || m_state->mode() == CaptureMode::AroundMouse) {
        return m_state->target().regionRect.size();
    }
    if (m_state->mode() == CaptureMode::Fullscreen) {
        const QRect b = currentCaptureBoundsPhysical();
        if (b.isValid() && !b.isEmpty()) {
            return b.size();
        }
    }
    if (m_state->mode() == CaptureMode::SpecificWindow && m_state->target().windowRect.isValid()) {
        return m_state->target().windowRect.size();
    }
    if (m_state->mode() == CaptureMode::Game && m_state->target().gameSize.isValid()) {
        return m_state->target().gameSize;
    }
    if (m_state->mode() == CaptureMode::Device && m_obs && m_obs->isInitialized()) {
        const QSize bs = m_obs->baseSize();
        if (bs.width() >= 16 && bs.height() >= 16) {
            return bs;
        }
    }
    const QRect pr = platform::DisplayInfo::primaryDisplay().physicalRect;
    return !pr.isEmpty() ? pr.size() : QSize(1920, 1080);
}

void MainWindow::openFormatSettings(bool forceAudioOnly)
{
    if (m_state->isSessionActive()) {
        m_state->showTransientStatus(tr("Stop recording before changing format settings."));
        return;
    }
    const bool audioOnly = forceAudioOnly || (m_state->mode() == CaptureMode::AudioOnly);
    if (audioOnly) {
        AudioFormatDialog dlg(m_state->settings().audioFormat, this);
        if (dlg.exec() == QDialog::Accepted) {
            const AudioFormatSettings updated = dlg.resultFormat();
            m_state->updateSettings([updated](Settings &s) { s.audioFormat = updated; });
        }
        return;
    }

    VideoFormatDialog dlg(m_state->settings().videoFormat, m_obs->summary().videoEncoders,
                          currentCaptureBaseSize(), m_obs->summary().gpuAdapters, this);
    if (dlg.exec() == QDialog::Accepted) {
        const VideoFormatSettings updated = dlg.resultFormat();
        m_state->updateSettings([updated](Settings &s) { s.videoFormat = updated; });
    }
}

void MainWindow::openAdvancedSettings()
{
    AdvancedDialog dlg(m_state->settings(),
                       m_obs->summary().videoEncoders,
                       m_obs->summary().gpuAdapters,
                       currentCaptureBaseSize(),
                       m_state->mode() != CaptureMode::None,
                       m_state->isSessionActive(),
                       m_state->isElevated(),
                       this,
                       m_state->hotkeyFailures());
    connect(&dlg, &AdvancedDialog::retryHotkeysRequested, m_state, &AppState::requestRetryHotkeys);
    connect(m_state, &AppState::hotkeyStatusChanged, &dlg, [this, &dlg]() {
        dlg.setHotkeyFailures(m_state->hotkeyFailures());
    });
    if (dlg.exec() != QDialog::Accepted) {
        return;
    }
    const Settings updated = dlg.resultSettings();
    const QString prevResolvedLang = i18n::activeLanguage();
    const QString nextResolvedLang = i18n::resolveLanguage(updated.general.language);
    m_state->updateSettings([updated](Settings &s) { s = updated; });
    if (dlg.restartRequested()) {
        m_state->saveSettingsNow();
        if (platform::relaunchSelf(dlg.restartElevated())) {
            close();
        } else {
            m_state->showTransientStatus(tr("Restart was cancelled or failed."));
        }
        return;
    }
    if (nextResolvedLang != prevResolvedLang) {
        m_state->saveSettingsNow();
        if (m_state->isSessionActive()) {
            m_state->showTransientStatus(tr("Language change will take effect after restarting Obscam."));
        } else {
            // Construct parentless so MainWindow's DarkTheme.qss does not cascade onto
            // the native Windows light dialog, then attach transient parent for z-order.
            QMessageBox msg(nullptr);
            msg.setWindowIcon(QIcon(QStringLiteral(":/icons/obscam.svg")));
            msg.setWindowModality(Qt::ApplicationModal);
            msg.setIcon(QMessageBox::Question);
            msg.setWindowTitle(tr("Restart required"));
            msg.setText(tr("Restart Obscam now to apply the selected language (%1)?")
                            .arg(i18n::nativeNameForCode(nextResolvedLang)));
            QPushButton *restartBtn = msg.addButton(tr("Restart now"), QMessageBox::AcceptRole);
            msg.addButton(tr("Later"), QMessageBox::RejectRole);
            msg.setDefaultButton(restartBtn);
            if (platform::isWindowAlwaysOnTop(this)) {
                msg.setWindowFlag(Qt::WindowStaysOnTopHint, true);
            }
            msg.winId();
            if (this->windowHandle() && msg.windowHandle()) {
                msg.windowHandle()->setTransientParent(this->windowHandle());
                msg.adjustSize();
                const QPoint center = frameGeometry().center();
                msg.move(center.x() - msg.width() / 2, center.y() - msg.height() / 2);
            }
            msg.exec();
            if (msg.clickedButton() == restartBtn) {
                const bool elevate = m_state->isElevated()
                                     || (updated.general.uacPolicy == UacPolicy::AlwaysAdmin);
                if (platform::relaunchSelf(elevate)) {
                    close();
                } else {
                    m_state->showTransientStatus(tr("Restart was cancelled or failed."));
                }
                return;
            }
        }
    }
    if (dlg.timerRequested()) {
        armTimer(dlg.requestedTimer());
    }
}

void MainWindow::minimizeToTray(bool silent)
{
    if (m_tray && m_tray->isAvailable()) {
        if (!windowHandle()) {
            // Materialize the native HWND so OS/external WM_CLOSE signals reach
            // MainWindow even when started straight into the tray.
            winId();
        }
        m_tray->show();
        hide();
        refreshTrayState();
        if (!silent) {
            m_tray->showBalloon(QStringLiteral("Obscam"),
                                tr("Obscam is running in the system tray."),
                                m_state->settings().general.suppressTrayBalloons);
        }
    } else {
        showMinimized();
    }
}

void MainWindow::restoreFromTray()
{
    if (isMinimized()) {
        showNormal();
    } else if (!isVisible()) {
        show();
    }
    raise();
    activateWindow();
    refreshTrayState();
}

void MainWindow::toggleTrayVisibility()
{
    if (isVisible() && !isMinimized()) {
        minimizeToTray(true);
    } else {
        restoreFromTray();
    }
}

void MainWindow::openAutoCompleteDialog()
{
    QWidget *anchor = isVisible() ? static_cast<QWidget *>(this) : nullptr;
    AutoCompleteDialog dlg(m_state->settings().autoComplete, anchor);
    if (dlg.exec() == QDialog::Accepted) {
        const AutoCompleteSettings updated = dlg.resultSettings();
        m_state->updateSettings([updated](Settings &s) { s.autoComplete = updated; });
    }
}

void MainWindow::openScheduleListDialog()
{
    QWidget *anchor = isVisible() ? static_cast<QWidget *>(this) : nullptr;
    ScheduleListDialog dlg(m_scheduleManager, m_state->settings().ui.lastRegionRect, anchor);
    dlg.exec();
    refreshScheduleSummary();
}

void MainWindow::openRecoveryDialog(const QString &initialFile)
{
    QWidget *anchor = isVisible() ? static_cast<QWidget *>(this) : nullptr;
    RecoveryDialog dlg(m_state->settings().general.outputFolder, anchor);
    connect(&dlg, &RecoveryDialog::playRequested, this, [this](const QString &path) {
        openPlayerWindow(path, false);
    });
    if (!initialFile.isEmpty()) {
        QTimer::singleShot(100, &dlg, [&dlg, initialFile]() {
            dlg.startRecoveryForFile(initialFile);
        });
    }
    dlg.exec();
}

void MainWindow::openPlayerWindow(const QString &initialFile, bool enterEditMode)
{
    for (auto it = m_players.begin(); it != m_players.end();) {
        if (it->isNull()) {
            it = m_players.erase(it);
        } else {
            ++it;
        }
    }

    auto *pw = new PlayerWindow(m_state->settings().general.outputFolder, nullptr);
    const int offset = static_cast<int>(m_players.size() % 8) * 28;
    const QScreen *scr = screen() ? screen() : QGuiApplication::primaryScreen();
    if (scr) {
        const QRect avail = scr->availableGeometry();
        const int x = qBound(avail.left(), avail.center().x() - pw->width() / 2 + offset, avail.right() - 120);
        const int y = qBound(avail.top(), avail.center().y() - pw->height() / 2 + offset, avail.bottom() - 120);
        pw->move(x, y);
    }

    connect(pw, &PlayerWindow::exportCompleted, this, [this](const QString &outPath) {
        if (m_libraryIndex) {
            m_libraryIndex->notifyFileSaved(outPath);
        }
        openPlayerWindow(outPath, false);
    });

    m_players.append(pw);
    pw->show();
    pw->raise();
    pw->activateWindow();
    if (!initialFile.isEmpty()) {
        pw->openFile(initialFile, enterEditMode);
    }
}

void MainWindow::armTimer(const TimerSettings &ts)
{
    cancelTimer();
    const QDateTime now = QDateTime::currentDateTime();
    QDateTime target;
    if (ts.startByDelay) {
        target = now.addSecs(qMax(1, ts.delayMinutes) * 60);
    } else {
        target = QDateTime(now.date(), ts.startAtTime.isValid() ? ts.startAtTime : now.time().addSecs(60));
        if (target <= now) {
            target = target.addDays(1);
        }
    }
    m_timerWaiting = std::make_unique<TimerWaitingDialog>(target, ts.minimizeToTray, nullptr);
    connect(m_timerWaiting.get(), &TimerWaitingDialog::timerExpired, this, [this](bool minTray) {
        m_timerWaiting.reset();
        if (m_closing) return;
        if (minTray) {
            minimizeToTray(true);
        }
        if (m_state->targetReady() && !m_state->isSessionActive()) {
            m_recorder->startImmediate();
        } else {
            m_state->showTransientStatus(tr("Timer expired, but no recording target was ready."));
        }
    });
    connect(m_timerWaiting.get(), &TimerWaitingDialog::timerCancelled, this, [this]() {
        m_timerWaiting.reset();
        m_state->showTransientStatus(tr("Timer recording cancelled."));
    });
    m_timerWaiting->show();
    m_timerWaiting->raise();
}

void MainWindow::cancelTimer()
{
    if (m_timerWaiting) {
        m_timerWaiting->blockSignals(true);
        m_timerWaiting->close();
        m_timerWaiting.reset();
    }
}

void MainWindow::onScheduleStartRequested(const ScheduleEntry &entry, int durationSeconds, const QDateTime &endAt)
{
    if (m_closing || m_state->isSessionActive()) {
        Log::info(QStringLiteral("schedule"),
                  QStringLiteral("Skipped schedule '%1' because a recording session is active.").arg(entry.name));
        return;
    }
    if (entry.targetType == ScheduleTargetType::Fullscreen) {
        m_state->setMode(CaptureMode::Fullscreen);
        const auto displays = platform::DisplayInfo::enumerate();
        CaptureTarget t = m_state->target();
        if (entry.displayIndex >= 0 && entry.displayIndex < displays.size()) {
            t.displayId = displays[entry.displayIndex].deviceName;
            t.displayName = tr("Display %1").arg(entry.displayIndex + 1);
        } else {
            t.displayId = platform::DisplayInfo::primaryDisplay().deviceName;
            t.displayName = tr("Display 1");
        }
        m_state->setTarget(t);
    } else if (entry.targetType == ScheduleTargetType::Rectangle) {
        m_state->setMode(CaptureMode::Rectangle);
        CaptureTarget t = m_state->target();
        t.regionRect = entry.regionRect;
        t.regionVisible = true;
        m_state->setTarget(t);
    }
    if (!m_state->targetReady()) {
        m_state->showTransientStatus(
            tr("Scheduled recording '%1' skipped: %2").arg(entry.name, m_state->notReadyReason()));
        return;
    }
    if (m_scheduleManager) {
        m_scheduleManager->setActiveRecordingSchedule(entry.id, endAt, entry.afterAction);
    }
    m_recorder->setExternalTimeLimitMs(static_cast<qint64>(durationSeconds) * 1000);
    m_recorder->startImmediate();
    if (m_tray && !isVisible()) {
        m_tray->showBalloon(QStringLiteral("Obscam"),
                            tr("Started scheduled recording: %1").arg(entry.name),
                            m_state->settings().general.suppressTrayBalloons);
    }
}

void MainWindow::onScheduleStopRequested(PostRecordAction action, const QString &scheduleName)
{
    m_recorder->stopWithPostAction(action, tr("Scheduled recording '%1' completed").arg(scheduleName));
}

void MainWindow::executePostRecordAction(PostRecordAction action)
{
    if (m_closing || action == PostRecordAction::DoNothing) {
        return;
    }
    if (action == PostRecordAction::StartNewRecording) {
        QTimer::singleShot(180, this, [this]() {
            if (!m_closing && m_state->targetReady() && !m_state->isSessionActive()) {
                m_recorder->startImmediate();
            }
        });
        return;
    }
    if (action == PostRecordAction::ExitApp) {
        QTimer::singleShot(150, this, &QWidget::close);
        return;
    }
    if (action == PostRecordAction::ShutDown || action == PostRecordAction::Hibernate) {
        const bool isHib = (action == PostRecordAction::Hibernate);
        ShutdownCountdownDialog dlg(isHib, 15, nullptr);
        if (dlg.exec() == QDialog::Accepted) {
            m_state->saveSettingsNow();
            QString err;
            const bool ok = isHib ? platform::SystemPower::hibernate(&err)
                                  : platform::SystemPower::shutdown(&err);
            if (!ok) {
                m_state->showTransientStatus(err);
            }
        }
    }
}

void MainWindow::refreshTrayState()
{
    if (!m_tray) return;
    const QString hint = (m_scheduleManager && !m_scheduleManager->entries().isEmpty())
                             ? m_scheduleManager->summaryText()
                             : QString();
    m_tray->updateState(m_state->phase(), m_state->targetReady(), isVisible() && !isMinimized(), hint);
}

void MainWindow::refreshScheduleSummary()
{
    if (m_settingsView && m_scheduleManager) {
        m_settingsView->setScheduleSummary(m_scheduleManager->summaryText());
    }
    refreshTrayState();
}

void MainWindow::syncAutoStartRegistry()
{
    const bool want = m_state->settings().general.runOnStartup;
    if (want == m_lastRunOnStartup) {
        return;
    }
    m_lastRunOnStartup = want;
    QString err;
    if (!platform::AutoStart::setEnabled(want, &err) && !err.isEmpty()) {
        m_state->showTransientStatus(err);
    }
}

void MainWindow::startFullscreenOnStartup()
{
    if (m_closing || m_state->isSessionActive()) return;
    const int idx = m_state->settings().general.recordOnStartupDisplay;
    const auto displays = platform::DisplayInfo::enumerate();
    CaptureTarget t = m_state->target();
    if (idx >= 0 && idx < displays.size()) {
        t.displayId = displays[idx].deviceName;
        t.displayName = tr("Display %1").arg(idx + 1);
    } else {
        t.displayId = platform::DisplayInfo::primaryDisplay().deviceName;
        t.displayName = tr("Display 1");
    }
    m_state->setTarget(t);
    m_state->setMode(CaptureMode::Fullscreen);
    if (m_state->targetReady()) {
        m_recorder->startImmediate();
    }
}

void MainWindow::openPresetsMenu()
{
    auto *menu = new QMenu(this);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    menu->setStyleSheet(QStringLiteral(
        "QMenu { background-color: #1f2b3a; border: 1px solid #38495e; color: #e2e8f0; padding: 4px 0; font-size: 12px; }"
        "QMenu::item { padding: 5px 28px 5px 22px; }"
        "QMenu::item:selected { background-color: #2d5f9e; color: #ffffff; }"
        "QMenu::item:disabled { color: #64748b; }"
        "QMenu::separator { height: 1px; background: #334356; margin: 4px 0; }"));

    const bool locked = m_state->isSessionActive();
    const QVector<BuiltInPreset> builtins = FormatPresets::builtIn(m_obs->summary().videoEncoders);
    int lastGroup = -1;
    for (const BuiltInPreset &bp : builtins) {
        if (lastGroup >= 0 && bp.group != lastGroup) {
            menu->addSeparator();
        }
        lastGroup = bp.group;
        QAction *act = menu->addAction(bp.label);
        act->setEnabled(!locked);
        const VideoFormatSettings fmt = bp.format;
        const QString lbl = bp.label;
        connect(act, &QAction::triggered, this, [this, fmt, lbl]() {
            if (m_state->isSessionActive()) {
                return;
            }
            m_state->updateSettings([fmt](Settings &s) { s.videoFormat = fmt; });
            m_state->showTransientStatus(tr("Preset applied: %1").arg(lbl));
        });
    }

    menu->addSeparator();
    QMenu *userMenu = menu->addMenu(tr("User Presets"));
    const QVector<UserFormatPreset> userPresets = m_state->settings().userPresets;
    if (!userPresets.isEmpty()) {
        for (const UserFormatPreset &up : userPresets) {
            QAction *act = userMenu->addAction(up.name);
            act->setEnabled(!locked);
            const VideoFormatSettings fmt = up.format;
            const QString name = up.name;
            connect(act, &QAction::triggered, this, [this, fmt, name]() {
                if (m_state->isSessionActive()) {
                    return;
                }
                m_state->updateSettings([fmt](Settings &s) { s.videoFormat = fmt; });
                m_state->showTransientStatus(tr("Preset applied: %1").arg(name));
            });
        }
        userMenu->addSeparator();
    }

    connect(userMenu->addAction(tr("Add a Preset")), &QAction::triggered, this, [this]() {
        QString name;
        const auto existing = m_state->settings().userPresets;
        if (PresetManagerDialog::promptPresetName(
                tr("Add a New Preset"),
                tr("You can save the current format settings as a new preset.\n"
                   "Enter a name for the new preset."),
                QString(), existing, -1, this, &name)) {
            const VideoFormatSettings snap = m_state->settings().videoFormat;
            m_state->updateSettings([name, snap](Settings &s) {
                s.userPresets.push_back(UserFormatPreset{name, snap});
            });
            m_state->showTransientStatus(tr("Preset saved: %1").arg(name));
        }
    });

    connect(userMenu->addAction(tr("Edit Presets")), &QAction::triggered, this, [this]() {
        PresetManagerDialog dlg(m_state->settings().userPresets, m_state->settings().videoFormat, this);
        if (dlg.exec() == QDialog::Accepted) {
            const auto updated = dlg.resultPresets();
            m_state->updateSettings([updated](Settings &s) { s.userPresets = updated; });
        }
    });

    const QPoint anchorTop = m_settingsView->presetsAnchorGlobal();
    const QSize hint = menu->sizeHint();
    QPoint pos(anchorTop.x(), anchorTop.y() - hint.height() - 2);
    if (QScreen *scr = QGuiApplication::screenAt(anchorTop)) {
        const QRect avail = scr->availableGeometry();
        if (pos.y() < avail.top()) {
            pos.setY(anchorTop.y() + 28);
        }
        if (pos.x() + hint.width() > avail.right()) {
            pos.setX(avail.right() - hint.width());
        }
    }
    menu->exec(pos);
}

void MainWindow::openImageLogoSettings()
{
    ImageSettingsDialog dlg(m_state->settings().image, this);
    if (dlg.exec() == QDialog::Accepted) {
        const ImageSettings updated = dlg.resultImageSettings();
        m_state->updateSettings([updated](Settings &s) { s.image = updated; });
    }
}

void MainWindow::onMeterTick()
{
    if (!m_obs || !m_obs->isInitialized()) {
        return;
    }
    float sl = 0.0f, sr = 0.0f, ml = 0.0f, mr = 0.0f;
    m_obs->audioRouter().speakerLevels(sl, sr);
    m_obs->audioRouter().micLevels(ml, mr);
    m_toolbar->setSpeakerLevels(sl, sr);
    m_toolbar->setMicLevels(ml, mr);
    if (m_regionFrame && m_regionFrame->isVisible()) {
        m_regionFrame->setAudioLevels(qMax(sl, sr), qMax(ml, mr));
    }
    if (m_devicePreview && m_devicePreview->isVisible()) {
        m_devicePreview->setAudioLevels(sl, sr);
        if (++m_deviceSizeCheckTick >= 15) {
            m_deviceSizeCheckTick = 0;
            maybeSyncDeviceNativeSize();
        }
    }
}

void MainWindow::maybeSyncDeviceNativeSize()
{
    if (!m_obs || !m_obs->isInitialized() || m_state->isSessionActive()
        || m_state->mode() != CaptureMode::Device) {
        return;
    }
    const CaptureTarget &t = m_state->target();
    if (t.deviceId.isEmpty() || t.deviceUseCustomFormat) {
        return;
    }
    obs_source_t *src = m_obs->sceneGraph().primarySource();
    if (!src) {
        return;
    }
    const uint32_t sw = obs_source_get_width(src);
    const uint32_t sh = obs_source_get_height(src);
    if (sw < 16 || sh < 16) {
        return;
    }
    const int rot = ((t.deviceRotateDeg % 360) + 360) % 360;
    const bool swapped = (rot == 90 || rot == 270);
    const int cw = (static_cast<int>(swapped ? sh : sw) + 3) & ~3;
    const int ch = (static_cast<int>(swapped ? sw : sh) + 1) & ~1;
    if (m_obs->baseSize() != QSize(cw, ch)) {
        m_recorder->syncIdleSources();
    }
}

QRect MainWindow::activeDisplayGeometry() const
{
    if (m_state->mode() == CaptureMode::Fullscreen && m_state->target().displayId != QLatin1String("all")) {
        const QRect lr = platform::DisplayInfo::findByDeviceName(m_state->target().displayId).logicalRect;
        if (lr.isValid() && !lr.isEmpty()) {
            return lr;
        }
    }
    const QRect pr = platform::DisplayInfo::primaryDisplay().logicalRect;
    if (pr.isValid() && !pr.isEmpty()) {
        return pr;
    }
    return QRect(0, 0, 1920, 1080);
}

QRect MainWindow::countdownTargetGeometry() const
{
    const CaptureMode mode = m_state->mode();
    const CaptureTarget &t = m_state->target();
    if (mode == CaptureMode::Rectangle || mode == CaptureMode::AroundMouse) {
        const QRect phys = (m_regionFrame && m_regionFrame->isVisible() && m_regionFrame->innerRect().isValid())
                               ? m_regionFrame->innerRect()
                               : t.regionRect;
        if (phys.isValid() && !phys.isEmpty()) {
            return platform::DisplayInfo::physicalToLogical(phys);
        }
    } else if (mode == CaptureMode::SpecificWindow) {
        if (t.windowState == TargetWindowState::Selected && t.windowRect.isValid() && !t.windowRect.isEmpty()) {
            return platform::DisplayInfo::physicalToLogical(t.windowRect);
        }
    } else if (mode == CaptureMode::Game) {
        if (!t.gameMinimized && t.gameWindowRect.isValid() && !t.gameWindowRect.isEmpty()) {
            return platform::DisplayInfo::physicalToLogical(t.gameWindowRect);
        }
    } else if (mode == CaptureMode::Device) {
        if (m_devicePreview && m_devicePreview->isVisible() && !m_devicePreview->isMinimized()) {
            const QRect g = m_devicePreview->frameGeometry();
            if (g.isValid() && !g.isEmpty()) {
                return g;
            }
        }
    }
    return activeDisplayGeometry();
}

void MainWindow::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    platform::applyWindows11RoundedCorners(this, true);
    applyWindowAttributes(true);
    m_recButton->raise();
    refreshTrayState();
}

void MainWindow::toggleRegionVisible()
{
    if (m_state->mode() != CaptureMode::Rectangle) {
        return;
    }
    CaptureTarget t = m_state->target();
    t.regionVisible = !t.regionVisible;
    m_state->setTarget(t);
    syncOverlaysForMode(false);
    m_state->showTransientStatus(t.regionVisible
                                     ? tr("Rectangle frame shown.")
                                     : tr("Rectangle frame hidden (Ctrl+Alt+H to show)."));
}

void MainWindow::startAreaSelection()
{
    if (m_pickerActive) {
        return;
    }
    if (m_state->isSessionActive()) {
        m_state->showTransientStatus(tr("Stop recording before changing the capture area."));
        return;
    }
    m_pickerActive = true;
    m_regionFrame->setDisplayMode(RegionFrameWindow::DisplayMode::Hidden);
    if (m_fullscreenBar) {
        m_fullscreenBar->setActive(false);
    }
    QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents, 30);
    m_picker->begin(WindowPickerOverlay::Mode::Area, platform::WindowTracker::currentProcessId());
}

void MainWindow::startWindowPicker()
{
    if (m_state->isSessionActive()) {
        m_state->showTransientStatus(tr("Stop recording before changing the target window."));
        return;
    }
    m_pickerActive = true;
    m_regionFrame->setDisplayMode(RegionFrameWindow::DisplayMode::Hidden);
    if (m_fullscreenBar) {
        m_fullscreenBar->setActive(false);
    }
    QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents, 30);
    m_picker->begin(WindowPickerOverlay::Mode::Window, platform::WindowTracker::currentProcessId());
}

void MainWindow::openCustomRegionSizeDialog()
{
    if (m_state->isSessionActive()) {
        return;
    }
    CustomSizeDialog dlg(m_state->target().regionRect.size(), tr("Custom size"), this);
    if (dlg.exec() == QDialog::Accepted) {
        CaptureTarget t = m_state->target();
        t.regionRect.setSize(dlg.resultSize());
        t.regionVisible = true;
        m_state->updateSettings([r = t.regionRect](Settings &s) { s.ui.lastRegionRect = r; });
        m_state->recordRecentRegion(t.regionRect);
        m_state->setTarget(t);
    }
}

void MainWindow::openDeviceSelectionDialog()
{
    if (m_state->isSessionActive()) {
        m_state->showTransientStatus(tr("Stop recording before changing the capture device."));
        return;
    }
    QWidget *anchor = (m_devicePreview && m_devicePreview->isVisible())
                          ? static_cast<QWidget *>(m_devicePreview.get())
                          : static_cast<QWidget *>(this);
    DeviceSelectionDialog dlg(m_state->target(), m_obs, anchor);
    if (dlg.exec() == QDialog::Accepted) {
        CaptureTarget updated = dlg.resultTarget();
        updated.devicePreviewOpen = (m_devicePreview && m_devicePreview->isVisible());
        m_state->setTarget(updated);
    }
}

void MainWindow::syncOverlaysForMode(bool allowAutoPicker)
{
    const CaptureMode prevMode = m_lastOverlayMode;
    const CaptureMode mode = m_state->mode();
    m_lastOverlayMode = mode;
    const CaptureTarget &t = m_state->target();
    const auto &r = m_state->settings().recording;
    const bool exclude = r.enhancedCapture && r.excludeFromCapture;
    m_regionFrame->applyExclusion(exclude);
    if (m_fullscreenBar) {
        m_fullscreenBar->applyExclusion(exclude);
    }

    if (mode != CaptureMode::Rectangle && m_regionFrame->isBlurActive()) {
        m_regionFrame->setBlurActive(false);
        if (mode != CaptureMode::Fullscreen || !m_fullscreenBar || !m_fullscreenBar->isBlurActive()) {
            m_recorder->setRegionBlur(false);
        }
    }
    if (mode != CaptureMode::Fullscreen && m_fullscreenBar) {
        if (m_fullscreenBar->isBlurActive()) {
            m_fullscreenBar->setBlurActive(false);
            if (mode != CaptureMode::Rectangle || !m_regionFrame->isBlurActive()) {
                m_recorder->setRegionBlur(false);
            }
        }
        m_fullscreenBar->setActive(false);
    }
    if (mode != CaptureMode::Game && m_gameMonitor) {
        m_gameMonitor->setActive(false);
    }
    if (mode != CaptureMode::Device && m_devicePreview) {
        m_devicePreview->hidePreview();
    }
    if (mode == CaptureMode::Device && m_webcamPreview) {
        m_webcamPreview->hidePreview();
    }
    if (!isScreenMode(mode) && m_drawingOverlay && m_drawingOverlay->isActive()) {
        setDrawingModeActive(false);
    }

    if (mode == CaptureMode::Game) {
        m_aroundMouse->setActive(false);
        m_windowTracker->clear();
        m_regionFrame->setDisplayMode(RegionFrameWindow::DisplayMode::Hidden);

        if (allowAutoPicker && prevMode != CaptureMode::Game && m_allowUacPrompt
            && platform::UacHelper::shouldElevateForGameMode(m_state->settings().general.uacPolicy,
                                                             m_state->isElevated())) {
            m_state->saveSettingsNow();
            if (platform::UacHelper::relaunchForGameMode()) {
                close();
                return;
            }
            m_state->showTransientStatus(
                tr("Administrator elevation was cancelled; running Game mode as standard user."));
        }
        if (m_gameMonitor) {
            m_gameMonitor->setActive(true);
        }
        return;
    }

    if (mode == CaptureMode::Device) {
        m_aroundMouse->setActive(false);
        m_windowTracker->clear();
        m_regionFrame->setDisplayMode(RegionFrameWindow::DisplayMode::Hidden);

        m_deviceSizeCheckTick = 0;
        if (m_devicePreview) {
            m_devicePreview->showPreview(this);
        }
        if (!t.devicePreviewOpen) {
            CaptureTarget updated = t;
            updated.devicePreviewOpen = true;
            m_state->setTarget(updated);
        }
        if (allowAutoPicker && prevMode != CaptureMode::Device && t.deviceId.isEmpty() && isVisible()) {
            QTimer::singleShot(80, this, [this]() {
                if (m_state->mode() == CaptureMode::Device && m_state->target().deviceId.isEmpty()
                    && m_devicePreview && m_devicePreview->isVisible()) {
                    openDeviceSelectionDialog();
                }
            });
        }
        return;
    }

    if (mode == CaptureMode::Rectangle) {
        m_aroundMouse->setActive(false);
        m_windowTracker->clear();
        m_regionFrame->setInnerRect(t.regionRect);
        m_regionFrame->setDisplayMode((!m_pickerActive && t.regionVisible)
                                          ? RegionFrameWindow::DisplayMode::Interactive
                                          : RegionFrameWindow::DisplayMode::Hidden);
        return;
    }

    if (mode == CaptureMode::AroundMouse) {
        m_windowTracker->clear();
        m_regionFrame->setInnerRect(t.regionRect);
        m_regionFrame->setDisplayMode(m_pickerActive
                                          ? RegionFrameWindow::DisplayMode::Hidden
                                          : RegionFrameWindow::DisplayMode::PassiveAroundMouse);
        m_aroundMouse->setActive(true);
        return;
    }

    if (mode == CaptureMode::SpecificWindow) {
        m_aroundMouse->setActive(false);
        if ((t.windowState == TargetWindowState::Selected || t.windowState == TargetWindowState::Minimized)
            && t.windowHandle != 0) {
            if (!m_windowTracker->isTracking() || m_windowTracker->tracked().hwnd != t.windowHandle) {
                const platform::WindowInfo info = platform::WindowTracker::inspectWindow(t.windowHandle);
                if (info.isValid()) {
                    m_windowTracker->track(info);
                }
            }
            if (!m_pickerActive && t.windowState == TargetWindowState::Selected && t.windowRect.isValid()) {
                m_regionFrame->setInnerRect(t.windowRect);
                m_regionFrame->setDisplayMode(RegionFrameWindow::DisplayMode::PassiveWindow);
            } else {
                m_regionFrame->setDisplayMode(RegionFrameWindow::DisplayMode::Hidden);
            }
        } else {
            m_windowTracker->clear();
            m_regionFrame->setDisplayMode(RegionFrameWindow::DisplayMode::Hidden);
            if (allowAutoPicker && !m_pickerActive && isVisible()) {
                QTimer::singleShot(80, this, [this]() {
                    if (m_state->mode() == CaptureMode::SpecificWindow
                        && m_state->target().windowState == TargetWindowState::None
                        && !m_pickerActive) {
                        startWindowPicker();
                    }
                });
            }
        }
        return;
    }

    m_aroundMouse->setActive(false);
    m_windowTracker->clear();
    m_regionFrame->setDisplayMode(RegionFrameWindow::DisplayMode::Hidden);

    if (mode == CaptureMode::Fullscreen && m_fullscreenBar) {
        m_fullscreenBar->setActive(!m_pickerActive);
        return;
    }

    if (mode == CaptureMode::None && t.windowState != TargetWindowState::None) {
        CaptureTarget cleared = t;
        cleared.windowHandle = 0;
        cleared.processId = 0;
        cleared.executableName.clear();
        cleared.windowClass.clear();
        cleared.windowTitle.clear();
        cleared.windowRect = {};
        cleared.windowState = TargetWindowState::None;
        cleared.regionBlur = false;
        m_state->setTarget(cleared);
    }
}

void MainWindow::syncOverlayGeometry()
{
    if (m_pickerActive) {
        return;
    }
    const CaptureMode mode = m_state->mode();
    const CaptureTarget &t = m_state->target();
    if (mode == CaptureMode::Rectangle) {
        m_regionFrame->setInnerRect(t.regionRect);
    } else if (mode == CaptureMode::Fullscreen && m_fullscreenBar) {
        m_fullscreenBar->syncTargetDisplay();
    } else if (mode == CaptureMode::AroundMouse) {
        m_regionFrame->setInnerRect(t.regionRect);
    } else if (mode == CaptureMode::SpecificWindow) {
        if (t.windowState == TargetWindowState::Selected && t.windowRect.isValid()) {
            m_regionFrame->setInnerRect(t.windowRect);
            m_regionFrame->setDisplayMode(RegionFrameWindow::DisplayMode::PassiveWindow);
        } else {
            m_regionFrame->setDisplayMode(RegionFrameWindow::DisplayMode::Hidden);
        }
    }
    if (m_drawingOverlay && m_drawingOverlay->isActive()) {
        const QRect b = currentCaptureBoundsPhysical();
        if (b.isValid()) {
            m_drawingOverlay->setBoundsPhysical(b);
            if (m_drawingToolbar && m_drawingToolbar->isVisible()) {
                m_drawingToolbar->raise();
            }
        }
    }
}

QRect MainWindow::currentCaptureBoundsPhysical() const
{
    const CaptureMode mode = m_state->mode();
    const CaptureTarget &t = m_state->target();
    if (mode == CaptureMode::Rectangle || mode == CaptureMode::AroundMouse) {
        return t.regionRect;
    }
    if (mode == CaptureMode::SpecificWindow) {
        return t.windowState == TargetWindowState::Selected ? t.windowRect : QRect();
    }
    if (mode == CaptureMode::Fullscreen) {
        if (t.displayId == QLatin1String("all")) {
            return platform::DisplayInfo::virtualPhysicalBounds();
        }
        return platform::DisplayInfo::findByDeviceName(t.displayId).physicalRect;
    }
    return {};
}

void MainWindow::toggleDrawingMode()
{
    setDrawingModeActive(!(m_drawingOverlay && m_drawingOverlay->isActive()));
}

void MainWindow::setDrawingModeActive(bool active)
{
    if (!m_drawingOverlay || !m_drawingToolbar) {
        return;
    }
    if (!active) {
        const bool wasActive = m_drawingOverlay->isActive();
        m_drawingToolbar->hideToolbar();
        m_drawingOverlay->setActive(false);
        if (wasActive) {
            emit drawingActiveChanged(false);
        }
        return;
    }
    const QRect bounds = currentCaptureBoundsPhysical();
    if (!isScreenMode(m_state->mode()) || !bounds.isValid() || bounds.width() < 16 || bounds.height() < 16) {
        m_state->showTransientStatus(tr("Drawing mode is available in Screen Recording Mode."));
        return;
    }
    m_drawingOverlay->setActive(true, bounds);
    m_drawingToolbar->showDockedTo(bounds);
    emit drawingActiveChanged(true);
}

void MainWindow::toggleWebcamPreview()
{
    if (!m_webcamPreview) return;
    if (m_state->mode() == CaptureMode::Device) {
        m_state->showTransientStatus(tr("Webcam preview is already shown in Device Recording Mode."));
        return;
    }
    m_webcamPreview->togglePreview();
}

void MainWindow::toggleWebcamMaximize()
{
    if (m_webcamPreview && m_webcamPreview->isVisible()) {
        m_webcamPreview->toggleMaximize();
    }
}

void MainWindow::handleDrawingHotkey(int hotkeyActionId)
{
    if (!m_drawingOverlay || !m_drawingOverlay->isActive()) {
        return;
    }
    using A = platform::HotkeyAction;
    switch (static_cast<A>(hotkeyActionId)) {
    case A::DrawWhiteboard: m_drawingOverlay->toggleWhiteboard(); break;
    case A::DrawCursor: m_drawingOverlay->setTool(DrawingTool::Cursor); break;
    case A::DrawPen: m_drawingOverlay->setTool(DrawingTool::Pen); break;
    case A::DrawHighlighter: m_drawingOverlay->setTool(DrawingTool::Highlighter); break;
    case A::DrawLine: m_drawingOverlay->setTool(DrawingTool::Line); break;
    case A::DrawArrow: m_drawingOverlay->setTool(DrawingTool::Arrow); break;
    case A::DrawBox: m_drawingOverlay->setTool(DrawingTool::Box); break;
    case A::DrawEllipse: m_drawingOverlay->setTool(DrawingTool::Ellipse); break;
    case A::DrawNumbering: m_drawingOverlay->setTool(DrawingTool::Numbering); break;
    case A::DrawTextTool: m_drawingOverlay->setTool(DrawingTool::Text); break;
    case A::DrawEraser: m_drawingOverlay->setTool(DrawingTool::Eraser); break;
    case A::DrawClearAll: m_drawingOverlay->clearAll(); break;
    default: break;
    }
}

void MainWindow::bindTargetWindow(const platform::WindowInfo &info)
{
    if (!info.isValid()) {
        return;
    }
    CaptureTarget t = m_state->target();
    t.windowHandle = info.hwnd;
    t.processId = info.pid;
    t.executableName = info.exeName;
    t.windowClass = info.className;
    t.windowTitle = info.title.isEmpty() ? info.exeName : info.title;
    t.windowRect = info.visibleRect;
    t.windowState = info.minimized ? TargetWindowState::Minimized : TargetWindowState::Selected;
    m_windowTracker->track(info);
    m_state->setTarget(t);
    syncOverlaysForMode(false);
}

void MainWindow::onTrackedWindowUpdated(const platform::WindowInfo &info)
{
    if (m_state->mode() != CaptureMode::SpecificWindow || m_state->target().windowHandle != info.hwnd) {
        return;
    }
    CaptureTarget t = m_state->target();
    t.windowTitle = info.title.isEmpty() ? info.exeName : info.title;
    t.windowRect = info.visibleRect;
    t.windowState = info.minimized ? TargetWindowState::Minimized : TargetWindowState::Selected;
    m_state->setTarget(t);
}

void MainWindow::onTrackedWindowLost()
{
    if (m_state->mode() != CaptureMode::SpecificWindow) {
        return;
    }
    m_regionFrame->setDisplayMode(RegionFrameWindow::DisplayMode::Hidden);
    if (m_state->isSessionActive()) {
        CaptureTarget t = m_state->target();
        t.windowState = TargetWindowState::Lost;
        m_state->setTarget(t);
        m_recorder->onTargetWindowLost();
        return;
    }
    CaptureTarget cleared = m_state->target();
    cleared.windowHandle = 0;
    cleared.processId = 0;
    cleared.executableName.clear();
    cleared.windowClass.clear();
    cleared.windowTitle.clear();
    cleared.windowRect = {};
    cleared.windowState = TargetWindowState::None;
    m_state->setTarget(cleared);
    m_state->setMode(CaptureMode::None);
    m_state->showTransientStatus(tr("Target window was closed."));
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    m_closing = true;
    for (const QPointer<PlayerWindow> &pw : m_players) {
        if (pw) {
            pw->close();
        }
    }
    m_players.clear();
    cancelTimer();
    if (m_scheduleManager) {
        m_scheduleManager->stop();
    }
    if (m_autoComplete) {
        m_autoComplete->shutdown();
    }
    if (m_autoPause) {
        m_autoPause->shutdown();
    }
    if (m_libraryIndex) {
        m_libraryIndex->shutdown();
    }
    if (m_tray) {
        m_tray->hide();
    }
    if (m_meterTimer) {
        m_meterTimer->stop();
    }
    if (m_aroundMouse) {
        m_aroundMouse->setActive(false);
    }
    if (m_windowTracker) {
        m_windowTracker->clear();
    }
    if (m_gameMonitor) {
        m_gameMonitor->setActive(false);
    }
    if (m_fpsHud) {
        m_fpsHud->hideOverlay();
    }
    if (m_devicePreview) {
        m_devicePreview->hidePreview();
    }
    if (m_drawingToolbar) {
        m_drawingToolbar->hideToolbar();
    }
    if (m_drawingOverlay) {
        m_drawingOverlay->setActive(false);
    }
    if (m_webcamPreview) {
        m_webcamPreview->hidePreview();
    }
    if (m_overlayController) {
        m_overlayController->shutdown();
    }
    if (m_picker) {
        m_picker->hide();
    }
    if (m_regionFrame) {
        m_regionFrame->setDisplayMode(RegionFrameWindow::DisplayMode::Hidden);
    }
    if (m_fullscreenBar) {
        m_fullscreenBar->setActive(false);
    }
    if (m_countdown) {
        m_countdown->hide();
    }
    if (m_savedToast) {
        m_savedToast->hide();
    }
    m_state->updateSettings([p = pos()](Settings &s) {
        s.ui.hasWindowPosition = true;
        s.ui.windowPosition = p;
    });
    QWidget::closeEvent(event);
    QCoreApplication::quit();
}

bool MainWindow::nativeEvent(const QByteArray &eventType, void *message, qintptr *result)
{
#ifdef _WIN32
    if (eventType == "windows_generic_MSG" && message && result) {
        const auto *msg = static_cast<MSG *>(message);
        if (msg->message == WM_NCHITTEST) {
            RECT winRect{};
            if (GetWindowRect(msg->hwnd, &winRect)) {
                const qreal dpr = devicePixelRatioF();
                const int localX = qRound((GET_X_LPARAM(msg->lParam) - winRect.left) / dpr);
                const int localY = qRound((GET_Y_LPARAM(msg->lParam) - winRect.top) / dpr);
                if (localY >= 0 && localY < kTitleBarHeight) {
                    if (!m_titleBar || !m_titleBar->isInteractivePoint(QPoint(localX, localY))) {
                        *result = HTCAPTION;
                        return true;
                    }
                }
            }
        }
    }
#else
    Q_UNUSED(eventType)
    Q_UNUSED(message)
    Q_UNUSED(result)
#endif
    return QWidget::nativeEvent(eventType, message, result);
}

} // namespace obscam::ui
