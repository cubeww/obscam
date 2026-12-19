#include "obs/EncodedMuxOutput.h"

#include "core/Log.h"

#include <QFile>
#include <QFileInfo>
#include <QString>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <obs.h>
#include <thread>

extern "C" {
#include <libavcodec/codec_desc.h>
#include <libavcodec/codec_par.h>
#include <libavcodec/defs.h>
#include <libavcodec/packet.h>
#include <libavformat/avformat.h>
#include <libavutil/dict.h>
#include <libavutil/error.h>
#include <libavutil/mem.h>
#include <libavutil/pixfmt.h>
#include <libavutil/rational.h>
}

namespace obscam {
namespace {

constexpr const char *kLogCategory = "encoded-mux";

QString avErrStr(int err)
{
    char buf[AV_ERROR_MAX_STRING_SIZE]{};
    av_strerror(err, buf, sizeof(buf));
    return QString::fromUtf8(buf);
}

struct EncodedMuxContext {
    obs_output_t *output = nullptr;
    QString path;
    QString formatName;

    std::atomic<bool> active{false};
    std::atomic<bool> capturing{false};
    std::atomic<bool> stopping{false};
    std::atomic<bool> closed{false};
    std::atomic<int64_t> stopTsUsec{0};
    std::atomic<uint64_t> totalBytes{0};

    std::mutex mutex;
    AVFormatContext *fmtCtx = nullptr;
    AVStream *videoStream = nullptr;
    AVPacket *pkt = nullptr;
    bool headerWritten = false;
    bool gotFirstPacket = false;
    int64_t firstDts = 0;
    int64_t lastDts = AV_NOPTS_VALUE;
    uint64_t packetsWritten = 0;

