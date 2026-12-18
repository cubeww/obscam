#pragma once

#include <QString>
#include <atomic>
#include <cstdint>
#include <functional>

namespace obscam::media {

struct ExportOptions {
    QString inputPath;
    QString outputPath; // if empty, derived via MediaExporter::deriveOutputPath()
    double startSec = 0.0;
    double endSec = 0.0;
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
    qint64 durationMs = 0;
    qint64 bytesWritten = 0;
    qint64 videoPacketsWritten = 0;
    qint64 audioPacketsWritten = 0;
};

// Non-destructive, watermark-free FFmpeg trim exporter.
// Writes <stem>_edit.<ext> (auto-numbered on collision) using NVENC H.264 when
// requested and available (falling back to libx264), or sample-accurate
// PCM/MP3 for audio-only files. Partial files are removed on cancel or error.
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
