#include "obs/AudioRouter.h"

#include "core/Log.h"
#include "platform/WindowTracker.h"

#include <QCoreApplication>
#include <QtGlobal>
#include <cmath>
#include <cstring>
#include <obs.hpp>

namespace obscam {
namespace {

constexpr const char *kLogCategory = "audio-router";

QVector<AudioDeviceEntry> enumDevices(const char *sourceId, bool isInput)
{
    QVector<AudioDeviceEntry> list;
    obs_properties_t *props = obs_get_source_properties(sourceId);
    if (!props) {
        return list;
    }
    obs_property_t *devProp = obs_properties_get(props, "device_id");
    if (devProp) {
        const size_t count = obs_property_list_item_count(devProp);
        for (size_t i = 0; i < count; ++i) {
            const char *id = obs_property_list_item_string(devProp, i);
            const char *name = obs_property_list_item_name(devProp, i);
            if (id && *id) {
                QString qid = QString::fromUtf8(id);
                QString qname = name ? QString::fromUtf8(name) : qid;
                if (qid == QLatin1String("default")) {
                    qname = isInput ? QCoreApplication::translate("Obscam", "(Default Input Device)")
                                    : QCoreApplication::translate("Obscam", "(Default Output Device)");
                }
                list.push_back(AudioDeviceEntry{qid, qname, isInput});
            }
        }
    }
    obs_properties_destroy(props);
    return list;
}

float dbToNormalized(float db)
{
    constexpr float kFloorDb = -60.0f;
    if (std::isnan(db) || db <= kFloorDb) {
        return 0.0f;
    }
    if (db >= 0.0f) {
        return 1.0f;
    }
    return (db - kFloorDb) / -kFloorDb;
}

} // namespace

AudioRouter::~AudioRouter()
{
    shutdown();
}

QVector<AudioDeviceEntry> AudioRouter::enumerateOutputDevices()
{
    return enumDevices("wasapi_output_capture", false);
}

QVector<AudioDeviceEntry> AudioRouter::enumerateInputDevices()
{
    return enumDevices("wasapi_input_capture", true);
}

void AudioRouter::volmeterCallback(void *data, const float /*magnitude*/[MAX_AUDIO_CHANNELS],
                                   const float peak[MAX_AUDIO_CHANNELS],
                                   const float /*inputPeak*/[MAX_AUDIO_CHANNELS])
{
    auto *slot = static_cast<ChannelSlot *>(data);
    if (!slot) {
        return;
    }
    slot->peakL.store(dbToNormalized(peak[0]), std::memory_order_relaxed);
    slot->peakR.store(dbToNormalized(peak[1]), std::memory_order_relaxed);
}

void AudioRouter::releaseSlot(ChannelSlot &slot)
{
    if (slot.volmeter) {
        obs_volmeter_remove_callback(slot.volmeter, volmeterCallback, &slot);
        obs_volmeter_detach_source(slot.volmeter);
        obs_volmeter_destroy(slot.volmeter);
        slot.volmeter = nullptr;
    }
    if (slot.source) {
        if (obs_initialized()) {
            obs_set_output_source(slot.channel, nullptr);
            obs_source_remove(slot.source);
        }
        obs_source_release(slot.source);
        slot.source = nullptr;
    }
    slot.sourceType.clear();
    slot.deviceId.clear();
    slot.peakL.store(0.0f, std::memory_order_relaxed);
    slot.peakR.store(0.0f, std::memory_order_relaxed);
}

void AudioRouter::configureSlot(ChannelSlot &slot, bool active, const char *obsType, const char *obsName,
                                const QString &deviceId, int volumePct, bool muted, bool mono,
                                uint32_t mixerMask, bool attachMeter)
{
    if (!active || deviceId.isEmpty()) {
        releaseSlot(slot);
        return;
    }

    const QString typeStr = QString::fromLatin1(obsType);
    if (!slot.source || slot.sourceType != typeStr || slot.deviceId != deviceId) {
        releaseSlot(slot);
        OBSDataAutoRelease s = obs_data_create();
        if (std::strcmp(obsType, "wasapi_process_output_capture") == 0) {
            obs_data_set_string(s, "window", deviceId.toUtf8().constData());
            obs_data_set_int(s, "priority", 0);
        } else {
            obs_data_set_string(s, "device_id", deviceId.toUtf8().constData());
        }
        slot.source = obs_source_create(obsType, obsName, s, nullptr);
        if (!slot.source) {
            Log::warning(kLogCategory, QStringLiteral("Failed to create %1 for device '%2'").arg(typeStr, deviceId));
            return;
        }
        slot.sourceType = typeStr;
        slot.deviceId = deviceId;
        obs_set_output_source(slot.channel, slot.source);

        if (attachMeter) {
            slot.volmeter = obs_volmeter_create(OBS_FADER_LOG);
            if (slot.volmeter) {
                obs_volmeter_add_callback(slot.volmeter, volmeterCallback, &slot);
                obs_volmeter_attach_source(slot.volmeter, slot.source);
            }
        }
    }

    const float gain = qBound(0.0f, static_cast<float>(volumePct) / 100.0f, 2.0f);
    obs_source_set_volume(slot.source, gain);
    obs_source_set_muted(slot.source, muted);
    uint32_t flags = obs_source_get_flags(slot.source);
    if (mono) {
        flags |= OBS_SOURCE_FLAG_FORCE_MONO;
    } else {
        flags &= ~OBS_SOURCE_FLAG_FORCE_MONO;
    }
    obs_source_set_flags(slot.source, flags);
    obs_source_set_audio_mixers(slot.source, mixerMask);
}

void AudioRouter::sync(CaptureMode mode, const CaptureTarget &target, const AudioSettings &audio, const RecordingSettings &rec)
{
    const bool audioOnly = (mode == CaptureMode::AudioOnly);
    const bool useSpeaker = audioOnly ? audio.audioOnlySpeaker : (audio.recordSound && audio.speakerEnabled);
    const bool useMic = audioOnly ? audio.audioOnlyMic : (audio.recordSound && audio.micEnabled);
    const bool useSecondary = (!audioOnly && audio.recordSound && !audio.secondaryDeviceId.isEmpty());

    const bool useProcessAudio = (mode == CaptureMode::SpecificWindow
                                  && rec.captureWindowProcessAudioOnly
                                  && (target.windowState == TargetWindowState::Selected
                                      || target.windowState == TargetWindowState::Minimized)
                                  && !target.executableName.isEmpty());

    const char *spkType = useProcessAudio ? "wasapi_process_output_capture" : "wasapi_output_capture";
    const QString spkId = useProcessAudio
                              ? platform::WindowTracker::encodeObsWindowString(
                                    target.windowTitle, target.windowClass, target.executableName)
                              : (audio.speakerDeviceId.isEmpty() ? QStringLiteral("default") : audio.speakerDeviceId);
    const QString micId = audio.micDeviceId.isEmpty() ? QStringLiteral("default") : audio.micDeviceId;

    const bool mixAll = audioOnly || audio.mixTwoSounds;
    const uint32_t spkMix = mixAll ? 0x1u : 0x1u;
    const uint32_t micMix = mixAll ? 0x1u : 0x2u;
    const uint32_t secMix = mixAll ? 0x1u : 0x4u;

    configureSlot(m_speaker, useSpeaker, spkType, "obscam_speaker",
                  spkId, audio.speakerVolume, false, audio.speakerMono, spkMix, true);
    configureSlot(m_mic, useMic, "wasapi_input_capture", "obscam_mic",
                  micId, audio.micVolume, false, audio.micMono, micMix, true);

    QString secId = audio.secondaryDeviceId;
    const char *secType = "wasapi_input_capture";
    if (secId.startsWith(QLatin1String("out:"))) {
        secType = "wasapi_output_capture";
        secId = secId.mid(4);
    } else if (secId.startsWith(QLatin1String("in:"))) {
        secType = "wasapi_input_capture";
        secId = secId.mid(3);
    }
    configureSlot(m_secondary, useSecondary, secType, "obscam_secondary_audio",
                  secId, audio.secondaryVolume, false, audio.secondaryMono, secMix, true);
    applyEffectiveMutes();

    m_activeMixerMask = 0;
    if (m_speaker.source)
        m_activeMixerMask |= spkMix;
    if (m_mic.source)
        m_activeMixerMask |= micMix;
    if (m_secondary.source)
        m_activeMixerMask |= secMix;
    if (mode == CaptureMode::Device && audio.recordSound && !target.deviceId.isEmpty()
        && target.deviceUseCustomAudio && !target.deviceAudioId.isEmpty()) {
        m_activeMixerMask |= 0x1u;
    }
}

void AudioRouter::setPttState(bool enabled, bool pushToMute, bool keyHeld)
{
    m_pttEnabled = enabled;
    m_pttPushToMute = pushToMute;
    m_pttKeyHeld = keyHeld;
    applyEffectiveMutes();
}

void AudioRouter::applyEffectiveMutes()
{
    if (!obs_initialized()) {
        return;
    }
    const bool pttMuted = m_pttEnabled && (m_pttPushToMute ? m_pttKeyHeld : !m_pttKeyHeld);
    if (m_mic.source) {
        obs_source_set_muted(m_mic.source, pttMuted);
    }
    if (m_secondary.source) {
        obs_source_set_muted(m_secondary.source, pttMuted);
    }
}

void AudioRouter::shutdown()
{
    releaseSlot(m_speaker);
    releaseSlot(m_mic);
    releaseSlot(m_secondary);
    m_activeMixerMask = 0;
}

void AudioRouter::speakerLevels(float &left, float &right) const
{
    left = m_speaker.peakL.load(std::memory_order_relaxed);
    right = m_speaker.peakR.load(std::memory_order_relaxed);
}

void AudioRouter::micLevels(float &left, float &right) const
{
    left = m_mic.peakL.load(std::memory_order_relaxed);
    right = m_mic.peakR.load(std::memory_order_relaxed);
}

void AudioRouter::secondaryLevels(float &left, float &right) const
{
    left = m_secondary.peakL.load(std::memory_order_relaxed);
    right = m_secondary.peakR.load(std::memory_order_relaxed);
}

float AudioRouter::combinedPeakNormalized() const
{
    const bool pttMuted = m_pttEnabled && (m_pttPushToMute ? m_pttKeyHeld : !m_pttKeyHeld);
    float peak = 0.0f;
    if (m_speaker.source) {
        peak = qMax(peak, qMax(m_speaker.peakL.load(std::memory_order_relaxed),
                               m_speaker.peakR.load(std::memory_order_relaxed)));
    }
    if (m_mic.source && !pttMuted) {
        peak = qMax(peak, qMax(m_mic.peakL.load(std::memory_order_relaxed),
                               m_mic.peakR.load(std::memory_order_relaxed)));
    }
    if (m_secondary.source && !pttMuted) {
        peak = qMax(peak, qMax(m_secondary.peakL.load(std::memory_order_relaxed),
                               m_secondary.peakR.load(std::memory_order_relaxed)));
    }
    return peak;
}

} // namespace obscam
