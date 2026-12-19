#include "core/SettingsStore.h"

#include "core/Log.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <utility>

namespace obscam {
namespace {

constexpr const char *kLogCategory = "settings";

QString colorToHex(const QColor &c)
{
    return c.isValid() ? c.name(QColor::HexRgb) : QStringLiteral("#ffffff");
}

QColor colorFromHex(const QJsonValue &val, const QColor &fallback)
{
    if (!val.isString()) {
        return fallback;
    }
    const QColor c(val.toString());
    return c.isValid() ? c : fallback;
}

QJsonObject logoToJson(const ImageLogoSettings &lo)
{
    return QJsonObject{
        {QStringLiteral("imagePath"), lo.imagePath},
        {QStringLiteral("opacityPct"), qBound(0, lo.opacityPct, 100)},
        {QStringLiteral("positionIndex"), qBound(0, lo.positionIndex, 8)},
        {QStringLiteral("marginXPct"), qBound(0, lo.marginXPct, 50)},
        {QStringLiteral("marginYPct"), qBound(0, lo.marginYPct, 50)},
    };
}

ImageLogoSettings logoFromJson(const QJsonValue &val, const ImageLogoSettings &fb)
{
    if (!val.isObject()) {
        return fb;
    }
    const QJsonObject o = val.toObject();
    ImageLogoSettings lo = fb;
    lo.imagePath = o.value(QStringLiteral("imagePath")).toString(fb.imagePath);
    lo.opacityPct = qBound(0, o.value(QStringLiteral("opacityPct")).toInt(fb.opacityPct), 100);
    lo.positionIndex = qBound(0, o.value(QStringLiteral("positionIndex")).toInt(fb.positionIndex), 8);
    lo.marginXPct = qBound(0, o.value(QStringLiteral("marginXPct")).toInt(fb.marginXPct), 50);
    lo.marginYPct = qBound(0, o.value(QStringLiteral("marginYPct")).toInt(fb.marginYPct), 50);
    return lo;
}

QJsonObject webcamToJson(const WebcamOverlaySettings &w)
{
    return QJsonObject{
        {QStringLiteral("deviceId"), w.deviceId},
        {QStringLiteral("deviceName"), w.deviceName},
        {QStringLiteral("useCustomFormat"), w.useCustomFormat},
        {QStringLiteral("resolution"), w.resolution},
        {QStringLiteral("frameInterval"), static_cast<double>(w.frameInterval)},
        {QStringLiteral("videoFormat"), w.videoFormat},
        {QStringLiteral("formatLabel"), w.formatLabel},
        {QStringLiteral("sizePct"), w.sizePct},
        {QStringLiteral("posXPct"), w.posXPct},
        {QStringLiteral("posYPct"), w.posYPct},
        {QStringLiteral("flipH"), w.flipH},
        {QStringLiteral("flipV"), w.flipV},
        {QStringLiteral("rotateDeg"), w.rotateDeg},
        {QStringLiteral("shapeIndex"), w.shapeIndex},
        {QStringLiteral("borderStyle"), w.borderStyle},
        {QStringLiteral("borderWidthPx"), w.borderWidthPx},
        {QStringLiteral("borderColor"), colorToHex(w.borderColor)},
        {QStringLiteral("backgroundMode"), w.backgroundMode},
        {QStringLiteral("blurStrength"), w.blurStrength},
        {QStringLiteral("chromaKeyColor"), colorToHex(w.chromaKeyColor)},
        {QStringLiteral("chromaSimilarity"), w.chromaSimilarity},
        {QStringLiteral("chromaBlend"), w.chromaBlend},
        {QStringLiteral("backgroundColor"), colorToHex(w.backgroundColor)},
        {QStringLiteral("backgroundImagePath"), w.backgroundImagePath},
    };
}

WebcamOverlaySettings webcamFromJson(const QJsonValue &val, const WebcamOverlaySettings &fb)
{
    if (!val.isObject()) {
        return fb;
    }
    const QJsonObject o = val.toObject();
    WebcamOverlaySettings w = fb;
    w.deviceId = o.value(QStringLiteral("deviceId")).toString(fb.deviceId);
    w.deviceName = o.value(QStringLiteral("deviceName")).toString(fb.deviceName);
    w.useCustomFormat = o.value(QStringLiteral("useCustomFormat")).toBool(fb.useCustomFormat);
    w.resolution = o.value(QStringLiteral("resolution")).toString(fb.resolution);
    w.frameInterval = static_cast<qint64>(o.value(QStringLiteral("frameInterval")).toDouble(static_cast<double>(fb.frameInterval)));
    w.videoFormat = o.value(QStringLiteral("videoFormat")).toInt(fb.videoFormat);
    w.formatLabel = o.value(QStringLiteral("formatLabel")).toString(fb.formatLabel);
    w.sizePct = qBound(10.0, o.value(QStringLiteral("sizePct")).toDouble(fb.sizePct), 100.0);
    w.posXPct = qBound(0.0, o.value(QStringLiteral("posXPct")).toDouble(fb.posXPct), 100.0);
    w.posYPct = qBound(0.0, o.value(QStringLiteral("posYPct")).toDouble(fb.posYPct), 100.0);
    w.flipH = o.value(QStringLiteral("flipH")).toBool(fb.flipH);
    w.flipV = o.value(QStringLiteral("flipV")).toBool(fb.flipV);
    const int rot = o.value(QStringLiteral("rotateDeg")).toInt(fb.rotateDeg);
    w.rotateDeg = (rot == 90 || rot == 180 || rot == 270) ? rot : 0;
    w.shapeIndex = qBound(0, o.value(QStringLiteral("shapeIndex")).toInt(fb.shapeIndex), 15);
    w.borderStyle = qBound(0, o.value(QStringLiteral("borderStyle")).toInt(fb.borderStyle), 2);
    w.borderWidthPx = qBound(1, o.value(QStringLiteral("borderWidthPx")).toInt(fb.borderWidthPx), 10);
    w.borderColor = colorFromHex(o.value(QStringLiteral("borderColor")), fb.borderColor);
    w.backgroundMode = o.value(QStringLiteral("backgroundMode")).toString(fb.backgroundMode);
    w.blurStrength = qBound(0, o.value(QStringLiteral("blurStrength")).toInt(fb.blurStrength), 100);
    w.chromaKeyColor = colorFromHex(o.value(QStringLiteral("chromaKeyColor")), fb.chromaKeyColor);
    w.chromaSimilarity = qBound(1, o.value(QStringLiteral("chromaSimilarity")).toInt(fb.chromaSimilarity), 1000);
    w.chromaBlend = qBound(1, o.value(QStringLiteral("chromaBlend")).toInt(fb.chromaBlend), 1000);
    w.backgroundColor = colorFromHex(o.value(QStringLiteral("backgroundColor")), fb.backgroundColor);
    w.backgroundImagePath = o.value(QStringLiteral("backgroundImagePath")).toString(fb.backgroundImagePath);
    return w;
}

QJsonObject textItemToJson(const TextOverlayItem &t)
{
    return QJsonObject{
        {QStringLiteral("enabled"), t.enabled},
        {QStringLiteral("text"), t.text},
        {QStringLiteral("hAlign"), t.hAlign},
        {QStringLiteral("vAlign"), t.vAlign},
        {QStringLiteral("fontFamily"), t.fontFamily},
        {QStringLiteral("bold"), t.bold},
        {QStringLiteral("italic"), t.italic},
        {QStringLiteral("fontSize"), t.fontSize},
        {QStringLiteral("marginPct"), t.marginPct},
        {QStringLiteral("transparencyPct"), t.transparencyPct},
        {QStringLiteral("textColor"), colorToHex(t.textColor)},
        {QStringLiteral("outline"), t.outline},
        {QStringLiteral("outlineColor"), colorToHex(t.outlineColor)},
        {QStringLiteral("shadow"), t.shadow},
        {QStringLiteral("shadowColor"), colorToHex(t.shadowColor)},
    };
}

TextOverlayItem textItemFromJson(const QJsonValue &val)
{
    TextOverlayItem t;
    if (!val.isObject()) {
        return t;
    }
    const QJsonObject o = val.toObject();
    t.enabled = o.value(QStringLiteral("enabled")).toBool(true);
    t.text = o.value(QStringLiteral("text")).toString(t.text);
    t.hAlign = qBound(0, o.value(QStringLiteral("hAlign")).toInt(0), 2);
    t.vAlign = qBound(0, o.value(QStringLiteral("vAlign")).toInt(0), 2);
    t.fontFamily = o.value(QStringLiteral("fontFamily")).toString(t.fontFamily);
    if (t.fontFamily.isEmpty()) t.fontFamily = QStringLiteral("Segoe UI");
    t.bold = o.value(QStringLiteral("bold")).toBool(true);
    t.italic = o.value(QStringLiteral("italic")).toBool(false);
    t.fontSize = qBound(6, o.value(QStringLiteral("fontSize")).toInt(15), 80);
    t.marginPct = qBound(0.0, o.value(QStringLiteral("marginPct")).toDouble(0.0), 25.0);
    t.transparencyPct = qBound(0, o.value(QStringLiteral("transparencyPct")).toInt(0), 100);
    t.textColor = colorFromHex(o.value(QStringLiteral("textColor")), t.textColor);
    t.outline = o.value(QStringLiteral("outline")).toBool(true);
    t.outlineColor = colorFromHex(o.value(QStringLiteral("outlineColor")), t.outlineColor);
    t.shadow = o.value(QStringLiteral("shadow")).toBool(true);
    t.shadowColor = colorFromHex(o.value(QStringLiteral("shadowColor")), t.shadowColor);
    return t;
}

QJsonObject toJson(const HotkeyBinding &hb)
{
    return QJsonObject{
        {QStringLiteral("enabled"), hb.enabled},
        {QStringLiteral("sequence"), hb.sequence},
    };
}

HotkeyBinding hotkeyFromJson(const QJsonValue &val, const HotkeyBinding &fallback)
{
    if (!val.isObject()) {
        return fallback;
    }
    const QJsonObject o = val.toObject();
    return HotkeyBinding{
        o.value(QStringLiteral("enabled")).toBool(fallback.enabled),
        o.value(QStringLiteral("sequence")).toString(fallback.sequence),
    };
}

QJsonObject rectToJson(const QRect &r)
{
    return QJsonObject{
        {QStringLiteral("x"), r.x()},
        {QStringLiteral("y"), r.y()},
        {QStringLiteral("w"), r.width()},
        {QStringLiteral("h"), r.height()},
    };
}

QRect rectFromJson(const QJsonValue &val, const QRect &fallback)
{
    if (!val.isObject()) {
        return fallback;
    }
    const QJsonObject o = val.toObject();
    const int w = o.value(QStringLiteral("w")).toInt(fallback.width());
    const int h = o.value(QStringLiteral("h")).toInt(fallback.height());
    if (w <= 0 || h <= 0) {
        return fallback;
    }
    return QRect(o.value(QStringLiteral("x")).toInt(fallback.x()),
                 o.value(QStringLiteral("y")).toInt(fallback.y()),
                 w,
                 h);
}

QJsonObject codecProfileToJson(const VideoCodecProfile &p)
{
    QJsonObject o{
        {QStringLiteral("videoCodec"), p.videoCodec},
        {QStringLiteral("videoCodecLabel"), p.videoCodecLabel},
        {QStringLiteral("profile"), p.profile},
        {QStringLiteral("rateControl"), p.rateControl == RateControl::Cbr ? QStringLiteral("cbr") : QStringLiteral("vbr")},
        {QStringLiteral("quality"), p.quality},
        {QStringLiteral("bitrateKbps"), p.bitrateKbps},
        {QStringLiteral("keyframeInterval"), p.keyframeInterval},
        {QStringLiteral("colorSpace"), p.colorSpace},
        {QStringLiteral("fourcc"), p.fourcc},
        {QStringLiteral("cpuPreset"), p.cpuPreset},
        {QStringLiteral("gpuIndex"), p.gpuIndex},
        {QStringLiteral("audioCodec"), p.audioCodec},
        {QStringLiteral("audioBitrateKbps"), p.audioBitrateKbps},
        {QStringLiteral("audioChannels"), p.audioChannels},
        {QStringLiteral("audioSampleRate"), p.audioSampleRate},
        {QStringLiteral("pcmPreserveOriginal"), p.pcmPreserveOriginal},
    };
    if (!p.obsEnabledCodecs.isEmpty()) {
        QJsonArray enabled;
        for (const QString &id : p.obsEnabledCodecs) {
            if (!id.isEmpty()) {
                enabled.append(id);
            }
        }
        if (!enabled.isEmpty()) {
            o.insert(QStringLiteral("obsEnabledCodecs"), enabled);
        }
    }
    if (!p.obsEncoderSettings.isEmpty()) {
        o.insert(QStringLiteral("obsEncoderSettings"), p.obsEncoderSettings);
    }
    return o;
}

VideoCodecProfile codecProfileFromJson(const QJsonValue &val, const VideoCodecProfile &fb)
{
    if (!val.isObject()) {
        return fb;
    }
    const QJsonObject o = val.toObject();
    VideoCodecProfile p = fb;
    p.videoCodec = o.value(QStringLiteral("videoCodec")).toString(fb.videoCodec);
    p.videoCodecLabel = o.value(QStringLiteral("videoCodecLabel")).toString(fb.videoCodecLabel);
    p.profile = o.value(QStringLiteral("profile")).toString(fb.profile);
    p.rateControl = (o.value(QStringLiteral("rateControl")).toString() == QStringLiteral("cbr")) ? RateControl::Cbr : RateControl::Vbr;
    p.quality = o.value(QStringLiteral("quality")).toInt(fb.quality);
    p.bitrateKbps = o.value(QStringLiteral("bitrateKbps")).toInt(fb.bitrateKbps);
    p.keyframeInterval = o.value(QStringLiteral("keyframeInterval")).toInt(fb.keyframeInterval);
    p.colorSpace = o.value(QStringLiteral("colorSpace")).toString(fb.colorSpace);
    p.fourcc = o.value(QStringLiteral("fourcc")).toString(fb.fourcc);
    p.cpuPreset = o.value(QStringLiteral("cpuPreset")).toString(fb.cpuPreset);
    p.gpuIndex = qMax(-1, o.value(QStringLiteral("gpuIndex")).toInt(fb.gpuIndex));
    p.audioCodec = o.value(QStringLiteral("audioCodec")).toString(fb.audioCodec);
    p.audioBitrateKbps = o.value(QStringLiteral("audioBitrateKbps")).toInt(fb.audioBitrateKbps);
    p.audioChannels = o.value(QStringLiteral("audioChannels")).toInt(fb.audioChannels);
    p.audioSampleRate = o.value(QStringLiteral("audioSampleRate")).toInt(fb.audioSampleRate);
    p.pcmPreserveOriginal = o.value(QStringLiteral("pcmPreserveOriginal")).toBool(fb.pcmPreserveOriginal);

    p.obsEnabledCodecs.clear();
    if (o.value(QStringLiteral("obsEnabledCodecs")).isArray()) {
        for (const QJsonValue &v : o.value(QStringLiteral("obsEnabledCodecs")).toArray()) {
            const QString id = v.toString();
            if (!id.isEmpty() && !p.obsEnabledCodecs.contains(id)) {
                p.obsEnabledCodecs.append(id);
            }
        }
    }
    p.obsEncoderSettings = {};
    if (o.value(QStringLiteral("obsEncoderSettings")).isObject()) {
        const QJsonObject map = o.value(QStringLiteral("obsEncoderSettings")).toObject();
        for (auto it = map.begin(); it != map.end(); ++it) {
            if (!it.key().isEmpty() && it.value().isObject()) {
                p.obsEncoderSettings.insert(it.key(), it.value().toObject());
            }
        }
    }
    return p;
}

QJsonObject videoFormatToJson(const VideoFormatSettings &vf)
{
    return QJsonObject{
        {QStringLiteral("container"), vf.containerExtension()},
        {QStringLiteral("sizeMode"), vf.sizeMode},
        {QStringLiteral("customWidth"), vf.customWidth},
        {QStringLiteral("customHeight"), vf.customHeight},
        {QStringLiteral("fpsLabel"), vf.fpsLabel},
        {QStringLiteral("fpsNum"), vf.fpsNum},
        {QStringLiteral("fpsDen"), vf.fpsDen},
        {QStringLiteral("preferCfr"), vf.preferCfr},
        {QStringLiteral("mp4Profile"), codecProfileToJson(vf.mp4Profile)},
        {QStringLiteral("mkvProfile"), codecProfileToJson(vf.mkvProfile)},
        {QStringLiteral("aviProfile"), codecProfileToJson(vf.aviProfile)},
    };
}

VideoFormatSettings videoFormatFromJson(const QJsonObject &vf, const VideoFormatSettings &fb)
{
    VideoFormatSettings out = fb;
    if (vf.isEmpty()) {
        return out;
    }
    const QString cont = vf.value(QStringLiteral("container")).toString();
    if (cont == QLatin1String("avi")) {
        out.container = VideoContainer::Avi;
    } else if (cont == QLatin1String("mkv")) {
        out.container = VideoContainer::Mkv;
    } else {
        out.container = VideoContainer::Mp4;
    }
    out.sizeMode = vf.value(QStringLiteral("sizeMode")).toString(fb.sizeMode);
    out.customWidth = qMax(16, vf.value(QStringLiteral("customWidth")).toInt(fb.customWidth));
    out.customHeight = qMax(16, vf.value(QStringLiteral("customHeight")).toInt(fb.customHeight));
    out.fpsLabel = vf.value(QStringLiteral("fpsLabel")).toString(fb.fpsLabel);
    out.fpsNum = qMax(1, vf.value(QStringLiteral("fpsNum")).toInt(fb.fpsNum));
    out.fpsDen = qMax(1, vf.value(QStringLiteral("fpsDen")).toInt(fb.fpsDen));
    out.preferCfr = vf.value(QStringLiteral("preferCfr")).toBool(fb.preferCfr);
    out.mp4Profile = codecProfileFromJson(vf.value(QStringLiteral("mp4Profile")), fb.mp4Profile);
    out.mkvProfile = codecProfileFromJson(vf.value(QStringLiteral("mkvProfile")), fb.mkvProfile);
    out.aviProfile = codecProfileFromJson(vf.value(QStringLiteral("aviProfile")), fb.aviProfile);
    return out;
}

QString imageFormatToString(ImageFormat f)
{
    switch (f) {
    case ImageFormat::Bmp:
        return QStringLiteral("bmp");
    case ImageFormat::Png:
        return QStringLiteral("png");
    case ImageFormat::JpgNormal:
        return QStringLiteral("jpg_normal");
    case ImageFormat::JpgHigh:
        return QStringLiteral("jpg_high");
    case ImageFormat::JpgCustom:
        return QStringLiteral("jpg_custom");
    }
    return QStringLiteral("jpg_high");
}

ImageFormat imageFormatFromString(const QString &s)
{
    if (s == QStringLiteral("bmp"))
        return ImageFormat::Bmp;
    if (s == QStringLiteral("png"))
        return ImageFormat::Png;
    if (s == QStringLiteral("jpg_normal"))
        return ImageFormat::JpgNormal;
    if (s == QStringLiteral("jpg_custom"))
        return ImageFormat::JpgCustom;
    return ImageFormat::JpgHigh;
}

} // namespace

SettingsStore::SettingsStore(QString filePath)
    : m_filePath(std::move(filePath))
{
}

Settings SettingsStore::load() const
{
    Settings s = Settings::createDefaults();
    QFile file(m_filePath);
    if (!file.exists()) {
        return s;
    }
    if (!file.open(QIODevice::ReadOnly)) {
        Log::warning(kLogCategory, QStringLiteral("Unable to open settings file %1").arg(m_filePath));
        return s;
    }

    QJsonParseError err{};
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll(), &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) {
        Log::warning(kLogCategory, QStringLiteral("Invalid settings JSON (%1); using defaults").arg(err.errorString()));
        return s;
    }

