#include "obs/SidecarAudioWriter.h"

#include "core/Log.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <atomic>
#include <cstring>
#include <mutex>
#include <string>

#include <media-io/audio-io.h>
#include <obs.h>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/audio_fifo.h>
#include <libavutil/channel_layout.h>
#include <libavutil/error.h>
#include <libavutil/frame.h>
}

namespace obscam {
namespace {

constexpr const char *kLogCategory = "sidecar-audio";

QString avErrStr(int errnum)
{
    char buf[AV_ERROR_MAX_STRING_SIZE]{};
    av_strerror(errnum, buf, sizeof(buf));
    return QString::fromUtf8(buf);
}

QString uniquePath(const QDir &dir, const QString &stem, const QString &ext)
{
    QString candidate = dir.filePath(QStringLiteral("%1.%2").arg(stem, ext));
    if (!QFileInfo::exists(candidate)) {
        return QDir::toNativeSeparators(candidate);
    }
    for (int i = 2; i < 10000; ++i) {
        candidate = dir.filePath(QStringLiteral("%1_%2.%3").arg(stem).arg(i).arg(ext));
        if (!QFileInfo::exists(candidate)) {
            return QDir::toNativeSeparators(candidate);
        }
    }
    return QDir::toNativeSeparators(dir.filePath(QStringLiteral("%1_audio.%2").arg(stem, ext)));
}

} // namespace

struct SidecarAudioWriter::Track {
    size_t mixIndex = 0;
    QString path;
    bool isWav = true;
    int sampleRate = 48000;
    int channels = 2;
    int chunkSamples = 1024;
    int64_t nextPts = 0;
    bool headerWritten = false;
    bool connected = false;
    std::atomic<bool> active{false};
    std::atomic<bool> paused{false};
    std::mutex mutex;

    AVFormatContext *fmtCtx = nullptr;
    AVCodecContext *codecCtx = nullptr;
    AVStream *stream = nullptr;
    AVAudioFifo *fifo = nullptr;
    AVFrame *frame = nullptr;
    AVPacket *pkt = nullptr;

    void cleanupFfmpeg()
    {
        if (pkt) av_packet_free(&pkt);
        if (frame) av_frame_free(&frame);
        if (fifo) {
            av_audio_fifo_free(fifo);
            fifo = nullptr;
        }
        if (codecCtx) avcodec_free_context(&codecCtx);
        if (fmtCtx) {
            if (!(fmtCtx->oformat->flags & AVFMT_NOFILE) && fmtCtx->pb) {
                avio_closep(&fmtCtx->pb);
            }
            avformat_free_context(fmtCtx);
            fmtCtx = nullptr;
        }
        stream = nullptr;
        headerWritten = false;
        nextPts = 0;
    }

    bool drainPackets()
    {
        while (true) {
            const int rc = avcodec_receive_packet(codecCtx, pkt);
            if (rc == AVERROR(EAGAIN) || rc == AVERROR_EOF) {
                return true;
            }
            if (rc < 0) {
                Log::warning(kLogCategory, QStringLiteral("avcodec_receive_packet failed: %1").arg(avErrStr(rc)));
                return false;
            }
            pkt->stream_index = stream->index;
            av_packet_rescale_ts(pkt, codecCtx->time_base, stream->time_base);
            const int wrc = av_interleaved_write_frame(fmtCtx, pkt);
            av_packet_unref(pkt);
            if (wrc < 0) {
                Log::warning(kLogCategory, QStringLiteral("av_interleaved_write_frame failed: %1").arg(avErrStr(wrc)));
                return false;
            }
        }
    }

    bool encodeChunks(bool flushPartial)
    {
        while (fifo) {
            const int avail = av_audio_fifo_size(fifo);
            if (avail <= 0) break;
            if (!flushPartial && avail < chunkSamples) break;
            const int count = (avail >= chunkSamples) ? chunkSamples : avail;

            av_frame_unref(frame);
            frame->nb_samples = count;
            frame->format = codecCtx->sample_fmt;
            frame->sample_rate = codecCtx->sample_rate;
            av_channel_layout_copy(&frame->ch_layout, &codecCtx->ch_layout);
            if (av_frame_get_buffer(frame, 0) < 0) return false;
            if (av_audio_fifo_read(fifo, reinterpret_cast<void **>(frame->data), count) < count) return false;

            frame->pts = nextPts;
            nextPts += count;

            if (avcodec_send_frame(codecCtx, frame) < 0) return false;
            if (!drainPackets()) return false;
        }
        return true;
    }

