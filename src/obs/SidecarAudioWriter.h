#pragma once

#include <QString>
#include <QStringList>
#include <cstdint>
#include <memory>
#include <vector>

struct audio_data;

namespace obscam {

// Records parallel WAV (PCM s16le) or MP3 (libmp3lame) audio sidecar files by
// subscribing directly to libobs's audio mixer tracks via audio_output_connect.
// Gating writes while paused keeps sidecar durations aligned with paused video.
class SidecarAudioWriter final {
public:
    SidecarAudioWriter();
    ~SidecarAudioWriter();

    SidecarAudioWriter(const SidecarAudioWriter &) = delete;
    SidecarAudioWriter &operator=(const SidecarAudioWriter &) = delete;

    // mainVideoPath supplies the directory and filename stem.
    // When mixTwoSounds is true, mix 0 is written to <stem>.<ext>.
    // Otherwise each active bit in mixerMask (0=speaker, 1=mic, 2=secondary) is
    // written to <stem>_<suffix>.<ext>.
    bool start(const QString &mainVideoPath,
               const QString &format, // "WAV" | "MP3"
               bool mixTwoSounds,
               uint32_t mixerMask,
               int sampleRate,
               int channels,
               int mp3BitrateKbps,
               QString *errorOut = nullptr);

    void setPaused(bool paused);
    void stop(bool deleteFiles = false);

    bool isActive() const { return !m_tracks.empty(); }
    QStringList outputPaths() const;

private:
    struct Track;
    static void rawAudioCallback(void *param, size_t mixIdx, ::audio_data *data);

    std::vector<std::unique_ptr<Track>> m_tracks;
};

} // namespace obscam