    const QJsonObject root = doc.object();
    const Settings def = Settings::createDefaults();

    if (const QJsonObject g = root.value(QStringLiteral("general")).toObject(); !g.isEmpty()) {
        const QString folder = g.value(QStringLiteral("outputFolder")).toString();
        if (!folder.isEmpty()) {
            s.general.outputFolder = folder;
        }
        s.general.alwaysOnTop = g.value(QStringLiteral("alwaysOnTop")).toBool(def.general.alwaysOnTop);
        s.general.startMinimizedToTray = g.value(QStringLiteral("startMinimizedToTray")).toBool(def.general.startMinimizedToTray);
        s.general.runOnStartup = g.value(QStringLiteral("runOnStartup")).toBool(def.general.runOnStartup);
        s.general.recordOnStartup = g.value(QStringLiteral("recordOnStartup")).toBool(def.general.recordOnStartup);
        s.general.showFpsInVideo = g.value(QStringLiteral("showFpsInVideo")).toBool(def.general.showFpsInVideo);
        s.general.showTipBar = g.value(QStringLiteral("showTipBar")).toBool(def.general.showTipBar);
        s.general.suppressTrayBalloons = g.value(QStringLiteral("suppressTrayBalloons")).toBool(def.general.suppressTrayBalloons);
        s.general.recordOnStartupDisplay = qMax(0, g.value(QStringLiteral("recordOnStartupDisplay")).toInt(def.general.recordOnStartupDisplay));
        const QString lang = g.value(QStringLiteral("language")).toString(def.general.language).trimmed();
        s.general.language = lang.isEmpty() ? QStringLiteral("auto") : lang;
        s.general.createSubfolder = g.value(QStringLiteral("createSubfolder")).toBool(def.general.createSubfolder);
        s.general.subfolderMode = g.value(QStringLiteral("subfolderMode")).toString(def.general.subfolderMode);
        s.general.enableWriteCaching = g.value(QStringLiteral("enableWriteCaching")).toBool(def.general.enableWriteCaching);
        s.general.prefixMode = g.value(QStringLiteral("prefixMode")).toString(def.general.prefixMode);
        s.general.customPrefix = g.value(QStringLiteral("customPrefix")).toString(def.general.customPrefix);
        s.general.suffixMode = g.value(QStringLiteral("suffixMode")).toString(def.general.suffixMode);
        s.general.sequenceNumber = qMax(1, g.value(QStringLiteral("sequenceNumber")).toInt(def.general.sequenceNumber));
        const QString uac = g.value(QStringLiteral("uacPolicy")).toString();
        if (uac == QStringLiteral("standard"))
            s.general.uacPolicy = UacPolicy::Standard;
        else if (uac == QStringLiteral("always"))
            s.general.uacPolicy = UacPolicy::AlwaysAdmin;
        else
            s.general.uacPolicy = UacPolicy::AdminForGameOnly;
    }