    bool open(const QString &outPath, bool wav, int sr, int ch, int mp3Kbps, QString *errOut)
    {
        path = outPath;
        isWav = wav;
        sampleRate = (sr >= 8000 && sr <= 192000) ? sr : 48000;
        channels = (ch == 1) ? 1 : 2;
        const std::string utf8 = outPath.toUtf8().toStdString();
        const char *muxName = wav ? "wav" : "mp3";
        const char *codecName = wav ? "pcm_s16le" : "libmp3lame";

        auto fail = [&](const QString &msg) -> bool {
            if (errOut) *errOut = msg;
            Log::warning(kLogCategory, msg);
            cleanupFfmpeg();
            return false;
        };

        int rc = avformat_alloc_output_context2(&fmtCtx, nullptr, muxName, utf8.c_str());
        if (rc < 0 || !fmtCtx) {
            return fail(QStringLiteral("Sidecar alloc_output_context2(%1) failed: %2").arg(QString::fromLatin1(muxName), avErrStr(rc)));
        }
        const AVCodec *codec = avcodec_find_encoder_by_name(codecName);
        if (!codec) {
            return fail(QStringLiteral("Sidecar encoder '%1' not found.").arg(QString::fromLatin1(codecName)));
        }
        stream = avformat_new_stream(fmtCtx, codec);
        codecCtx = avcodec_alloc_context3(codec);
        if (!stream || !codecCtx) {
            return fail(QStringLiteral("Failed to allocate sidecar stream/codec context."));
        }

        codecCtx->sample_rate = sampleRate;
        av_channel_layout_default(&codecCtx->ch_layout, channels);
        codecCtx->sample_fmt = wav ? AV_SAMPLE_FMT_S16 : AV_SAMPLE_FMT_FLTP;
        codecCtx->time_base = AVRational{1, sampleRate};
        if (!wav) {
            const int br = (mp3Kbps >= 64 && mp3Kbps <= 320) ? mp3Kbps : 192;
            codecCtx->bit_rate = static_cast<int64_t>(br) * 1000;
        }
        if (fmtCtx->oformat->flags & AVFMT_GLOBALHEADER) {
            codecCtx->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
        }

        rc = avcodec_open2(codecCtx, codec, nullptr);
        if (rc < 0) {
            return fail(QStringLiteral("Sidecar avcodec_open2(%1) failed: %2").arg(QString::fromLatin1(codecName), avErrStr(rc)));
        }
        stream->time_base = codecCtx->time_base;
        rc = avcodec_parameters_from_context(stream->codecpar, codecCtx);
        if (rc < 0) {
            return fail(QStringLiteral("Sidecar avcodec_parameters_from_context failed: %1").arg(avErrStr(rc)));
        }
        if (!(fmtCtx->oformat->flags & AVFMT_NOFILE)) {
            rc = avio_open(&fmtCtx->pb, utf8.c_str(), AVIO_FLAG_WRITE);
            if (rc < 0) {
                return fail(QStringLiteral("Sidecar avio_open('%1') failed: %2").arg(outPath, avErrStr(rc)));
            }
        }
        rc = avformat_write_header(fmtCtx, nullptr);
        if (rc < 0) {
            return fail(QStringLiteral("Sidecar avformat_write_header failed: %1").arg(avErrStr(rc)));
        }
        headerWritten = true;
        chunkSamples = (codecCtx->frame_size > 0) ? codecCtx->frame_size : 1024;
        fifo = av_audio_fifo_alloc(codecCtx->sample_fmt, channels, chunkSamples * 8);
        frame = av_frame_alloc();
        pkt = av_packet_alloc();
        if (!fifo || !frame || !pkt) {
            return fail(QStringLiteral("Failed to allocate sidecar FFmpeg buffers."));
        }
        return true;
    }

