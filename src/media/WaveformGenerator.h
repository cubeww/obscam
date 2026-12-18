#pragma once

#include <QImage>
#include <QSize>
#include <QString>
#include <QVector>
#include <atomic>
#include <functional>

namespace obscam::media {

// Offline FFmpeg helpers generating normalized audio peak buckets and evenly
// spaced video filmstrip thumbnails for the player viewport and TrimTimeline.
class WaveformGenerator final {
public:
    static QVector<float> extractPeaks(const QString &filePath,
                                       int bucketCount = 512,
                                       const std::atomic<bool> *cancelFlag = nullptr);

    using TileCallback = std::function<void(int index, const QImage &tile)>;

    static QVector<QImage> extractFilmstrip(const QString &filePath,
                                            int tileCount,
                                            const QSize &tileSize,
                                            const std::atomic<bool> *cancelFlag = nullptr,
                                            const TileCallback &onTile = {});
};

} // namespace obscam::media