    if (const QJsonObject ac = root.value(QStringLiteral("autoComplete")).toObject(); !ac.isEmpty()) {
        const QString mode = ac.value(QStringLiteral("mode")).toString();
        if (mode == QLatin1String("time")) s.autoComplete.mode = AutoCompleteMode::ByTime;
        else if (mode == QLatin1String("size")) s.autoComplete.mode = AutoCompleteMode::ByFileSize;
        else if (mode == QLatin1String("silence")) s.autoComplete.mode = AutoCompleteMode::BySilence;
        else s.autoComplete.mode = AutoCompleteMode::Disabled;
        s.autoComplete.maxSeconds = qBound(1, ac.value(QStringLiteral("maxSeconds")).toInt(def.autoComplete.maxSeconds), 359999);
        s.autoComplete.maxSizeValue = qBound(1, ac.value(QStringLiteral("maxSizeValue")).toInt(def.autoComplete.maxSizeValue), 1048576);
        const QString unit = ac.value(QStringLiteral("maxSizeUnit")).toString(def.autoComplete.maxSizeUnit).toUpper();
        s.autoComplete.maxSizeUnit = (unit == QLatin1String("GB")) ? QStringLiteral("GB") : QStringLiteral("MB");
        s.autoComplete.maxSilenceSeconds = qBound(1, ac.value(QStringLiteral("maxSilenceSeconds")).toInt(def.autoComplete.maxSilenceSeconds), 86400);
        s.autoComplete.warnBeforeSilenceStop = ac.value(QStringLiteral("warnBeforeSilenceStop")).toBool(def.autoComplete.warnBeforeSilenceStop);
        const QString act = ac.value(QStringLiteral("action")).toString();
        if (act == QLatin1String("new_recording")) s.autoComplete.action = PostRecordAction::StartNewRecording;
        else if (act == QLatin1String("exit")) s.autoComplete.action = PostRecordAction::ExitApp;
        else if (act == QLatin1String("shutdown")) s.autoComplete.action = PostRecordAction::ShutDown;
        else if (act == QLatin1String("hibernate")) s.autoComplete.action = PostRecordAction::Hibernate;
        else s.autoComplete.action = PostRecordAction::DoNothing;
    }

