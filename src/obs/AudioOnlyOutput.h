#pragma once

#include <obs.h>

namespace obscam {

// Custom libobs audio-only output ("obscam_audio_output") writing pure MP3
// (libmp3lame) or WAV (pcm_s16le) files via obs-deps' FFmpeg libraries.
//
// Why this exists instead of OBS's built-in ffmpeg_output:
// 1. FFmpeg's mp3 muxer declares video_codec = AV_CODEC_ID_PNG (for cover art),
//    which causes obs-ffmpeg-output to create an unwanted 1920x1080 PNG video
//    stream and invoke swscale during audio-only recordings.
// 2. OBS's raw output pause path (get_closest_v_ts) relies on video frame
//    timestamps; dropping paused audio chunks directly here yields clean,
//    sample-accurate, pause-excluding MP3 and WAV durations without video.
class AudioOnlyOutput {
public:
    static constexpr const char *kOutputId = "obscam_audio_output";

    static void registerOutput();
    static bool setPaused(obs_output_t *output, bool paused);
};

} // namespace obscam
