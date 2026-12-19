#include "core/AppState.h"
#include "core/I18n.h"
#include "core/Log.h"
#include "core/SettingsStore.h"
#include "obs/EncoderFactory.h"
#include "obs/ObsEngine.h"
#include "obs/StillCapture.h"
#include "platform/HotkeyManager.h"
#include "platform/UacHelper.h"
#include "platform/WindowUtils.h"
#include "services/RecorderController.h"
#include "ui/shell/MainWindow.h"
#include "ui/widgets/HotkeyField.h"

#include <QApplication>
#include <QCoreApplication>
#include <QDir>
#include <QIcon>
#include <QStandardPaths>
#include <QTimer>
#include <algorithm>

int main(int argc, char *argv[])
{
    // Keep Qt Multimedia on the native Windows WASAPI backend (used strictly
    // for QAudioSink/QMediaDevices) so no second FFmpeg ABI is ever loaded.
    qputenv("QT_MEDIA_BACKEND", "windows");
    QApplication::setHighDpiScaleFactorRoundingPolicy(Qt::HighDpiScaleFactorRoundingPolicy::PassThrough);

    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("Obscam"));
    app.setApplicationVersion(QStringLiteral("0.3.2"));
    app.setWindowIcon(QIcon(QStringLiteral(":/icons/obscam.svg")));
    app.setQuitOnLastWindowClosed(false);

    // Match OBS Studio's Windows layout (<baseDir>/bin/64bit/obscam.exe) so
    // libobs resolves ../../data/libobs and helper executables consistently.
    const QString exeDir = QCoreApplication::applicationDirPath();
    QDir::setCurrent(exeDir);
    const QString baseDir = QDir(exeDir).absoluteFilePath(QStringLiteral("../.."));

    const QString appDataDir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    obscam::Log::initialize(QDir(appDataDir).filePath(QStringLiteral("logs")));
    obscam::Log::info(QStringLiteral("app"),
                      QStringLiteral("Obscam %1 starting (Qt %2)").arg(app.applicationVersion(), QString::fromLatin1(qVersion())));

    obscam::SettingsStore settingsStore(QDir(appDataDir).filePath(QStringLiteral("config.json")));
    obscam::i18n::initialize(app, baseDir, settingsStore.load().general.language);
    obscam::AppState appState(&settingsStore);
    appState.setElevated(obscam::platform::isRunningAsAdmin());

    obscam::ObsInitOptions initOptions;
    initOptions.moduleConfigDir = QDir(appDataDir).filePath(QStringLiteral("plugin_config"));
    initOptions.baseDir = baseDir;
    initOptions.locale = obscam::i18n::activeObsLocale();

    obscam::ObsEngine obsEngine;
    QString initError;
    if (!obsEngine.initialize(initOptions, &initError)) {
        appState.showTransientStatus(QCoreApplication::translate("Obscam", "libobs error: %1").arg(initError));
    } else {
        const QStringList &vEnc = obsEngine.summary().videoEncoders;
        const QString preferred = obscam::EncoderFactory::preferredH264Codec(vEnc);
        auto needsReconcile = [&](const obscam::VideoCodecProfile &prof) {
            return obscam::EncoderFactory::isNativeObsCodec(prof.videoCodec)
                   && !vEnc.contains(prof.videoCodec)
                   && prof.videoCodec != preferred;
        };
        const auto &vf = appState.settings().videoFormat;
        if (needsReconcile(vf.mp4Profile) || needsReconcile(vf.mkvProfile) || needsReconcile(vf.aviProfile)) {
            appState.updateSettings([&](obscam::Settings &s) {
                auto fix = [&](obscam::VideoCodecProfile &prof) {
                    if (needsReconcile(prof)) {
                        prof.videoCodec = preferred;
                        prof.videoCodecLabel = obscam::EncoderFactory::defaultLabelForCodec(preferred);
                        if (!obscam::EncoderFactory::isHardwareCodec(preferred)
                            || obscam::EncoderFactory::isAv1Codec(preferred)) {
                            prof.profile.clear();
                        } else if (prof.profile.isEmpty()) {
                            prof.profile = QStringLiteral("Auto");
                        }
                    }
                };
                fix(s.videoFormat.mp4Profile);
                fix(s.videoFormat.mkvProfile);
                fix(s.videoFormat.aviProfile);
            });
        }
    }

    obscam::StillCapture stillCapture;
    if (obsEngine.isInitialized()) {
        stillCapture.initialize();
    }

    obscam::RecorderController recorder(&appState, &obsEngine, &stillCapture);

    obscam::platform::HotkeyManager hotkeys;
    auto summarizeFailedHotkeys = [&]() -> QString {
        const QHash<int, QString> failed = hotkeys.failedBindings();
        if (failed.isEmpty()) {
            return {};
        }
        using A = obscam::platform::HotkeyAction;
        const auto &s = appState.settings();
        auto seqFor = [&](int id) -> QString {
            switch (static_cast<A>(id)) {
            case A::RecordStop: return s.recording.recordStopHotkey.sequence;
            case A::Pause: return s.recording.pauseHotkey.sequence;
            case A::Cancel: return s.recording.cancelHotkey.sequence;
            case A::CaptureImage: return s.image.captureHotkey.sequence;
            case A::MuteSpeaker: return s.recording.muteSpeakerHotkey.sequence;
            case A::MuteMic: return s.recording.muteMicHotkey.sequence;
            case A::ToggleRegionVisible: return s.recording.toggleRegionHotkey.sequence;
            case A::SelectArea: return s.recording.selectAreaHotkey.sequence;
            case A::CopyClipboard: return QStringLiteral("Ctrl+Alt+C");
            case A::FpsShowHide: return s.fps.showHideHotkey.sequence;
            case A::FpsPosition: return s.fps.positionHotkey.sequence;
            case A::DrawingMode: return s.recording.drawingModeHotkey.sequence;
            default: return QStringLiteral("#%1").arg(id);
            }
        };
        QList<int> ids = failed.keys();
        std::sort(ids.begin(), ids.end());
        QStringList names;
        for (int id : ids) {
            const QString q = seqFor(id).trimmed();
            if (!q.isEmpty()) {
                names << q;
            }
        }
        return names.join(QStringLiteral(", "));
    };
    QObject::connect(&hotkeys, &obscam::platform::HotkeyManager::registrationChanged, &appState, [&]() {
        appState.setHotkeyFailures(hotkeys.failedBindings());
    });
    QObject::connect(&appState, &obscam::AppState::retryHotkeysRequested, &hotkeys, [&]() {
        hotkeys.retryFailed();
        appState.setHotkeyFailures(hotkeys.failedBindings());
        const QString list = summarizeFailedHotkeys();
        if (list.isEmpty()) {
            appState.showTransientStatus(
                QCoreApplication::translate("Obscam", "All enabled global hotkeys are now active."));
        } else {
            appState.showTransientStatus(
                QCoreApplication::translate("Obscam", "Unavailable hotkeys: %1 (toolbar buttons still work).").arg(list));
        }
    });
    hotkeys.syncFromSettings(appState.settings());
    appState.setHotkeyFailures(hotkeys.failedBindings());
    QObject::connect(&appState, &obscam::AppState::settingsChanged, &hotkeys, [&]() {
        if (!qobject_cast<obscam::ui::HotkeyField *>(app.focusWidget())) {
            hotkeys.syncFromSettings(appState.settings());
        }
    });
    // Temporarily suspend global hotkeys while a user is recording a new binding.
    QObject::connect(&app, &QApplication::focusChanged, &hotkeys, [&](QWidget *old, QWidget *now) {
        const bool wasField = qobject_cast<obscam::ui::HotkeyField *>(old) != nullptr;
        const bool isField = qobject_cast<obscam::ui::HotkeyField *>(now) != nullptr;
        if (isField && !wasField) {
            hotkeys.unregisterAll(false);
        } else if (!isField && wasField) {
            hotkeys.syncFromSettings(appState.settings());
            appState.setHotkeyFailures(hotkeys.failedBindings());
        }
    });
    QObject::connect(&hotkeys, &obscam::platform::HotkeyManager::triggered, &recorder,
                     [&](obscam::platform::HotkeyAction action) {
                         using A = obscam::platform::HotkeyAction;
                         switch (action) {
                         case A::RecordStop:
                             recorder.toggleRecord();
                             break;
                         case A::Pause:
                             recorder.togglePause();
                             break;
                         case A::Cancel:
                             recorder.cancel();
                             break;
                         case A::CaptureImage:
                             recorder.toggleRepeatCapture();
                             break;
                         case A::MuteSpeaker: {
                             const bool audioOnly = (appState.mode() == obscam::CaptureMode::AudioOnly);
                             appState.updateSettings([audioOnly](obscam::Settings &s) {
                                 if (audioOnly) {
                                     s.audio.audioOnlySpeaker = !s.audio.audioOnlySpeaker;
                                     if (s.audio.audioOnlySpeaker && s.audio.speakerDeviceId.isEmpty()) {
                                         s.audio.speakerDeviceId = QStringLiteral("default");
                                     }
                                 } else if (s.audio.recordSound && s.audio.speakerEnabled) {
                                     s.audio.speakerEnabled = false;
                                 } else {
                                     s.audio.recordSound = true;
                                     s.audio.speakerEnabled = true;
                                     if (s.audio.speakerDeviceId.isEmpty()) {
                                         s.audio.speakerDeviceId = QStringLiteral("default");
                                     }
                                 }
                             });
                             break;
                         }
                         case A::MuteMic: {
                             const bool audioOnly = (appState.mode() == obscam::CaptureMode::AudioOnly);
                             appState.updateSettings([audioOnly](obscam::Settings &s) {
                                 if (audioOnly) {
                                     s.audio.audioOnlyMic = !s.audio.audioOnlyMic;
                                     if (s.audio.audioOnlyMic && s.audio.micDeviceId.isEmpty()) {
                                         s.audio.micDeviceId = QStringLiteral("default");
                                     }
                                 } else if (s.audio.recordSound && s.audio.micEnabled) {
                                     s.audio.micEnabled = false;
                                 } else {
                                     s.audio.recordSound = true;
                                     s.audio.micEnabled = true;
                                     if (s.audio.micDeviceId.isEmpty()) {
                                         s.audio.micDeviceId = QStringLiteral("default");
                                     }
                                 }
                             });
                             break;
                         }
                         case A::CopyClipboard:
                             recorder.captureToClipboard();
                             break;
                         case A::FpsShowHide:
                             if (appState.mode() == obscam::CaptureMode::Game) {
                                 appState.updateSettings([](obscam::Settings &s) {
                                     s.fps.showOverlay = !s.fps.showOverlay;
                                 });
                             }
                             break;
                         case A::FpsPosition:
                             if (appState.mode() == obscam::CaptureMode::Game) {
                                 appState.updateSettings([](obscam::Settings &s) {
                                     s.fps.anchorIndex = (s.fps.anchorIndex + 1) % 6;
                                 });
                             }
                             break;
                         default:
                             break;
                         }
                     });

    const QStringList args = app.arguments();
    obscam::CaptureMode initialMode = obscam::CaptureMode::None;
    const bool hasInitialMode = obscam::platform::UacHelper::parseInitialModeArg(args, &initialMode);
    const bool noElevate = obscam::platform::UacHelper::hasNoElevateArg(args);
    bool openRepair = false;
    QString repairFile;
    bool openPlayer = false;
    bool openPlayerEdit = false;
    QString playerFile;
    for (int i = 1; i < args.size(); ++i) {
        const QString &a = args[i];
        if (a == QLatin1String("--repair") || a == QLatin1String("--fix")) {
            openRepair = true;
        } else if (a.startsWith(QLatin1String("--repair="))) {
            openRepair = true;
            repairFile = a.mid(9);
        } else if (a == QLatin1String("--player")) {
            openPlayer = true;
        } else if (a.startsWith(QLatin1String("--play="))) {
            openPlayer = true;
            playerFile = a.mid(7);
        } else if (a.startsWith(QLatin1String("--edit="))) {
            openPlayer = true;
            openPlayerEdit = true;
            playerFile = a.mid(7);
        }
    }

    int exitCode = 0;
    {
        obscam::ui::MainWindow window(&appState, &obsEngine, &recorder);
        if (noElevate) {
            window.setAllowUacPrompt(false);
        }
        QObject::connect(&window, &obscam::ui::MainWindow::drawingActiveChanged, &hotkeys,
                         [&](bool active) { hotkeys.setDrawingActive(active); });
        QObject::connect(&window, &obscam::ui::MainWindow::webcamPreviewVisibilityChanged, &hotkeys,
                         [&](bool visible) { hotkeys.setWebcamPreviewActive(visible); });
        QObject::connect(&hotkeys, &obscam::platform::HotkeyManager::triggered, &window,
                         [&](obscam::platform::HotkeyAction action) {
                             using A = obscam::platform::HotkeyAction;
                             if (action == A::ToggleRegionVisible) {
                                 window.toggleRegionVisible();
                             } else if (action == A::SelectArea) {
                                 window.startAreaSelection();
                             } else if (action == A::DrawingMode) {
                                 window.toggleDrawingMode();
                             } else if (action == A::MaximizeWebcam) {
                                 window.toggleWebcamMaximize();
                             } else if (action == A::ToggleWebcamPreview) {
                                 window.toggleWebcamPreview();
                             } else if (static_cast<int>(action) >= static_cast<int>(A::DrawWhiteboard)
                                        && static_cast<int>(action) <= static_cast<int>(A::DrawClearAll)) {
                                 window.handleDrawingHotkey(static_cast<int>(action));
                             }
                         });
        if (openRepair) {
            window.show();
            QTimer::singleShot(120, &window, [&window, repairFile]() {
                window.openRecoveryDialog(repairFile);
            });
        } else if (appState.settings().general.startMinimizedToTray && !hasInitialMode) {
            window.minimizeToTray(true);
        } else {
            window.show();
        }
        if (openPlayer) {
            QTimer::singleShot(120, &window, [&window, playerFile, openPlayerEdit]() {
                window.openPlayerWindow(playerFile, openPlayerEdit);
            });
        }
        if (hasInitialMode) {
            appState.setMode(initialMode);
        } else if (!openRepair && !openPlayer && appState.settings().general.recordOnStartup) {
            QTimer::singleShot(600, &window, &obscam::ui::MainWindow::startFullscreenOnStartup);
        }
        if (!hotkeys.failedBindings().isEmpty() && !openPlayer && !openRepair) {
            const QString list = summarizeFailedHotkeys();
            if (!list.isEmpty()) {
                QTimer::singleShot(300, &window, [&appState, list]() {
                    appState.showTransientStatus(
                        QCoreApplication::translate("Obscam", "Unavailable hotkeys: %1 (toolbar buttons still work).").arg(list));
                });
            }
        }
        exitCode = app.exec();
    }

    // Tear down in strict reverse ownership order before obs_shutdown().
    hotkeys.unregisterAll();
    recorder.shutdown();
    stillCapture.shutdown();
    obsEngine.shutdown();
    obscam::Log::info(QStringLiteral("app"), QStringLiteral("Obscam exiting with code %1").arg(exitCode));
    obscam::Log::shutdown();
    return exitCode;
}