    if (const QJsonObject f = root.value(QStringLiteral("fps")).toObject(); !f.isEmpty()) {
        s.fps.showHideHotkey = hotkeyFromJson(f.value(QStringLiteral("showHideHotkey")), def.fps.showHideHotkey);
        s.fps.positionHotkey = hotkeyFromJson(f.value(QStringLiteral("positionHotkey")), def.fps.positionHotkey);
        s.fps.limitHotkey = hotkeyFromJson(f.value(QStringLiteral("limitHotkey")), def.fps.limitHotkey);
        s.fps.showOverlay = f.value(QStringLiteral("showOverlay")).toBool(def.fps.showOverlay);
        s.fps.anchorIndex = qBound(0, f.value(QStringLiteral("anchorIndex")).toInt(def.fps.anchorIndex), 5);
        s.fps.limitEnabled = f.value(QStringLiteral("limitEnabled")).toBool(def.fps.limitEnabled);
        s.fps.limitValue = qBound(1, f.value(QStringLiteral("limitValue")).toInt(def.fps.limitValue), 1000);
        s.fps.limitOnlyWhenCapturing = f.value(QStringLiteral("limitOnlyWhenCapturing")).toBool(def.fps.limitOnlyWhenCapturing);
    }

    if (const QJsonObject vf = root.value(QStringLiteral("videoFormat")).toObject(); !vf.isEmpty()) {
        s.videoFormat = videoFormatFromJson(vf, def.videoFormat);
    }

    if (const QJsonObject af = root.value(QStringLiteral("audioFormat")).toObject(); !af.isEmpty()) {
        s.audioFormat.container = (af.value(QStringLiteral("container")).toString() == QStringLiteral("wav"))
                                      ? AudioContainer::Wav
                                      : AudioContainer::Mp3;
        s.audioFormat.bitrateKbps = af.value(QStringLiteral("bitrateKbps")).toInt(def.audioFormat.bitrateKbps);
        s.audioFormat.channels = af.value(QStringLiteral("channels")).toInt(def.audioFormat.channels);
        s.audioFormat.sampleRate = af.value(QStringLiteral("sampleRate")).toInt(def.audioFormat.sampleRate);
    }

    if (const QJsonObject a = root.value(QStringLiteral("audio")).toObject(); !a.isEmpty()) {
        s.audio.recordSound = a.value(QStringLiteral("recordSound")).toBool(def.audio.recordSound);
        s.audio.saveSidecar = a.value(QStringLiteral("saveSidecar")).toBool(def.audio.saveSidecar);
        s.audio.sidecarFormat = a.value(QStringLiteral("sidecarFormat")).toString(def.audio.sidecarFormat);
        s.audio.speakerDeviceId = a.value(QStringLiteral("speakerDeviceId")).toString(def.audio.speakerDeviceId);
        s.audio.speakerEnabled = a.value(QStringLiteral("speakerEnabled")).toBool(def.audio.speakerEnabled);
        s.audio.speakerVolume = qBound(0, a.value(QStringLiteral("speakerVolume")).toInt(def.audio.speakerVolume), 200);
        s.audio.speakerMono = a.value(QStringLiteral("speakerMono")).toBool(def.audio.speakerMono);
        s.audio.micDeviceId = a.value(QStringLiteral("micDeviceId")).toString(def.audio.micDeviceId);
        s.audio.micEnabled = a.value(QStringLiteral("micEnabled")).toBool(def.audio.micEnabled);
        s.audio.micVolume = qBound(0, a.value(QStringLiteral("micVolume")).toInt(def.audio.micVolume), 200);
        s.audio.micMono = a.value(QStringLiteral("micMono")).toBool(def.audio.micMono);
        s.audio.secondaryDeviceId = a.value(QStringLiteral("secondaryDeviceId")).toString(def.audio.secondaryDeviceId);
        s.audio.secondaryVolume = qBound(0, a.value(QStringLiteral("secondaryVolume")).toInt(def.audio.secondaryVolume), 200);
        s.audio.secondaryMono = a.value(QStringLiteral("secondaryMono")).toBool(def.audio.secondaryMono);
        s.audio.mixTwoSounds = a.value(QStringLiteral("mixTwoSounds")).toBool(def.audio.mixTwoSounds);
        s.audio.pushToTalkEnabled = a.value(QStringLiteral("pushToTalkEnabled")).toBool(def.audio.pushToTalkEnabled);
        s.audio.pushToMuteMode = a.value(QStringLiteral("pushToMuteMode")).toBool(def.audio.pushToMuteMode);
        s.audio.pushToTalkKey = a.value(QStringLiteral("pushToTalkKey")).toString(def.audio.pushToTalkKey);
        if (s.audio.pushToTalkKey.trimmed().isEmpty()) s.audio.pushToTalkKey = def.audio.pushToTalkKey;
        s.audio.audioOnlySpeaker = a.value(QStringLiteral("audioOnlySpeaker")).toBool(def.audio.audioOnlySpeaker);
        s.audio.audioOnlyMic = a.value(QStringLiteral("audioOnlyMic")).toBool(def.audio.audioOnlyMic);
        // Migrate legacy separate mute flags into the unified enabled state.
        if (a.value(QStringLiteral("speakerMuted")).toBool(false)) {
            s.audio.speakerEnabled = false;
            s.audio.audioOnlySpeaker = false;
        }
        if (a.value(QStringLiteral("micMuted")).toBool(false)) {
            s.audio.micEnabled = false;
            s.audio.audioOnlyMic = false;
        }
    }