    std::thread stopThread;
};

void freeFfmpegLocked(EncodedMuxContext *ctx)
{
    if (ctx->pkt) {
        av_packet_free(&ctx->pkt);
    }
    if (ctx->fmtCtx) {
        if (ctx->fmtCtx->oformat && !(ctx->fmtCtx->oformat->flags & AVFMT_NOFILE) && ctx->fmtCtx->pb) {
            avio_closep(&ctx->fmtCtx->pb);
        }
        avformat_free_context(ctx->fmtCtx);
        ctx->fmtCtx = nullptr;
    }
    ctx->videoStream = nullptr;
    ctx->headerWritten = false;
    ctx->gotFirstPacket = false;
    ctx->firstDts = 0;
    ctx->lastDts = AV_NOPTS_VALUE;
}

void applyVideoColorInfo(AVCodecParameters *par, const video_output_info *voi)
{
    if (!par || !voi) {
        return;
    }
    par->color_range = (voi->range == VIDEO_RANGE_FULL) ? AVCOL_RANGE_JPEG : AVCOL_RANGE_MPEG;
    switch (voi->colorspace) {
    case VIDEO_CS_601:
        par->color_space = AVCOL_SPC_SMPTE170M;
        par->color_primaries = AVCOL_PRI_SMPTE170M;
        par->color_trc = AVCOL_TRC_SMPTE170M;
        break;
    case VIDEO_CS_SRGB:
    case VIDEO_CS_709:
    case VIDEO_CS_2100_PQ:
    case VIDEO_CS_2100_HLG:
    case VIDEO_CS_DEFAULT:
    default:
        par->color_space = AVCOL_SPC_BT709;
        par->color_primaries = AVCOL_PRI_BT709;
        par->color_trc = AVCOL_TRC_BT709;
        break;
    }
}

bool openMuxerLocked(EncodedMuxContext *ctx, const encoder_packet *firstPkt)
{
    obs_encoder_t *venc = obs_output_get_video_encoder(ctx->output);
    if (!venc) {
        obs_output_set_last_error(ctx->output, "No video encoder attached.");
        return false;
    }
    const char *codecName = obs_encoder_get_codec(venc);
    const AVCodecDescriptor *desc = codecName ? avcodec_descriptor_get_by_name(codecName) : nullptr;
    if (!desc) {
        Log::error(kLogCategory, QStringLiteral("Unknown video codec '%1'").arg(QString::fromLatin1(codecName ? codecName : "")));
        obs_output_set_last_error(ctx->output, "Unsupported encoded video codec.");
        return false;
    }

    const QByteArray fmtUtf8 = ctx->formatName.toLatin1();
    const QByteArray pathUtf8 = ctx->path.toUtf8();
    int rc = avformat_alloc_output_context2(&ctx->fmtCtx, nullptr, fmtUtf8.constData(), pathUtf8.constData());
    if (rc < 0 || !ctx->fmtCtx) {
        Log::error(kLogCategory, QStringLiteral("avformat_alloc_output_context2 failed: %1").arg(avErrStr(rc)));
        obs_output_set_last_error(ctx->output, "Failed to create output muxer.");
        freeFfmpegLocked(ctx);
        return false;
    }

    ctx->videoStream = avformat_new_stream(ctx->fmtCtx, nullptr);
    if (!ctx->videoStream) {
        obs_output_set_last_error(ctx->output, "Failed to allocate output video stream.");
        freeFfmpegLocked(ctx);
        return false;
    }

    AVCodecParameters *par = ctx->videoStream->codecpar;
    par->codec_type = AVMEDIA_TYPE_VIDEO;
    par->codec_id = desc->id;
    par->codec_tag = 0;
    par->width = static_cast<int>(obs_encoder_get_width(venc));
    par->height = static_cast<int>(obs_encoder_get_height(venc));

    const video_t *video = obs_encoder_video(venc);
    const video_output_info *voi = video ? video_output_get_info(video) : nullptr;
    applyVideoColorInfo(par, voi);

    uint8_t *extraData = nullptr;
    size_t extraSize = 0;
    if (obs_encoder_get_extra_data(venc, &extraData, &extraSize) && extraData && extraSize > 0) {
        auto *buf = static_cast<uint8_t *>(av_mallocz(extraSize + AV_INPUT_BUFFER_PADDING_SIZE));
        if (!buf) {
            obs_output_set_last_error(ctx->output, "Out of memory allocating codec extradata.");
            freeFfmpegLocked(ctx);
            return false;
        }
        std::memcpy(buf, extraData, extraSize);
        par->extradata = buf;
        par->extradata_size = static_cast<int>(extraSize);
    }

    const int tbNum = (firstPkt->timebase_num > 0) ? firstPkt->timebase_num : 1;
    const int tbDen = (firstPkt->timebase_den > 0) ? firstPkt->timebase_den : 30;
    ctx->videoStream->time_base = AVRational{tbNum, tbDen};
    if (voi && voi->fps_num > 0 && voi->fps_den > 0) {
        ctx->videoStream->avg_frame_rate = AVRational{static_cast<int>(voi->fps_num), static_cast<int>(voi->fps_den)};
    } else {
        ctx->videoStream->avg_frame_rate = AVRational{tbDen, tbNum};
    }

    if (!(ctx->fmtCtx->oformat->flags & AVFMT_NOFILE)) {
        rc = avio_open(&ctx->fmtCtx->pb, pathUtf8.constData(), AVIO_FLAG_WRITE);
        if (rc < 0) {
            Log::error(kLogCategory, QStringLiteral("avio_open('%1') failed: %2").arg(ctx->path, avErrStr(rc)));
            obs_output_set_last_error(ctx->output, "Unable to open output file for writing.");
            freeFfmpegLocked(ctx);
            return false;
        }
    }

    AVDictionary *muxOpts = nullptr;
    if (ctx->formatName == QLatin1String("mp4")) {
        // Keep silent MP4 crash-safe with fragmented moof/mdat boxes.
        av_dict_set(&muxOpts, "movflags", "frag_keyframe+empty_moov+default_base_moof", 0);
    }
    rc = avformat_write_header(ctx->fmtCtx, &muxOpts);
    av_dict_free(&muxOpts);
    if (rc < 0) {
        Log::error(kLogCategory, QStringLiteral("avformat_write_header failed: %1").arg(avErrStr(rc)));
        obs_output_set_last_error(ctx->output, "Failed to write container header.");
        freeFfmpegLocked(ctx);
        QFile::remove(ctx->path);
        return false;
    }

    ctx->pkt = av_packet_alloc();
    if (!ctx->pkt) {
        obs_output_set_last_error(ctx->output, "Out of memory allocating packet.");
        freeFfmpegLocked(ctx);
        QFile::remove(ctx->path);
        return false;
    }

    ctx->headerWritten = true;
    Log::info(kLogCategory, QStringLiteral("Opened %1 (%2, %3x%4, extra=%5) -> %6")
                                .arg(ctx->formatName, QString::fromLatin1(codecName))
                                .arg(par->width)
                                .arg(par->height)
                                .arg(par->extradata_size)
                                .arg(ctx->path));
    return true;
}

void deactivate(EncodedMuxContext *ctx, int code)
{
    if (ctx->closed.exchange(true, std::memory_order_acq_rel)) {
        return;
    }
    ctx->active.store(false, std::memory_order_release);
    ctx->capturing.store(false, std::memory_order_release);

    bool ok = (code == 0);
    bool dropEmpty = false;
    QString pathCopy;
    uint64_t written = 0;

    {
        std::lock_guard<std::mutex> lock(ctx->mutex);
        written = ctx->packetsWritten;
        pathCopy = ctx->path;
        if (ctx->fmtCtx && ctx->headerWritten) {
            const int trc = av_write_trailer(ctx->fmtCtx);
            if (trc < 0) {
                Log::error(kLogCategory, QStringLiteral("av_write_trailer failed: %1").arg(avErrStr(trc)));
                ok = false;
            }
            if (ctx->fmtCtx->pb) {
                const int64_t pos = avio_tell(ctx->fmtCtx->pb);
                if (pos > 0) {
                    ctx->totalBytes.store(static_cast<uint64_t>(pos), std::memory_order_relaxed);
                }
            }
        }
        dropEmpty = (!ok && written == 0 && !pathCopy.isEmpty());
        freeFfmpegLocked(ctx);
    }

    if (dropEmpty) {
        QFile::remove(pathCopy);
    }
    Log::info(kLogCategory, QStringLiteral("Finalized silent %1 (%2 packet(s), %3 bytes, ok=%4)")
                                .arg(ctx->formatName)
                                .arg(written)
                                .arg(ctx->totalBytes.load(std::memory_order_relaxed))
                                .arg(ok));

    if (ok) {
        obs_output_end_data_capture(ctx->output);
    } else {
        obs_output_signal_stop(ctx->output, (code != 0) ? code : OBS_OUTPUT_ENCODE_ERROR);
    }
}

const char *emGetName(void * /*unused*/)
{
    return "Obscam Encoded Video Muxer";
}

void *emCreate(obs_data_t *settings, obs_output_t *output)
{
    auto *ctx = new EncodedMuxContext();
    ctx->output = output;
    const char *p = obs_data_get_string(settings, "path");
    ctx->path = p ? QString::fromUtf8(p) : QString();
    const QString ext = QFileInfo(ctx->path).suffix().toLower();
    if (ext == QLatin1String("mkv")) {
        ctx->formatName = QStringLiteral("matroska");
    } else if (ext == QLatin1String("mov")) {
        ctx->formatName = QStringLiteral("mov");
    } else {
        ctx->formatName = QStringLiteral("mp4");
    }
    return ctx;
}

void emDestroy(void *data)
{
    auto *ctx = static_cast<EncodedMuxContext *>(data);
    if (!ctx) {
        return;
    }
    if (ctx->stopThread.joinable()) {
        ctx->stopThread.join();
    }
    {
        std::lock_guard<std::mutex> lock(ctx->mutex);
        freeFfmpegLocked(ctx);
    }
    delete ctx;
}

bool emStart(void *data)
{
    auto *ctx = static_cast<EncodedMuxContext *>(data);
    if (!ctx || ctx->path.isEmpty()) {
        return false;
    }
    if (!obs_output_can_begin_data_capture(ctx->output, 0)) {
        return false;
    }
    if (!obs_output_initialize_encoders(ctx->output, 0)) {
        return false;
    }
    if (ctx->stopThread.joinable()) {
        ctx->stopThread.join();
    }
    ctx->closed.store(false, std::memory_order_release);
    ctx->stopping.store(false, std::memory_order_release);
    ctx->stopTsUsec.store(0, std::memory_order_release);
    ctx->totalBytes.store(0, std::memory_order_release);
    ctx->packetsWritten = 0;
    ctx->active.store(true, std::memory_order_release);
    ctx->capturing.store(true, std::memory_order_release);
    obs_output_begin_data_capture(ctx->output, 0);
    return true;
}

void emStop(void *data, uint64_t ts)
{
    auto *ctx = static_cast<EncodedMuxContext *>(data);
    if (!ctx) {
        return;
    }
    if (ctx->capturing.load(std::memory_order_acquire) || ts == 0) {
        ctx->stopTsUsec.store(static_cast<int64_t>(ts / 1000ULL), std::memory_order_release);
        ctx->stopping.store(true, std::memory_order_release);
        ctx->capturing.store(false, std::memory_order_release);
        if (ts == 0) {
            if (ctx->stopThread.joinable()) {
                ctx->stopThread.join();
            }
            ctx->stopThread = std::thread([ctx]() { deactivate(ctx, 0); });
        }
    }
}

void emEncodedPacket(void *data, encoder_packet *packet)
{
    auto *ctx = static_cast<EncodedMuxContext *>(data);
    if (!ctx || !ctx->active.load(std::memory_order_acquire)) {
        return;
    }
    if (!packet) {
        deactivate(ctx, OBS_OUTPUT_ENCODE_ERROR);
        return;
    }
    if (packet->type != OBS_ENCODER_VIDEO) {
        return;
    }
    if (ctx->stopping.load(std::memory_order_acquire)
        && packet->sys_dts_usec >= ctx->stopTsUsec.load(std::memory_order_acquire)) {
        deactivate(ctx, 0);
        return;
    }

    bool failed = false;
    {
        std::lock_guard<std::mutex> lock(ctx->mutex);
        if (!ctx->headerWritten) {
            if (!packet->keyframe) {
                return;
            }
            if (!openMuxerLocked(ctx, packet)) {
                failed = true;
            }
        }
        if (!failed && ctx->fmtCtx && ctx->videoStream && ctx->pkt) {
            if (!ctx->gotFirstPacket) {
                ctx->gotFirstPacket = true;
                ctx->firstDts = packet->dts;
            }
            int64_t dts = packet->dts - ctx->firstDts;
            int64_t pts = packet->pts - ctx->firstDts;
            if (ctx->lastDts != AV_NOPTS_VALUE && dts <= ctx->lastDts) {
                const int64_t delta = (ctx->lastDts + 1) - dts;
                dts += delta;
                pts += delta;
            }
            if (pts < dts) {
                pts = dts;
            }
            ctx->lastDts = dts;

            av_packet_unref(ctx->pkt);
            if (av_new_packet(ctx->pkt, static_cast<int>(packet->size)) < 0) {
                failed = true;
            } else {
                std::memcpy(ctx->pkt->data, packet->data, packet->size);
                ctx->pkt->stream_index = ctx->videoStream->index;
                ctx->pkt->dts = dts;
                ctx->pkt->pts = pts;
                ctx->pkt->flags = packet->keyframe ? AV_PKT_FLAG_KEY : 0;
                const AVRational srcTb{
                    (packet->timebase_num > 0) ? packet->timebase_num : 1,
                    (packet->timebase_den > 0) ? packet->timebase_den : 30,
                };
                av_packet_rescale_ts(ctx->pkt, srcTb, ctx->videoStream->time_base);

                const int wrc = av_interleaved_write_frame(ctx->fmtCtx, ctx->pkt);
                av_packet_unref(ctx->pkt);
                if (wrc < 0) {
                    Log::error(kLogCategory, QStringLiteral("av_interleaved_write_frame failed: %1").arg(avErrStr(wrc)));
                    failed = true;
                } else {
                    ++ctx->packetsWritten;
                    if (ctx->fmtCtx->pb && (ctx->packetsWritten % 15 == 1)) {
                        const int64_t pos = avio_tell(ctx->fmtCtx->pb);
                        if (pos > 0) {
                            ctx->totalBytes.store(static_cast<uint64_t>(pos), std::memory_order_relaxed);
                        }
                    }
                }
            }
        }
    }

    if (failed) {
        deactivate(ctx, OBS_OUTPUT_ERROR);
    }
}

uint64_t emGetTotalBytes(void *data)
{
    auto *ctx = static_cast<EncodedMuxContext *>(data);
    return ctx ? ctx->totalBytes.load(std::memory_order_relaxed) : 0;
}

} // namespace

void EncodedMuxOutput::registerOutput()
{
    obs_output_info info{};
    info.id = kOutputId;
    info.flags = OBS_OUTPUT_VIDEO | OBS_OUTPUT_ENCODED | OBS_OUTPUT_CAN_PAUSE;
    info.get_name = emGetName;
    info.create = emCreate;
    info.destroy = emDestroy;
    info.start = emStart;
    info.stop = emStop;
    info.encoded_packet = emEncodedPacket;
    info.get_total_bytes = emGetTotalBytes;
    obs_register_output(&info);
}

} // namespace obscam
