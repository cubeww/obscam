#pragma once

#include <obs.h>

namespace obscam {

// Custom raw OBS output backed directly by the staged FFmpeg 8.1 libraries.
// Replaces OBS's built-in ffmpeg_output for silent MP4, MP4+MP3, MP4+MPEG-4,
// AVI, and separate webcam MP4 recordings so that:
//   1. Delayed video/audio encoder frames (e.g. x264/NVENC lookahead & B-frames)
//      are fully drained on stop before writing the container trailer.
//   2. Uncompressed AVI formats match their promised pixel format and FourCC
//      (packed BGR24 for RGB24, swapped Y-V-U planar with tag YV12 for YV12).
class FfmpegMediaOutput final {
public:
    static constexpr const char *kOutputId = "obscam_ffmpeg_output";

    static void registerOutput();

    // Immediately stops accepting new raw video/audio frames before calling
    // obs_output_stop(), preventing libobs's internal unpause-on-stop from
    // delivering extra frames when stopping while paused.
    static void beginStopping(obs_output_t *output);
};

} // namespace obscam