    if (const QJsonObject r = root.value(QStringLiteral("recording")).toObject(); !r.isEmpty()) {
        s.recording.recordStopHotkey = hotkeyFromJson(r.value(QStringLiteral("recordStopHotkey")), def.recording.recordStopHotkey);
        s.recording.pauseHotkey = hotkeyFromJson(r.value(QStringLiteral("pauseHotkey")), def.recording.pauseHotkey);
        s.recording.cancelHotkey = hotkeyFromJson(r.value(QStringLiteral("cancelHotkey")), def.recording.cancelHotkey);
        s.recording.muteSpeakerHotkey = hotkeyFromJson(r.value(QStringLiteral("muteSpeakerHotkey")), def.recording.muteSpeakerHotkey);
        s.recording.muteMicHotkey = hotkeyFromJson(r.value(QStringLiteral("muteMicHotkey")), def.recording.muteMicHotkey);
        s.recording.toggleRegionHotkey = hotkeyFromJson(r.value(QStringLiteral("toggleRegionHotkey")), def.recording.toggleRegionHotkey);
        s.recording.drawingModeHotkey = hotkeyFromJson(r.value(QStringLiteral("drawingModeHotkey")), def.recording.drawingModeHotkey);
        s.recording.selectAreaHotkey = hotkeyFromJson(r.value(QStringLiteral("selectAreaHotkey")), def.recording.selectAreaHotkey);
        s.recording.maximizeWebcamHotkey = hotkeyFromJson(r.value(QStringLiteral("maximizeWebcamHotkey")), def.recording.maximizeWebcamHotkey);
        s.recording.showCursor = r.value(QStringLiteral("showCursor")).toBool(def.recording.showCursor);
        s.recording.cursorSizePct = qBound(50, r.value(QStringLiteral("cursorSizePct")).toInt(def.recording.cursorSizePct), 300);
        s.recording.addClickEffects = r.value(QStringLiteral("addClickEffects")).toBool(def.recording.addClickEffects);
        s.recording.clickEffectSizePct = qBound(50, r.value(QStringLiteral("clickEffectSizePct")).toInt(def.recording.clickEffectSizePct), 300);
        s.recording.leftClickColor = colorFromHex(r.value(QStringLiteral("leftClickColor")), def.recording.leftClickColor);
        s.recording.rightClickColor = colorFromHex(r.value(QStringLiteral("rightClickColor")), def.recording.rightClickColor);
        s.recording.addHighlightEffect = r.value(QStringLiteral("addHighlightEffect")).toBool(def.recording.addHighlightEffect);
        s.recording.highlightSizePct = qBound(50, r.value(QStringLiteral("highlightSizePct")).toInt(def.recording.highlightSizePct), 300);
        s.recording.highlightColor = colorFromHex(r.value(QStringLiteral("highlightColor")), def.recording.highlightColor);
        s.recording.highlightOpacityPct = qBound(5, r.value(QStringLiteral("highlightOpacityPct")).toInt(def.recording.highlightOpacityPct), 100);
        s.recording.leftClickSound = r.value(QStringLiteral("leftClickSound")).toBool(def.recording.leftClickSound);
        s.recording.rightClickSound = r.value(QStringLiteral("rightClickSound")).toBool(def.recording.rightClickSound);
        s.recording.addWebcamOverlay = r.value(QStringLiteral("addWebcamOverlay")).toBool(def.recording.addWebcamOverlay);
        s.recording.saveWebcamSeparateMp4 = r.value(QStringLiteral("saveWebcamSeparateMp4")).toBool(def.recording.saveWebcamSeparateMp4);
        s.recording.webcamPreviewOnScreen = r.value(QStringLiteral("webcamPreviewOnScreen")).toBool(def.recording.webcamPreviewOnScreen);
        s.recording.webcamPreviewHotkey = hotkeyFromJson(r.value(QStringLiteral("webcamPreviewHotkey")), def.recording.webcamPreviewHotkey);
        s.recording.webcam = webcamFromJson(r.value(QStringLiteral("webcam")), def.recording.webcam);
        s.recording.addKeystrokeOverlay = r.value(QStringLiteral("addKeystrokeOverlay")).toBool(def.recording.addKeystrokeOverlay);
        if (const QJsonObject ks = r.value(QStringLiteral("keystroke")).toObject(); !ks.isEmpty()) {
            s.recording.keystroke.sizeIndex = qBound(0, ks.value(QStringLiteral("sizeIndex")).toInt(1), 2);
            s.recording.keystroke.positionIndex = qBound(0, ks.value(QStringLiteral("positionIndex")).toInt(6), 8);
        }
        s.recording.addLogoOverlay = r.value(QStringLiteral("addLogoOverlay")).toBool(def.recording.addLogoOverlay);
        s.recording.logo = logoFromJson(r.value(QStringLiteral("logo")), def.recording.logo);
        s.recording.addTextOverlay = r.value(QStringLiteral("addTextOverlay")).toBool(def.recording.addTextOverlay);
        for (const QJsonValue &tv : r.value(QStringLiteral("textOverlays")).toArray()) {
            s.recording.textOverlays.push_back(textItemFromJson(tv));
        }
        s.recording.showCountdown = r.value(QStringLiteral("showCountdown")).toBool(def.recording.showCountdown);
        s.recording.countdownSeconds = qBound(1, r.value(QStringLiteral("countdownSeconds")).toInt(def.recording.countdownSeconds), 10);
        s.recording.hideMainWindowWhileRecording = r.value(QStringLiteral("hideMainWindowWhileRecording")).toBool(def.recording.hideMainWindowWhileRecording);
        s.recording.enhancedCapture = r.value(QStringLiteral("enhancedCapture")).toBool(def.recording.enhancedCapture);
        s.recording.captureMethod = r.value(QStringLiteral("captureMethod")).toString(def.recording.captureMethod);
        s.recording.excludeFromCapture = r.value(QStringLiteral("excludeFromCapture")).toBool(def.recording.excludeFromCapture);
        s.recording.playEventSounds = r.value(QStringLiteral("playEventSounds")).toBool(def.recording.playEventSounds);
        s.recording.openPlayerAfterRecording = r.value(QStringLiteral("openPlayerAfterRecording")).toBool(def.recording.openPlayerAfterRecording);
        s.recording.priority = r.value(QStringLiteral("priority")).toString(def.recording.priority);
        s.recording.skipUnchangedGameFrames = r.value(QStringLiteral("skipUnchangedGameFrames")).toBool(def.recording.skipUnchangedGameFrames);
        s.recording.autoPauseEnabled = r.value(QStringLiteral("autoPauseEnabled")).toBool(def.recording.autoPauseEnabled);
        s.recording.autoPauseIdleSeconds = qBound(5, r.value(QStringLiteral("autoPauseIdleSeconds")).toInt(def.recording.autoPauseIdleSeconds), 300);
        s.recording.alwaysShowFullscreenControlBar = r.value(QStringLiteral("alwaysShowFullscreenControlBar")).toBool(def.recording.alwaysShowFullscreenControlBar);
        s.recording.alwaysHideFullscreenControlBar = r.value(QStringLiteral("alwaysHideFullscreenControlBar")).toBool(def.recording.alwaysHideFullscreenControlBar);
        if (s.recording.alwaysHideFullscreenControlBar) {
            s.recording.alwaysShowFullscreenControlBar = false;
        }
        s.recording.captureWindowProcessAudioOnly = r.value(QStringLiteral("captureWindowProcessAudioOnly")).toBool(def.recording.captureWindowProcessAudioOnly);
    }

    if (const QJsonObject img = root.value(QStringLiteral("image")).toObject(); !img.isEmpty()) {
        s.image.captureHotkey = hotkeyFromJson(img.value(QStringLiteral("captureHotkey")), def.image.captureHotkey);
        s.image.repeatCapture = img.value(QStringLiteral("repeatCapture")).toBool(def.image.repeatCapture);
        s.image.repeatIntervalSec = qBound(0.1, img.value(QStringLiteral("repeatIntervalSec")).toDouble(def.image.repeatIntervalSec), 3600.0);
        s.image.showCursor = img.value(QStringLiteral("showCursor")).toBool(def.image.showCursor);
        s.image.addLogoOverlay = img.value(QStringLiteral("addLogoOverlay")).toBool(def.image.addLogoOverlay);
        if (const QJsonObject lo = img.value(QStringLiteral("logo")).toObject(); !lo.isEmpty()) {
            s.image.logo.imagePath = lo.value(QStringLiteral("imagePath")).toString();
            s.image.logo.opacityPct = qBound(0, lo.value(QStringLiteral("opacityPct")).toInt(100), 100);
            s.image.logo.positionIndex = qBound(0, lo.value(QStringLiteral("positionIndex")).toInt(8), 8);
            s.image.logo.marginXPct = qBound(0, lo.value(QStringLiteral("marginXPct")).toInt(0), 50);
            s.image.logo.marginYPct = qBound(0, lo.value(QStringLiteral("marginYPct")).toInt(0), 50);
        }
        s.image.shutterSound = img.value(QStringLiteral("shutterSound")).toBool(def.image.shutterSound);
        s.image.format = imageFormatFromString(img.value(QStringLiteral("format")).toString());
        s.image.customJpgQuality = qBound(20, img.value(QStringLiteral("customJpgQuality")).toInt(def.image.customJpgQuality), 100);
    }

