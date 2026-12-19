#pragma once

#include "core/AppTypes.h"

#include <QColor>
#include <QDateTime>
#include <QJsonObject>
#include <QPoint>
#include <QRect>
#include <QSize>
#include <QString>
#include <QStringList>
#include <QTime>
#include <QVector>

namespace obscam {

struct GeneralSettings {
    QString outputFolder;
    bool alwaysOnTop = false;
    bool startMinimizedToTray = false;
    bool runOnStartup = false;
    bool recordOnStartup = false;
    bool showFpsInVideo = false;
    bool showTipBar = true;
    bool suppressTrayBalloons = false;
    int recordOnStartupDisplay = 0; // 0-based index into DisplayInfo::enumerate()
    QString language = QStringLiteral("auto"); // "auto" (follow system), "en", "zh_CN", ...
    UacPolicy uacPolicy = UacPolicy::AdminForGameOnly;

    bool createSubfolder = false;
    QString subfolderMode = QStringLiteral("target"); // target | type | date
    bool enableWriteCaching = false;
    QString prefixMode = QStringLiteral("target"); // target | custom | none
    QString customPrefix = QStringLiteral("My Video");
    QString suffixMode = QStringLiteral("datetime"); // datetime | sequence
    int sequenceNumber = 1;
};

struct AutoCompleteSettings {
    AutoCompleteMode mode = AutoCompleteMode::Disabled;
    int maxSeconds = 3600;
    int maxSizeValue = 100;
    QString maxSizeUnit = QStringLiteral("MB"); // MB | GB
    int maxSilenceSeconds = 30;
    bool warnBeforeSilenceStop = true;
    PostRecordAction action = PostRecordAction::DoNothing;

    qint64 maxSizeBytes() const
    {
        const qint64 val = qMax(1, maxSizeValue);
        if (maxSizeUnit.compare(QStringLiteral("GB"), Qt::CaseInsensitive) == 0) {
            return val * 1024LL * 1024LL * 1024LL;
        }
        return val * 1024LL * 1024LL;
    }

    QString summaryText() const;
    bool operator==(const AutoCompleteSettings &) const = default;
};

struct TimerSettings {
    bool startByDelay = true;
    int delayMinutes = 30;
    QTime startAtTime;
    bool minimizeToTray = false;
};

struct ScheduleEntry {
    QString id;
    QString name;
    bool active = true;
    ScheduleRecurrence recurrence = ScheduleRecurrence::OneTime;
    QDateTime startDateTime;
    QDateTime endDateTime;
    bool useDuration = false;
    int durationSeconds = 3600;
    int weekdayMask = 0; // bit 0 = Sunday .. bit 6 = Saturday
    ScheduleTargetType targetType = ScheduleTargetType::Fullscreen;
    int displayIndex = 0;
    QRect regionRect{320, 180, 1280, 720};
    PostRecordAction afterAction = PostRecordAction::DoNothing;
    QString lastFiredKey;

    bool operator==(const ScheduleEntry &) const = default;
};

struct FpsSettings {
    HotkeyBinding showHideHotkey{false, QStringLiteral("F9")};
    HotkeyBinding positionHotkey{false, QStringLiteral("Shift+F9")};
    HotkeyBinding limitHotkey{false, QStringLiteral("F10")};
    bool showOverlay = true;
    int anchorIndex = 0; // 0..5 across 3x2 grid (row-major)
    bool limitEnabled = false;
    int limitValue = 60;
    bool limitOnlyWhenCapturing = true;
};

struct VideoCodecProfile {
    QString videoCodec = QStringLiteral("obs_nvenc_h264_tex");
    QString videoCodecLabel = QStringLiteral("H264 - NVIDIA NVENC");
    QString profile = QStringLiteral("Auto");
    RateControl rateControl = RateControl::Vbr;
    int quality = 80;
    int bitrateKbps = 8000;
    int keyframeInterval = 60;
    QString colorSpace = QStringLiteral("Rec. 709");
    QString fourcc = QStringLiteral("H264");
    QString cpuPreset = QStringLiteral("faster"); // faster | balanced | smaller
    int gpuIndex = -1; // -1 = Auto Select

    QString audioCodec = QStringLiteral("AAC");
    int audioBitrateKbps = 256;
    int audioChannels = 2;
    int audioSampleRate = 48000;
    bool pcmPreserveOriginal = false;

