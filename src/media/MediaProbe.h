#pragma once

#include "core/AppTypes.h"

#include <QMetaType>
#include <QString>
#include <QStringList>
#include <cstdint>

namespace obscam::media {

struct MediaInfo {
    bool probed = false;
    bool valid = false;
    MediaKind kind = MediaKind::Video;
    QString error;

    // Video / Image dimensions
    int width = 0;
    int height = 0;
    int bitDepth = 0; // image source bit depth (e.g. 24, 32, 8)

    // Video / container timing & rate
    QString videoCodec; // normalized uppercase, e.g. "H264", "HEVC", "MJPEG"
    double fps = 0.0;
    qint64 bitrateBps = 0;
    qint64 durationMs = 0;

    // Audio
    bool hasAudio = false;
    QString audioCodec; // normalized uppercase, e.g. "PCM", "MP3", "AAC"
    int sampleRate = 0;
    int channels = 0;

    // Container / image format label, e.g. "MP4", "AVI", "WAV", "MP3", "PNG"
    QString formatLabel;

    // Multi-line inspector summary matching Obscam's Media info panel.
    QString formatInspectorText(qint64 fileSizeBytes) const;
};

// Lightweight, read-only metadata probe backed by the staged OBS FFmpeg
// libraries (video/audio) and QImageReader (still images). Safe to call on
// background worker threads; file handles are closed before returning.
class MediaProbe final {
public:
    static bool classifyExtension(const QString &pathOrExt, MediaKind *outKind);
    static QStringList supportedExtensionsFor(MediaKind kind);
    static MediaInfo probe(const QString &filePath, MediaKind kind);
    // Quickly checks that a finalized media file contains at least one
    // decodable frame for each required stream type. Stops as soon as one
    // frame per required stream is decoded.
    static bool verifyDecodableFile(const QString &filePath,
                                    bool requireVideo,
                                    bool requireAudio,
                                    QString *errorOut = nullptr);
};

} // namespace obscam::media

Q_DECLARE_METATYPE(obscam::media::MediaInfo)
