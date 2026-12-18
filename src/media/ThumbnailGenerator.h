#pragma once

#include "core/AppTypes.h"

#include <QImage>
#include <QSize>
#include <QString>
#include <atomic>

namespace obscam::media {

// Thread-safe thumbnail decoder returning a scaled RGBA8888 QImage (or a null
// QImage for audio files and unreadable inputs). Safe to call on worker threads.
class ThumbnailGenerator final {
public:
    static QImage generate(const QString &filePath,
                           MediaKind kind,
                           const QSize &maxSize = QSize(300, 226),
                           const std::atomic<bool> *cancelFlag = nullptr);
};

} // namespace obscam::media