    // Per-codec native libobs encoder overrides (keyed by OBS encoder ID).
    QStringList obsEnabledCodecs;
    QJsonObject obsEncoderSettings;

    bool isObsModeEnabled(const QString &codecId = {}) const
    {
        const QString key = codecId.isEmpty() ? videoCodec : codecId;
        return !key.isEmpty() && obsEnabledCodecs.contains(key);
    }
    void setObsModeEnabled(const QString &codecId, bool enabled)
    {
        const QString key = codecId.isEmpty() ? videoCodec : codecId;
        if (key.isEmpty()) return;
        obsEnabledCodecs.removeAll(key);
        if (enabled) obsEnabledCodecs.append(key);
    }
    bool hasObsSettingsFor(const QString &codecId = {}) const
    {
        const QString key = codecId.isEmpty() ? videoCodec : codecId;
        return !key.isEmpty() && obsEncoderSettings.value(key).isObject();
    }
    QJsonObject obsSettingsFor(const QString &codecId = {}) const
    {
        const QString key = codecId.isEmpty() ? videoCodec : codecId;
        return obsEncoderSettings.value(key).toObject();
    }
    void setObsSettingsFor(const QString &codecId, const QJsonObject &settings)
    {
        const QString key = codecId.isEmpty() ? videoCodec : codecId;
        if (!key.isEmpty()) obsEncoderSettings.insert(key, settings);
    }
};

struct VideoFormatSettings {
    VideoContainer container = VideoContainer::Mp4;
    QString sizeMode = QStringLiteral("Full Size");
    int customWidth = 1920;
    int customHeight = 1080;
    QString fpsLabel = QStringLiteral("30");
    int fpsNum = 30;
    int fpsDen = 1;
    bool preferCfr = true;

    VideoCodecProfile mp4Profile;
    VideoCodecProfile mkvProfile;
    VideoCodecProfile aviProfile;

    VideoCodecProfile &activeProfile()
    {
        if (container == VideoContainer::Mkv) return mkvProfile;
        if (container == VideoContainer::Avi) return aviProfile;
        return mp4Profile;
    }
    const VideoCodecProfile &activeProfile() const
    {
        if (container == VideoContainer::Mkv) return mkvProfile;
        if (container == VideoContainer::Avi) return aviProfile;
        return mp4Profile;
    }

    QString containerLabel() const
    {
        if (container == VideoContainer::Mkv) return QStringLiteral("MKV");
        if (container == VideoContainer::Avi) return QStringLiteral("AVI");
        return QStringLiteral("MP4");
    }
    QString containerExtension() const
    {
        if (container == VideoContainer::Mkv) return QStringLiteral("mkv");
        if (container == VideoContainer::Avi) return QStringLiteral("avi");
        return QStringLiteral("mp4");
    }
    QString videoSummaryLine1() const;
    QString videoSummaryLine2() const;
    QString audioSummaryLine1() const;
    QString audioSummaryLine2() const;
};

struct AudioFormatSettings {
    AudioContainer container = AudioContainer::Mp3;
    int bitrateKbps = 192;
    int channels = 2;
    int sampleRate = 48000;

    QString containerLabel() const { return container == AudioContainer::Mp3 ? QStringLiteral("MP3") : QStringLiteral("WAV"); }
    QString summaryLine1() const;
    QString summaryLine2() const;
};

struct AudioSettings {
    bool recordSound = true;
    bool saveSidecar = false;
    QString sidecarFormat = QStringLiteral("WAV"); // WAV | MP3

    QString speakerDeviceId = QStringLiteral("default");
    bool speakerEnabled = true;
    int speakerVolume = 100;
    bool speakerMono = false;

    QString micDeviceId;
    bool micEnabled = false;
    int micVolume = 100;
    bool micMono = false;

    QString secondaryDeviceId;
    int secondaryVolume = 100;
    bool secondaryMono = false;
    bool mixTwoSounds = true;
    bool pushToTalkEnabled = false;
    bool pushToMuteMode = false;
    QString pushToTalkKey = QStringLiteral("Space");

