#include "media/MediaExporter.h"

#include "core/Log.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QVector>
#include <QtGlobal>
#include <algorithm>
#include <cmath>
#include <cstring>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/audio_fifo.h>
#include <libavutil/avutil.h>
#include <libavutil/channel_layout.h>
#include <libavutil/dict.h>
#include <libavutil/error.h>
#include <libavutil/imgutils.h>
#include <libavutil/opt.h>
#include <libswresample/swresample.h>
#include <libswscale/swscale.h>
}

namespace obscam::media {
namespace {

constexpr const char *kLogCategory = "media-exporter";

bool isCancelled(const std::atomic<bool> *flag)
{
    return flag && flag->load(std::memory_order_relaxed);
}

QString avErrStr(int err)
{
    char buf[AV_ERROR_MAX_STRING_SIZE]{};
    av_strerror(err, buf, sizeof(buf));
    return QString::fromUtf8(buf);
}

QString muxerNameForExt(const QString &ext)
{
    const QString e = ext.toLower();
    if (e == QLatin1String("avi")) return QStringLiteral("avi");
    if (e == QLatin1String("mov")) return QStringLiteral("mov");
    if (e == QLatin1String("mkv")) return QStringLiteral("matroska");
    if (e == QLatin1String("wav")) return QStringLiteral("wav");
    if (e == QLatin1String("mp3")) return QStringLiteral("mp3");
    return QStringLiteral("mp4");
}

bool drainEncoder(AVCodecContext *enc,
                  AVStream *outStream,
                  AVFormatContext *outFmt,
                  AVPacket *pkt,
                  qint64 &lastPts,
                  qint64 &packetsWritten,
                  QString *errOut)
{
    while (true) {
        const int r = avcodec_receive_packet(enc, pkt);
        if (r == AVERROR(EAGAIN) || r == AVERROR_EOF) {
            return true;
        }
        if (r < 0) {
            if (errOut) *errOut = avErrStr(r);
            return false;
        }
        if (pkt->pts == AV_NOPTS_VALUE) {
            pkt->pts = (lastPts == AV_NOPTS_VALUE) ? 0 : (lastPts + 1);
        }
        if (lastPts != AV_NOPTS_VALUE && pkt->pts <= lastPts) {
            pkt->pts = lastPts + 1;
        }
        if (pkt->dts == AV_NOPTS_VALUE || pkt->dts > pkt->pts) {
            pkt->dts = pkt->pts;
        }
        lastPts = pkt->pts;
        pkt->stream_index = outStream->index;
        av_packet_rescale_ts(pkt, enc->time_base, outStream->time_base);
        const int w = av_interleaved_write_frame(outFmt, pkt);
        av_packet_unref(pkt);
        if (w < 0) {
            if (errOut) *errOut = avErrStr(w);
            return false;
        }
        ++packetsWritten;
    }
}

void fillBlackYuv420(AVFrame *frame)
{
    if (!frame || frame->format != AV_PIX_FMT_YUV420P) {
        return;
    }
    for (int y = 0; y < frame->height; ++y) {
        std::memset(frame->data[0] + y * frame->linesize[0], 0, static_cast<size_t>(frame->width));
    }
    const int cw = frame->width / 2;
    const int ch = frame->height / 2;
    for (int y = 0; y < ch; ++y) {
        std::memset(frame->data[1] + y * frame->linesize[1], 128, static_cast<size_t>(cw));
        std::memset(frame->data[2] + y * frame->linesize[2], 128, static_cast<size_t>(cw));
    }
}

bool probeHwEncoder(const char *name)
{
    const AVCodec *enc = avcodec_find_encoder_by_name(name);
    if (!enc) {
        return false;
    }
    AVCodecContext *ctx = avcodec_alloc_context3(enc);
    if (!ctx) {
        return false;
    }
    ctx->width = 256;
    ctx->height = 256;
    ctx->time_base = AVRational{1, 30};
    ctx->framerate = AVRational{30, 1};
    ctx->pix_fmt = AV_PIX_FMT_YUV420P;
    const bool ok = (avcodec_open2(ctx, enc, nullptr) == 0);
    avcodec_free_context(&ctx);
    return ok;
}

ExportResult exportClipLossless(AVFormatContext *inFmt,
                                AVFormatContext *outFmt,
                                const QString &muxer,
                                const QString &outPath,
                                int inVideoIdx,
                                bool audioOnlyOut,
                                double baseStartSec,
                                double startSec,
                                double endSec,
                                const std::atomic<bool> *cancelFlag,
                                const MediaExporter::ProgressCallback &onProgress,
                                bool *outRemoveFile)
{
    ExportResult res;
    res.outputPath = outPath;
    res.encoderUsed = QStringLiteral("copy");
    *outRemoveFile = false;

    QVector<int> streamMap(static_cast<int>(inFmt->nb_streams), -1);
    int mappedAudioCount = 0;
    for (unsigned i = 0; i < inFmt->nb_streams; ++i) {
        const AVStream *ist = inFmt->streams[i];
        if (!ist || !ist->codecpar) {
            continue;
        }
        const bool keepVideo = (!audioOnlyOut && static_cast<int>(i) == inVideoIdx);
        const bool keepAudio = (ist->codecpar->codec_type == AVMEDIA_TYPE_AUDIO);
        if (!keepVideo && !keepAudio) {
            continue;
        }
        AVStream *ost = avformat_new_stream(outFmt, nullptr);
        if (!ost || avcodec_parameters_copy(ost->codecpar, ist->codecpar) < 0) {
            res.error = QCoreApplication::translate("Obscam", "Failed to create output stream for lossless export.");
            return res;
        }
        if (ost->codecpar->codec_tag != 0 && outFmt->oformat->codec_tag
            && av_codec_get_id(outFmt->oformat->codec_tag, ost->codecpar->codec_tag) != ost->codecpar->codec_id) {
            ost->codecpar->codec_tag = 0;
        } else if (ost->codecpar->codec_id != AV_CODEC_ID_RAWVIDEO) {
            ost->codecpar->codec_tag = 0;
        }
        ost->time_base = ist->time_base;
        if (keepVideo) {
            if (ist->avg_frame_rate.num > 0 && ist->avg_frame_rate.den > 0) {
                ost->avg_frame_rate = ist->avg_frame_rate;
            }
            if (ist->r_frame_rate.num > 0 && ist->r_frame_rate.den > 0) {
                ost->r_frame_rate = ist->r_frame_rate;
            }
        } else {
            ++mappedAudioCount;
        }
        streamMap[static_cast<int>(i)] = ost->index;
    }

    if (outFmt->nb_streams == 0) {
        res.error = QCoreApplication::translate("Obscam", "The input file contains no exportable video or audio streams.");
        return res;
    }

    const QByteArray outUtf8 = outPath.toUtf8();
    if (!(outFmt->oformat->flags & AVFMT_NOFILE)) {
        const int orc = avio_open(&outFmt->pb, outUtf8.constData(), AVIO_FLAG_WRITE);
        if (orc < 0) {
            res.error = QCoreApplication::translate("Obscam", "Unable to create output file (%1).").arg(avErrStr(orc));
            return res;
        }
    }

    AVDictionary *muxOpts = nullptr;
    if (muxer == QLatin1String("mp4") || muxer == QLatin1String("mov")) {
        av_dict_set(&muxOpts, "movflags", "+faststart", 0);
    }
    int rc = avformat_write_header(outFmt, &muxOpts);
    av_dict_free(&muxOpts);
    if (rc < 0) {
        res.error = QCoreApplication::translate("Obscam", "Unable to write output header (%1).").arg(avErrStr(rc));
        *outRemoveFile = true;
        return res;
    }

    const double targetStartAbs = baseStartSec + startSec;
    const double targetEndAbs = baseStartSec + endSec;
    const double spanSec = qMax(0.02, endSec - startSec);

    if (startSec > 0.001) {
        int seekIdx = (inVideoIdx >= 0) ? inVideoIdx : -1;
        if (seekIdx >= 0) {
            const AVStream *sst = inFmt->streams[seekIdx];
            const int64_t seekTs = av_rescale_q(static_cast<int64_t>(std::llround(targetStartAbs * AV_TIME_BASE)),
                                                AV_TIME_BASE_Q, sst->time_base);
            if (av_seek_frame(inFmt, seekIdx, seekTs, AVSEEK_FLAG_BACKWARD) < 0) {
                av_seek_frame(inFmt, -1, static_cast<int64_t>(std::llround(targetStartAbs * AV_TIME_BASE)),
                              AVSEEK_FLAG_BACKWARD);
            }
        } else {
            av_seek_frame(inFmt, -1, static_cast<int64_t>(std::llround(targetStartAbs * AV_TIME_BASE)),
                          AVSEEK_FLAG_BACKWARD);
        }
    }

    AVPacket *pkt = av_packet_alloc();
    if (!pkt) {
        res.error = QCoreApplication::translate("Obscam", "Out of memory allocating packet.");
        *outRemoveFile = true;
        return res;
    }

    QVector<int64_t> lastOutDts(static_cast<int>(outFmt->nb_streams), AV_NOPTS_VALUE);
    QVector<bool> streamDone(static_cast<int>(outFmt->nb_streams), false);
    int remainingStreams = static_cast<int>(outFmt->nb_streams);

    const bool hasVideo = (!audioOnlyOut && inVideoIdx >= 0);
    bool videoStarted = !hasVideo;
    bool hasAnchor = false;
    double anchorSec = targetStartAbs;
    double lastWrittenSec = anchorSec;
    int lastPct = 0;
    bool readError = false;

    while (remainingStreams > 0) {
        if (isCancelled(cancelFlag)) {
            av_packet_free(&pkt);
            res.cancelled = true;
            *outRemoveFile = true;
            return res;
        }
        const int r = av_read_frame(inFmt, pkt);
        if (r == AVERROR_EOF) {
            break;
        }
        if (r < 0) {
            readError = true;
            break;
        }

        const int inIdx = pkt->stream_index;
        if (inIdx < 0 || inIdx >= streamMap.size() || streamMap[inIdx] < 0) {
            av_packet_unref(pkt);
            continue;
        }
        const int outIdx = streamMap[inIdx];
        if (streamDone[outIdx]) {
            av_packet_unref(pkt);
            continue;
        }

        const AVStream *ist = inFmt->streams[inIdx];
        const AVStream *ost = outFmt->streams[outIdx];
        const bool isVid = (hasVideo && inIdx == inVideoIdx);
        const double tbSec = av_q2d(ist->time_base);
        const int64_t rawDts = (pkt->dts != AV_NOPTS_VALUE) ? pkt->dts : pkt->pts;
        const int64_t rawPts = (pkt->pts != AV_NOPTS_VALUE) ? pkt->pts : rawDts;
        const double dtsSec = (rawDts != AV_NOPTS_VALUE) ? (static_cast<double>(rawDts) * tbSec) : anchorSec;
        const double ptsSec = (rawPts != AV_NOPTS_VALUE) ? (static_cast<double>(rawPts) * tbSec) : dtsSec;

        if (isVid) {
            if (!videoStarted) {
                if ((pkt->flags & AV_PKT_FLAG_KEY) == 0) {
                    av_packet_unref(pkt);
                    continue;
                }
                videoStarted = true;
                hasAnchor = true;
                anchorSec = dtsSec;
                res.actualStartSec = qMax(0.0, anchorSec - baseStartSec);
            }
            if (ptsSec > targetEndAbs + 0.001) {
                streamDone[outIdx] = true;
                --remainingStreams;
                av_packet_unref(pkt);
                continue;
            }
        } else {
            if (hasVideo && !videoStarted) {
                av_packet_unref(pkt);
                continue;
            }
            if (!hasVideo) {
                if (dtsSec < targetStartAbs - 0.02) {
                    av_packet_unref(pkt);
                    continue;
                }
                if (!hasAnchor) {
                    hasAnchor = true;
                    anchorSec = dtsSec;
                    res.actualStartSec = qMax(0.0, anchorSec - baseStartSec);
                }
            } else if (dtsSec < anchorSec - 0.02) {
                av_packet_unref(pkt);
                continue;
            }
            if (dtsSec > targetEndAbs + (hasVideo ? 0.02 : 0.001)) {
                streamDone[outIdx] = true;
                --remainingStreams;
                av_packet_unref(pkt);
                continue;
            }
        }

        const int64_t anchorInTb = (tbSec > 0.0) ? static_cast<int64_t>(std::llround(anchorSec / tbSec)) : 0;
        const int64_t shiftedDts = (rawDts != AV_NOPTS_VALUE) ? (rawDts - anchorInTb) : 0;
        const int64_t shiftedPts = (rawPts != AV_NOPTS_VALUE) ? (rawPts - anchorInTb) : shiftedDts;

        int64_t outDts = av_rescale_q(shiftedDts, ist->time_base, ost->time_base);
        int64_t outPts = av_rescale_q(shiftedPts, ist->time_base, ost->time_base);
        if (lastOutDts[outIdx] == AV_NOPTS_VALUE && outDts < 0) {
            outPts -= outDts;
            outDts = 0;
        }
        if (lastOutDts[outIdx] != AV_NOPTS_VALUE && outDts <= lastOutDts[outIdx]) {
            const int64_t delta = (lastOutDts[outIdx] + 1) - outDts;
            outDts += delta;
            outPts += delta;
        }
        if (outPts < outDts) {
            outPts = outDts;
        }
        lastOutDts[outIdx] = outDts;

        pkt->dts = outDts;
        pkt->pts = outPts;
        if (pkt->duration > 0) {
            pkt->duration = av_rescale_q(pkt->duration, ist->time_base, ost->time_base);
        }
        pkt->pos = -1;
        pkt->stream_index = outIdx;

        const int wrc = av_interleaved_write_frame(outFmt, pkt);
        av_packet_unref(pkt);
        if (wrc < 0) {
            av_packet_free(&pkt);
            res.error = QCoreApplication::translate("Obscam", "Unable to write output file (%1).").arg(avErrStr(wrc));
            *outRemoveFile = true;
            return res;
        }

        if (isVid) {
            ++res.videoPacketsWritten;
        } else {
            ++res.audioPacketsWritten;
        }
        const double curSec = qMax(ptsSec, dtsSec);
        if (curSec > lastWrittenSec) {
            lastWrittenSec = curSec;
        }
        if (onProgress && (isVid || !hasVideo)) {
            const int pct = qBound(1, static_cast<int>(std::lround(((curSec - targetStartAbs) / spanSec) * 98.0)), 99);
            if (pct > lastPct) {
                lastPct = pct;
                onProgress(pct);
            }
        }
    }

    av_packet_free(&pkt);

    if (hasVideo && res.videoPacketsWritten == 0) {
        res.error = QCoreApplication::translate(
            "Obscam",
            "No readable video footage was found in the selected range. The source file may be damaged or truncated.");
        *outRemoveFile = true;
        return res;
    }
    if (!hasVideo && res.audioPacketsWritten == 0) {
        res.error = QCoreApplication::translate(
            "Obscam",
            "No readable audio data was found in the selected range. The source file may be damaged or truncated.");
        *outRemoveFile = true;
        return res;
    }

    const int trc = av_write_trailer(outFmt);
    if (trc < 0) {
        res.error = QCoreApplication::translate("Obscam", "Unable to finalize output file (%1).").arg(avErrStr(trc));
        *outRemoveFile = true;
        return res;
    }
    if (outFmt->oformat && !(outFmt->oformat->flags & AVFMT_NOFILE) && outFmt->pb) {
        const int crc = avio_closep(&outFmt->pb);
        if (crc < 0) {
            res.error = QCoreApplication::translate("Obscam", "Unable to close output file (%1).").arg(avErrStr(crc));
            *outRemoveFile = true;
            return res;
        }
    }

    const QFileInfo outFi(outPath);
    if (!outFi.exists() || outFi.size() <= 0) {
        res.error = QCoreApplication::translate("Obscam", "Exported file was empty.");
        *outRemoveFile = true;
        return res;
    }

    const double actualSec = qMax(0.0, lastWrittenSec - anchorSec);
    res.success = true;
    res.bytesWritten = outFi.size();
    res.durationMs = static_cast<qint64>(std::llround(actualSec * 1000.0));
    if (readError && actualSec + 0.5 < spanSec) {
        res.partial = true;
        res.warning = QCoreApplication::translate(
            "Obscam",
            "The source file appears damaged or truncated. Exported %1 s of the requested %2 s (original file left unchanged).")
            .arg(QString::number(actualSec, 'f', 2), QString::number(spanSec, 'f', 2));
    } else if (hasVideo && mappedAudioCount > 0 && res.audioPacketsWritten == 0 && spanSec >= 0.25) {
        res.partial = true;
        res.warning = QCoreApplication::translate(
            "Obscam",
            "Audio in the selected range was missing or unreadable. Exported %1 s of video without complete audio (original file left unchanged).")
            .arg(QString::number(actualSec, 'f', 2));
    }

    Log::info(kLogCategory,
              QStringLiteral("Lossless exported %1 (req=%2s-%3s, start=%4s, actual=%5s, vpkts=%6, apkts=%7, %8 audio track(s), %9 bytes)")
                  .arg(outFi.fileName(),
                       QString::number(startSec, 'f', 2),
                       QString::number(endSec, 'f', 2),
                       QString::number(res.actualStartSec, 'f', 2),
                       QString::number(actualSec, 'f', 2))
                  .arg(res.videoPacketsWritten)
                  .arg(res.audioPacketsWritten)
                  .arg(mappedAudioCount)
                  .arg(res.bytesWritten));
    if (onProgress) {
        onProgress(100);
    }
    return res;
}

} // namespace

bool MediaExporter::isHardwareEncoderAvailable()
{
    static const bool kAvail = probeHwEncoder("h264_nvenc") || probeHwEncoder("h264_amf");
    return kAvail;
}

QString MediaExporter::deriveOutputPath(const QString &inputPath)
{
    const QFileInfo fi(inputPath);
    const QDir dir = fi.dir();
    const QString name = fi.fileName();
    const int dot = name.lastIndexOf(QLatin1Char('.'));
    const QString stem = (dot > 0) ? name.left(dot) : name;
    const QString ext = (dot > 0) ? name.mid(dot + 1) : QStringLiteral("mp4");

    QString candidate = dir.filePath(QStringLiteral("%1_edit.%2").arg(stem, ext));
    if (!QFileInfo::exists(candidate)) {
        return QDir::toNativeSeparators(candidate);
    }
    for (int i = 2; i < 10000; ++i) {
        candidate = dir.filePath(QStringLiteral("%1_edit_%2.%3").arg(stem).arg(i).arg(ext));
        if (!QFileInfo::exists(candidate)) {
            return QDir::toNativeSeparators(candidate);
        }
    }
    return QDir::toNativeSeparators(dir.filePath(QStringLiteral("%1_trimmed.%2").arg(stem, ext)));
}

ExportResult MediaExporter::exportClip(const ExportOptions &options,
                                       const std::atomic<bool> *cancelFlag,
                                       const ProgressCallback &onProgress)
{
    ExportResult res;
    if (options.inputPath.isEmpty()) {
        res.error = QCoreApplication::translate("Obscam", "Input file path is empty.");
        return res;
    }

    const QString outPath = options.outputPath.isEmpty() ? deriveOutputPath(options.inputPath) : options.outputPath;
    res.outputPath = QDir::toNativeSeparators(outPath);

    AVFormatContext *inFmt = nullptr;
    AVFormatContext *outFmt = nullptr;
    AVCodecContext *vDec = nullptr;
    AVCodecContext *aDec = nullptr;
    AVCodecContext *vEnc = nullptr;
    AVCodecContext *aEnc = nullptr;
    SwsContext *sws = nullptr;
    SwrContext *swr = nullptr;
    AVAudioFifo *fifo = nullptr;
    AVPacket *inPkt = nullptr;
    AVPacket *outPkt = nullptr;
    AVFrame *decFrame = nullptr;
    AVFrame *vOutFrame = nullptr;
    AVFrame *aOutFrame = nullptr;
    bool headerWritten = false;

    auto cleanup = [&](bool removeOutput) {
        if (headerWritten && outFmt && !removeOutput) {
            av_write_trailer(outFmt);
        }
        if (aOutFrame) av_frame_free(&aOutFrame);
        if (vOutFrame) av_frame_free(&vOutFrame);
        if (decFrame) av_frame_free(&decFrame);
        if (outPkt) av_packet_free(&outPkt);
        if (inPkt) av_packet_free(&inPkt);
        if (fifo) av_audio_fifo_free(fifo);
        if (swr) swr_free(&swr);
        if (sws) sws_freeContext(sws);
        if (aEnc) avcodec_free_context(&aEnc);
        if (vEnc) avcodec_free_context(&vEnc);
        if (aDec) avcodec_free_context(&aDec);
        if (vDec) avcodec_free_context(&vDec);
        if (outFmt) {
            if (outFmt->oformat && !(outFmt->oformat->flags & AVFMT_NOFILE) && outFmt->pb) {
                avio_closep(&outFmt->pb);
            }
            avformat_free_context(outFmt);
        }
        if (inFmt) avformat_close_input(&inFmt);
        if (removeOutput && !res.outputPath.isEmpty()) {
            QFile::remove(res.outputPath);
        }
    };

    const QByteArray inUtf8 = options.inputPath.toUtf8();
    int err = avformat_open_input(&inFmt, inUtf8.constData(), nullptr, nullptr);
    if (err < 0) {
        res.error = QCoreApplication::translate("Obscam", "Unable to open input file (%1).").arg(avErrStr(err));
        cleanup(false);
        return res;
    }
    err = avformat_find_stream_info(inFmt, nullptr);
    if (err < 0) {
        res.error = QCoreApplication::translate("Obscam", "Unable to read stream metadata (%1).").arg(avErrStr(err));
        cleanup(false);
        return res;
    }

    int inVideoIdx = -1;
    for (unsigned i = 0; i < inFmt->nb_streams; ++i) {
        const AVStream *st = inFmt->streams[i];
        if (st && st->codecpar && st->codecpar->codec_type == AVMEDIA_TYPE_VIDEO
            && (st->disposition & AV_DISPOSITION_ATTACHED_PIC) == 0) {
            inVideoIdx = static_cast<int>(i);
            break;
        }
    }
    const int inAudioIdx = av_find_best_stream(inFmt, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);

    const QString outExt = QFileInfo(res.outputPath).suffix().toLower();
    const bool audioOnlyOut = (outExt == QLatin1String("wav") || outExt == QLatin1String("mp3") || inVideoIdx < 0);
    if (audioOnlyOut) {
        inVideoIdx = -1;
    }
    if (inVideoIdx < 0 && inAudioIdx < 0) {
        res.error = QCoreApplication::translate("Obscam", "The input file contains no exportable video or audio streams.");
        cleanup(false);
        return res;
    }

    double totalDur = 0.0;
    if (inFmt->duration != AV_NOPTS_VALUE && inFmt->duration > 0) {
        totalDur = static_cast<double>(inFmt->duration) / static_cast<double>(AV_TIME_BASE);
    } else if (inVideoIdx >= 0 && inFmt->streams[inVideoIdx]->duration != AV_NOPTS_VALUE) {
        totalDur = static_cast<double>(inFmt->streams[inVideoIdx]->duration) * av_q2d(inFmt->streams[inVideoIdx]->time_base);
    } else if (inAudioIdx >= 0 && inFmt->streams[inAudioIdx]->duration != AV_NOPTS_VALUE) {
        totalDur = static_cast<double>(inFmt->streams[inAudioIdx]->duration) * av_q2d(inFmt->streams[inAudioIdx]->time_base);
    }

    const double baseStartSec = (inFmt->start_time != AV_NOPTS_VALUE)
                                    ? static_cast<double>(inFmt->start_time) / static_cast<double>(AV_TIME_BASE)
                                    : 0.0;
    double startSec = qMax(0.0, options.startSec);
    double endSec = (options.endSec > 0.0) ? options.endSec : totalDur;
    if (totalDur > 0.0) {
        startSec = qBound(0.0, startSec, totalDur);
        endSec = qBound(startSec, endSec, totalDur);
    }
    const double spanSec = endSec - startSec;
    if (spanSec < 0.02) {
        res.error = QCoreApplication::translate("Obscam", "Selected trim range is too short to export.");
        cleanup(false);
        return res;
    }

    // Open output format context
    const QString muxer = muxerNameForExt(outExt);
    const QByteArray outUtf8 = res.outputPath.toUtf8();
    err = avformat_alloc_output_context2(&outFmt, nullptr, muxer.toLatin1().constData(), outUtf8.constData());
    if (err < 0 || !outFmt) {
        res.error = QCoreApplication::translate("Obscam", "Unable to initialize %1 output (%2).").arg(muxer, avErrStr(err));
        cleanup(false);
        return res;
    }

    if (options.mode == ExportMode::Lossless) {
        bool removeFile = false;
        res = exportClipLossless(inFmt, outFmt, muxer, res.outputPath, inVideoIdx, audioOnlyOut,
                                 baseStartSec, startSec, endSec, cancelFlag, onProgress, &removeFile);
        cleanup(removeFile);
        return res;
    }

    AVStream *outVideoStream = nullptr;
    AVStream *outAudioStream = nullptr;
    AVRational fps{30, 1};
    double frameDurSec = 1.0 / 30.0;
    int srcW = 0;
    int srcH = 0;
    int dstW = 0;
    int dstH = 0;

    if (inVideoIdx >= 0) {
        AVStream *ivs = inFmt->streams[inVideoIdx];
        const AVCodec *vc = avcodec_find_decoder(ivs->codecpar->codec_id);
        if (!vc) {
            res.error = QCoreApplication::translate("Obscam", "Unsupported input video codec.");
            cleanup(false);
            return res;
        }
        vDec = avcodec_alloc_context3(vc);
        if (!vDec || avcodec_parameters_to_context(vDec, ivs->codecpar) < 0) {
            res.error = QCoreApplication::translate("Obscam", "Failed to configure video decoder.");
            cleanup(false);
            return res;
        }
        vDec->thread_count = 0;
        if (avcodec_open2(vDec, vc, nullptr) < 0) {
            res.error = QCoreApplication::translate("Obscam", "Failed to open video decoder.");
            cleanup(false);
            return res;
        }

        AVRational guessed = av_guess_frame_rate(inFmt, ivs, nullptr);
        if (guessed.num <= 0 || guessed.den <= 0) guessed = ivs->avg_frame_rate;
        if (guessed.num <= 0 || guessed.den <= 0) guessed = ivs->r_frame_rate;
        if (guessed.num > 0 && guessed.den > 0) {
            const double val = av_q2d(guessed);
            if (val >= 1.0 && val <= 480.0) {
                fps = guessed;
            }
        }
        frameDurSec = 1.0 / av_q2d(fps);

        srcW = qMax(2, vDec->width);
        srcH = qMax(2, vDec->height);
        dstW = (srcW + 1) & ~1;
        dstH = (srcH + 1) & ~1;

        auto tryOpenVideoEnc = [&](const char *name, bool isNvenc) -> bool {
            const AVCodec *ec = avcodec_find_encoder_by_name(name);
            if (!ec) return false;
            AVCodecContext *ctx = avcodec_alloc_context3(ec);
            if (!ctx) return false;
            ctx->width = dstW;
            ctx->height = dstH;
            ctx->pix_fmt = AV_PIX_FMT_YUV420P;
            ctx->framerate = fps;
            ctx->time_base = (muxer == QLatin1String("avi")) ? av_inv_q(fps) : AVRational{1, 90000};
            ctx->gop_size = qBound(12, static_cast<int>(std::lround(av_q2d(fps) * 2.0)), 240);
            ctx->max_b_frames = 0;
            if (outFmt->oformat->flags & AVFMT_GLOBALHEADER) {
                ctx->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
            }
            if (isNvenc) {
                av_opt_set(ctx->priv_data, "preset", "p4", 0);
                av_opt_set(ctx->priv_data, "rc", "vbr", 0);
                av_opt_set_int(ctx->priv_data, "cq", 20, 0);
                ctx->bit_rate = 0;
            } else if (std::strcmp(name, "h264_amf") == 0) {
                av_opt_set(ctx->priv_data, "quality", "balanced", 0);
                av_opt_set(ctx->priv_data, "rc", "cqp", 0);
                av_opt_set_int(ctx->priv_data, "qp_i", 20, 0);
                av_opt_set_int(ctx->priv_data, "qp_p", 20, 0);
            } else {
                av_opt_set(ctx->priv_data, "preset", "veryfast", 0);
                av_opt_set(ctx->priv_data, "crf", "18", 0);
            }
            if (avcodec_open2(ctx, ec, nullptr) == 0) {
                vEnc = ctx;
                res.encoderUsed = QString::fromLatin1(name);
                return true;
            }
            avcodec_free_context(&ctx);
            return false;
        };

        bool openedEnc = false;
        if (options.useHardwareEncoder) {
            openedEnc = tryOpenVideoEnc("h264_nvenc", true);
            if (!openedEnc) {
                openedEnc = tryOpenVideoEnc("h264_amf", false);
            }
        }
        if (!openedEnc) {
            openedEnc = tryOpenVideoEnc("libx264", false);
        }
        if (!openedEnc) {
            res.error = QCoreApplication::translate("Obscam", "No compatible H.264 encoder is available.");
            cleanup(false);
            return res;
        }

        outVideoStream = avformat_new_stream(outFmt, nullptr);
        if (!outVideoStream || avcodec_parameters_from_context(outVideoStream->codecpar, vEnc) < 0) {
            res.error = QCoreApplication::translate("Obscam", "Failed to create output video stream.");
            cleanup(false);
            return res;
        }
        outVideoStream->time_base = vEnc->time_base;
        outVideoStream->avg_frame_rate = fps;

        vOutFrame = av_frame_alloc();
        if (!vOutFrame) {
            res.error = QCoreApplication::translate("Obscam", "Out of memory allocating video frame.");
            cleanup(false);
            return res;
        }
        vOutFrame->format = AV_PIX_FMT_YUV420P;
        vOutFrame->width = dstW;
        vOutFrame->height = dstH;
        if (av_frame_get_buffer(vOutFrame, 32) < 0) {
            res.error = QCoreApplication::translate("Obscam", "Out of memory allocating video buffer.");
            cleanup(false);
            return res;
        }
    }

    int outSampleRate = 48000;
    int audioFrameSize = 1024;
    qint64 totalAudioSamplesTarget = 0;

    if (inAudioIdx >= 0) {
        const AVStream *ias = inFmt->streams[inAudioIdx];
        const AVCodec *ac = avcodec_find_decoder(ias->codecpar->codec_id);
        if (!ac) {
            res.error = QCoreApplication::translate("Obscam", "Unsupported input audio codec.");
            cleanup(false);
            return res;
        }
        aDec = avcodec_alloc_context3(ac);
        if (!aDec || avcodec_parameters_to_context(aDec, ias->codecpar) < 0
            || avcodec_open2(aDec, ac, nullptr) < 0) {
            res.error = QCoreApplication::translate("Obscam", "Failed to open audio decoder.");
            cleanup(false);
            return res;
        }

        const char *aEncName = "aac";
        AVSampleFormat aEncFmt = AV_SAMPLE_FMT_FLTP;
        int64_t aBitrate = 192000;
        if (muxer == QLatin1String("wav")) {
            aEncName = "pcm_s16le";
            aEncFmt = AV_SAMPLE_FMT_S16;
            aBitrate = 0;
        } else if (muxer == QLatin1String("mp3") || muxer == QLatin1String("avi")) {
            if (muxer == QLatin1String("avi")
                && QString::fromLatin1(avcodec_get_name(ias->codecpar->codec_id)).startsWith(QLatin1String("pcm_"))) {
                aEncName = "pcm_s16le";
                aEncFmt = AV_SAMPLE_FMT_S16;
                aBitrate = 0;
            } else {
                aEncName = "libmp3lame";
                aEncFmt = AV_SAMPLE_FMT_FLTP;
                aBitrate = (ias->codecpar->bit_rate >= 64000) ? ias->codecpar->bit_rate : 192000;
            }
        }

        const AVCodec *aec = avcodec_find_encoder_by_name(aEncName);
        if (!aec) {
            res.error = QCoreApplication::translate("Obscam", "Audio encoder '%1' is unavailable.").arg(QString::fromLatin1(aEncName));
            cleanup(false);
            return res;
        }
        aEnc = avcodec_alloc_context3(aec);
        if (!aEnc) {
            res.error = QCoreApplication::translate("Obscam", "Out of memory allocating audio encoder.");
            cleanup(false);
            return res;
        }

        outSampleRate = qMax(8000, aDec->sample_rate);
        if (muxer == QLatin1String("mp3")
            && outSampleRate != 44100 && outSampleRate != 48000 && outSampleRate != 32000
            && outSampleRate != 24000 && outSampleRate != 22050 && outSampleRate != 16000) {
            outSampleRate = 48000;
        }
        aEnc->sample_rate = outSampleRate;
        aEnc->sample_fmt = aEncFmt;
        aEnc->time_base = AVRational{1, outSampleRate};
        if (aBitrate > 0) {
            aEnc->bit_rate = aBitrate;
        }
        const int outCh = qBound(1, aDec->ch_layout.nb_channels > 0 ? aDec->ch_layout.nb_channels : 2, 2);
        av_channel_layout_default(&aEnc->ch_layout, outCh);
        if (outFmt->oformat->flags & AVFMT_GLOBALHEADER) {
            aEnc->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
        }
        err = avcodec_open2(aEnc, aec, nullptr);
        if (err < 0) {
            res.error = QCoreApplication::translate("Obscam", "Failed to open audio encoder '%1' (%2).")
                            .arg(QString::fromLatin1(aEncName), avErrStr(err));
            cleanup(false);
            return res;
        }
        if (res.encoderUsed.isEmpty()) {
            res.encoderUsed = QString::fromLatin1(aEncName);
        }

        outAudioStream = avformat_new_stream(outFmt, nullptr);
        if (!outAudioStream || avcodec_parameters_from_context(outAudioStream->codecpar, aEnc) < 0) {
            res.error = QCoreApplication::translate("Obscam", "Failed to create output audio stream.");
            cleanup(false);
            return res;
        }
        outAudioStream->time_base = aEnc->time_base;

        AVChannelLayout inLayout{};
        if (aDec->ch_layout.nb_channels > 0) {
            av_channel_layout_copy(&inLayout, &aDec->ch_layout);
        } else {
            av_channel_layout_default(&inLayout, 2);
        }
        err = swr_alloc_set_opts2(&swr, &aEnc->ch_layout, aEnc->sample_fmt, outSampleRate,
                                  &inLayout, aDec->sample_fmt, qMax(8000, aDec->sample_rate), 0, nullptr);
        av_channel_layout_uninit(&inLayout);
        if (err < 0 || !swr || swr_init(swr) < 0) {
            res.error = QCoreApplication::translate("Obscam", "Failed to initialize audio resampler.");
            cleanup(false);
            return res;
        }

        audioFrameSize = (aEnc->frame_size > 0) ? aEnc->frame_size : 1024;
        fifo = av_audio_fifo_alloc(aEnc->sample_fmt, aEnc->ch_layout.nb_channels, audioFrameSize * 4);
        aOutFrame = av_frame_alloc();
        if (!fifo || !aOutFrame) {
            res.error = QCoreApplication::translate("Obscam", "Out of memory allocating audio FIFO.");
            cleanup(false);
            return res;
        }
        totalAudioSamplesTarget = qMax<qint64>(1, static_cast<qint64>(std::llround(spanSec * outSampleRate)));
    }

    if (!(outFmt->oformat->flags & AVFMT_NOFILE)) {
        err = avio_open(&outFmt->pb, outUtf8.constData(), AVIO_FLAG_WRITE);
        if (err < 0) {
            res.error = QCoreApplication::translate("Obscam", "Unable to create output file (%1).").arg(avErrStr(err));
            cleanup(false);
            return res;
        }
    }

    AVDictionary *muxOpts = nullptr;
    if (muxer == QLatin1String("mp4") || muxer == QLatin1String("mov")) {
        av_dict_set(&muxOpts, "movflags", "+faststart", 0);
    }
    err = avformat_write_header(outFmt, &muxOpts);
    av_dict_free(&muxOpts);
    if (err < 0) {
        res.error = QCoreApplication::translate("Obscam", "Unable to write output header (%1).").arg(avErrStr(err));
        cleanup(true);
        return res;
    }
    headerWritten = true;

    inPkt = av_packet_alloc();
    outPkt = av_packet_alloc();
    decFrame = av_frame_alloc();
    if (!inPkt || !outPkt || !decFrame) {
        res.error = QCoreApplication::translate("Obscam", "Out of memory allocating transfer buffers.");
        cleanup(true);
        return res;
    }

    if (startSec > 0.1) {
        const double preRoll = qMax(0.0, startSec - (inVideoIdx >= 0 ? 1.5 : 0.25));
        const qint64 seekUs = static_cast<qint64>((baseStartSec + preRoll) * static_cast<double>(AV_TIME_BASE));
        if (av_seek_frame(inFmt, -1, seekUs, AVSEEK_FLAG_BACKWARD) < 0) {
            av_seek_frame(inFmt, -1, 0, AVSEEK_FLAG_BACKWARD);
        }
    }

    bool videoDone = (inVideoIdx < 0);
    bool audioDone = (inAudioIdx < 0);
    qint64 lastVideoPts = AV_NOPTS_VALUE;
    qint64 lastAudioPts = AV_NOPTS_VALUE;
    qint64 lastEncodedVideoPts = AV_NOPTS_VALUE;
    qint64 videoPacketsWritten = 0;
    qint64 audioPacketsWritten = 0;
    qint64 encodedVideoFrames = 0;
    double firstVideoPtsRel = -1.0;
    double lastVideoPtsRel = -1.0;
    qint64 nextAudioPts = 0;
    qint64 audioSamplesPushed = 0;
    qint64 decodedAudioFallbackSamples = 0;
    int lastPct = -1;
    int swsSrcW = 0;
    int swsSrcH = 0;
    int swsSrcFmt = AV_PIX_FMT_NONE;

    auto reportProgress = [&](double curSec) {
        if (!onProgress) return;
        const int pct = qBound(0, static_cast<int>(((curSec - startSec) / spanSec) * 99.0), 99);
        if (pct > lastPct) {
            lastPct = pct;
            onProgress(pct);
        }
    };

    auto encodeAudioFifo = [&](bool flushPartial, QString *errOut) -> bool {
        while (av_audio_fifo_size(fifo) >= audioFrameSize
               || (flushPartial && av_audio_fifo_size(fifo) > 0)) {
            const int take = qMin(av_audio_fifo_size(fifo), audioFrameSize);
            av_frame_unref(aOutFrame);
            aOutFrame->nb_samples = take;
            aOutFrame->format = aEnc->sample_fmt;
            aOutFrame->sample_rate = outSampleRate;
            av_channel_layout_copy(&aOutFrame->ch_layout, &aEnc->ch_layout);
            if (av_frame_get_buffer(aOutFrame, 0) < 0) {
                if (errOut) *errOut = QCoreApplication::translate("Obscam", "Out of memory allocating audio output frame.");
                return false;
            }
            if (av_audio_fifo_read(fifo, reinterpret_cast<void **>(aOutFrame->data), take) < take) {
                if (errOut) *errOut = QCoreApplication::translate("Obscam", "Failed to read resampled audio samples.");
                return false;
            }
            aOutFrame->pts = nextAudioPts;
            nextAudioPts += take;
            const int sr = avcodec_send_frame(aEnc, aOutFrame);
            if (sr < 0) {
                if (errOut) *errOut = avErrStr(sr);
                return false;
            }
            if (!drainEncoder(aEnc, outAudioStream, outFmt, outPkt, lastAudioPts, audioPacketsWritten, errOut)) {
                return false;
            }
        }
        return true;
    };

    auto handleVideoFrame = [&](AVFrame *f, QString *errOut) -> bool {
        if (videoDone || f->width <= 0 || f->height <= 0 || f->format == AV_PIX_FMT_NONE) {
            return true;
        }
        const AVStream *ivs = inFmt->streams[inVideoIdx];
        double ptsRel = startSec;
        if (f->best_effort_timestamp != AV_NOPTS_VALUE) {
            ptsRel = static_cast<double>(f->best_effort_timestamp) * av_q2d(ivs->time_base) - baseStartSec;
        }
        if (ptsRel < startSec - frameDurSec * 0.5) {
            return true;
        }
        if (ptsRel >= endSec - 0.0005 && lastEncodedVideoPts != AV_NOPTS_VALUE) {
            videoDone = true;
            return true;
        }

        if (!sws || swsSrcW != f->width || swsSrcH != f->height || swsSrcFmt != f->format) {
            if (sws) sws_freeContext(sws);
            sws = sws_getContext(f->width, f->height, static_cast<AVPixelFormat>(f->format),
                                 srcW, srcH, AV_PIX_FMT_YUV420P,
                                 SWS_BILINEAR, nullptr, nullptr, nullptr);
            swsSrcW = f->width;
            swsSrcH = f->height;
            swsSrcFmt = f->format;
        }
        if (!sws) {
            if (errOut) *errOut = QCoreApplication::translate("Obscam", "Failed to initialize video pixel converter.");
            return false;
        }

        if (av_frame_make_writable(vOutFrame) < 0) {
            if (errOut) *errOut = QCoreApplication::translate("Obscam", "Failed to prepare output video frame.");
            return false;
        }
        if (dstW != srcW || dstH != srcH) {
            fillBlackYuv420(vOutFrame);
        }
        sws_scale(sws, f->data, f->linesize, 0, f->height, vOutFrame->data, vOutFrame->linesize);

        const qint64 relUs = qMax<qint64>(0, static_cast<qint64>(std::llround((ptsRel - startSec) * static_cast<double>(AV_TIME_BASE))));
        qint64 outPts = av_rescale_q(relUs, AV_TIME_BASE_Q, vEnc->time_base);
        if (lastEncodedVideoPts != AV_NOPTS_VALUE && outPts <= lastEncodedVideoPts) {
            outPts = lastEncodedVideoPts + 1;
        }
        lastEncodedVideoPts = outPts;
        vOutFrame->pts = outPts;
        vOutFrame->duration = av_rescale_q(1, av_inv_q(fps), vEnc->time_base);

        const int sr = avcodec_send_frame(vEnc, vOutFrame);
        if (sr < 0) {
            if (errOut) *errOut = avErrStr(sr);
            return false;
        }
        ++encodedVideoFrames;
        if (firstVideoPtsRel < 0.0) {
            firstVideoPtsRel = ptsRel;
        }
        lastVideoPtsRel = ptsRel;
        reportProgress(ptsRel);
        return drainEncoder(vEnc, outVideoStream, outFmt, outPkt, lastVideoPts, videoPacketsWritten, errOut);
    };

    auto handleAudioFrame = [&](AVFrame *f, QString *errOut) -> bool {
        if (audioDone || f->nb_samples <= 0) {
            return true;
        }
        const AVStream *ias = inFmt->streams[inAudioIdx];
        double ptsRel = static_cast<double>(decodedAudioFallbackSamples) / static_cast<double>(qMax(1, aDec->sample_rate));
        if (f->best_effort_timestamp != AV_NOPTS_VALUE) {
            ptsRel = static_cast<double>(f->best_effort_timestamp) * av_q2d(ias->time_base) - baseStartSec;
        }
        decodedAudioFallbackSamples += f->nb_samples;

        const double dur = static_cast<double>(f->nb_samples) / static_cast<double>(qMax(1, aDec->sample_rate));
        if (ptsRel + dur <= startSec) {
            return true;
        }
        if (ptsRel >= endSec || audioSamplesPushed >= totalAudioSamplesTarget) {
            audioDone = true;
            return true;
        }

        const int maxOut = swr_get_out_samples(swr, f->nb_samples) + 32;
        uint8_t **convData = nullptr;
        int convLine = 0;
        if (av_samples_alloc_array_and_samples(&convData, &convLine, aEnc->ch_layout.nb_channels,
                                               maxOut, aEnc->sample_fmt, 0) < 0) {
            if (errOut) *errOut = QCoreApplication::translate("Obscam", "Out of memory allocating resample buffer.");
            return false;
        }
        const int got = swr_convert(swr, convData, maxOut,
                                    const_cast<const uint8_t **>(f->extended_data), f->nb_samples);
        bool ok = true;
        if (got > 0) {
            int skip = 0;
            if (ptsRel < startSec) {
                skip = qBound(0, static_cast<int>(std::llround((startSec - ptsRel) * outSampleRate)), got);
            }
            const qint64 remaining = qMax<qint64>(0, totalAudioSamplesTarget - audioSamplesPushed);
            const int keep = static_cast<int>(qMin<qint64>(got - skip, remaining));
            if (keep > 0) {
                const int bps = av_get_bytes_per_sample(aEnc->sample_fmt);
                const bool planar = av_sample_fmt_is_planar(aEnc->sample_fmt) != 0;
                uint8_t *shifted[8]{};
                const int planes = planar ? aEnc->ch_layout.nb_channels : 1;
                const int stride = planar ? bps : (bps * aEnc->ch_layout.nb_channels);
                for (int p = 0; p < planes && p < 8; ++p) {
                    shifted[p] = convData[p] + skip * stride;
                }
                if (av_audio_fifo_realloc(fifo, av_audio_fifo_size(fifo) + keep) < 0
                    || av_audio_fifo_write(fifo, reinterpret_cast<void **>(shifted), keep) < keep) {
                    if (errOut) *errOut = QCoreApplication::translate("Obscam", "Failed to write samples into audio FIFO.");
                    ok = false;
                } else {
                    audioSamplesPushed += keep;
                    if (inVideoIdx < 0) {
                        reportProgress(startSec + static_cast<double>(audioSamplesPushed) / static_cast<double>(outSampleRate));
                    }
                    ok = encodeAudioFifo(false, errOut);
                }
            }
            if (audioSamplesPushed >= totalAudioSamplesTarget) {
                audioDone = true;
            }
        }
        av_freep(&convData[0]);
        av_freep(&convData);
        return ok;
    };

    QString runErr;
    bool ok = true;
    bool readError = false;
    QString readErrMsg;
    int decodeErrors = 0;

    while (ok && !(videoDone && audioDone) && !isCancelled(cancelFlag)) {
        const int r = av_read_frame(inFmt, inPkt);
        if (r == AVERROR_EOF) {
            break;
        }
        if (r < 0) {
            readError = true;
            readErrMsg = avErrStr(r);
            Log::warning(kLogCategory, QStringLiteral("Input read error during export: %1").arg(readErrMsg));
            break;
        }
        if (inPkt->stream_index == inVideoIdx && !videoDone) {
            const int sr = avcodec_send_packet(vDec, inPkt);
            if (sr >= 0) {
                while (ok && !videoDone) {
                    const int fr = avcodec_receive_frame(vDec, decFrame);
                    if (fr == 0) {
                        ok = handleVideoFrame(decFrame, &runErr);
                        av_frame_unref(decFrame);
                    } else {
                        if (fr != AVERROR(EAGAIN) && fr != AVERROR_EOF) {
                            ++decodeErrors;
                        }
                        break;
                    }
                }
            } else if (sr != AVERROR(EAGAIN) && sr != AVERROR_EOF) {
                ++decodeErrors;
            }
        } else if (inPkt->stream_index == inAudioIdx && !audioDone) {
            const int sr = avcodec_send_packet(aDec, inPkt);
            if (sr >= 0) {
                while (ok && !audioDone) {
                    const int fr = avcodec_receive_frame(aDec, decFrame);
                    if (fr == 0) {
                        ok = handleAudioFrame(decFrame, &runErr);
                        av_frame_unref(decFrame);
                    } else {
                        if (fr != AVERROR(EAGAIN) && fr != AVERROR_EOF) {
                            ++decodeErrors;
                        }
                        break;
                    }
                }
            } else if (sr != AVERROR(EAGAIN) && sr != AVERROR_EOF) {
                ++decodeErrors;
            }
        }
        av_packet_unref(inPkt);
    }

    if (ok && !isCancelled(cancelFlag)) {
        if (vDec && !videoDone && avcodec_send_packet(vDec, nullptr) >= 0) {
            while (ok && !videoDone && avcodec_receive_frame(vDec, decFrame) == 0) {
                ok = handleVideoFrame(decFrame, &runErr);
                av_frame_unref(decFrame);
            }
        }
        if (aDec && !audioDone && avcodec_send_packet(aDec, nullptr) >= 0) {
            while (ok && !audioDone && avcodec_receive_frame(aDec, decFrame) == 0) {
                ok = handleAudioFrame(decFrame, &runErr);
                av_frame_unref(decFrame);
            }
        }
        if (ok && aEnc && fifo) {
            ok = encodeAudioFifo(true, &runErr);
        }
        if (ok && vEnc) {
            const int fr = avcodec_send_frame(vEnc, nullptr);
            if (fr < 0 && fr != AVERROR_EOF) {
                runErr = avErrStr(fr);
                ok = false;
            } else {
                ok = drainEncoder(vEnc, outVideoStream, outFmt, outPkt, lastVideoPts, videoPacketsWritten, &runErr);
            }
        }
        if (ok && aEnc) {
            const int fr = avcodec_send_frame(aEnc, nullptr);
            if (fr < 0 && fr != AVERROR_EOF) {
                runErr = avErrStr(fr);
                ok = false;
            } else {
                ok = drainEncoder(aEnc, outAudioStream, outFmt, outPkt, lastAudioPts, audioPacketsWritten, &runErr);
            }
        }
    }

    if (isCancelled(cancelFlag)) {
        res.cancelled = true;
        cleanup(true);
        return res;
    }
    if (!ok) {
        res.error = runErr.isEmpty() ? QCoreApplication::translate("Obscam", "Export failed during encoding.") : runErr;
        cleanup(true);
        return res;
    }

    if (inVideoIdx >= 0 && videoPacketsWritten == 0) {
        res.error = QCoreApplication::translate(
            "Obscam",
            "No readable video footage was found in the selected range. The source file may be damaged or truncated.");
        if (readError && !readErrMsg.isEmpty()) {
            res.error += QStringLiteral(" (%1)").arg(readErrMsg);
        }
        cleanup(true);
        return res;
    }
    if (inVideoIdx < 0 && inAudioIdx >= 0 && audioPacketsWritten == 0) {
        res.error = QCoreApplication::translate(
            "Obscam",
            "No readable audio data was found in the selected range. The source file may be damaged or truncated.");
        if (readError && !readErrMsg.isEmpty()) {
            res.error += QStringLiteral(" (%1)").arg(readErrMsg);
        }
        cleanup(true);
        return res;
    }

    if (headerWritten && outFmt) {
        const int trc = av_write_trailer(outFmt);
        headerWritten = false;
        if (trc < 0) {
            res.error = QCoreApplication::translate("Obscam", "Unable to finalize output file (%1).").arg(avErrStr(trc));
            cleanup(true);
            return res;
        }
    }
    if (outFmt && outFmt->oformat && !(outFmt->oformat->flags & AVFMT_NOFILE) && outFmt->pb) {
        const int crc = avio_closep(&outFmt->pb);
        if (crc < 0) {
            res.error = QCoreApplication::translate("Obscam", "Unable to close output file (%1).").arg(avErrStr(crc));
            cleanup(true);
            return res;
        }
    }

    cleanup(false);
    const QFileInfo outFi(res.outputPath);
    if (!outFi.exists() || outFi.size() <= 0) {
        res.error = QCoreApplication::translate("Obscam", "Exported file was empty.");
        QFile::remove(res.outputPath);
        return res;
    }

    const double actualVideoSec = (encodedVideoFrames > 0)
                                      ? qMax(frameDurSec, (lastVideoPtsRel - firstVideoPtsRel) + frameDurSec)
                                      : 0.0;
    const double actualAudioSec = (outSampleRate > 0 && audioSamplesPushed > 0)
                                      ? (static_cast<double>(audioSamplesPushed) / static_cast<double>(outSampleRate))
                                      : 0.0;
    const double actualSec = (inVideoIdx >= 0) ? actualVideoSec : actualAudioSec;

    const double videoTol = qMax(0.25, frameDurSec * 2.5);
    const double audioTol = 0.25;
    const bool missingVideoHead = (inVideoIdx >= 0 && firstVideoPtsRel > startSec + videoTol);
    const bool missingVideoTail = (inVideoIdx >= 0 && !videoDone && actualVideoSec + videoTol < spanSec);
    const bool missingAudioOnly = (inVideoIdx < 0 && inAudioIdx >= 0 && !audioDone && actualAudioSec + audioTol < spanSec);
    const bool missingAudioTrack = (inVideoIdx >= 0 && inAudioIdx >= 0 && audioPacketsWritten == 0 && spanSec >= audioTol);
    const bool earlyReadFail = readError && !(videoDone && audioDone);

    res.success = true;
    res.bytesWritten = outFi.size();
    res.durationMs = static_cast<qint64>(std::llround(actualSec * 1000.0));
    res.videoPacketsWritten = videoPacketsWritten;
    res.audioPacketsWritten = audioPacketsWritten;

    if (missingVideoHead || missingVideoTail || missingAudioOnly || missingAudioTrack || earlyReadFail) {
        res.partial = true;
        if (missingAudioTrack && !missingVideoHead && !missingVideoTail && !earlyReadFail) {
            res.warning = QCoreApplication::translate(
                "Obscam",
                "Audio in the selected range was missing or unreadable. Exported %1 s of video without complete audio (original file left unchanged).")
                .arg(QString::number(actualSec, 'f', 2));
        } else {
            res.warning = QCoreApplication::translate(
                "Obscam",
                "The source file appears damaged or truncated. Exported %1 s of the requested %2 s (original file left unchanged).")
                .arg(QString::number(actualSec, 'f', 2), QString::number(spanSec, 'f', 2));
        }
        Log::warning(kLogCategory,
                     QStringLiteral("Partially exported %1 (%2s/%3s, encoder=%4, vpkts=%5, apkts=%6, decodeErrors=%7, %8 bytes)")
                         .arg(outFi.fileName(),
                              QString::number(actualSec, 'f', 2),
                              QString::number(spanSec, 'f', 2),
                              res.encoderUsed)
                         .arg(videoPacketsWritten)
                         .arg(audioPacketsWritten)
                         .arg(decodeErrors)
                         .arg(res.bytesWritten));
    } else {
        Log::info(kLogCategory,
                  QStringLiteral("Exported %1 (%2s-%3s, actual=%4s, encoder=%5, %6 bytes)")
                      .arg(outFi.fileName(),
                           QString::number(startSec, 'f', 2),
                           QString::number(endSec, 'f', 2),
                           QString::number(actualSec, 'f', 2),
                           res.encoderUsed)
                      .arg(res.bytesWritten));
    }

    if (onProgress) {
        onProgress(100);
    }
    return res;
}

} // namespace obscam::media
