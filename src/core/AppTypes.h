#pragma once

#include <QMetaType>
#include <QRect>
#include <QString>
#include <cstdint>

namespace obscam {

enum class CaptureMode {
    None,
    Rectangle,
    Fullscreen,
    SpecificWindow,
    AroundMouse,
    Device,
    Game,
    AudioOnly,
};

enum class RecorderPhase {
    Idle,
    Countdown,
    Starting,
    Recording,
    Paused,
    Stopping,
    Error,
};

enum class MainSection {
    Home,
    Settings,
};

enum class HomeTab {
    GetStarted,
    Videos,
    Audios,
    Images,
};

enum class SettingsPage {
    General,
    Fps,
    Video,
    Audio,
    Image,
    About,
};

enum class TargetWindowState {
    None,
    Selected,
    Minimized,
    Lost,
};

enum class VideoContainer {
    Mp4,
    Mkv,
    Avi,
};

enum class AudioContainer {
    Mp3,
    Wav,
};

enum class ImageFormat {
    Bmp,
    Png,
    JpgNormal,
    JpgHigh,
    JpgCustom,
};

enum class RateControl {
    Vbr,
    Cbr,
};

enum class AutoCompleteMode {
    Disabled,
    ByTime,
    ByFileSize,
    BySilence,
};

enum class PostRecordAction {
    DoNothing,
    StartNewRecording,
    ExitApp,
    ShutDown,
    Hibernate,
};

enum class ScheduleRecurrence {
    OneTime,
    Daily,
    Weekly,
};

enum class ScheduleTargetType {
    KeepCurrent,
    Fullscreen,
    Rectangle,
};

enum class UacPolicy {
    Standard,
    AlwaysAdmin,
    AdminForGameOnly,
};

enum class LibrarySort {
    Date,
    Name,
    Size,
};

enum class MediaKind {
    Video,
    Audio,
    Image,
};

struct HotkeyBinding {
    bool enabled = false;
    QString sequence;

    bool operator==(const HotkeyBinding &) const = default;
};

struct CaptureTarget {
    // Fullscreen
    QString displayId; // empty or "all" for all displays
    QString displayName;

    // Rectangle & AroundMouse (physical pixels, exclusive right/bottom)
    QRect regionRect{320, 180, 1280, 720};
    bool regionVisible = true;
    bool regionBlur = false;

    // SpecificWindow
    quintptr windowHandle = 0;
    quint32 processId = 0;
    QString executableName;
    QString windowClass;
    QString windowTitle;
    QRect windowRect;
    TargetWindowState windowState = TargetWindowState::None;

    // Device
    QString deviceId;
    QString deviceName;
    QString deviceFormat;
    QString deviceResolution;
    qint64 deviceFrameInterval = 0; // 100-ns units (0 = device preferred)
    int deviceVideoFormat = 0;      // OBS dshow_input video_format enum
    bool deviceUseCustomFormat = false;
    bool deviceUseCustomAudio = false;
    QString deviceAudioId;
    QString deviceAudioName;
    int deviceDeinterlace = 0; // 0=disable,1=discard,2=retro,3=blend,4=linear,5=yadif
    int deviceRotateDeg = 0;   // 0, 90, 180, 270
    bool deviceFlipH = false;
    bool deviceFlipV = false;
    bool devicePreviewOpen = false;

    // Game
    quintptr gameWindowHandle = 0;
    QString gameWindowTitle;
    QRect gameWindowRect;
    bool gameMinimized = false;
    QString gameProcess;
    QString gameApi;
    QSize gameSize;
};

struct RecordingTelemetry {
    qint64 elapsedMs = 0;
    qint64 remainingMs = -1; // >= 0 when a time-based limit is active
    qint64 bytesWritten = 0;
    qint64 freeDiskBytes = 0;
    int countdownSeconds = 0;
};

inline bool isScreenMode(CaptureMode mode)
{
    return mode == CaptureMode::Rectangle || mode == CaptureMode::Fullscreen
           || mode == CaptureMode::SpecificWindow || mode == CaptureMode::AroundMouse;
}

inline QString captureModeToString(CaptureMode mode)
{
    switch (mode) {
    case CaptureMode::None:
        return QStringLiteral("none");
    case CaptureMode::Rectangle:
        return QStringLiteral("rectangle");
    case CaptureMode::Fullscreen:
        return QStringLiteral("fullscreen");
    case CaptureMode::SpecificWindow:
        return QStringLiteral("specific_window");
    case CaptureMode::AroundMouse:
        return QStringLiteral("around_mouse");
    case CaptureMode::Device:
        return QStringLiteral("device");
    case CaptureMode::Game:
        return QStringLiteral("game");
    case CaptureMode::AudioOnly:
        return QStringLiteral("audio_only");
    }
    return QStringLiteral("none");
}

inline CaptureMode captureModeFromString(const QString &value)
{
    if (value == QStringLiteral("rectangle"))
        return CaptureMode::Rectangle;
    if (value == QStringLiteral("fullscreen"))
        return CaptureMode::Fullscreen;
    if (value == QStringLiteral("specific_window"))
        return CaptureMode::SpecificWindow;
    if (value == QStringLiteral("around_mouse"))
        return CaptureMode::AroundMouse;
    if (value == QStringLiteral("device"))
        return CaptureMode::Device;
    if (value == QStringLiteral("game"))
        return CaptureMode::Game;
    if (value == QStringLiteral("audio_only"))
        return CaptureMode::AudioOnly;
    return CaptureMode::None;
}

} // namespace obscam

Q_DECLARE_METATYPE(obscam::CaptureMode)
Q_DECLARE_METATYPE(obscam::RecorderPhase)
Q_DECLARE_METATYPE(obscam::MainSection)
Q_DECLARE_METATYPE(obscam::HomeTab)
Q_DECLARE_METATYPE(obscam::SettingsPage)
Q_DECLARE_METATYPE(obscam::MediaKind)
