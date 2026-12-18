#include "media/ThumbnailGenerator.h"

#include <QFile>
#include <QImageReader>
#include <QtGlobal>
#include <algorithm>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/avutil.h>
#include <libavutil/imgutils.h>
#include <libswscale/swscale.h>
}

namespace obscam::media {
namespace {

bool isCancelled(const std::atomic<bool> *flag)
{
    return flag && flag->load(std::memory_order_relaxed);
}

QSize fitWithin(const QSize &src, const QSize &maxSize)
{
    if (src.width() <= 0 || src.height() <= 0) {
        return {};
    }
    if (maxSize.width() <= 0 || maxSize.height() <= 0) {
        return src;
    }
    if (src.width() <= maxSize.width() && src.height() <= maxSize.height()) {
        return src;
    }
    return src.scaled(maxSize, Qt::KeepAspectRatio);
}

QImage generateImageThumb(const QString &filePath, const QSize &maxSize)
{
    QImageReader reader(filePath);
    reader.setAutoTransform(true);
    const QSize orig = reader.size();
    if (orig.isValid()) {
        const QSize target = fitWithin(orig, maxSize);
        if (target.isValid() && target != orig) {
            reader.setScaledSize(target);
        }
    }
    QImage img = reader.read();
    if (img.isNull()) {
        return {};
    }
    const QSize target = fitWithin(img.size(), maxSize);
    if (target.isValid() && target != img.size()) {
        img = img.scaled(target, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    }
    if (img.format() != QImage::Format_RGBA8888) {
        img = img.convertToFormat(QImage::Format_RGBA8888);
    }
    return img;
}

bool decodeOneFrame(AVFormatContext *fmtCtx,
                    int videoIdx,
                    AVCodecContext *decCtx,
                    AVPacket *pkt,
                    AVFrame *frame,
                    const std::atomic<bool> *cancelFlag)
{
    constexpr int kMaxPackets = 180;
    int readCount = 0;
    while (readCount < kMaxPackets && !isCancelled(cancelFlag)) {
        const int r = av_read_frame(fmtCtx, pkt);
        if (r < 0) {
            break;
        }
        ++readCount;
        if (pkt->stream_index != videoIdx) {
            av_packet_unref(pkt);
            continue;
        }
        const int sendErr = avcodec_send_packet(decCtx, pkt);
        av_packet_unref(pkt);
        if (sendErr < 0 && sendErr != AVERROR(EAGAIN)) {
            continue;
        }
        const int recvErr = avcodec_receive_frame(decCtx, frame);
        if (recvErr == 0) {
            return true;
        }
    }

    if (isCancelled(cancelFlag)) {
        return false;
    }

    // Flush delayed B-frames / single-frame streams.
    if (avcodec_send_packet(decCtx, nullptr) >= 0) {
        if (avcodec_receive_frame(decCtx, frame) == 0) {
            return true;
        }
    }
    return false;
}

QImage generateVideoThumb(const QString &filePath, const QSize &maxSize, const std::atomic<bool> *cancelFlag)
{
    AVFormatContext *fmtCtx = avformat_alloc_context();
    AVCodecContext *decCtx = nullptr;
    AVPacket *pkt = nullptr;
    AVFrame *frame = nullptr;
    SwsContext *sws = nullptr;

    auto cleanup = [&]() {
        if (sws) sws_freeContext(sws);
        if (frame) av_frame_free(&frame);
        if (pkt) av_packet_free(&pkt);
        if (decCtx) avcodec_free_context(&decCtx);
        if (fmtCtx) avformat_close_input(&fmtCtx);
    };

    if (!fmtCtx || isCancelled(cancelFlag)) {
        cleanup();
        return {};
    }
    fmtCtx->probesize = 2 * 1024 * 1024;
    fmtCtx->max_analyze_duration = 1500000;

    const QByteArray utf8Path = filePath.toUtf8();
    if (avformat_open_input(&fmtCtx, utf8Path.constData(), nullptr, nullptr) < 0) {
        cleanup();
        return {};
    }
    if (isCancelled(cancelFlag) || avformat_find_stream_info(fmtCtx, nullptr) < 0) {
        cleanup();
        return {};
    }

    int videoIdx = -1;
    for (unsigned i = 0; i < fmtCtx->nb_streams; ++i) {
        const AVStream *st = fmtCtx->streams[i];
        if (st && st->codecpar && st->codecpar->codec_type == AVMEDIA_TYPE_VIDEO
            && (st->disposition & AV_DISPOSITION_ATTACHED_PIC) == 0) {
            videoIdx = static_cast<int>(i);
            break;
        }
    }
    if (videoIdx < 0) {
        cleanup();
        return {};
    }

    const AVStream *vs = fmtCtx->streams[videoIdx];
    const AVCodec *codec = avcodec_find_decoder(vs->codecpar->codec_id);
    if (!codec) {
        cleanup();
        return {};
    }

    decCtx = avcodec_alloc_context3(codec);
    if (!decCtx || avcodec_parameters_to_context(decCtx, vs->codecpar) < 0) {
        cleanup();
        return {};
    }
    decCtx->thread_count = 1;
    decCtx->flags2 |= AV_CODEC_FLAG2_FAST;
    if (avcodec_open2(decCtx, codec, nullptr) < 0) {
        cleanup();
        return {};
    }

    pkt = av_packet_alloc();
    frame = av_frame_alloc();
    if (!pkt || !frame) {
        cleanup();
        return {};
    }

    // Grab slightly past the start when the clip is long enough to avoid an
    // all-black opening fade, then fall back to frame 0 if seeking yields EOF.
    bool sought = false;
    if (fmtCtx->duration != AV_NOPTS_VALUE && fmtCtx->duration > AV_TIME_BASE) {
        const qint64 targetUs = std::min<qint64>(AV_TIME_BASE / 2, fmtCtx->duration / 10);
        if (targetUs > 0 && av_seek_frame(fmtCtx, -1, targetUs, AVSEEK_FLAG_BACKWARD) >= 0) {
            avcodec_flush_buffers(decCtx);
            sought = true;
        }
    }

    bool gotFrame = decodeOneFrame(fmtCtx, videoIdx, decCtx, pkt, frame, cancelFlag);
    if (!gotFrame && sought && !isCancelled(cancelFlag)) {
        if (av_seek_frame(fmtCtx, -1, 0, AVSEEK_FLAG_BACKWARD) >= 0) {
            avcodec_flush_buffers(decCtx);
            gotFrame = decodeOneFrame(fmtCtx, videoIdx, decCtx, pkt, frame, cancelFlag);
        }
    }

    if (!gotFrame || frame->width <= 0 || frame->height <= 0 || frame->format == AV_PIX_FMT_NONE) {
        cleanup();
        return {};
    }

    const QSize dstSz = fitWithin(QSize(frame->width, frame->height), maxSize);
    if (!dstSz.isValid()) {
        cleanup();
        return {};
    }

    sws = sws_getContext(frame->width,
                         frame->height,
                         static_cast<AVPixelFormat>(frame->format),
                         dstSz.width(),
                         dstSz.height(),
                         AV_PIX_FMT_RGBA,
                         SWS_BILINEAR,
                         nullptr,
                         nullptr,
                         nullptr);
    if (!sws) {
        cleanup();
        return {};
    }

    QImage out(dstSz, QImage::Format_RGBA8888);
    if (out.isNull()) {
        cleanup();
        return {};
    }
    uint8_t *dstData[4] = {out.bits(), nullptr, nullptr, nullptr};
    int dstLinesize[4] = {static_cast<int>(out.bytesPerLine()), 0, 0, 0};
    sws_scale(sws, frame->data, frame->linesize, 0, frame->height, dstData, dstLinesize);

    cleanup();
    return out;
}

} // namespace

QImage ThumbnailGenerator::generate(const QString &filePath,
                                    MediaKind kind,
                                    const QSize &maxSize,
                                    const std::atomic<bool> *cancelFlag)
{
    if (filePath.isEmpty() || kind == MediaKind::Audio || isCancelled(cancelFlag)) {
        return {};
    }
    if (kind == MediaKind::Image) {
        return generateImageThumb(filePath, maxSize);
    }
    return generateVideoThumb(filePath, maxSize, cancelFlag);
}

} // namespace obscam::media
