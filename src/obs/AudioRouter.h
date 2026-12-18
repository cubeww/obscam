#pragma once

#include "core/AppTypes.h"
#include "core/Settings.h"

#include <QString>
#include <QVector>
#include <atomic>
#include <cstdint>

#include <obs.h>

namespace obscam {

struct AudioDeviceEntry {
    QString id;
    QString name;
    bool isInput = false;
};

// Manages WASAPI loopback/input capture sources on OBS output channels 1..3
// and exposes lock-free stereo peak levels for the UI toolbar meters.
class AudioRouter {
public:
    AudioRouter() = default;
    ~AudioRouter();

    AudioRouter(const AudioRouter &) = delete;
    AudioRouter &operator=(const AudioRouter &) = delete;

    static QVector<AudioDeviceEntry> enumerateOutputDevices();
    static QVector<AudioDeviceEntry> enumerateInputDevices();

    void sync(CaptureMode mode, const CaptureTarget &target, const AudioSettings &audio, const RecordingSettings &rec);
    void setPttState(bool enabled, bool pushToMute, bool keyHeld);
    void shutdown();

    uint32_t activeMixerMask() const { return m_activeMixerMask; }
    bool hasActiveAudio() const { return m_activeMixerMask != 0; }

    void speakerLevels(float &left, float &right) const;
    void micLevels(float &left, float &right) const;
    void secondaryLevels(float &left, float &right) const;
    float combinedPeakNormalized() const;

private:
    struct ChannelSlot {
        uint32_t channel = 0;
        obs_source_t *source = nullptr;
        obs_volmeter_t *volmeter = nullptr;
        QString sourceType;
        QString deviceId;
        std::atomic<float> peakL{0.0f};
        std::atomic<float> peakR{0.0f};
    };

    static void volmeterCallback(void *data, const float magnitude[MAX_AUDIO_CHANNELS],
                                 const float peak[MAX_AUDIO_CHANNELS],
                                 const float inputPeak[MAX_AUDIO_CHANNELS]);

    void configureSlot(ChannelSlot &slot, bool active, const char *obsType, const char *obsName,
                       const QString &deviceId, int volumePct, bool muted, bool mono,
                       uint32_t mixerMask, bool attachMeter);
    void releaseSlot(ChannelSlot &slot);

    void applyEffectiveMutes();

    ChannelSlot m_speaker{1};
    ChannelSlot m_mic{2};
    ChannelSlot m_secondary{3};
    uint32_t m_activeMixerMask = 0;
    bool m_pttEnabled = false;
    bool m_pttPushToMute = false;
    bool m_pttKeyHeld = false;
};

} // namespace obscam