    // Audio-only mode toggles
    bool audioOnlySpeaker = true;
    bool audioOnlyMic = false;
};

struct ImageLogoSettings {
    QString imagePath;
    int opacityPct = 100;  // 0..100
    int positionIndex = 8; // 0..8 across 3x3 grid (row-major, default bottom-right)
    int marginXPct = 0;    // 0..50
    int marginYPct = 0;    // 0..50

    bool operator==(const ImageLogoSettings &) const = default;
};

struct WebcamOverlaySettings {
    QString deviceId;
    QString deviceName;
    bool useCustomFormat = false;
    QString resolution;
    qint64 frameInterval = 0;
    int videoFormat = 0;
    QString formatLabel;

    double sizePct = 30.0; // 10..100 (% of canvas height)
    double posXPct = 98.0; // 0..100
    double posYPct = 98.0; // 0..100
    bool flipH = true;
    bool flipV = false;
    int rotateDeg = 0;     // 0, 90, 180, 270
    int shapeIndex = 2;    // 0..15 (2 = rounded square)
    int borderStyle = 1;   // 0 = none, 1 = solid, 2 = faded
    int borderWidthPx = 3; // 1..10
    QColor borderColor{255, 255, 255};

    QString backgroundMode = QStringLiteral("none"); // none | blur | chroma_transparent | chroma_color | chroma_image
    int blurStrength = 50;                           // 0..100
    QColor chromaKeyColor{0, 177, 64};
    int chromaSimilarity = 400; // 1..1000
    int chromaBlend = 80;       // 1..1000
    QColor backgroundColor{24, 34, 48};
    QString backgroundImagePath;

    bool operator==(const WebcamOverlaySettings &) const = default;
};

struct KeystrokeOverlaySettings {
    int sizeIndex = 1;     // 0 = Small, 1 = Medium, 2 = Large
    int positionIndex = 6; // 0..8 (6 = bottom-left)

    bool operator==(const KeystrokeOverlaySettings &) const = default;
};

struct TextOverlayItem {
    bool enabled = true;
    QString text = QStringLiteral("Add your text here");
    int hAlign = 0; // 0 = left, 1 = center, 2 = right
    int vAlign = 0; // 0 = top, 1 = middle, 2 = bottom
    QString fontFamily = QStringLiteral("Segoe UI");
    bool bold = true;
    bool italic = false;
    int fontSize = 15;         // 6..80 (relative to 360px reference height)
    double marginPct = 0.0;    // 0..25
    int transparencyPct = 0;   // 0 = opaque, 100 = fully transparent
    QColor textColor{255, 255, 255};
    bool outline = true;
    QColor outlineColor{0, 0, 0};
    bool shadow = true;
    QColor shadowColor{0, 0, 0};

    bool operator==(const TextOverlayItem &) const = default;
};

struct RecordingSettings {
    HotkeyBinding recordStopHotkey{true, QStringLiteral("F12")};
    HotkeyBinding pauseHotkey{false, QStringLiteral("Shift+F12")};
    HotkeyBinding cancelHotkey{false, QStringLiteral("Ctrl+Shift+F12")};
    HotkeyBinding muteSpeakerHotkey{true, QStringLiteral("Ctrl+Alt+S")};
    HotkeyBinding muteMicHotkey{true, QStringLiteral("Ctrl+Alt+M")};
    HotkeyBinding toggleRegionHotkey{true, QStringLiteral("Ctrl+Alt+H")};
    HotkeyBinding drawingModeHotkey{true, QStringLiteral("Ctrl+Alt+D")};
    HotkeyBinding selectAreaHotkey{true, QStringLiteral("Ctrl+Shift+F")};
    HotkeyBinding maximizeWebcamHotkey{true, QStringLiteral("Shift+Tab")};

    bool showCursor = false;
    int cursorSizePct = 100;
    bool addClickEffects = false;
    int clickEffectSizePct = 100;
    QColor leftClickColor{255, 0, 0};
    QColor rightClickColor{0, 120, 255};
    bool addHighlightEffect = false;
    int highlightSizePct = 100;
    QColor highlightColor{255, 255, 0};
    int highlightOpacityPct = 25;
    bool leftClickSound = false;
    bool rightClickSound = false;

    bool addWebcamOverlay = false;
    bool saveWebcamSeparateMp4 = false;
    bool webcamPreviewOnScreen = false;
    HotkeyBinding webcamPreviewHotkey{false, QStringLiteral("Tab")};
    WebcamOverlaySettings webcam;

