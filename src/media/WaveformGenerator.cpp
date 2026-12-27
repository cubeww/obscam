#include "media/WaveformGenerator.h"

#include "core/Log.h"
#include "media/D3d11HwDecode.h"

#include <QElapsedTimer>
#include <QtGlobal>
#include <algorithm>
#include <cmath>
#include <vector>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/avutil.h>
#include <libavutil/channel_layout.h>
#include <libavutil/hwcontext.h>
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

    QElapsedTimer totalClock;
    totalClock.start();

    AVFormatContext *fmt = nullptr;
    AVCodecContext *dec = nullptr;
    AVBufferRef *hwDeviceCtx = nullptr;
    AVPacket *pkt = nullptr;
    AVFrame *frame = nullptr;
    AVFrame *swFrame = nullptr;
    AVFrame *holdFrame = nullptr;
    SwsContext *sws = nullptr;
#ifdef _WIN32
    D3d11VideoConverter d3d11Conv;
#endif
    int swsSrcW = 0;
    int swsSrcH = 0;
    int swsSrcFmt = AV_PIX_FMT_NONE;
    int swsDstW = 0;
    int swsDstH = 0;
    bool usingHwDecode = false;

    auto closeDecoder = [&]() {
        if (holdFrame) av_frame_unref(holdFrame);
        if (swFrame) av_frame_unref(swFrame);
        if (frame) av_frame_unref(frame);
#ifdef _WIN32
        d3d11Conv.reset();
        d3d11Conv.resetFailureFlag();
#endif
        if (sws) {
            sws_freeContext(sws);
            sws = nullptr;
        }
        if (dec) avcodec_free_context(&dec);
        if (hwDeviceCtx) av_buffer_unref(&hwDeviceCtx);
        swsSrcW = swsSrcH = swsDstW = swsDstH = 0;
        swsSrcFmt = AV_PIX_FMT_NONE;
        usingHwDecode = false;
    };

    auto cleanup = [&]() {
        closeDecoder();
        if (holdFrame) av_frame_free(&holdFrame);
        if (swFrame) av_frame_free(&swFrame);
        if (frame) av_frame_free(&frame);
        if (pkt) av_packet_free(&pkt);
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

    AVStream *vs = fmt->streams[videoIdx];
    pkt = av_packet_alloc();
    frame = av_frame_alloc();
    swFrame = av_frame_alloc();
    holdFrame = av_frame_alloc();
    if (!pkt || !frame || !swFrame || !holdFrame) {
        cleanup();
        return tiles;
    }

    const double durSec = resolveDurationSec(fmt, vs);
    const double baseStart = (fmt->start_time != AV_NOPTS_VALUE)
                                 ? static_cast<double>(fmt->start_time) / static_cast<double>(AV_TIME_BASE)
                                 : 0.0;
    const double tileStep = (tileCount > 0 && durSec > 0.0) ? (durSec / static_cast<double>(tileCount)) : 0.0;
    // On longer clips (>= ~40 s for 16 tiles), accepting a keyframe within 45%
    // of a tile span avoids decoding full GOPs while looking identical at 96x54.
    const double keyframeToleranceSec = (tileStep >= 2.5) ? qMin(tileStep * 0.45, 4.0) : 0.05;

    auto openDecoder = [&](bool tryHardware) -> bool {
        closeDecoder();
#ifdef _WIN32
        if (tryHardware) {
            const AVCodec *hwCodec = (vs->codecpar->codec_id == AV_CODEC_ID_AV1)
                                         ? avcodec_find_decoder_by_name("av1")
                                         : avcodec_find_decoder(vs->codecpar->codec_id);
            if (hwCodec) {
                hwDeviceCtx = createD3d11HwDeviceForStream(vs->codecpar);
                if (hwDeviceCtx) {
                    dec = avcodec_alloc_context3(hwCodec);
                    if (dec && avcodec_parameters_to_context(dec, vs->codecpar) == 0) {
                        dec->hw_device_ctx = av_buffer_ref(hwDeviceCtx);
                        dec->get_format = selectD3d11PixFormat;
                        dec->thread_count = 1;
                        dec->extra_hw_frames = 4;
                        if ((vs->codecpar->codec_id == AV_CODEC_ID_H264
                             || vs->codecpar->codec_id == AV_CODEC_ID_HEVC)
                            && tileStep >= 0.25) {
                            dec->skip_frame = AVDISCARD_NONREF;
                        }
                        if (avcodec_open2(dec, hwCodec, nullptr) == 0) {
                            usingHwDecode = true;
                            return true;
                        }
                    }
                    closeDecoder();
                }
            }
        }
#else
        Q_UNUSED(tryHardware)
#endif
        const AVCodec *codec = avcodec_find_decoder(vs->codecpar->codec_id);
        if (!codec) {
            return false;
        }
        dec = avcodec_alloc_context3(codec);
        if (!dec || avcodec_parameters_to_context(dec, vs->codecpar) < 0) {
            closeDecoder();
            return false;
        }
        dec->thread_count = 0;
        dec->thread_type = FF_THREAD_FRAME | FF_THREAD_SLICE;
        dec->flags2 |= AV_CODEC_FLAG2_FAST;
        if (vs->codecpar->codec_id != AV_CODEC_ID_AV1 && tileStep >= 0.4) {
            dec->skip_frame = AVDISCARD_NONREF;
        }
        if (avcodec_open2(dec, codec, nullptr) < 0) {
            closeDecoder();
            return false;
        }
        return true;
    };

    auto renderTileImage = [&](const AVFrame *f) -> QImage {
        if (!f || f->width <= 0 || f->height <= 0 || f->format == AV_PIX_FMT_NONE) {
            return {};
        }
        const QSize scaled = QSize(f->width, f->height).scaled(tileSize, Qt::KeepAspectRatioByExpanding);
        const QSize target(qMax(2, scaled.width()), qMax(2, scaled.height()));

        QImage full;
        const AVFrame *swSrc = f;
#ifdef _WIN32
        if (f->format == AV_PIX_FMT_D3D11) {
            if (hwDeviceCtx && !d3d11Conv.permanentlyFailed()) {
                full = d3d11Conv.convert(hwDeviceCtx, f, target);
            }
            if (full.isNull()) {
                av_frame_unref(swFrame);
                if (av_hwframe_transfer_data(swFrame, f, 0) < 0) {
                    return {};
                }
                swFrame->colorspace = f->colorspace;
                swFrame->color_range = f->color_range;
                swSrc = swFrame;
            }
        }
#endif
        if (full.isNull()) {
            if (!swSrc || swSrc->width <= 0 || swSrc->height <= 0 || swSrc->format == AV_PIX_FMT_NONE) {
                return {};
            }
            if (!sws || swsSrcW != swSrc->width || swsSrcH != swSrc->height || swsSrcFmt != swSrc->format
                || swsDstW != target.width() || swsDstH != target.height()) {
                if (sws) sws_freeContext(sws);
                sws = sws_getContext(swSrc->width, swSrc->height, static_cast<AVPixelFormat>(swSrc->format),
                                     target.width(), target.height(), AV_PIX_FMT_BGRA,
                                     SWS_FAST_BILINEAR, nullptr, nullptr, nullptr);
                swsSrcW = swSrc->width;
                swsSrcH = swSrc->height;
                swsSrcFmt = swSrc->format;
                swsDstW = target.width();
                swsDstH = target.height();
            }
            if (!sws) {
                if (swSrc == swFrame) av_frame_unref(swFrame);
                return {};
            }
            full = QImage(target, QImage::Format_RGB32);
            if (!full.isNull()) {
                uint8_t *dstData[4] = {full.bits(), nullptr, nullptr, nullptr};
                int dstLine[4] = {static_cast<int>(full.bytesPerLine()), 0, 0, 0};
                sws_scale(sws, swSrc->data, swSrc->linesize, 0, swSrc->height, dstData, dstLine);
            }
            if (swSrc == swFrame) {
                av_frame_unref(swFrame);
            }
        }
        if (full.isNull()) {
            return {};
        }
        const int cx = qMax(0, (full.width() - tileSize.width()) / 2);
        const int cy = qMax(0, (full.height() - tileSize.height()) / 2);
        return full.copy(cx, cy, tileSize.width(), tileSize.height());
    };

    auto runPass = [&](bool tryHardware) -> bool {
        if (!openDecoder(tryHardware)) {
            return false;
        }
        tiles.fill(QImage(), tileCount);

        bool haveStreamPos = false;
        bool streamEof = false;
        bool haveHold = false;
        double lastDecodedPts = -1e9;
        QImage lastRenderedTile;
        bool holdTileValid = false;
        int totalDecodedFrames = 0;
        int totalSeeks = 0;

        for (int i = 0; i < tileCount && !cancelled(cancelFlag); ++i) {
            const double frac = (tileCount == 1) ? 0.0 : (static_cast<double>(i) + 0.5) / static_cast<double>(tileCount);
            const double targetRel = qMax(0.0, durSec * frac);
            const qint64 seekUs = static_cast<qint64>((baseStart + targetRel) * static_cast<double>(AV_TIME_BASE));
            const int64_t targetStreamTs = av_rescale_q(seekUs, AV_TIME_BASE_Q, vs->time_base);

            // Reuse the currently held frame if our forward scan already reached
            // this tile's target timestamp (common on very short clips).
            if (haveHold && lastDecodedPts >= targetRel - keyframeToleranceSec) {
                if (!holdTileValid) {
                    lastRenderedTile = renderTileImage(holdFrame);
                    holdTileValid = !lastRenderedTile.isNull();
                }
                if (holdTileValid) {
                    tiles[i] = lastRenderedTile;
                    if (onTile) onTile(i, tiles[i]);
                    continue;
                }
            }

            // Decide whether to seek forward to a newer keyframe or simply keep
            // decoding linearly through the current GOP (eliminating redundant
            // backward re-decoding of the same GOP across consecutive tiles).
            bool needSeek = !haveStreamPos;
            if (!needSeek && !streamEof) {
                const int idx = av_index_search_timestamp(vs, targetStreamTs, AVSEEK_FLAG_BACKWARD);
                const AVIndexEntry *ie = (idx >= 0) ? avformat_index_get_entry(vs, idx) : nullptr;
                if (ie) {
                    const double kfRel = static_cast<double>(ie->timestamp) * av_q2d(vs->time_base) - baseStart;
                    if (kfRel > lastDecodedPts + 0.15) {
                        needSeek = true;
                    }
                } else if (targetRel - lastDecodedPts > 4.0) {
                    needSeek = true;
                }
            }

            if (needSeek) {
                if (av_seek_frame(fmt, videoIdx, targetStreamTs, AVSEEK_FLAG_BACKWARD) < 0) {
                    av_seek_frame(fmt, -1, seekUs, AVSEEK_FLAG_BACKWARD);
                }
                avcodec_flush_buffers(dec);
                av_frame_unref(holdFrame);
                av_frame_unref(frame);
                haveHold = false;
                holdTileValid = false;
                lastDecodedPts = -1e9;
                streamEof = false;
                haveStreamPos = true;
                ++totalSeeks;
            }

            bool reached = false;
            int videoReads = 0;
            int sendErrors = 0;

            auto drainFrames = [&]() {
                while (!reached && avcodec_receive_frame(dec, frame) == 0) {
                    ++totalDecodedFrames;
                    double ptsRel = targetRel;
                    if (frame->best_effort_timestamp != AV_NOPTS_VALUE) {
                        ptsRel = static_cast<double>(frame->best_effort_timestamp) * av_q2d(vs->time_base) - baseStart;
                    }
                    av_frame_unref(holdFrame);
                    av_frame_move_ref(holdFrame, frame);
                    haveHold = true;
                    holdTileValid = false;
                    lastDecodedPts = ptsRel;
                    if (ptsRel >= targetRel - keyframeToleranceSec || videoReads > 360) {
                        reached = true;
                        break;
                    }
                }
            };

            while (!reached && !streamEof && videoReads < 400 && !cancelled(cancelFlag)) {
                const int rr = av_read_frame(fmt, pkt);
                if (rr < 0) {
                    streamEof = true;
                    break;
                }
                if (pkt->stream_index != videoIdx) {
                    av_packet_unref(pkt);
                    continue;
                }
                ++videoReads;
                int sr = avcodec_send_packet(dec, pkt);
                if (sr == AVERROR(EAGAIN)) {
                    drainFrames();
                    if (!reached) {
                        sr = avcodec_send_packet(dec, pkt);
                    }
                }
                av_packet_unref(pkt);
                if (sr >= 0) {
                    drainFrames();
                } else if (sr != AVERROR_EOF) {
                    if (++sendErrors >= 4 && !haveHold) {
                        break;
                    }
                }
            }

            if (!reached && streamEof && !cancelled(cancelFlag) && avcodec_send_packet(dec, nullptr) >= 0) {
                while (avcodec_receive_frame(dec, frame) == 0) {
                    ++totalDecodedFrames;
                    double ptsRel = targetRel;
                    if (frame->best_effort_timestamp != AV_NOPTS_VALUE) {
                        ptsRel = static_cast<double>(frame->best_effort_timestamp) * av_q2d(vs->time_base) - baseStart;
                    }
                    av_frame_unref(holdFrame);
                    av_frame_move_ref(holdFrame, frame);
                    haveHold = true;
                    holdTileValid = false;
                    lastDecodedPts = ptsRel;
                }
            }

            // If hardware decoding fails before producing any valid frame, fall
            // back cleanly to the multi-threaded software decoder pass.
            if (i == 0 && usingHwDecode && (!haveHold || sendErrors >= 4)) {
                return false;
            }

            if (!haveHold || holdFrame->width <= 0 || holdFrame->height <= 0 || holdFrame->format == AV_PIX_FMT_NONE) {
                if (i > 0 && !tiles[i - 1].isNull()) {
                    tiles[i] = tiles[i - 1];
                    if (onTile) onTile(i, tiles[i]);
                }
                continue;
            }

            if (!holdTileValid) {
                lastRenderedTile = renderTileImage(holdFrame);
                holdTileValid = !lastRenderedTile.isNull();
            }
            if (holdTileValid) {
                tiles[i] = lastRenderedTile;
                if (onTile) {
                    onTile(i, tiles[i]);
                }
            } else if (i > 0 && !tiles[i - 1].isNull()) {
                tiles[i] = tiles[i - 1];
                if (onTile) onTile(i, tiles[i]);
            }
        }

        if (!cancelled(cancelFlag)) {
            Log::info(QStringLiteral("player"),
                      QStringLiteral("Filmstrip extracted %1 tiles in %2 ms (%3, %4 seeks, %5 frames decoded)")
                          .arg(tileCount)
                          .arg(totalClock.elapsed())
                          .arg(usingHwDecode ? QStringLiteral("D3D11VA") : QStringLiteral("CPU"))
                          .arg(totalSeeks)
                          .arg(totalDecodedFrames));
        }
        return true;
    };

    if (!runPass(true) && !cancelled(cancelFlag)) {
        Log::warning(QStringLiteral("player"),
                     QStringLiteral("D3D11VA filmstrip decode failed; falling back to multi-threaded CPU decoder"));
        runPass(false);
    }

    cleanup();
    return tiles;
}

} // namespace obscam::media