    if (const QJsonObject hk = root.value(QStringLiteral("hooking")).toObject(); !hk.isEmpty()) {
        s.hooking.openGl = hk.value(QStringLiteral("openGl")).toBool(def.hooking.openGl);
        s.hooking.directDraw = hk.value(QStringLiteral("directDraw")).toBool(def.hooking.directDraw);
        s.hooking.directX7 = hk.value(QStringLiteral("directX7")).toBool(def.hooking.directX7);
        s.hooking.directX8 = hk.value(QStringLiteral("directX8")).toBool(def.hooking.directX8);
        s.hooking.directX9 = hk.value(QStringLiteral("directX9")).toBool(def.hooking.directX9);
        s.hooking.directX10 = hk.value(QStringLiteral("directX10")).toBool(def.hooking.directX10);
        s.hooking.directX11 = hk.value(QStringLiteral("directX11")).toBool(def.hooking.directX11);
        s.hooking.directX12 = hk.value(QStringLiteral("directX12")).toBool(def.hooking.directX12);
        s.hooking.vulkan = hk.value(QStringLiteral("vulkan")).toBool(def.hooking.vulkan);
        s.hooking.uwp = hk.value(QStringLiteral("uwp")).toBool(def.hooking.uwp);
        s.hooking.disableDxOnBrowsers = hk.value(QStringLiteral("disableDxOnBrowsers")).toBool(def.hooking.disableDxOnBrowsers);
        s.hooking.blockDirectXVideoOverlay = hk.value(QStringLiteral("blockDirectXVideoOverlay")).toBool(def.hooking.blockDirectXVideoOverlay);
        for (const QJsonValue &v : hk.value(QStringLiteral("blockedProcesses")).toArray()) {
            const QString proc = v.toString().trimmed();
            if (!proc.isEmpty() && !s.hooking.blockedProcesses.contains(proc, Qt::CaseInsensitive)) {
                s.hooking.blockedProcesses.append(proc);
            }
        }
    }

    if (const QJsonObject dh = root.value(QStringLiteral("drawingHotkeys")).toObject(); !dh.isEmpty()) {
        s.drawingHotkeys.whiteboard = hotkeyFromJson(dh.value(QStringLiteral("whiteboard")), def.drawingHotkeys.whiteboard);
        s.drawingHotkeys.cursor = hotkeyFromJson(dh.value(QStringLiteral("cursor")), def.drawingHotkeys.cursor);
        s.drawingHotkeys.pen = hotkeyFromJson(dh.value(QStringLiteral("pen")), def.drawingHotkeys.pen);
        s.drawingHotkeys.highlighter = hotkeyFromJson(dh.value(QStringLiteral("highlighter")), def.drawingHotkeys.highlighter);
        s.drawingHotkeys.line = hotkeyFromJson(dh.value(QStringLiteral("line")), def.drawingHotkeys.line);
        s.drawingHotkeys.arrow = hotkeyFromJson(dh.value(QStringLiteral("arrow")), def.drawingHotkeys.arrow);
        s.drawingHotkeys.box = hotkeyFromJson(dh.value(QStringLiteral("box")), def.drawingHotkeys.box);
        s.drawingHotkeys.ellipse = hotkeyFromJson(dh.value(QStringLiteral("ellipse")), def.drawingHotkeys.ellipse);
        s.drawingHotkeys.numbering = hotkeyFromJson(dh.value(QStringLiteral("numbering")), def.drawingHotkeys.numbering);
        s.drawingHotkeys.text = hotkeyFromJson(dh.value(QStringLiteral("text")), def.drawingHotkeys.text);
        s.drawingHotkeys.eraser = hotkeyFromJson(dh.value(QStringLiteral("eraser")), def.drawingHotkeys.eraser);
        s.drawingHotkeys.clearAll = hotkeyFromJson(dh.value(QStringLiteral("clearAll")), def.drawingHotkeys.clearAll);
    }

    if (const QJsonArray presets = root.value(QStringLiteral("userPresets")).toArray(); !presets.isEmpty()) {
        QStringList seen;
        for (const QJsonValue &v : presets) {
            const QJsonObject po = v.toObject();
            const QString name = po.value(QStringLiteral("name")).toString().trimmed();
            const QString key = name.toLower();
            if (name.isEmpty() || seen.contains(key)) {
                continue;
            }
            seen.append(key);
            s.userPresets.push_back(UserFormatPreset{
                name,
                videoFormatFromJson(po.value(QStringLiteral("format")).toObject(), def.videoFormat),
            });
        }
    }

    if (const QJsonObject ui = root.value(QStringLiteral("ui")).toObject(); !ui.isEmpty()) {
        s.ui.collapsed = ui.value(QStringLiteral("collapsed")).toBool(def.ui.collapsed);
        if (ui.contains(QStringLiteral("windowX")) && ui.contains(QStringLiteral("windowY"))) {
            s.ui.hasWindowPosition = true;
            s.ui.windowPosition = QPoint(ui.value(QStringLiteral("windowX")).toInt(),
                                         ui.value(QStringLiteral("windowY")).toInt());
        }
        const CaptureMode sub = captureModeFromString(ui.value(QStringLiteral("lastScreenSubMode")).toString());
        if (isScreenMode(sub)) {
            s.ui.lastScreenSubMode = sub;
        }
        s.ui.lastRegionRect = rectFromJson(ui.value(QStringLiteral("lastRegionRect")), def.ui.lastRegionRect);
        const int amW = ui.value(QStringLiteral("aroundMouseW")).toInt(def.ui.aroundMouseSize.width());
        const int amH = ui.value(QStringLiteral("aroundMouseH")).toInt(def.ui.aroundMouseSize.height());
        if (amW > 0 && amH > 0) {
            s.ui.aroundMouseSize = QSize(amW, amH);
        }
        s.ui.libraryGridView = ui.value(QStringLiteral("libraryGridView")).toBool(def.ui.libraryGridView);
        const QString sort = ui.value(QStringLiteral("librarySort")).toString();
        if (sort == QStringLiteral("name"))
            s.ui.librarySort = LibrarySort::Name;
        else if (sort == QStringLiteral("size"))
            s.ui.librarySort = LibrarySort::Size;
        else
            s.ui.librarySort = LibrarySort::Date;
        s.ui.regionOpacityPct = qBound(20, ui.value(QStringLiteral("regionOpacityPct")).toInt(def.ui.regionOpacityPct), 100);
        s.ui.regionToolbarFolded = ui.value(QStringLiteral("regionToolbarFolded")).toBool(def.ui.regionToolbarFolded);
        const QJsonArray recent = ui.value(QStringLiteral("recentRegionSizes")).toArray();
        for (const QJsonValue &v : recent) {
            const QString entry = v.toString().trimmed();
            if (!entry.isEmpty() && !s.ui.recentRegionSizes.contains(entry)) {
                s.ui.recentRegionSizes.append(entry);
            }
        }
        while (s.ui.recentRegionSizes.size() > 8) {
            s.ui.recentRegionSizes.removeLast();
        }
    }

    return s;
}