    bool addKeystrokeOverlay = false;
    KeystrokeOverlaySettings keystroke;
    bool addLogoOverlay = false;
    ImageLogoSettings logo;
    bool addTextOverlay = false;
    QVector<TextOverlayItem> textOverlays;

    bool showCountdown = true;
    int countdownSeconds = 3;
    bool hideMainWindowWhileRecording = false;
    bool enhancedCapture = true;
    QString captureMethod = QStringLiteral("auto"); // auto | dxgi | wgc
    bool excludeFromCapture = true;
    bool playEventSounds = false;
    bool openPlayerAfterRecording = false;
    QString priority = QStringLiteral("high"); // normal | high | highest
    bool skipUnchangedGameFrames = true;
    bool autoPauseEnabled = false;
    int autoPauseIdleSeconds = 10;

    bool alwaysShowFullscreenControlBar = false;
    bool alwaysHideFullscreenControlBar = false;
    bool captureWindowProcessAudioOnly = false;
};

struct HookingSettings {
    bool openGl = true;
    bool directDraw = true;
    bool directX7 = true;
    bool directX8 = true;
    bool directX9 = true;
    bool directX10 = true;
    bool directX11 = true;
    bool directX12 = true;
    bool vulkan = true;
    bool uwp = false;
    bool disableDxOnBrowsers = true;
    bool blockDirectXVideoOverlay = true;
    QStringList blockedProcesses;
};

struct DrawingHotkeySettings {
    HotkeyBinding whiteboard{true, QStringLiteral("Ctrl+Alt+Q")};
    HotkeyBinding cursor{true, QStringLiteral("Ctrl+Alt+1")};
    HotkeyBinding pen{true, QStringLiteral("Ctrl+Alt+2")};
    HotkeyBinding highlighter{true, QStringLiteral("Ctrl+Alt+3")};
    HotkeyBinding line{true, QStringLiteral("Ctrl+Alt+4")};
    HotkeyBinding arrow{true, QStringLiteral("Ctrl+Alt+5")};
    HotkeyBinding box{true, QStringLiteral("Ctrl+Alt+6")};
    HotkeyBinding ellipse{true, QStringLiteral("Ctrl+Alt+O")};
    HotkeyBinding numbering{true, QStringLiteral("Ctrl+Alt+7")};
    HotkeyBinding text{true, QStringLiteral("Ctrl+Alt+8")};
    HotkeyBinding eraser{true, QStringLiteral("Ctrl+Alt+9")};
    HotkeyBinding clearAll{true, QStringLiteral("Ctrl+Alt+0")};
};

struct UserFormatPreset {
    QString name;
    VideoFormatSettings format;
};

struct ImageSettings {
    HotkeyBinding captureHotkey{true, QStringLiteral("F11")};
    bool repeatCapture = false;
    double repeatIntervalSec = 1.0;
    bool showCursor = false;
    bool addLogoOverlay = false;
    ImageLogoSettings logo;
    bool shutterSound = false;
    ImageFormat format = ImageFormat::JpgHigh;
    int customJpgQuality = 100;
};

struct UiSettings {
    bool collapsed = false;
    bool hasWindowPosition = false;
    QPoint windowPosition{100, 100};
    CaptureMode lastScreenSubMode = CaptureMode::Rectangle;
    QRect lastRegionRect{320, 180, 1280, 720};
    QSize aroundMouseSize{1280, 720};
    bool libraryGridView = false;
    LibrarySort librarySort = LibrarySort::Date;
    QStringList recentRegionSizes;
    int regionOpacityPct = 100;
    bool regionToolbarFolded = false;
};

struct Settings {
    int schemaVersion = 1;
    GeneralSettings general;
    AutoCompleteSettings autoComplete;
    FpsSettings fps;
    VideoFormatSettings videoFormat;
    AudioFormatSettings audioFormat;
    AudioSettings audio;
    RecordingSettings recording;
    ImageSettings image;
    HookingSettings hooking;
    DrawingHotkeySettings drawingHotkeys;
    QVector<UserFormatPreset> userPresets;
    UiSettings ui;

    static Settings createDefaults();
};

} // namespace obscam
