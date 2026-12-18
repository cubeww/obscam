#include "media/WaveformGenerator.h"

#include <QtGlobal>
#include <algorithm>
#include <cmath>
#include <vector>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/avutil.h>
#include <libavutil/channel_layout.h>
#include <libswresample/swresample.h>
#include <libswscale/swscale.h>
}

namespace obscam::media {
namespace {

bool cancelled(const std::atomic<bool> *flag)
{
    return flag && flag->load(std::memory_order_relaxed);
}

int findPrimaryVideoStream(AVFormatContext *fmt)
{
    for (unsigned i = 0; i < fmt->nb_streams; ++i) {
        const AVStream *st = fmt->streams[i];
        if (st && st->codecpar && st->codecpar->codec_type == AVMEDIA_TYPE_VIDEO
            && (st->disposition & AV_DISPOSITION_ATTACHED_PIC) == 0) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

double resolveDurationSec(AVFormatContext *fmt, const AVStream *st)
{
    if (st && st->duration != AV_NOPTS_VALUE && st->duration > 0) {
        return static_cast<double>(st->duration) * av_q2d(st->time_base);
    }
    if (fmt && fmt->duration != AV_NOPTS_VALUE && fmt->duration > 0) {
        return static_cast<double>(fmt->duration) / static_cast<double>(AV_TIME_BASE);
    }
    return 0.0;
}

double resolveStartSec(AVFormatContext *fmt, const AVStream *st)
{
    if (st && st->start_time != AV_NOPTS_VALUE) {
        return static_cast<double>(st->start_time) * av_q2d(st->time_base);
    }
    if (fmt && fmt->start_time != AV_NOPTS_VALUE) {
        return static_cast<double>(fmt->start_time) / static_cast<double>(AV_TIME_BASE);
    }
    return 0.0;
}

} // namespace

QVector<float> WaveformGenerator::extractPeaks(const QString &filePath,
                                               int bucketCount,
                                               const std::atomic<bool> *cancelFlag)
{
    QVector<float> peaks;
    if (filePath.isEmpty() || bucketCount <= 0 || cancelled(cancelFlag)) {
        return peaks;
    }

    AVFormatContext *fmt = nullptr;
    AVCodecContext *dec = nullptr;
    SwrContext *swr = nullptr;
    AVPacket *pkt = nullptr;
    AVFrame *frame = nullptr;
    AVChannelLayout monoLayout{};
    av_channel_layout_default(&monoLayout, 1);

    auto cleanup = [&]() {
        if (swr) swr_free(&swr);
        if (frame) av_frame_free(&frame);
        if (pkt) av_packet_free(&pkt);
        if (dec) avcodec_free_context(&dec);
        if (fmt) avformat_close_input(&fmt);
        av_channel_layout_uninit(&monoLayout);
    };

    const QByteArray utf8 = filePath.toUtf8();
    if (avformat_open_input(&fmt, utf8.constData(), nullptr, nullptr) < 0) {
        cleanup();
        return peaks;
    }
    if (cancelled(cancelFlag) || avformat_find_stream_info(fmt, nullptr) < 0) {
        cleanup();
        return peaks;
    }

    const int audioIdx = av_find_best_stream(fmt, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);
    if (audioIdx < 0) {
        cleanup();
        return peaks;
    }

    const AVStream *as = fmt->streams[audioIdx];
    const AVCodec *codec = avcodec_find_decoder(as->codecpar->codec_id);
    if (!codec) {
        cleanup();
        return peaks;
    }

    dec = avcodec_alloc_context3(codec);
    if (!dec || avcodec_parameters_to_context(dec, as->codecpar) < 0
        || avcodec_open2(dec, codec, nullptr) < 0) {
        cleanup();
        return peaks;
    }

    const int sampleRate = qMax(1, dec->sample_rate);
    AVChannelLayout inLayout{};
    if (dec->ch_layout.nb_channels > 0) {
        av_channel_layout_copy(&inLayout, &dec->ch_layout);
    } else {
        av_channel_layout_default(&inLayout, 2);
    }

    // Downsample very long audio lightly during peak extraction to stay snappy.
    const double durSec = resolveDurationSec(fmt, as);
    const double startSec = resolveStartSec(fmt, as);
    const int targetRate = (durSec > 180.0) ? qMin(sampleRate, 8000) : qMin(sampleRate, 16000);

    const int swrErr = swr_alloc_set_opts2(
        &swr, &monoLayout, AV_SAMPLE_FMT_FLT, targetRate,
        &inLayout, dec->sample_fmt, sampleRate, 0, nullptr);
    av_channel_layout_uninit(&inLayout);
    if (swrErr < 0 || !swr || swr_init(swr) < 0) {
        cleanup();
        return peaks;
    }

    pkt = av_packet_alloc();
    frame = av_frame_alloc();
    if (!pkt || !frame) {
        cleanup();
        return peaks;
    }

    peaks.fill(0.0f, bucketCount);
    std::vector<float> tmp;
    qint64 sampleCursor = 0;
    const qint64 estTotal = (durSec > 0.0) ? qMax<qint64>(1, static_cast<qint64>(durSec * targetRate)) : 0;

    auto consumeFrame = [&](AVFrame *f) {
        const int maxOut = swr_get_out_samples(swr, f->nb_samples) + 16;
        if (maxOut <= 0) {
            return;
        }
        if (static_cast<int>(tmp.size()) < maxOut) {
            tmp.resize(static_cast<size_t>(maxOut));
        }
        uint8_t *outPtr[1] = {reinterpret_cast<uint8_t *>(tmp.data())};
        const int got = swr_convert(swr, outPtr, maxOut,
                                    const_cast<const uint8_t **>(f->extended_data), f->nb_samples);
        if (got <= 0) {
            return;
        }

        double frameRelSec = static_cast<double>(sampleCursor) / static_cast<double>(targetRate);
        if (f->best_effort_timestamp != AV_NOPTS_VALUE && durSec > 0.0) {
            frameRelSec = qMax(0.0, static_cast<double>(f->best_effort_timestamp) * av_q2d(as->time_base) - startSec);
        }

        for (int i = 0; i < got; ++i) {
            int b = 0;
            if (durSec > 0.0) {
                const double t = frameRelSec + static_cast<double>(i) / static_cast<double>(targetRate);
                b = static_cast<int>((t / durSec) * bucketCount);
            } else if (estTotal > 0) {
                b = static_cast<int>((static_cast<double>(sampleCursor + i) / static_cast<double>(estTotal)) * bucketCount);
            } else {
                b = static_cast<int>((sampleCursor + i) % bucketCount);
            }
            b = qBound(0, b, bucketCount - 1);
            const float mag = std::min(1.0f, std::fabs(tmp[static_cast<size_t>(i)]));
            if (mag > peaks[b]) {
                peaks[b] = mag;
            }
        }
        sampleCursor += got;
    };

    while (!cancelled(cancelFlag) && av_read_frame(fmt, pkt) >= 0) {
        if (pkt->stream_index != audioIdx) {
            av_packet_unref(pkt);
            continue;
        }
        if (avcodec_send_packet(dec, pkt) >= 0) {
            while (!cancelled(cancelFlag) && avcodec_receive_frame(dec, frame) == 0) {
                consumeFrame(frame);
                av_frame_unref(frame);
            }
        }
        av_packet_unref(pkt);
    }

    if (!cancelled(cancelFlag) && avcodec_send_packet(dec, nullptr) >= 0) {
        while (!cancelled(cancelFlag) && avcodec_receive_frame(dec, frame) == 0) {
            consumeFrame(frame);
            av_frame_unref(frame);
        }
    }

    if (cancelled(cancelFlag)) {
        peaks.clear();
    }
    cleanup();
    return peaks;
}

QVector<QImage> WaveformGenerator::extractFilmstrip(const QString &filePath,
                                                    int tileCount,
                                                    const QSize &tileSize,
                                                    const std::atomic<bool> *cancelFlag,
                                                    const TileCallback &onTile)
{
    QVector<QImage> tiles;
    if (filePath.isEmpty() || tileCount <= 0 || tileSize.width() <= 0 || tileSize.height() <= 0
        || cancelled(cancelFlag)) {
        return tiles;
    }

    AVFormatContext *fmt = nullptr;
    AVCodecContext *dec = nullptr;
    AVPacket *pkt = nullptr;
    AVFrame *frame = nullptr;
    AVFrame *holdFrame = nullptr;
    SwsContext *sws = nullptr;
    int swsSrcW = 0;
    int swsSrcH = 0;
    int swsSrcFmt = AV_PIX_FMT_NONE;

    auto cleanup = [&]() {
        if (sws) sws_freeContext(sws);
        if (holdFrame) av_frame_free(&holdFrame);
        if (frame) av_frame_free(&frame);
        if (pkt) av_packet_free(&pkt);
        if (dec) avcodec_free_context(&dec);
        if (fmt) avformat_close_input(&fmt);
    };

    const QByteArray utf8 = filePath.toUtf8();
    if (avformat_open_input(&fmt, utf8.constData(), nullptr, nullptr) < 0) {
        cleanup();
        return tiles;
    }
    if (cancelled(cancelFlag) || avformat_find_stream_info(fmt, nullptr) < 0) {
        cleanup();
        return tiles;
    }

    const int videoIdx = findPrimaryVideoStream(fmt);
    if (videoIdx < 0) {
        cleanup();
        return tiles;
    }
    for (unsigned i = 0; i < fmt->nb_streams; ++i) {
        if (static_cast<int>(i) != videoIdx && fmt->streams[i]) {
            fmt->streams[i]->discard = AVDISCARD_ALL;
        }
    }

    const AVStream *vs = fmt->streams[videoIdx];
    const AVCodec *codec = avcodec_find_decoder(vs->codecpar->codec_id);
    if (!codec) {
        cleanup();
        return tiles;
    }
    dec = avcodec_alloc_context3(codec);
    if (!dec || avcodec_parameters_to_context(dec, vs->codecpar) < 0) {
        cleanup();
        return tiles;
    }
    dec->thread_count = 1;
    dec->flags2 |= AV_CODEC_FLAG2_FAST;
    if (avcodec_open2(dec, codec, nullptr) < 0) {
        cleanup();
        return tiles;
    }

    pkt = av_packet_alloc();
    frame = av_frame_alloc();
    holdFrame = av_frame_alloc();
    if (!pkt || !frame || !holdFrame) {
        cleanup();
        return tiles;
    }

    const double durSec = resolveDurationSec(fmt, vs);
    const double baseStart = (fmt->start_time != AV_NOPTS_VALUE)
                                 ? static_cast<double>(fmt->start_time) / static_cast<double>(AV_TIME_BASE)
                                 : 0.0;
    tiles.resize(tileCount);

    for (int i = 0; i < tileCount && !cancelled(cancelFlag); ++i) {
        const double frac = (tileCount == 1) ? 0.0 : (static_cast<double>(i) + 0.5) / static_cast<double>(tileCount);
        const double targetRel = qMax(0.0, durSec * frac);
        const qint64 seekUs = static_cast<qint64>((baseStart + targetRel) * static_cast<double>(AV_TIME_BASE));

        av_seek_frame(fmt, -1, seekUs, AVSEEK_FLAG_BACKWARD);
        avcodec_flush_buffers(dec);

        av_frame_unref(holdFrame);
        av_frame_unref(frame);
        bool haveHold = false;
        bool reached = false;
        int videoReads = 0;
        while (!reached && videoReads < 240 && !cancelled(cancelFlag) && av_read_frame(fmt, pkt) >= 0) {
            if (pkt->stream_index != videoIdx) {
                av_packet_unref(pkt);
                continue;
            }
            ++videoReads;
            const int sr = avcodec_send_packet(dec, pkt);
            av_packet_unref(pkt);
            if (sr < 0 && sr != AVERROR(EAGAIN)) {
                continue;
            }
            while (avcodec_receive_frame(dec, frame) == 0) {
                double ptsRel = targetRel;
                if (frame->best_effort_timestamp != AV_NOPTS_VALUE) {
                    ptsRel = static_cast<double>(frame->best_effort_timestamp) * av_q2d(vs->time_base) - baseStart;
                }
                // Move into holdFrame so a subsequent avcodec_receive_frame()
                // returning EAGAIN cannot unref our last valid decoded frame.
                av_frame_unref(holdFrame);
                av_frame_move_ref(holdFrame, frame);
                haveHold = true;
                if (ptsRel >= targetRel - 0.05 || videoReads > 180) {
                    reached = true;
                    break;
                }
            }
        }
        if (!reached && !cancelled(cancelFlag) && avcodec_send_packet(dec, nullptr) >= 0) {
            while (avcodec_receive_frame(dec, frame) == 0) {
                av_frame_unref(holdFrame);
                av_frame_move_ref(holdFrame, frame);
                haveHold = true;
            }
        }

        if (!haveHold || holdFrame->width <= 0 || holdFrame->height <= 0 || holdFrame->format == AV_PIX_FMT_NONE) {
            if (i > 0 && !tiles[i - 1].isNull()) {
                tiles[i] = tiles[i - 1];
                if (onTile) onTile(i, tiles[i]);
            }
            continue;
        }

        const QSize scaled = QSize(holdFrame->width, holdFrame->height).scaled(tileSize, Qt::KeepAspectRatioByExpanding);
        if (!sws || swsSrcW != holdFrame->width || swsSrcH != holdFrame->height || swsSrcFmt != holdFrame->format) {
            if (sws) sws_freeContext(sws);
            sws = sws_getContext(holdFrame->width, holdFrame->height, static_cast<AVPixelFormat>(holdFrame->format),
                                 scaled.width(), scaled.height(), AV_PIX_FMT_RGBA,
                                 SWS_FAST_BILINEAR, nullptr, nullptr, nullptr);
            swsSrcW = holdFrame->width;
            swsSrcH = holdFrame->height;
            swsSrcFmt = holdFrame->format;
        }
        if (!sws) {
            continue;
        }

        QImage full(scaled, QImage::Format_RGBA8888);
        uint8_t *dstData[4] = {full.bits(), nullptr, nullptr, nullptr};
        int dstLine[4] = {static_cast<int>(full.bytesPerLine()), 0, 0, 0};
        sws_scale(sws, holdFrame->data, holdFrame->linesize, 0, holdFrame->height, dstData, dstLine);

        const int cx = qMax(0, (scaled.width() - tileSize.width()) / 2);
        const int cy = qMax(0, (scaled.height() - tileSize.height()) / 2);
        tiles[i] = full.copy(cx, cy, tileSize.width(), tileSize.height());
        if (onTile) {
            onTile(i, tiles[i]);
        }
        av_frame_unref(holdFrame);
    }

    cleanup();
    return tiles;
}

} // namespace obscam::media
