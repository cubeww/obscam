#include "obs/FfmpegMediaOutput.h"

#include "core/Log.h"

#include <QFile>
#include <QHash>
#include <QString>
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <media-io/audio-io.h>
#include <media-io/video-io.h>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/audio_fifo.h>
#include <libavutil/channel_layout.h>
#include <libavutil/dict.h>
#include <libavutil/error.h>
#include <libavutil/frame.h>
#include <libavutil/opt.h>
#include <libavutil/pixdesc.h>
#include <libavutil/samplefmt.h>
#include <libswscale/swscale.h>
}

namespace obscam {
namespace {

constexpr const char *kLogCategory = "ffmpeg-output";

struct AudioTrack {
    size_t mixIndex = 0;
    AVStream *stream = nullptr;
    AVCodecContext *ctx = nullptr;
    AVAudioFifo *fifo = nullptr;
    AVFrame *frame = nullptr;
    AVPacket *pkt = nullptr;
    int chunkSamples = 1024;
    int channels = 2;
    int planeCount = 1;
    int64_t nextPts = 0;
    int64_t lastDts = AV_NOPTS_VALUE;
    uint64_t packetsWritten = 0;

    void cleanup()
    {
        if (pkt) av_packet_free(&pkt);
        if (frame) av_frame_free(&frame);
        if (fifo) {
            av_audio_fifo_free(fifo);
            fifo = nullptr;
        }
        if (ctx) avcodec_free_context(&ctx);
        stream = nullptr;
    }
};

struct MediaOutputContext {
    obs_output_t *output = nullptr;

    // Lock acquisition order: videoMutex -> audioMutex -> muxMutex.
    std::mutex videoMutex;
    std::mutex audioMutex;
    std::mutex muxMutex;

    std::atomic<bool> active{false};
    std::atomic<bool> stopping{false};
    std::atomic<bool> stopStarted{false};
    std::atomic<bool> hadError{false};
    std::atomic<uint64_t> totalBytes{0};
    std::thread stopThread;

    QString outputPath;
    AVFormatContext *fmtCtx = nullptr;
    bool headerWritten = false;

    AVStream *vStream = nullptr;
    AVCodecContext *vCtx = nullptr;
    AVFrame *vFrame = nullptr;
    AVPacket *vPkt = nullptr;
    SwsContext *sws = nullptr;
    AVPixelFormat srcPixFmt = AV_PIX_FMT_NV12;
    int width = 0;
    int height = 0;
    bool swapYv12Chroma = false;
    int64_t totalVideoFrames = 0;
    int64_t vLastDts = AV_NOPTS_VALUE;
    uint64_t videoPacketsWritten = 0;

    std::vector<std::unique_ptr<AudioTrack>> audioTracks;
    std::array<int, MAX_AUDIO_MIXES> mixToTrack{};

