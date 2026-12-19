#pragma once

#include <QString>
#include <atomic>
#include <cstdint>
#include <functional>

namespace obscam::media {

enum class ExportMode {
    Lossless,
    Reencode,
};

struct ExportOptions {
    QString inputPath;
    QString outputPath; // if empty, derived via MediaExporter::deriveOutputPath()
    double startSec = 0.0;
    double endSec = 0.0;
    ExportMode mode = ExportMode::Lossless;
    bool useHardwareEncoder = true;
};

struct ExportResult {
    bool success = false;
    bool cancelled = false;
    bool partial = false;
    QString outputPath;
    QString encoderUsed;
    QString error;
    QString warning;
    double actualStartSec = 0.0;
    qint64 durationMs = 0;
    qint64 bytesWritten = 0;
    qint64 videoPacketsWritten = 0;
    qint64 audioPacketsWritten = 0;
};

// Non-destructive, watermark-free FFmpeg trim exporter.
// Writes <stem>_edit.<ext> (auto-numbered on collision). Defaults to lossless
// keyframe-aligned stream copy (preserving quality and all audio tracks), with
// optional frame-accurate re-encoding (NVENC/AMF H.264 or libx264, and PCM/MP3
// for audio-only files). Partial files are removed on cancel or error.
class MediaExporter final {
public:
    using ProgressCallback = std::function<void(int percent)>;

    static bool isHardwareEncoderAvailable();
    static QString deriveOutputPath(const QString &inputPath);
    static ExportResult exportClip(const ExportOptions &options,
                                   const std::atomic<bool> *cancelFlag = nullptr,
                                   const ProgressCallback &onProgress = {});
};

} // namespace obscam::media