bool SettingsStore::save(const Settings &s) const
{
    const QFileInfo fi(m_filePath);
    QDir().mkpath(fi.absolutePath());

    QString uacStr = QStringLiteral("game_only");
    if (s.general.uacPolicy == UacPolicy::Standard)
        uacStr = QStringLiteral("standard");
    else if (s.general.uacPolicy == UacPolicy::AlwaysAdmin)
        uacStr = QStringLiteral("always");

    QString sortStr = QStringLiteral("date");
    if (s.ui.librarySort == LibrarySort::Name)
        sortStr = QStringLiteral("name");
    else if (s.ui.librarySort == LibrarySort::Size)
        sortStr = QStringLiteral("size");

    QJsonObject uiObj{
        {QStringLiteral("collapsed"), s.ui.collapsed},
        {QStringLiteral("lastScreenSubMode"), captureModeToString(s.ui.lastScreenSubMode)},
        {QStringLiteral("lastRegionRect"), rectToJson(s.ui.lastRegionRect)},
        {QStringLiteral("aroundMouseW"), s.ui.aroundMouseSize.width()},
        {QStringLiteral("aroundMouseH"), s.ui.aroundMouseSize.height()},
        {QStringLiteral("libraryGridView"), s.ui.libraryGridView},
        {QStringLiteral("librarySort"), sortStr},
        {QStringLiteral("regionOpacityPct"), qBound(20, s.ui.regionOpacityPct, 100)},
        {QStringLiteral("regionToolbarFolded"), s.ui.regionToolbarFolded},
    };
    QJsonArray recentArr;
    for (const QString &entry : s.ui.recentRegionSizes) {
        recentArr.append(entry);
    }
    uiObj.insert(QStringLiteral("recentRegionSizes"), recentArr);
    if (s.ui.hasWindowPosition) {
        uiObj.insert(QStringLiteral("windowX"), s.ui.windowPosition.x());
        uiObj.insert(QStringLiteral("windowY"), s.ui.windowPosition.y());
    }

    QJsonArray blockedArr;
    for (const QString &proc : s.hooking.blockedProcesses) {
        const QString trimmed = proc.trimmed();
        if (!trimmed.isEmpty()) {
            blockedArr.append(trimmed);
        }
    }
    QJsonArray presetsArr;
    for (const UserFormatPreset &up : s.userPresets) {
        const QString trimmed = up.name.trimmed();
        if (trimmed.isEmpty()) {
            continue;
        }
        presetsArr.append(QJsonObject{
            {QStringLiteral("name"), trimmed},
            {QStringLiteral("format"), videoFormatToJson(up.format)},
        });
    }

    const QJsonObject root{
        {QStringLiteral("schemaVersion"), s.schemaVersion},
        {QStringLiteral("general"), QJsonObject{
            {QStringLiteral("outputFolder"), s.general.outputFolder},
            {QStringLiteral("alwaysOnTop"), s.general.alwaysOnTop},
            {QStringLiteral("startMinimizedToTray"), s.general.startMinimizedToTray},
            {QStringLiteral("runOnStartup"), s.general.runOnStartup},
            {QStringLiteral("recordOnStartup"), s.general.recordOnStartup},
            {QStringLiteral("showFpsInVideo"), s.general.showFpsInVideo},
            {QStringLiteral("showTipBar"), s.general.showTipBar},
            {QStringLiteral("suppressTrayBalloons"), s.general.suppressTrayBalloons},
            {QStringLiteral("recordOnStartupDisplay"), s.general.recordOnStartupDisplay},
            {QStringLiteral("language"), s.general.language},
            {QStringLiteral("uacPolicy"), uacStr},
            {QStringLiteral("createSubfolder"), s.general.createSubfolder},
            {QStringLiteral("subfolderMode"), s.general.subfolderMode},
            {QStringLiteral("enableWriteCaching"), s.general.enableWriteCaching},
            {QStringLiteral("prefixMode"), s.general.prefixMode},
            {QStringLiteral("customPrefix"), s.general.customPrefix},
            {QStringLiteral("suffixMode"), s.general.suffixMode},
            {QStringLiteral("sequenceNumber"), s.general.sequenceNumber},
        }},
        {QStringLiteral("autoComplete"), [&]() {
            QString modeStr = QStringLiteral("disabled");
            if (s.autoComplete.mode == AutoCompleteMode::ByTime) modeStr = QStringLiteral("time");
            else if (s.autoComplete.mode == AutoCompleteMode::ByFileSize) modeStr = QStringLiteral("size");
            else if (s.autoComplete.mode == AutoCompleteMode::BySilence) modeStr = QStringLiteral("silence");
            QString actStr = QStringLiteral("none");
            if (s.autoComplete.action == PostRecordAction::StartNewRecording) actStr = QStringLiteral("new_recording");
            else if (s.autoComplete.action == PostRecordAction::ExitApp) actStr = QStringLiteral("exit");
            else if (s.autoComplete.action == PostRecordAction::ShutDown) actStr = QStringLiteral("shutdown");
            else if (s.autoComplete.action == PostRecordAction::Hibernate) actStr = QStringLiteral("hibernate");
            return QJsonObject{
                {QStringLiteral("mode"), modeStr},
                {QStringLiteral("maxSeconds"), qBound(1, s.autoComplete.maxSeconds, 359999)},
                {QStringLiteral("maxSizeValue"), qBound(1, s.autoComplete.maxSizeValue, 1048576)},
                {QStringLiteral("maxSizeUnit"), s.autoComplete.maxSizeUnit},
                {QStringLiteral("maxSilenceSeconds"), qBound(1, s.autoComplete.maxSilenceSeconds, 86400)},
                {QStringLiteral("warnBeforeSilenceStop"), s.autoComplete.warnBeforeSilenceStop},
                {QStringLiteral("action"), actStr},
            };
        }()},
        {QStringLiteral("fps"), QJsonObject{
            {QStringLiteral("showHideHotkey"), toJson(s.fps.showHideHotkey)},
            {QStringLiteral("positionHotkey"), toJson(s.fps.positionHotkey)},
            {QStringLiteral("limitHotkey"), toJson(s.fps.limitHotkey)},
            {QStringLiteral("showOverlay"), s.fps.showOverlay},
            {QStringLiteral("anchorIndex"), s.fps.anchorIndex},
            {QStringLiteral("limitEnabled"), s.fps.limitEnabled},
            {QStringLiteral("limitValue"), s.fps.limitValue},
            {QStringLiteral("limitOnlyWhenCapturing"), s.fps.limitOnlyWhenCapturing},
        }},
        {QStringLiteral("videoFormat"), videoFormatToJson(s.videoFormat)},
        {QStringLiteral("audioFormat"), QJsonObject{
            {QStringLiteral("container"), s.audioFormat.container == AudioContainer::Wav ? QStringLiteral("wav") : QStringLiteral("mp3")},
            {QStringLiteral("bitrateKbps"), s.audioFormat.bitrateKbps},
            {QStringLiteral("channels"), s.audioFormat.channels},
            {QStringLiteral("sampleRate"), s.audioFormat.sampleRate},
        }},
        {QStringLiteral("audio"), QJsonObject{
            {QStringLiteral("recordSound"), s.audio.recordSound},
            {QStringLiteral("saveSidecar"), s.audio.saveSidecar},
            {QStringLiteral("sidecarFormat"), s.audio.sidecarFormat},
            {QStringLiteral("speakerDeviceId"), s.audio.speakerDeviceId},
            {QStringLiteral("speakerEnabled"), s.audio.speakerEnabled},
            {QStringLiteral("speakerVolume"), s.audio.speakerVolume},
            {QStringLiteral("speakerMono"), s.audio.speakerMono},
            {QStringLiteral("micDeviceId"), s.audio.micDeviceId},
            {QStringLiteral("micEnabled"), s.audio.micEnabled},
            {QStringLiteral("micVolume"), s.audio.micVolume},
            {QStringLiteral("micMono"), s.audio.micMono},
            {QStringLiteral("secondaryDeviceId"), s.audio.secondaryDeviceId},
            {QStringLiteral("secondaryVolume"), s.audio.secondaryVolume},
            {QStringLiteral("secondaryMono"), s.audio.secondaryMono},
            {QStringLiteral("mixTwoSounds"), s.audio.mixTwoSounds},
            {QStringLiteral("pushToTalkEnabled"), s.audio.pushToTalkEnabled},
            {QStringLiteral("pushToMuteMode"), s.audio.pushToMuteMode},
            {QStringLiteral("pushToTalkKey"), s.audio.pushToTalkKey},
            {QStringLiteral("audioOnlySpeaker"), s.audio.audioOnlySpeaker},
            {QStringLiteral("audioOnlyMic"), s.audio.audioOnlyMic},
        }},
        {QStringLiteral("recording"), [&]() {
            QJsonArray textsArr;
            for (const auto &ti : s.recording.textOverlays) {
                textsArr.append(textItemToJson(ti));
            }
            return QJsonObject{
                {QStringLiteral("recordStopHotkey"), toJson(s.recording.recordStopHotkey)},
                {QStringLiteral("pauseHotkey"), toJson(s.recording.pauseHotkey)},
                {QStringLiteral("cancelHotkey"), toJson(s.recording.cancelHotkey)},
                {QStringLiteral("muteSpeakerHotkey"), toJson(s.recording.muteSpeakerHotkey)},
                {QStringLiteral("muteMicHotkey"), toJson(s.recording.muteMicHotkey)},
                {QStringLiteral("toggleRegionHotkey"), toJson(s.recording.toggleRegionHotkey)},
                {QStringLiteral("drawingModeHotkey"), toJson(s.recording.drawingModeHotkey)},
                {QStringLiteral("selectAreaHotkey"), toJson(s.recording.selectAreaHotkey)},
                {QStringLiteral("maximizeWebcamHotkey"), toJson(s.recording.maximizeWebcamHotkey)},
                {QStringLiteral("showCursor"), s.recording.showCursor},
                {QStringLiteral("cursorSizePct"), s.recording.cursorSizePct},
                {QStringLiteral("addClickEffects"), s.recording.addClickEffects},
                {QStringLiteral("clickEffectSizePct"), s.recording.clickEffectSizePct},
                {QStringLiteral("leftClickColor"), colorToHex(s.recording.leftClickColor)},
                {QStringLiteral("rightClickColor"), colorToHex(s.recording.rightClickColor)},
                {QStringLiteral("addHighlightEffect"), s.recording.addHighlightEffect},
                {QStringLiteral("highlightSizePct"), s.recording.highlightSizePct},
                {QStringLiteral("highlightColor"), colorToHex(s.recording.highlightColor)},
                {QStringLiteral("highlightOpacityPct"), s.recording.highlightOpacityPct},
                {QStringLiteral("leftClickSound"), s.recording.leftClickSound},
                {QStringLiteral("rightClickSound"), s.recording.rightClickSound},
                {QStringLiteral("addWebcamOverlay"), s.recording.addWebcamOverlay},
                {QStringLiteral("saveWebcamSeparateMp4"), s.recording.saveWebcamSeparateMp4},
                {QStringLiteral("webcamPreviewOnScreen"), s.recording.webcamPreviewOnScreen},
                {QStringLiteral("webcamPreviewHotkey"), toJson(s.recording.webcamPreviewHotkey)},
                {QStringLiteral("webcam"), webcamToJson(s.recording.webcam)},
                {QStringLiteral("addKeystrokeOverlay"), s.recording.addKeystrokeOverlay},
                {QStringLiteral("keystroke"), QJsonObject{
                    {QStringLiteral("sizeIndex"), s.recording.keystroke.sizeIndex},
                    {QStringLiteral("positionIndex"), s.recording.keystroke.positionIndex},
                }},
                {QStringLiteral("addLogoOverlay"), s.recording.addLogoOverlay},
                {QStringLiteral("logo"), logoToJson(s.recording.logo)},
                {QStringLiteral("addTextOverlay"), s.recording.addTextOverlay},
                {QStringLiteral("textOverlays"), textsArr},
                {QStringLiteral("showCountdown"), s.recording.showCountdown},
                {QStringLiteral("countdownSeconds"), s.recording.countdownSeconds},
                {QStringLiteral("hideMainWindowWhileRecording"), s.recording.hideMainWindowWhileRecording},
                {QStringLiteral("enhancedCapture"), s.recording.enhancedCapture},
                {QStringLiteral("captureMethod"), s.recording.captureMethod},
                {QStringLiteral("excludeFromCapture"), s.recording.excludeFromCapture},
                {QStringLiteral("playEventSounds"), s.recording.playEventSounds},
                {QStringLiteral("openPlayerAfterRecording"), s.recording.openPlayerAfterRecording},
                {QStringLiteral("priority"), s.recording.priority},
                {QStringLiteral("skipUnchangedGameFrames"), s.recording.skipUnchangedGameFrames},
                {QStringLiteral("autoPauseEnabled"), s.recording.autoPauseEnabled},
                {QStringLiteral("autoPauseIdleSeconds"), s.recording.autoPauseIdleSeconds},
                {QStringLiteral("alwaysShowFullscreenControlBar"), s.recording.alwaysShowFullscreenControlBar},
                {QStringLiteral("alwaysHideFullscreenControlBar"), s.recording.alwaysHideFullscreenControlBar},
                {QStringLiteral("captureWindowProcessAudioOnly"), s.recording.captureWindowProcessAudioOnly},
            };
        }()},
        {QStringLiteral("image"), QJsonObject{
            {QStringLiteral("captureHotkey"), toJson(s.image.captureHotkey)},
            {QStringLiteral("repeatCapture"), s.image.repeatCapture},
            {QStringLiteral("repeatIntervalSec"), s.image.repeatIntervalSec},
            {QStringLiteral("showCursor"), s.image.showCursor},
            {QStringLiteral("addLogoOverlay"), s.image.addLogoOverlay},
            {QStringLiteral("logo"), QJsonObject{
                {QStringLiteral("imagePath"), s.image.logo.imagePath},
                {QStringLiteral("opacityPct"), qBound(0, s.image.logo.opacityPct, 100)},
                {QStringLiteral("positionIndex"), qBound(0, s.image.logo.positionIndex, 8)},
                {QStringLiteral("marginXPct"), qBound(0, s.image.logo.marginXPct, 50)},
                {QStringLiteral("marginYPct"), qBound(0, s.image.logo.marginYPct, 50)},
            }},
            {QStringLiteral("shutterSound"), s.image.shutterSound},
            {QStringLiteral("format"), imageFormatToString(s.image.format)},
            {QStringLiteral("customJpgQuality"), s.image.customJpgQuality},
        }},
        {QStringLiteral("hooking"), QJsonObject{
            {QStringLiteral("openGl"), s.hooking.openGl},
            {QStringLiteral("directDraw"), s.hooking.directDraw},
            {QStringLiteral("directX7"), s.hooking.directX7},
            {QStringLiteral("directX8"), s.hooking.directX8},
            {QStringLiteral("directX9"), s.hooking.directX9},
            {QStringLiteral("directX10"), s.hooking.directX10},
            {QStringLiteral("directX11"), s.hooking.directX11},
            {QStringLiteral("directX12"), s.hooking.directX12},
            {QStringLiteral("vulkan"), s.hooking.vulkan},
            {QStringLiteral("uwp"), s.hooking.uwp},
            {QStringLiteral("disableDxOnBrowsers"), s.hooking.disableDxOnBrowsers},
            {QStringLiteral("blockDirectXVideoOverlay"), s.hooking.blockDirectXVideoOverlay},
            {QStringLiteral("blockedProcesses"), blockedArr},
        }},
        {QStringLiteral("drawingHotkeys"), QJsonObject{
            {QStringLiteral("whiteboard"), toJson(s.drawingHotkeys.whiteboard)},
            {QStringLiteral("cursor"), toJson(s.drawingHotkeys.cursor)},
            {QStringLiteral("pen"), toJson(s.drawingHotkeys.pen)},
            {QStringLiteral("highlighter"), toJson(s.drawingHotkeys.highlighter)},
            {QStringLiteral("line"), toJson(s.drawingHotkeys.line)},
            {QStringLiteral("arrow"), toJson(s.drawingHotkeys.arrow)},
            {QStringLiteral("box"), toJson(s.drawingHotkeys.box)},
            {QStringLiteral("ellipse"), toJson(s.drawingHotkeys.ellipse)},
            {QStringLiteral("numbering"), toJson(s.drawingHotkeys.numbering)},
            {QStringLiteral("text"), toJson(s.drawingHotkeys.text)},
            {QStringLiteral("eraser"), toJson(s.drawingHotkeys.eraser)},
            {QStringLiteral("clearAll"), toJson(s.drawingHotkeys.clearAll)},
        }},
        {QStringLiteral("userPresets"), presetsArr},
        {QStringLiteral("ui"), uiObj},
    };

    QSaveFile file(m_filePath);
    if (!file.open(QIODevice::WriteOnly)) {
        Log::warning(kLogCategory, QStringLiteral("Unable to write settings file %1").arg(m_filePath));
        return false;
    }

    const QByteArray bytes = QJsonDocument(root).toJson(QJsonDocument::Indented);
    if (file.write(bytes) != bytes.size() || !file.commit()) {
        Log::warning(kLogCategory, QStringLiteral("Failed to commit settings file %1").arg(m_filePath));
        return false;
    }
    return true;
}

} // namespace obscam