    void finalize()
    {
        std::lock_guard<std::mutex> lock(mutex);
        if (fmtCtx && codecCtx && fifo && frame && pkt) {
            if (encodeChunks(true)) {
                const int rc = avcodec_send_frame(codecCtx, nullptr);
                if (rc >= 0 || rc == AVERROR_EOF) {
                    drainPackets();
                }
            }
            if (headerWritten) {
                av_write_trailer(fmtCtx);
            }
        }
        cleanupFfmpeg();
    }
};

SidecarAudioWriter::SidecarAudioWriter() = default;

SidecarAudioWriter::~SidecarAudioWriter()
{
    stop(false);
}

void SidecarAudioWriter::rawAudioCallback(void *param, size_t /*mixIdx*/, struct audio_data *data)
{
    auto *t = static_cast<Track *>(param);
    if (!t || !data || data->frames == 0) {
        return;
    }
    if (!t->active.load(std::memory_order_acquire) || t->paused.load(std::memory_order_acquire)) {
        return;
    }
    std::lock_guard<std::mutex> lock(t->mutex);
    if (!t->fifo || !t->active.load(std::memory_order_relaxed)) {
        return;
    }
    const int needed = av_audio_fifo_size(t->fifo) + static_cast<int>(data->frames);
    if (av_audio_fifo_realloc(t->fifo, needed) < 0) {
        return;
    }
    void *planes[MAX_AV_PLANES]{};
    const int planeCount = t->isWav ? 1 : t->channels;
    for (int i = 0; i < planeCount; ++i) {
        planes[i] = data->data[i];
        if (!planes[i]) return;
    }
    if (av_audio_fifo_write(t->fifo, planes, static_cast<int>(data->frames)) < 0) {
        return;
    }
    t->encodeChunks(false);
}

bool SidecarAudioWriter::start(const QString &mainVideoPath,
                               const QString &format,
                               bool mixTwoSounds,
                               uint32_t mixerMask,
                               int sampleRate,
                               int channels,
                               int mp3BitrateKbps,
                               QString *errorOut)
{
    stop(false);
    if (!obs_initialized() || mixerMask == 0 || mainVideoPath.isEmpty()) {
        return false;
    }
    audio_t *audio = obs_get_audio();
    if (!audio) {
        if (errorOut) *errorOut = QStringLiteral("OBS audio output is unavailable.");
        return false;
    }

    const bool wav = (format.compare(QStringLiteral("MP3"), Qt::CaseInsensitive) != 0);
    const QString ext = wav ? QStringLiteral("wav") : QStringLiteral("mp3");
    const QFileInfo fi(mainVideoPath);
    const QDir dir = fi.dir();
    const QString stem = fi.completeBaseName();

    struct Spec { size_t mixIdx; QString suffix; };
    std::vector<Spec> specs;
    if (mixTwoSounds) {
        if (mixerMask & 0x1u) {
            specs.push_back({0, QString()});
        }
    } else {
        if (mixerMask & 0x1u) specs.push_back({0, QStringLiteral("_speaker")});
        if (mixerMask & 0x2u) specs.push_back({1, QStringLiteral("_mic")});
        if (mixerMask & 0x4u) specs.push_back({2, QStringLiteral("_secondary")});
    }
    if (specs.empty()) {
        return false;
    }

    const int ch = (channels == 1) ? 1 : 2;
    const int sr = (sampleRate >= 8000 && sampleRate <= 192000) ? sampleRate : 48000;
    bool anyStarted = false;
    for (const Spec &sp : specs) {
        auto tr = std::make_unique<Track>();
        tr->mixIndex = sp.mixIdx;
        const QString outPath = uniquePath(dir, stem + sp.suffix, ext);
        QString err;
        if (!tr->open(outPath, wav, sr, ch, mp3BitrateKbps, &err)) {
            if (errorOut && errorOut->isEmpty()) *errorOut = err;
            continue;
        }
        audio_convert_info aci{};
        aci.samples_per_sec = static_cast<uint32_t>(sr);
        aci.format = wav ? AUDIO_FORMAT_16BIT : AUDIO_FORMAT_FLOAT_PLANAR;
        aci.speakers = (ch == 1) ? SPEAKERS_MONO : SPEAKERS_STEREO;
        tr->active.store(true, std::memory_order_release);
        if (!audio_output_connect(audio, sp.mixIdx, &aci, rawAudioCallback, tr.get())) {
            tr->active.store(false, std::memory_order_release);
            tr->finalize();
            QFile::remove(outPath);
            Log::warning(kLogCategory, QStringLiteral("audio_output_connect failed for mix %1").arg(sp.mixIdx));
            continue;
        }
        tr->connected = true;
        Log::info(kLogCategory, QStringLiteral("Started sidecar track (mix %1) -> %2").arg(sp.mixIdx).arg(outPath));
        m_tracks.push_back(std::move(tr));
        anyStarted = true;
    }
    return anyStarted;
}

void SidecarAudioWriter::setPaused(bool paused)
{
    for (auto &tr : m_tracks) {
        if (tr) {
            tr->paused.store(paused, std::memory_order_release);
        }
    }
}

void SidecarAudioWriter::stop(bool deleteFiles)
{
    if (m_tracks.empty()) {
        return;
    }
    audio_t *audio = obs_initialized() ? obs_get_audio() : nullptr;
    for (auto &tr : m_tracks) {
        if (!tr) continue;
        tr->active.store(false, std::memory_order_release);
        if (tr->connected && audio) {
            audio_output_disconnect(audio, tr->mixIndex, rawAudioCallback, tr.get());
            tr->connected = false;
        }
        tr->finalize();
        if (deleteFiles) {
            if (!tr->path.isEmpty() && QFileInfo::exists(tr->path)) {
                QFile::remove(tr->path);
            }
        } else {
            const QFileInfo fi(tr->path);
            Log::info(kLogCategory, QStringLiteral("Saved sidecar track: %1 (%2 bytes)").arg(tr->path).arg(fi.size()));
        }
    }
    m_tracks.clear();
}

QStringList SidecarAudioWriter::outputPaths() const
{
    QStringList out;
    for (const auto &tr : m_tracks) {
        if (tr) out.push_back(tr->path);
    }
    return out;
}

} // namespace obscam