    MediaOutputContext() { mixToTrack.fill(-1); }
};

std::mutex g_registryMutex;
QHash<obs_output_t *, MediaOutputContext *> g_registry;

QString avErrStr(int errnum)
{
    char buf[AV_ERROR_MAX_STRING_SIZE]{};
    av_strerror(errnum, buf, sizeof(buf));
    return QString::fromUtf8(buf);
}

AVPixelFormat mapObsPixelFormat(enum video_format fmt)
{
    switch (fmt) {
    case VIDEO_FORMAT_NV12: return AV_PIX_FMT_NV12;
    case VIDEO_FORMAT_I420: return AV_PIX_FMT_YUV420P;
    case VIDEO_FORMAT_I444: return AV_PIX_FMT_YUV444P;
    case VIDEO_FORMAT_BGRA: return AV_PIX_FMT_BGRA;
    case VIDEO_FORMAT_BGRX: return AV_PIX_FMT_BGR0;
    case VIDEO_FORMAT_RGBA: return AV_PIX_FMT_RGBA;
    default: return AV_PIX_FMT_NV12;
    }
}

enum audio_format mapAvSampleFormat(AVSampleFormat fmt)
{
    switch (fmt) {
    case AV_SAMPLE_FMT_S16: return AUDIO_FORMAT_16BIT;
    case AV_SAMPLE_FMT_S16P: return AUDIO_FORMAT_16BIT_PLANAR;
    case AV_SAMPLE_FMT_FLT: return AUDIO_FORMAT_FLOAT;
    case AV_SAMPLE_FMT_FLTP: return AUDIO_FORMAT_FLOAT_PLANAR;
    default: return AUDIO_FORMAT_UNKNOWN;
    }
}

bool isFullRangeJpegFormat(AVPixelFormat fmt)
{
    return fmt == AV_PIX_FMT_YUVJ420P || fmt == AV_PIX_FMT_YUVJ422P
           || fmt == AV_PIX_FMT_YUVJ444P || fmt == AV_PIX_FMT_YUVJ440P;
}

void cleanupFfmpeg(MediaOutputContext *ctx)
{
    if (ctx->vPkt) av_packet_free(&ctx->vPkt);
    if (ctx->vFrame) av_frame_free(&ctx->vFrame);
    if (ctx->sws) {
        sws_freeContext(ctx->sws);
        ctx->sws = nullptr;
    }
    if (ctx->vCtx) avcodec_free_context(&ctx->vCtx);
    ctx->vStream = nullptr;

    for (auto &tr : ctx->audioTracks) {
        if (tr) tr->cleanup();
    }
    ctx->audioTracks.clear();
    ctx->mixToTrack.fill(-1);

    if (ctx->fmtCtx) {
        if (ctx->fmtCtx->oformat && !(ctx->fmtCtx->oformat->flags & AVFMT_NOFILE) && ctx->fmtCtx->pb) {
            avio_closep(&ctx->fmtCtx->pb);
        }
        avformat_free_context(ctx->fmtCtx);
        ctx->fmtCtx = nullptr;
    }
    ctx->headerWritten = false;
    ctx->totalVideoFrames = 0;
    ctx->vLastDts = AV_NOPTS_VALUE;
    ctx->videoPacketsWritten = 0;
    ctx->swapYv12Chroma = false;
}

bool drainPackets(MediaOutputContext *ctx,
                  AVCodecContext *codecCtx,
                  AVStream *stream,
                  AVPacket *pkt,
                  int64_t &lastDts,
                  uint64_t &packetsWritten)
{
    while (true) {
        const int rc = avcodec_receive_packet(codecCtx, pkt);
        if (rc == AVERROR(EAGAIN) || rc == AVERROR_EOF) {
            return true;
        }
        if (rc < 0) {
            Log::error(kLogCategory, QStringLiteral("avcodec_receive_packet failed: %1").arg(avErrStr(rc)));
            ctx->hadError.store(true, std::memory_order_release);
            return false;
        }

        pkt->stream_index = stream->index;
        if (pkt->duration <= 0 && codecCtx->codec_type == AVMEDIA_TYPE_VIDEO) {
            pkt->duration = 1;
        }
        av_packet_rescale_ts(pkt, codecCtx->time_base, stream->time_base);

        const int pktSize = pkt->size;
        int wrc = 0;
        {
            std::lock_guard<std::mutex> muxLock(ctx->muxMutex);
            if (!ctx->fmtCtx) {
                av_packet_unref(pkt);
                return false;
            }
            if (pkt->dts == AV_NOPTS_VALUE && pkt->pts != AV_NOPTS_VALUE) {
                pkt->dts = pkt->pts;
            }
            if (pkt->dts != AV_NOPTS_VALUE && lastDts != AV_NOPTS_VALUE && pkt->dts <= lastDts) {
                pkt->dts = lastDts + 1;
            }
            if (pkt->pts != AV_NOPTS_VALUE && pkt->dts != AV_NOPTS_VALUE && pkt->pts < pkt->dts) {
                pkt->pts = pkt->dts;
            }
            if (pkt->dts != AV_NOPTS_VALUE) {
                lastDts = pkt->dts;
            }
            wrc = av_interleaved_write_frame(ctx->fmtCtx, pkt);
        }
        av_packet_unref(pkt);

        if (wrc < 0) {
            Log::error(kLogCategory, QStringLiteral("av_interleaved_write_frame failed: %1").arg(avErrStr(wrc)));
            ctx->hadError.store(true, std::memory_order_release);
            return false;
        }
        ++packetsWritten;
        if (pktSize > 0) {
            ctx->totalBytes.fetch_add(static_cast<uint64_t>(pktSize), std::memory_order_relaxed);
        }
    }
}

void copyPlane(uint8_t *dst, int dstStride, const uint8_t *src, int srcStride, int rowBytes, int rows)
{
    if (!dst || !src || rowBytes <= 0 || rows <= 0) {
        return;
    }
    const size_t copyBytes = static_cast<size_t>(std::min({dstStride, srcStride, rowBytes}));
    for (int y = 0; y < rows; ++y) {
        std::memcpy(dst + static_cast<size_t>(y) * dstStride,
                    src + static_cast<size_t>(y) * srcStride,
                    copyBytes);
    }
}

void copyVideoFrame(const MediaOutputContext *ctx, const struct video_data *src, AVFrame *dst)
{
    const int w = ctx->width;
    const int h = ctx->height;
    switch (dst->format) {
    case AV_PIX_FMT_NV12:
        copyPlane(dst->data[0], dst->linesize[0], src->data[0], static_cast<int>(src->linesize[0]), w, h);
        copyPlane(dst->data[1], dst->linesize[1], src->data[1], static_cast<int>(src->linesize[1]), w, h / 2);
        break;
    case AV_PIX_FMT_YUV420P:
    case AV_PIX_FMT_YUVJ420P: {
        // FFmpeg rawvideo tagged YV12 expects plane 1 = V and plane 2 = U.
        const int p1 = ctx->swapYv12Chroma ? 2 : 1;
        const int p2 = ctx->swapYv12Chroma ? 1 : 2;
        copyPlane(dst->data[0], dst->linesize[0], src->data[0], static_cast<int>(src->linesize[0]), w, h);
        copyPlane(dst->data[1], dst->linesize[1], src->data[p1], static_cast<int>(src->linesize[p1]), w / 2, h / 2);
        copyPlane(dst->data[2], dst->linesize[2], src->data[p2], static_cast<int>(src->linesize[p2]), w / 2, h / 2);
        break;
    }
    case AV_PIX_FMT_YUV444P:
    case AV_PIX_FMT_YUVJ444P:
        for (int p = 0; p < 3; ++p) {
            copyPlane(dst->data[p], dst->linesize[p], src->data[p], static_cast<int>(src->linesize[p]), w, h);
        }
        break;
    default: {
        const AVPixFmtDescriptor *desc = av_pix_fmt_desc_get(static_cast<AVPixelFormat>(dst->format));
        const int bpp = desc ? (av_get_bits_per_pixel(desc) / 8) : 4;
        copyPlane(dst->data[0], dst->linesize[0], src->data[0], static_cast<int>(src->linesize[0]), w * std::max(1, bpp), h);
        break;
    }
    }
}

bool encodeAudioTrack(MediaOutputContext *ctx, AudioTrack *tr, bool flushPartial)
{
    while (tr->fifo) {
        const int avail = av_audio_fifo_size(tr->fifo);
        if (avail <= 0) {
            break;
        }
        if (!flushPartial && avail < tr->chunkSamples) {
            break;
        }
        const int count = (avail >= tr->chunkSamples) ? tr->chunkSamples : avail;

        av_frame_unref(tr->frame);
        tr->frame->nb_samples = count;
        tr->frame->format = tr->ctx->sample_fmt;
        tr->frame->sample_rate = tr->ctx->sample_rate;
        av_channel_layout_copy(&tr->frame->ch_layout, &tr->ctx->ch_layout);

        int rc = av_frame_get_buffer(tr->frame, 0);
        if (rc < 0) {
            Log::error(kLogCategory, QStringLiteral("av_frame_get_buffer(audio) failed: %1").arg(avErrStr(rc)));
            ctx->hadError.store(true, std::memory_order_release);
            return false;
        }
        if (av_audio_fifo_read(tr->fifo, reinterpret_cast<void **>(tr->frame->data), count) < count) {
            Log::error(kLogCategory, QStringLiteral("av_audio_fifo_read short read"));
            ctx->hadError.store(true, std::memory_order_release);
            return false;
        }
        tr->frame->pts = tr->nextPts;
        tr->nextPts += count;

        rc = avcodec_send_frame(tr->ctx, tr->frame);
        if (rc < 0) {
            Log::error(kLogCategory, QStringLiteral("avcodec_send_frame(audio) failed: %1").arg(avErrStr(rc)));
            ctx->hadError.store(true, std::memory_order_release);
            return false;
        }
        if (!drainPackets(ctx, tr->ctx, tr->stream, tr->pkt, tr->lastDts, tr->packetsWritten)) {
            return false;
        }
    }
    return true;
}

AVSampleFormat chooseAudioSampleFormat(AVCodecContext *ctx, const AVCodec *codec, const std::string &codecName)
{
    const AVSampleFormat *fmts = nullptr;
    int numFmts = 0;
    avcodec_get_supported_config(ctx, codec, AV_CODEC_CONFIG_SAMPLE_FORMAT, 0,
                                 reinterpret_cast<const void **>(&fmts), &numFmts);

    const bool preferS16 = (codecName == "pcm_s16le" || codecName == "mp2");
    const std::array<AVSampleFormat, 4> order = preferS16
        ? std::array<AVSampleFormat, 4>{AV_SAMPLE_FMT_S16, AV_SAMPLE_FMT_S16P, AV_SAMPLE_FMT_FLTP, AV_SAMPLE_FMT_FLT}
        : std::array<AVSampleFormat, 4>{AV_SAMPLE_FMT_FLTP, AV_SAMPLE_FMT_FLT, AV_SAMPLE_FMT_S16, AV_SAMPLE_FMT_S16P};

    if (fmts && numFmts > 0) {
        for (AVSampleFormat pref : order) {
            for (int i = 0; i < numFmts; ++i) {
                if (fmts[i] == pref) {
                    return pref;
                }
            }
        }
        for (int i = 0; i < numFmts; ++i) {
            if (mapAvSampleFormat(fmts[i]) != AUDIO_FORMAT_UNKNOWN) {
                return fmts[i];
            }
        }
    }
    return preferS16 ? AV_SAMPLE_FMT_S16 : AV_SAMPLE_FMT_FLTP;
}

const char *fmoGetName(void * /*typeData*/)
{
    return "Obscam FFmpeg Media Output";
}

void *fmoCreate(obs_data_t * /*settings*/, obs_output_t *output)
{
    auto *ctx = new MediaOutputContext();
    ctx->output = output;
    {
        std::lock_guard<std::mutex> lock(g_registryMutex);
        g_registry.insert(output, ctx);
    }
    return ctx;
}

void fmoDestroy(void *data)
{
    auto *ctx = static_cast<MediaOutputContext *>(data);
    if (!ctx) {
        return;
    }
    {
        std::lock_guard<std::mutex> lock(g_registryMutex);
        g_registry.remove(ctx->output);
    }
    ctx->stopping.store(true, std::memory_order_release);
    ctx->active.store(false, std::memory_order_release);
    if (ctx->stopThread.joinable()) {
        ctx->stopThread.join();
    }
    {
        std::scoped_lock lock(ctx->videoMutex, ctx->audioMutex, ctx->muxMutex);
        cleanupFfmpeg(ctx);
    }
    delete ctx;
}

bool fmoStart(void *data)
{
    auto *ctx = static_cast<MediaOutputContext *>(data);
    if (!ctx || !obs_output_can_begin_data_capture(ctx->output, 0)) {
        return false;
    }
    if (ctx->stopThread.joinable()) {
        ctx->stopThread.join();
    }

    obs_data_t *settings = obs_output_get_settings(ctx->output);
    const std::string url = obs_data_get_string(settings, "url");
    const std::string formatName = obs_data_get_string(settings, "format_name");
    const std::string vCodecName = obs_data_get_string(settings, "video_encoder");
    const int64_t vBitrateKbps = obs_data_get_int(settings, "video_bitrate");
    const int gopSize = static_cast<int>(obs_data_get_int(settings, "gop_size"));
    const std::string vSettings = obs_data_get_string(settings, "video_settings");
    const std::string rawFormat = obs_data_get_string(settings, "raw_format");
    const std::string aCodecName = obs_data_get_string(settings, "audio_encoder");
    const int64_t aBitrateKbps = obs_data_get_int(settings, "audio_bitrate");
    obs_data_release(settings);

    if (url.empty()) {
        obs_output_set_last_error(ctx->output, "Empty output file path.");
        return false;
    }

    video_t *video = obs_output_video(ctx->output);
    const video_output_info *voi = video ? video_output_get_info(video) : nullptr;
    if (!voi || voi->width == 0 || voi->height == 0 || voi->fps_num == 0 || voi->fps_den == 0) {
        obs_output_set_last_error(ctx->output, "No active video output.");
        return false;
    }

    std::scoped_lock lock(ctx->videoMutex, ctx->audioMutex, ctx->muxMutex);
    cleanupFfmpeg(ctx);

    ctx->outputPath = QString::fromUtf8(url.c_str());
    ctx->stopping.store(false, std::memory_order_relaxed);
    ctx->stopStarted.store(false, std::memory_order_relaxed);
    ctx->hadError.store(false, std::memory_order_relaxed);
    ctx->totalBytes.store(0, std::memory_order_relaxed);
    ctx->width = static_cast<int>(voi->width);
    ctx->height = static_cast<int>(voi->height);
    ctx->srcPixFmt = mapObsPixelFormat(voi->format);

    auto fail = [&](const QString &msg, bool removeFile = false) -> bool {
        Log::error(kLogCategory, msg);
        obs_output_set_last_error(ctx->output, msg.toUtf8().constData());
        const QString pathCopy = ctx->outputPath;
        cleanupFfmpeg(ctx);
        if (removeFile && !pathCopy.isEmpty()) {
            QFile::remove(pathCopy);
        }
        return false;
    };

    const char *muxName = formatName.empty() ? nullptr : formatName.c_str();
    int rc = avformat_alloc_output_context2(&ctx->fmtCtx, nullptr, muxName, url.c_str());
    if (rc < 0 || !ctx->fmtCtx) {
        return fail(QStringLiteral("avformat_alloc_output_context2 failed: %1").arg(avErrStr(rc)));
    }

    // Video stream & encoder
    const AVCodec *vCodec = avcodec_find_encoder_by_name(vCodecName.c_str());
    if (!vCodec && vCodecName == "rawvideo") {
        vCodec = avcodec_find_encoder(AV_CODEC_ID_RAWVIDEO);
    }
    if (!vCodec) {
        return fail(QStringLiteral("Video encoder '%1' not found.").arg(QString::fromUtf8(vCodecName.c_str())));
    }

    ctx->vStream = avformat_new_stream(ctx->fmtCtx, nullptr);
    ctx->vCtx = avcodec_alloc_context3(vCodec);
    if (!ctx->vStream || !ctx->vCtx) {
        return fail(QStringLiteral("Failed to allocate video stream or codec context."));
    }

    ctx->vCtx->width = ctx->width;
    ctx->vCtx->height = ctx->height;
    ctx->vCtx->time_base = AVRational{static_cast<int>(voi->fps_den), static_cast<int>(voi->fps_num)};
    ctx->vCtx->framerate = AVRational{static_cast<int>(voi->fps_num), static_cast<int>(voi->fps_den)};
    ctx->vCtx->gop_size = std::max(1, gopSize);
    ctx->vCtx->thread_count = 0;

    const bool isConstQuality = (vSettings.find("rc=constqp") != std::string::npos)
                                || (vSettings.find("crf=") != std::string::npos);
    if (vBitrateKbps > 0 && !isConstQuality) {
        ctx->vCtx->bit_rate = vBitrateKbps * 1000;
    }

    // Colorspace metadata
    ctx->vCtx->color_range = (voi->range == VIDEO_RANGE_FULL) ? AVCOL_RANGE_JPEG : AVCOL_RANGE_MPEG;
    if (voi->colorspace == VIDEO_CS_601) {
        ctx->vCtx->colorspace = AVCOL_SPC_SMPTE170M;
        ctx->vCtx->color_primaries = AVCOL_PRI_SMPTE170M;
        ctx->vCtx->color_trc = AVCOL_TRC_SMPTE170M;
    } else if (voi->colorspace == VIDEO_CS_SRGB) {
        ctx->vCtx->colorspace = AVCOL_SPC_RGB;
        ctx->vCtx->color_primaries = AVCOL_PRI_BT709;
        ctx->vCtx->color_trc = AVCOL_TRC_IEC61966_2_1;
        ctx->vCtx->color_range = AVCOL_RANGE_JPEG;
    } else {
        ctx->vCtx->colorspace = AVCOL_SPC_BT709;
        ctx->vCtx->color_primaries = AVCOL_PRI_BT709;
        ctx->vCtx->color_trc = AVCOL_TRC_BT709;
    }

    AVPixelFormat dstPixFmt = ctx->srcPixFmt;
    uint32_t forcedCodecTag = 0;
    int forcedBitsPerSample = 0;
    if (vCodec->id == AV_CODEC_ID_RAWVIDEO && rawFormat == "rgb24") {
        dstPixFmt = AV_PIX_FMT_BGR24;
        forcedCodecTag = 0; // BI_RGB 24-bit in AVI
        forcedBitsPerSample = 24;
        ctx->swapYv12Chroma = false;
    } else if (vCodec->id == AV_CODEC_ID_RAWVIDEO && rawFormat == "yv12") {
        dstPixFmt = AV_PIX_FMT_YUV420P;
        forcedCodecTag = MKTAG('Y', 'V', '1', '2');
        ctx->swapYv12Chroma = true;
    } else {
        const AVPixelFormat *pixFmts = nullptr;
        avcodec_get_supported_config(ctx->vCtx, vCodec, AV_CODEC_CONFIG_PIX_FORMAT, 0,
                                     reinterpret_cast<const void **>(&pixFmts), nullptr);
        if (pixFmts) {
            const int hasAlpha = (ctx->srcPixFmt == AV_PIX_FMT_BGRA || ctx->srcPixFmt == AV_PIX_FMT_RGBA) ? 1 : 0;
            const AVPixelFormat best = avcodec_find_best_pix_fmt_of_list(pixFmts, ctx->srcPixFmt, hasAlpha, nullptr);
            if (best != AV_PIX_FMT_NONE) {
                dstPixFmt = best;
            }
        }
    }

    ctx->vCtx->pix_fmt = dstPixFmt;
    if (isFullRangeJpegFormat(dstPixFmt) || vCodec->id == AV_CODEC_ID_MJPEG) {
        ctx->vCtx->color_range = AVCOL_RANGE_JPEG;
    }
    if (vCodec->id == AV_CODEC_ID_MJPEG) {
        ctx->vCtx->strict_std_compliance = FF_COMPLIANCE_UNOFFICIAL;
    }
    if (forcedCodecTag != 0) {
        ctx->vCtx->codec_tag = forcedCodecTag;
    }
    if (forcedBitsPerSample != 0) {
        ctx->vCtx->bits_per_coded_sample = forcedBitsPerSample;
    }
    if (ctx->fmtCtx->oformat->flags & AVFMT_GLOBALHEADER) {
        ctx->vCtx->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
    }

    AVDictionary *vOpts = nullptr;
    if (!vSettings.empty()) {
        av_dict_parse_string(&vOpts, vSettings.c_str(), "=", " ", 0);
    }
    rc = avcodec_open2(ctx->vCtx, vCodec, &vOpts);
    if (vOpts) {
        AVDictionaryEntry *entry = nullptr;
        while ((entry = av_dict_get(vOpts, "", entry, AV_DICT_IGNORE_SUFFIX)) != nullptr) {
            Log::debug(kLogCategory, QStringLiteral("Unused video option: %1=%2")
                                         .arg(QString::fromUtf8(entry->key), QString::fromUtf8(entry->value)));
        }
        av_dict_free(&vOpts);
    }
    if (rc < 0) {
        return fail(QStringLiteral("avcodec_open2(%1) failed: %2")
                        .arg(QString::fromUtf8(vCodecName.c_str()), avErrStr(rc)));
    }

    ctx->vStream->time_base = ctx->vCtx->time_base;
    ctx->vStream->avg_frame_rate = ctx->vCtx->framerate;
    rc = avcodec_parameters_from_context(ctx->vStream->codecpar, ctx->vCtx);
    if (rc < 0) {
        return fail(QStringLiteral("avcodec_parameters_from_context(video) failed: %1").arg(avErrStr(rc)));
    }
    if (vCodec->id == AV_CODEC_ID_RAWVIDEO && rawFormat == "rgb24") {
        ctx->vStream->codecpar->codec_tag = 0;
        ctx->vStream->codecpar->bits_per_coded_sample = 24;
    } else if (forcedCodecTag != 0) {
        ctx->vStream->codecpar->codec_tag = forcedCodecTag;
    }

    if (dstPixFmt != ctx->srcPixFmt) {
        ctx->sws = sws_getContext(ctx->width, ctx->height, ctx->srcPixFmt,
                                  ctx->width, ctx->height, dstPixFmt,
                                  SWS_BILINEAR, nullptr, nullptr, nullptr);
        if (!ctx->sws) {
            return fail(QStringLiteral("Failed to initialize video pixel format converter."));
        }
    }

    ctx->vFrame = av_frame_alloc();
    ctx->vPkt = av_packet_alloc();
    if (!ctx->vFrame || !ctx->vPkt) {
        return fail(QStringLiteral("Out of memory allocating video frame/packet."));
    }
    ctx->vFrame->format = dstPixFmt;
    ctx->vFrame->width = ctx->width;
    ctx->vFrame->height = ctx->height;
    rc = av_frame_get_buffer(ctx->vFrame, 32);
    if (rc < 0) {
        return fail(QStringLiteral("av_frame_get_buffer(video) failed: %1").arg(avErrStr(rc)));
    }

    // Audio stream(s) matching mixer mask
    const size_t mixerMask = obs_output_get_mixers(ctx->output);
    audio_t *audio = obs_output_audio(ctx->output);
    const audio_output_info *aoi = audio ? audio_output_get_info(audio) : nullptr;
    audio_convert_info aci{};
    bool configureAudioConv = false;

    if (mixerMask != 0 && aoi && !aCodecName.empty()) {
        const AVCodec *aCodec = avcodec_find_encoder_by_name(aCodecName.c_str());
        if (!aCodec) {
            return fail(QStringLiteral("Audio encoder '%1' not found.").arg(QString::fromUtf8(aCodecName.c_str())));
        }
        const int sampleRate = static_cast<int>(aoi->samples_per_sec);
        const int channels = std::max(1, static_cast<int>(get_audio_channels(aoi->speakers)));
        const bool isPcm = (aCodecName.rfind("pcm_", 0) == 0);

        AVSampleFormat chosenFmt = AV_SAMPLE_FMT_NONE;
        for (size_t mix = 0; mix < MAX_AUDIO_MIXES; ++mix) {
            if ((mixerMask & (static_cast<size_t>(1) << mix)) == 0) {
                continue;
            }
            auto tr = std::make_unique<AudioTrack>();
            tr->mixIndex = mix;
            tr->channels = channels;
            tr->stream = avformat_new_stream(ctx->fmtCtx, nullptr);
            tr->ctx = avcodec_alloc_context3(aCodec);
            if (!tr->stream || !tr->ctx) {
                return fail(QStringLiteral("Failed to allocate audio stream or codec context."));
            }
            if (chosenFmt == AV_SAMPLE_FMT_NONE) {
                chosenFmt = chooseAudioSampleFormat(tr->ctx, aCodec, aCodecName);
            }
            tr->ctx->sample_rate = sampleRate;
            av_channel_layout_default(&tr->ctx->ch_layout, channels);
            tr->ctx->sample_fmt = chosenFmt;
            tr->ctx->time_base = AVRational{1, sampleRate};
            if (!isPcm && aBitrateKbps > 0) {
                tr->ctx->bit_rate = aBitrateKbps * 1000;
            }
            if (ctx->fmtCtx->oformat->flags & AVFMT_GLOBALHEADER) {
                tr->ctx->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
            }

            rc = avcodec_open2(tr->ctx, aCodec, nullptr);
            if (rc < 0) {
                return fail(QStringLiteral("avcodec_open2(%1) failed: %2")
                                .arg(QString::fromUtf8(aCodecName.c_str()), avErrStr(rc)));
            }
            tr->stream->time_base = tr->ctx->time_base;
            rc = avcodec_parameters_from_context(tr->stream->codecpar, tr->ctx);
            if (rc < 0) {
                return fail(QStringLiteral("avcodec_parameters_from_context(audio) failed: %1").arg(avErrStr(rc)));
            }

            tr->chunkSamples = (tr->ctx->frame_size > 0) ? tr->ctx->frame_size : 1024;
            tr->planeCount = av_sample_fmt_is_planar(chosenFmt) ? channels : 1;
            tr->fifo = av_audio_fifo_alloc(chosenFmt, channels, tr->chunkSamples * 8);
            tr->frame = av_frame_alloc();
            tr->pkt = av_packet_alloc();
            if (!tr->fifo || !tr->frame || !tr->pkt) {
                return fail(QStringLiteral("Out of memory allocating audio FIFO/frame/packet."));
            }

            const int trackIdx = static_cast<int>(ctx->audioTracks.size());
            ctx->mixToTrack[mix] = trackIdx;
            ctx->audioTracks.push_back(std::move(tr));
        }

        if (!ctx->audioTracks.empty() && chosenFmt != AV_SAMPLE_FMT_NONE) {
            const enum audio_format obsFmt = mapAvSampleFormat(chosenFmt);
            if (obsFmt == AUDIO_FORMAT_UNKNOWN) {
                return fail(QStringLiteral("Unsupported audio sample format for '%1'.")
                                .arg(QString::fromUtf8(aCodecName.c_str())));
            }
            aci.samples_per_sec = aoi->samples_per_sec;
            aci.format = obsFmt;
            aci.speakers = aoi->speakers;
            configureAudioConv = true;
        }
    }

    if (!(ctx->fmtCtx->oformat->flags & AVFMT_NOFILE)) {
        rc = avio_open(&ctx->fmtCtx->pb, url.c_str(), AVIO_FLAG_WRITE);
        if (rc < 0) {
            return fail(QStringLiteral("Unable to open '%1': %2")
                            .arg(QString::fromUtf8(url.c_str()), avErrStr(rc)));
        }
    }

    rc = avformat_write_header(ctx->fmtCtx, nullptr);
    if (rc < 0) {
        return fail(QStringLiteral("avformat_write_header failed: %1").arg(avErrStr(rc)), true);
    }
    ctx->headerWritten = true;

    if (configureAudioConv) {
        obs_output_set_audio_conversion(ctx->output, &aci);
    }

    ctx->active.store(true, std::memory_order_release);
    if (!obs_output_begin_data_capture(ctx->output, 0)) {
        ctx->active.store(false, std::memory_order_release);
        return fail(QStringLiteral("obs_output_begin_data_capture() failed."), true);
    }
    return true;
}

void fmoStop(void *data, uint64_t /*ts*/)
{
    auto *ctx = static_cast<MediaOutputContext *>(data);
    if (!ctx) {
        return;
    }
    ctx->stopping.store(true, std::memory_order_release);
    ctx->active.store(false, std::memory_order_release);
    if (ctx->stopStarted.exchange(true, std::memory_order_acq_rel)) {
        return;
    }

    if (ctx->stopThread.joinable()) {
        ctx->stopThread.join();
    }
    ctx->stopThread = std::thread([ctx]() {
        bool ok = !ctx->hadError.load(std::memory_order_acquire);
        {
            // Hold videoMutex and audioMutex to drain all in-flight raw callbacks.
            // Do NOT hold muxMutex yet because drainPackets() acquires muxMutex itself.
            std::scoped_lock ioLock(ctx->videoMutex, ctx->audioMutex);
            if (ctx->fmtCtx) {
                for (auto &tr : ctx->audioTracks) {
                    if (!tr || !tr->ctx) continue;
                    if (!encodeAudioTrack(ctx, tr.get(), true)) {
                        ok = false;
                        continue;
                    }
                    const int rc = avcodec_send_frame(tr->ctx, nullptr);
                    if (rc >= 0 || rc == AVERROR_EOF) {
                        if (!drainPackets(ctx, tr->ctx, tr->stream, tr->pkt, tr->lastDts, tr->packetsWritten)) {
                            ok = false;
                        }
                    } else {
                        ok = false;
                    }
                }

                if (ctx->vCtx && ctx->vStream && ctx->vPkt) {
                    const int rc = avcodec_send_frame(ctx->vCtx, nullptr);
                    if (rc >= 0 || rc == AVERROR_EOF) {
                        if (!drainPackets(ctx, ctx->vCtx, ctx->vStream, ctx->vPkt,
                                          ctx->vLastDts, ctx->videoPacketsWritten)) {
                            ok = false;
                        }
                    } else {
                        ok = false;
                    }
                }

                std::lock_guard<std::mutex> muxLock(ctx->muxMutex);
                if (ctx->videoPacketsWritten == 0 && ok) {
                    ok = false;
                    obs_output_set_last_error(ctx->output, "No video frames were captured.");
                }

                Log::info(kLogCategory,
                          QStringLiteral("Finalized output: submitted %1 video frame(s), wrote %2 video packet(s)")
                              .arg(ctx->totalVideoFrames)
                              .arg(ctx->videoPacketsWritten));

                if (ctx->headerWritten) {
                    const int trc = av_write_trailer(ctx->fmtCtx);
                    if (trc < 0) {
                        Log::error(kLogCategory, QStringLiteral("av_write_trailer failed: %1").arg(avErrStr(trc)));
                        ok = false;
                    }
                }
                if (ctx->fmtCtx->pb) {
                    const int64_t pos = avio_tell(ctx->fmtCtx->pb);
                    if (pos > 0) {
                        ctx->totalBytes.store(static_cast<uint64_t>(pos), std::memory_order_relaxed);
                    }
                }
            }
            const bool dropEmpty = (!ok && ctx->videoPacketsWritten == 0 && !ctx->outputPath.isEmpty());
            const QString pathCopy = ctx->outputPath;
            {
                std::lock_guard<std::mutex> muxLock(ctx->muxMutex);
                cleanupFfmpeg(ctx);
            }
            if (dropEmpty) {
                QFile::remove(pathCopy);
            }
        }

        if (ok) {
            obs_output_end_data_capture(ctx->output);
        } else {
            obs_output_signal_stop(ctx->output, OBS_OUTPUT_ENCODE_ERROR);
        }
    });
}

void fmoRawVideo(void *data, struct video_data *frame)
{
    auto *ctx = static_cast<MediaOutputContext *>(data);
    if (!ctx || !frame || !frame->data[0]) {
        return;
    }
    if (!ctx->active.load(std::memory_order_acquire)
        || ctx->stopping.load(std::memory_order_acquire)
        || ctx->hadError.load(std::memory_order_acquire)) {
        return;
    }

    std::lock_guard<std::mutex> lock(ctx->videoMutex);
    if (!ctx->vCtx || !ctx->vFrame || !ctx->vPkt
        || !ctx->active.load(std::memory_order_relaxed)
        || ctx->stopping.load(std::memory_order_relaxed)) {
        return;
    }

    int rc = av_frame_make_writable(ctx->vFrame);
    if (rc < 0) {
        Log::error(kLogCategory, QStringLiteral("av_frame_make_writable failed: %1").arg(avErrStr(rc)));
        ctx->hadError.store(true, std::memory_order_release);
        return;
    }

    if (ctx->sws) {
        int srcStrides[AV_NUM_DATA_POINTERS]{};
        for (int i = 0; i < MAX_AV_PLANES && i < AV_NUM_DATA_POINTERS; ++i) {
            srcStrides[i] = static_cast<int>(frame->linesize[i]);
        }
        sws_scale(ctx->sws, frame->data, srcStrides, 0, ctx->height, ctx->vFrame->data, ctx->vFrame->linesize);
    } else {
        copyVideoFrame(ctx, frame, ctx->vFrame);
    }

    ctx->vFrame->pts = ctx->totalVideoFrames++;
    ctx->vFrame->duration = 1;

    rc = avcodec_send_frame(ctx->vCtx, ctx->vFrame);
    if (rc < 0) {
        Log::error(kLogCategory, QStringLiteral("avcodec_send_frame(video) failed: %1").arg(avErrStr(rc)));
        ctx->hadError.store(true, std::memory_order_release);
        return;
    }
    drainPackets(ctx, ctx->vCtx, ctx->vStream, ctx->vPkt, ctx->vLastDts, ctx->videoPacketsWritten);
}

void fmoRawAudio2(void *data, size_t mixIdx, struct audio_data *frames)
{
    auto *ctx = static_cast<MediaOutputContext *>(data);
    if (!ctx || !frames || frames->frames == 0 || mixIdx >= MAX_AUDIO_MIXES) {
        return;
    }
    if (!ctx->active.load(std::memory_order_acquire)
        || ctx->stopping.load(std::memory_order_acquire)
        || ctx->hadError.load(std::memory_order_acquire)) {
        return;
    }

    std::lock_guard<std::mutex> lock(ctx->audioMutex);
    if (!ctx->active.load(std::memory_order_relaxed) || ctx->stopping.load(std::memory_order_relaxed)) {
        return;
    }
    const int idx = ctx->mixToTrack[mixIdx];
    if (idx < 0 || idx >= static_cast<int>(ctx->audioTracks.size())) {
        return;
    }
    AudioTrack *tr = ctx->audioTracks[static_cast<size_t>(idx)].get();
    if (!tr || !tr->fifo) {
        return;
    }

    const int needed = av_audio_fifo_size(tr->fifo) + static_cast<int>(frames->frames);
    if (av_audio_fifo_realloc(tr->fifo, needed) < 0) {
        Log::error(kLogCategory, QStringLiteral("av_audio_fifo_realloc(%1) failed").arg(needed));
        ctx->hadError.store(true, std::memory_order_release);
        return;
    }

    void *planes[MAX_AV_PLANES]{};
    for (int i = 0; i < tr->planeCount; ++i) {
        planes[i] = frames->data[i];
        if (!planes[i]) {
            return;
        }
    }
    if (av_audio_fifo_write(tr->fifo, planes, static_cast<int>(frames->frames)) < 0) {
        Log::error(kLogCategory, QStringLiteral("av_audio_fifo_write failed"));
        ctx->hadError.store(true, std::memory_order_release);
        return;
    }
    encodeAudioTrack(ctx, tr, false);
}

uint64_t fmoTotalBytes(void *data)
{
    auto *ctx = static_cast<MediaOutputContext *>(data);
    return ctx ? ctx->totalBytes.load(std::memory_order_relaxed) : 0;
}

} // namespace

void FfmpegMediaOutput::registerOutput()
{
    obs_output_info info{};
    info.id = kOutputId;
    info.flags = OBS_OUTPUT_AUDIO | OBS_OUTPUT_VIDEO | OBS_OUTPUT_MULTI_TRACK | OBS_OUTPUT_CAN_PAUSE;
    info.get_name = fmoGetName;
    info.create = fmoCreate;
    info.destroy = fmoDestroy;
    info.start = fmoStart;
    info.stop = fmoStop;
    info.raw_video = fmoRawVideo;
    info.raw_audio2 = fmoRawAudio2;
    info.get_total_bytes = fmoTotalBytes;
    obs_register_output_s(&info, sizeof(info));
}

void FfmpegMediaOutput::beginStopping(obs_output_t *output)
{
    if (!output) {
        return;
    }
    std::lock_guard<std::mutex> lock(g_registryMutex);
    if (MediaOutputContext *ctx = g_registry.value(output, nullptr)) {
        ctx->stopping.store(true, std::memory_order_release);
        ctx->active.store(false, std::memory_order_release);
    }
}

} // namespace obscam
