#include "obs/AudioOnlyOutput.h"

#include "core/Log.h"

#include <QHash>
#include <QString>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/audio_fifo.h>
#include <libavutil/channel_layout.h>
#include <libavutil/error.h>
#include <libavutil/frame.h>
#include <libavutil/opt.h>
}

namespace obscam {
namespace {

constexpr const char *kLogCategory = "audio-output";

struct AudioOutputContext {
    obs_output_t *output = nullptr;

    std::mutex mutex;
    std::atomic<bool> active{false};
    std::atomic<bool> stopping{false};
    std::atomic<bool> paused{false};
    std::atomic<uint64_t> totalBytes{0};
    std::thread stopThread;

    AVFormatContext *fmtCtx = nullptr;
    AVCodecContext *codecCtx = nullptr;
    AVStream *stream = nullptr;
    AVAudioFifo *fifo = nullptr;
    AVFrame *frame = nullptr;
    AVPacket *pkt = nullptr;
    int chunkSamples = 1024;
    int sampleRate = 48000;
    int channels = 2;
    int64_t nextPts = 0;
    bool headerWritten = false;
    bool isWav = false;
};

std::mutex g_registryMutex;
QHash<obs_output_t *, AudioOutputContext *> g_registry;

QString avErrStr(int errnum)
{
    char buf[AV_ERROR_MAX_STRING_SIZE]{};
    av_strerror(errnum, buf, sizeof(buf));
    return QString::fromUtf8(buf);
}

void cleanupFfmpeg(AudioOutputContext *ctx)
{
    if (ctx->pkt) {
        av_packet_free(&ctx->pkt);
    }
    if (ctx->frame) {
        av_frame_free(&ctx->frame);
    }
    if (ctx->fifo) {
        av_audio_fifo_free(ctx->fifo);
        ctx->fifo = nullptr;
    }
    if (ctx->codecCtx) {
        avcodec_free_context(&ctx->codecCtx);
    }
    if (ctx->fmtCtx) {
        if (!(ctx->fmtCtx->oformat->flags & AVFMT_NOFILE) && ctx->fmtCtx->pb) {
            avio_closep(&ctx->fmtCtx->pb);
        }
        avformat_free_context(ctx->fmtCtx);
        ctx->fmtCtx = nullptr;
    }
    ctx->stream = nullptr;
    ctx->headerWritten = false;
    ctx->nextPts = 0;
}

bool drainEncodedPackets(AudioOutputContext *ctx)
{
    while (true) {
        const int rc = avcodec_receive_packet(ctx->codecCtx, ctx->pkt);
        if (rc == AVERROR(EAGAIN) || rc == AVERROR_EOF) {
            return true;
        }
        if (rc < 0) {
            Log::error(kLogCategory, QStringLiteral("avcodec_receive_packet failed: %1").arg(avErrStr(rc)));
            return false;
        }
        ctx->pkt->stream_index = ctx->stream->index;
        av_packet_rescale_ts(ctx->pkt, ctx->codecCtx->time_base, ctx->stream->time_base);
        const int pktSize = ctx->pkt->size;
        const int wrc = av_interleaved_write_frame(ctx->fmtCtx, ctx->pkt);
        av_packet_unref(ctx->pkt);
        if (wrc < 0) {
            Log::error(kLogCategory, QStringLiteral("av_interleaved_write_frame failed: %1").arg(avErrStr(wrc)));
            return false;
        }
        if (pktSize > 0) {
            ctx->totalBytes.fetch_add(static_cast<uint64_t>(pktSize), std::memory_order_relaxed);
        }
    }
}

bool encodeFifoChunks(AudioOutputContext *ctx, bool flushPartial)
{
    while (ctx->fifo) {
        const int avail = av_audio_fifo_size(ctx->fifo);
        if (avail <= 0) {
            break;
        }
        if (!flushPartial && avail < ctx->chunkSamples) {
            break;
        }
        const int count = (avail >= ctx->chunkSamples) ? ctx->chunkSamples : avail;

        av_frame_unref(ctx->frame);
        ctx->frame->nb_samples = count;
        ctx->frame->format = ctx->codecCtx->sample_fmt;
        ctx->frame->sample_rate = ctx->codecCtx->sample_rate;
        av_channel_layout_copy(&ctx->frame->ch_layout, &ctx->codecCtx->ch_layout);

        int rc = av_frame_get_buffer(ctx->frame, 0);
        if (rc < 0) {
            Log::error(kLogCategory, QStringLiteral("av_frame_get_buffer failed: %1").arg(avErrStr(rc)));
            return false;
        }

        const int read = av_audio_fifo_read(ctx->fifo, reinterpret_cast<void **>(ctx->frame->data), count);
        if (read < count) {
            Log::error(kLogCategory, QStringLiteral("av_audio_fifo_read short read (%1 < %2)").arg(read).arg(count));
            return false;
        }

        ctx->frame->pts = ctx->nextPts;
        ctx->nextPts += count;

        rc = avcodec_send_frame(ctx->codecCtx, ctx->frame);
        if (rc < 0) {
            Log::error(kLogCategory, QStringLiteral("avcodec_send_frame failed: %1").arg(avErrStr(rc)));
            return false;
        }
        if (!drainEncodedPackets(ctx)) {
            return false;
        }
    }
    return true;
}

const char *aoGetName(void * /*typeData*/)
{
    return "Obscam Audio-Only Output";
}

void *aoCreate(obs_data_t * /*settings*/, obs_output_t *output)
{
    auto *ctx = new AudioOutputContext();
    ctx->output = output;
    {
        std::lock_guard<std::mutex> lock(g_registryMutex);
        g_registry.insert(output, ctx);
    }
    return ctx;
}

void aoDestroy(void *data)
{
    auto *ctx = static_cast<AudioOutputContext *>(data);
    if (!ctx) {
        return;
    }
    {
        std::lock_guard<std::mutex> lock(g_registryMutex);
        g_registry.remove(ctx->output);
    }
    if (ctx->stopThread.joinable()) {
        ctx->stopThread.join();
    }
    {
        std::lock_guard<std::mutex> lock(ctx->mutex);
        cleanupFfmpeg(ctx);
    }
    delete ctx;
}

bool aoStart(void *data)
{
    auto *ctx = static_cast<AudioOutputContext *>(data);
    if (!ctx || !obs_output_can_begin_data_capture(ctx->output, 0)) {
        return false;
    }

    if (ctx->stopThread.joinable()) {
        ctx->stopThread.join();
    }

    obs_data_t *settings = obs_output_get_settings(ctx->output);
    const std::string path = obs_data_get_string(settings, "path");
    const std::string format = obs_data_get_string(settings, "format");
    const int bitrateKbps = static_cast<int>(obs_data_get_int(settings, "bitrate"));
    const int sampleRate = static_cast<int>(obs_data_get_int(settings, "sample_rate"));
    const int channels = static_cast<int>(obs_data_get_int(settings, "channels"));
    obs_data_release(settings);

    if (path.empty()) {
        obs_output_set_last_error(ctx->output, "Empty audio output path.");
        return false;
    }

    std::lock_guard<std::mutex> lock(ctx->mutex);
    cleanupFfmpeg(ctx);

    ctx->isWav = (format == "wav");
    ctx->sampleRate = (sampleRate > 0) ? sampleRate : 48000;
    ctx->channels = (channels == 1) ? 1 : 2;
    ctx->totalBytes.store(0, std::memory_order_relaxed);
    ctx->paused.store(false, std::memory_order_relaxed);
    ctx->stopping.store(false, std::memory_order_relaxed);

    const char *muxName = ctx->isWav ? "wav" : "mp3";
    const char *codecName = ctx->isWav ? "pcm_s16le" : "libmp3lame";

    auto fail = [&](const QString &msg) -> bool {
        Log::error(kLogCategory, msg);
        obs_output_set_last_error(ctx->output, msg.toUtf8().constData());
        cleanupFfmpeg(ctx);
        return false;
    };

    int rc = avformat_alloc_output_context2(&ctx->fmtCtx, nullptr, muxName, path.c_str());
    if (rc < 0 || !ctx->fmtCtx) {
        return fail(QStringLiteral("avformat_alloc_output_context2(%1) failed: %2").arg(QString::fromLatin1(muxName), avErrStr(rc)));
    }

    const AVCodec *codec = avcodec_find_encoder_by_name(codecName);
    if (!codec) {
        return fail(QStringLiteral("Audio encoder '%1' not found.").arg(QString::fromLatin1(codecName)));
    }

    ctx->stream = avformat_new_stream(ctx->fmtCtx, codec);
    if (!ctx->stream) {
        return fail(QStringLiteral("Failed to create audio output stream."));
    }

    ctx->codecCtx = avcodec_alloc_context3(codec);
    if (!ctx->codecCtx) {
        return fail(QStringLiteral("Failed to allocate audio codec context."));
    }

    ctx->codecCtx->sample_rate = ctx->sampleRate;
    av_channel_layout_default(&ctx->codecCtx->ch_layout, ctx->channels);
    ctx->codecCtx->sample_fmt = ctx->isWav ? AV_SAMPLE_FMT_S16 : AV_SAMPLE_FMT_FLTP;
    ctx->codecCtx->time_base = AVRational{1, ctx->sampleRate};
    if (!ctx->isWav) {
        const int br = (bitrateKbps >= 64 && bitrateKbps <= 320) ? bitrateKbps : 192;
        ctx->codecCtx->bit_rate = static_cast<int64_t>(br) * 1000;
    }
    if (ctx->fmtCtx->oformat->flags & AVFMT_GLOBALHEADER) {
        ctx->codecCtx->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
    }

    rc = avcodec_open2(ctx->codecCtx, codec, nullptr);
    if (rc < 0) {
        return fail(QStringLiteral("avcodec_open2(%1) failed: %2").arg(QString::fromLatin1(codecName), avErrStr(rc)));
    }

    ctx->stream->time_base = ctx->codecCtx->time_base;
    rc = avcodec_parameters_from_context(ctx->stream->codecpar, ctx->codecCtx);
    if (rc < 0) {
        return fail(QStringLiteral("avcodec_parameters_from_context failed: %1").arg(avErrStr(rc)));
    }

    if (!(ctx->fmtCtx->oformat->flags & AVFMT_NOFILE)) {
        rc = avio_open(&ctx->fmtCtx->pb, path.c_str(), AVIO_FLAG_WRITE);
        if (rc < 0) {
            return fail(QStringLiteral("avio_open('%1') failed: %2").arg(QString::fromUtf8(path.c_str()), avErrStr(rc)));
        }
    }

    rc = avformat_write_header(ctx->fmtCtx, nullptr);
    if (rc < 0) {
        return fail(QStringLiteral("avformat_write_header failed: %1").arg(avErrStr(rc)));
    }
    ctx->headerWritten = true;

    ctx->chunkSamples = (ctx->codecCtx->frame_size > 0) ? ctx->codecCtx->frame_size : 1024;
    ctx->fifo = av_audio_fifo_alloc(ctx->codecCtx->sample_fmt, ctx->channels, ctx->chunkSamples * 8);
    ctx->frame = av_frame_alloc();
    ctx->pkt = av_packet_alloc();
    if (!ctx->fifo || !ctx->frame || !ctx->pkt) {
        return fail(QStringLiteral("Failed to allocate FFmpeg audio FIFO/frame/packet."));
    }

    audio_convert_info aci{};
    aci.samples_per_sec = static_cast<uint32_t>(ctx->sampleRate);
    aci.format = ctx->isWav ? AUDIO_FORMAT_16BIT : AUDIO_FORMAT_FLOAT_PLANAR;
    aci.speakers = (ctx->channels == 1) ? SPEAKERS_MONO : SPEAKERS_STEREO;
    obs_output_set_audio_conversion(ctx->output, &aci);

    ctx->active.store(true, std::memory_order_release);
    obs_output_begin_data_capture(ctx->output, 0);
    return true;
}

void aoStop(void *data, uint64_t /*ts*/)
{
    auto *ctx = static_cast<AudioOutputContext *>(data);
    if (!ctx) {
        return;
    }
    if (ctx->stopping.exchange(true, std::memory_order_acq_rel)) {
        return;
    }
    ctx->active.store(false, std::memory_order_release);
    ctx->paused.store(false, std::memory_order_release);

    if (ctx->stopThread.joinable()) {
        ctx->stopThread.join();
    }
    ctx->stopThread = std::thread([ctx]() {
        bool ok = true;
        {
            std::lock_guard<std::mutex> lock(ctx->mutex);
            if (ctx->fmtCtx && ctx->codecCtx && ctx->fifo && ctx->frame && ctx->pkt) {
                ok = encodeFifoChunks(ctx, true);
                if (ok) {
                    const int rc = avcodec_send_frame(ctx->codecCtx, nullptr);
                    if (rc >= 0 || rc == AVERROR_EOF) {
                        ok = drainEncodedPackets(ctx);
                    }
                }
                if (ctx->headerWritten) {
                    if (const int trc = av_write_trailer(ctx->fmtCtx); trc < 0) {
                        Log::warning(kLogCategory, QStringLiteral("av_write_trailer warning: %1").arg(avErrStr(trc)));
                    }
                }
                if (ctx->fmtCtx->pb) {
                    const int64_t pos = avio_tell(ctx->fmtCtx->pb);
                    if (pos > 0) {
                        ctx->totalBytes.store(static_cast<uint64_t>(pos), std::memory_order_relaxed);
                    }
                }
            }
            cleanupFfmpeg(ctx);
        }
        if (ok) {
            obs_output_end_data_capture(ctx->output);
        } else {
            obs_output_signal_stop(ctx->output, OBS_OUTPUT_ENCODE_ERROR);
        }
    });
}

void aoRawAudio(void *data, struct audio_data *frames)
{
    auto *ctx = static_cast<AudioOutputContext *>(data);
    if (!ctx || !frames || frames->frames == 0) {
        return;
    }
    if (!ctx->active.load(std::memory_order_acquire) || ctx->stopping.load(std::memory_order_acquire)
        || ctx->paused.load(std::memory_order_acquire)) {
        return;
    }

    std::lock_guard<std::mutex> lock(ctx->mutex);
    if (!ctx->fifo || ctx->stopping.load(std::memory_order_relaxed) || !ctx->active.load(std::memory_order_relaxed)) {
        return;
    }

    const int newSize = av_audio_fifo_size(ctx->fifo) + static_cast<int>(frames->frames);
    if (av_audio_fifo_realloc(ctx->fifo, newSize) < 0) {
        Log::error(kLogCategory, QStringLiteral("av_audio_fifo_realloc(%1) failed").arg(newSize));
        return;
    }

    void *planes[MAX_AV_PLANES]{};
    const int planeCount = ctx->isWav ? 1 : ctx->channels;
    for (int i = 0; i < planeCount; ++i) {
        planes[i] = frames->data[i];
        if (!planes[i]) {
            return;
        }
    }
    if (av_audio_fifo_write(ctx->fifo, planes, static_cast<int>(frames->frames)) < 0) {
        Log::error(kLogCategory, QStringLiteral("av_audio_fifo_write failed"));
        return;
    }
    encodeFifoChunks(ctx, false);
}

uint64_t aoTotalBytes(void *data)
{
    auto *ctx = static_cast<AudioOutputContext *>(data);
    return ctx ? ctx->totalBytes.load(std::memory_order_relaxed) : 0;
}

} // namespace

void AudioOnlyOutput::registerOutput()
{
    obs_output_info info{};
    info.id = kOutputId;
    info.flags = OBS_OUTPUT_AUDIO;
    info.get_name = aoGetName;
    info.create = aoCreate;
    info.destroy = aoDestroy;
    info.start = aoStart;
    info.stop = aoStop;
    info.raw_audio = aoRawAudio;
    info.get_total_bytes = aoTotalBytes;
    obs_register_output_s(&info, sizeof(info));
}

bool AudioOnlyOutput::setPaused(obs_output_t *output, bool paused)
{
    if (!output) {
        return false;
    }
    bool changed = false;
    {
        std::lock_guard<std::mutex> lock(g_registryMutex);
        AudioOutputContext *ctx = g_registry.value(output, nullptr);
        if (!ctx || !ctx->active.load(std::memory_order_acquire) || ctx->stopping.load(std::memory_order_acquire)) {
            return false;
        }
        const bool prev = ctx->paused.exchange(paused, std::memory_order_acq_rel);
        changed = (prev != paused);
    }
    if (changed) {
        if (signal_handler_t *sh = obs_output_get_signal_handler(output)) {
            calldata_t cd{};
            calldata_init(&cd);
            calldata_set_ptr(&cd, "output", output);
            signal_handler_signal(sh, paused ? "pause" : "unpause", &cd);
            calldata_free(&cd);
        }
    }
    return true;
}

} // namespace obscam
