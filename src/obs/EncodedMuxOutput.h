#pragma once

namespace obscam {

// Lightweight in-process libobs encoded video-only output backed by libavformat.
// OBS's built-in mp4_output and ffmpeg_muxer declare OBS_OUTPUT_AV and require
// at least one attached audio encoder; this output handles silent recordings
// using any native OBS video encoder (NVENC, QSV, AMF, x264, SVT-AV1, AOM-AV1)
// without falling back to CPU encoding, writing Matroska (.mkv) or crash-safe
// fragmented MP4 (.mp4).
class EncodedMuxOutput {
public:
    static constexpr const char *kOutputId = "obscam_encoded_video_mux";

    static void registerOutput();
};

} // namespace obscam
