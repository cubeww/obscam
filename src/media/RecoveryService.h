#pragma once

#include <QString>
#include <atomic>
#include <cstdint>
#include <functional>

namespace obscam::media {

enum class RecoveryStatus {
    Intact,
    Recovered,
    CorruptUnrecoverable,
    OpenFailed,
    Cancelled,
};

struct RecoveryResult {
    RecoveryStatus status = RecoveryStatus::OpenFailed;
    QString inputPath;
    QString outputPath; // populated only when status == Recovered
    QString headline;
    QString detail;
    qint64 packetsRead = 0;
    qint64 packetsWritten = 0;
    qint64 durationMs = 0;
};

// Probes a media file with FFmpeg and performs a non-destructive remux into
// <stem>_fixed.<ext> (auto-numbered on collision) when recoverable container
// or index damage is found. The input file is never modified in place.
class RecoveryService final {
public:
    using ProgressCallback = std::function<void(int percent, const QString &stage)>;

    static RecoveryResult inspectAndRecover(const QString &inputPath,
                                            const std::atomic<bool> *cancelFlag = nullptr,
                                            const ProgressCallback &progress = {});
};

} // namespace obscam::media
