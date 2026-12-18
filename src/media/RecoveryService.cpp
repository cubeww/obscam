#include "media/RecoveryService.h"

#include "core/Log.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStringList>
#include <QtGlobal>
#include <cstring>
#include <string>
#include <vector>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/avutil.h>
#include <libavutil/error.h>
#include <libavutil/opt.h>
}

namespace obscam::media {
namespace {

constexpr const char *kLogCategory = "recovery";

QString avErrStr(int errnum)
{
    char buf[AV_ERROR_MAX_STRING_SIZE]{};
    av_strerror(errnum, buf, sizeof(buf));
    return QString::fromUtf8(buf);
}

QString fmtDuration(qint64 ms)
{
    if (ms < 0) ms = 0;
    const qint64 sec = ms / 1000;
    const qint64 h = sec / 3600;
    const qint64 m = (sec % 3600) / 60;
    const qint64 s = sec % 60;
    if (h > 0) {
        return QStringLiteral("%1:%2:%3")
            .arg(h, 2, 10, QLatin1Char('0'))
            .arg(m, 2, 10, QLatin1Char('0'))
            .arg(s, 2, 10, QLatin1Char('0'));
    }
    return QStringLiteral("%1:%2.%3")
        .arg(m, 2, 10, QLatin1Char('0'))
        .arg(s, 2, 10, QLatin1Char('0'))
        .arg((ms % 1000) / 100);
}

QString uniqueFixedPath(const QFileInfo &inFi, const QString &ext)
{
    const QDir dir = inFi.dir();
    const QString stem = inFi.completeBaseName();
    QString candidate = dir.filePath(QStringLiteral("%1_fixed.%2").arg(stem, ext));
    if (!QFileInfo::exists(candidate)) {
        return QDir::toNativeSeparators(candidate);
    }
    for (int i = 2; i < 10000; ++i) {
        candidate = dir.filePath(QStringLiteral("%1_fixed_%2.%3").arg(stem).arg(i).arg(ext));
        if (!QFileInfo::exists(candidate)) {
            return QDir::toNativeSeparators(candidate);
        }
    }
    return QDir::toNativeSeparators(dir.filePath(QStringLiteral("%1_recovered.%2").arg(stem, ext)));
}

uint32_t readLe32(const unsigned char *p)
{
    return static_cast<uint32_t>(p[0])
           | (static_cast<uint32_t>(p[1]) << 8)
           | (static_cast<uint32_t>(p[2]) << 16)
           | (static_cast<uint32_t>(p[3]) << 24);
}

bool isIsoBmff(const QByteArray &head)
{
    return head.size() >= 8 && std::memcmp(head.constData() + 4, "ftyp", 4) == 0;
}

bool isRiffAvi(const QByteArray &head, qint64 *expectedTotalSize)
{
    if (head.size() < 12) return false;
    if (std::memcmp(head.constData(), "RIFF", 4) != 0 || std::memcmp(head.constData() + 8, "AVI ", 4) != 0) {
        return false;
    }
    const uint32_t riffLen = readLe32(reinterpret_cast<const unsigned char *>(head.constData() + 4));
    if (expectedTotalSize) {
        *expectedTotalSize = static_cast<qint64>(riffLen) + 8;
    }
    return true;
}

bool fileContainsToken(const QString &path, const char *token4)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return false;
    constexpr qint64 kChunk = 256 * 1024;
    QByteArray prev;
    while (!f.atEnd()) {
        const QByteArray buf = f.read(kChunk);
        if (buf.isEmpty()) break;
        const QByteArray combined = prev + buf;
        if (combined.contains(token4)) {
            return true;
        }
        prev = buf.right(3);
    }
    return false;
}

bool isCancelled(const std::atomic<bool> *flag)
{
    return flag && flag->load(std::memory_order_acquire);
}

struct HeaderInfo {
    bool isMp4Family = false;
    bool isAvi = false;
    bool aviTruncated = false;
    bool mp4HasMoov = false;
    bool mp4HasMoof = false;
    qint64 fileSize = 0;
    qint64 aviExpectedSize = 0;
};

HeaderInfo probeFileHeader(const QString &path)
{
    HeaderInfo info;
    const QFileInfo fi(path);
    info.fileSize = fi.size();
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        return info;
    }
    const QByteArray head = f.read(32);
    f.close();
    info.isMp4Family = isIsoBmff(head);
    info.isAvi = isRiffAvi(head, &info.aviExpectedSize);
    if (info.isAvi && info.aviExpectedSize > 12 && info.fileSize + 8 < info.aviExpectedSize) {
        info.aviTruncated = true;
    }
    if (info.isMp4Family) {
        info.mp4HasMoov = fileContainsToken(path, "moov");
        info.mp4HasMoof = fileContainsToken(path, "moof");
    }
    return info;
}

QString describeStreams(AVFormatContext *ctx, const QString &fileSuffix, qint64 durationMs)
{
    QStringList parts;
    if (ctx->iformat && ctx->iformat->name) {
        const QString fmt = QString::fromLatin1(ctx->iformat->name);
        if (fmt.contains(QLatin1String("mp4")) && !fileSuffix.isEmpty()) {
            parts << fileSuffix.toUpper();
        } else {
            parts << fmt.section(QLatin1Char(','), 0, 0).toUpper();
        }
    }
    for (unsigned int i = 0; i < ctx->nb_streams; ++i) {
        const AVStream *st = ctx->streams[i];
        const AVCodecParameters *cp = st->codecpar;
        const char *cname = avcodec_get_name(cp->codec_id);
        if (cp->codec_type == AVMEDIA_TYPE_VIDEO && cp->width > 0 && cp->height > 0) {
            parts << QStringLiteral("%1 %2x%3").arg(QString::fromLatin1(cname)).arg(cp->width).arg(cp->height);
        } else if (cp->codec_type == AVMEDIA_TYPE_AUDIO) {
            parts << QStringLiteral("%1 %2 Hz").arg(QString::fromLatin1(cname)).arg(cp->sample_rate);
        }
    }
    if (durationMs > 0) {
        parts << fmtDuration(durationMs);
    }
    return parts.join(QStringLiteral(" · "));
}

} // namespace

RecoveryResult RecoveryService::inspectAndRecover(const QString &inputPath,
                                                  const std::atomic<bool> *cancelFlag,
                                                  const ProgressCallback &progress)
{
    RecoveryResult res;
    res.inputPath = QDir::toNativeSeparators(inputPath);
    const QFileInfo inFi(inputPath);
    if (!inFi.exists() || !inFi.isFile()) {
        res.status = RecoveryStatus::OpenFailed;
        res.headline = QCoreApplication::translate("Obscam", "File not found");
        res.detail = QCoreApplication::translate("Obscam", "The selected file does not exist or cannot be read.");
        return res;
    }
    if (inFi.size() < 16) {
        res.status = RecoveryStatus::CorruptUnrecoverable;
        res.headline = QCoreApplication::translate("Obscam", "File is empty or truncated");
        res.detail = QCoreApplication::translate("Obscam", "The file is only %1 bytes and contains no media data.").arg(inFi.size());
        return res;
    }

    auto report = [&](int pct, const QString &stage) {
        if (progress) progress(qBound(0, pct, 100), stage);
    };

    report(5, QCoreApplication::translate("Obscam", "Inspecting container header..."));
    const HeaderInfo hdr = probeFileHeader(inputPath);
    if (isCancelled(cancelFlag)) {
        res.status = RecoveryStatus::Cancelled;
        res.headline = QCoreApplication::translate("Obscam", "Cancelled");
        return res;
    }

    const std::string inUtf8 = inputPath.toUtf8().toStdString();
    AVFormatContext *inCtx = nullptr;
    AVDictionary *openOpts = nullptr;
    av_dict_set(&openOpts, "err_detect", "ignore_err", 0);
    int rc = avformat_open_input(&inCtx, inUtf8.c_str(), nullptr, &openOpts);
    av_dict_free(&openOpts);

    if (rc < 0 || !inCtx) {
        res.status = RecoveryStatus::CorruptUnrecoverable;
        const QString err = avErrStr(rc);
        if (hdr.isMp4Family && !hdr.mp4HasMoov) {
            res.headline = QCoreApplication::translate("Obscam", "Missing MP4 metadata (moov atom)");
            res.detail = QCoreApplication::translate(
                             "Obscam",
                             "This non-fragmented MP4/MOV file is missing its trailing moov index atom "
                             "and cannot be remuxed without a reference sample. (FFmpeg: %1)")
                             .arg(err);
        } else if (hdr.isAvi) {
            res.headline = QCoreApplication::translate("Obscam", "Unreadable AVI header");
            res.detail = QCoreApplication::translate(
                             "Obscam",
                             "The AVI container header is damaged and could not be opened. (FFmpeg: %1)")
                             .arg(err);
        } else {
            res.status = RecoveryStatus::OpenFailed;
            res.headline = QCoreApplication::translate("Obscam", "Unable to open media file");
            res.detail = QCoreApplication::translate("Obscam", "FFmpeg could not open this file: %1").arg(err);
        }
        Log::info(kLogCategory, QStringLiteral("Inspect '%1': %2").arg(res.inputPath, res.headline));
        return res;
    }

    struct InGuard {
        AVFormatContext **p;
        ~InGuard() { if (p && *p) avformat_close_input(p); }
    } inGuard{&inCtx};

    report(12, QCoreApplication::translate("Obscam", "Reading stream metadata..."));
    rc = avformat_find_stream_info(inCtx, nullptr);
    if (rc < 0 || inCtx->nb_streams == 0) {
        res.status = RecoveryStatus::CorruptUnrecoverable;
        res.headline = QCoreApplication::translate("Obscam", "No readable media streams");
        res.detail = QCoreApplication::translate("Obscam", "The file opened, but no valid audio or video streams were found.");
        return res;
    }

    bool needsRepair = false;
    QStringList reasons;
    if (hdr.aviTruncated) {
        needsRepair = true;
        reasons << QCoreApplication::translate("Obscam", "truncated AVI container (%1 of %2 bytes)")
                       .arg(hdr.fileSize).arg(hdr.aviExpectedSize);
    }
    if (inCtx->duration == AV_NOPTS_VALUE || inCtx->duration <= 0) {
        needsRepair = true;
        reasons << QCoreApplication::translate("Obscam", "missing container duration/index");
    }

    // Pass 1: fast read-only packet scan to distinguish intact files from damaged ones.
    report(18, QCoreApplication::translate("Obscam", "Scanning packets..."));
    AVPacket *pkt = av_packet_alloc();
    struct PktGuard {
        AVPacket **p;
        ~PktGuard() { if (p && *p) av_packet_free(p); }
    } pktGuard{&pkt};
    if (!pkt) {
        res.status = RecoveryStatus::OpenFailed;
        res.headline = QCoreApplication::translate("Obscam", "Out of memory");
        return res;
    }

    qint64 scanCount = 0;
    qint64 corruptPackets = 0;
    bool dtsAnomaly = false;
    bool readError = false;
    QString readErrorMsg;
    std::vector<int64_t> lastDts(inCtx->nb_streams, AV_NOPTS_VALUE);
    int64_t maxEndMs = 0;

    while (true) {
        if (isCancelled(cancelFlag)) {
            res.status = RecoveryStatus::Cancelled;
            res.headline = QCoreApplication::translate("Obscam", "Cancelled");
            return res;
        }
        rc = av_read_frame(inCtx, pkt);
        if (rc == AVERROR_EOF) {
            break;
        }
        if (rc < 0) {
            readError = true;
            readErrorMsg = avErrStr(rc);
            break;
        }
        ++scanCount;
        if (pkt->flags & AV_PKT_FLAG_CORRUPT) {
            ++corruptPackets;
        }
        const int si = pkt->stream_index;
        if (si >= 0 && static_cast<unsigned int>(si) < inCtx->nb_streams) {
            if (pkt->dts != AV_NOPTS_VALUE) {
                if (lastDts[si] != AV_NOPTS_VALUE && pkt->dts < lastDts[si]) {
                    dtsAnomaly = true;
                }
                lastDts[si] = pkt->dts;
            }
            const int64_t ts = (pkt->pts != AV_NOPTS_VALUE) ? pkt->pts : pkt->dts;
            if (ts != AV_NOPTS_VALUE) {
                const AVRational tb = inCtx->streams[si]->time_base;
                const int64_t endTs = ts + qMax<int64_t>(0, pkt->duration);
                const int64_t ms = av_rescale_q(endTs, tb, AVRational{1, 1000});
                if (ms > maxEndMs) maxEndMs = ms;
            }
        }
        if ((scanCount & 127) == 0 && hdr.fileSize > 0 && inCtx->pb) {
            const int64_t pos = avio_tell(inCtx->pb);
            if (pos >= 0) {
                const int pct = 18 + static_cast<int>(qMin<int64_t>(40, (pos * 40) / hdr.fileSize));
                report(pct, QCoreApplication::translate("Obscam", "Scanning packets..."));
            }
        }
        av_packet_unref(pkt);
    }

    res.packetsRead = scanCount;
    const qint64 headerDurMs = (inCtx->duration != AV_NOPTS_VALUE && inCtx->duration > 0)
                                   ? (inCtx->duration / 1000)
                                   : 0;
    res.durationMs = (maxEndMs > 0) ? maxEndMs : headerDurMs;

    if (scanCount == 0) {
        res.status = RecoveryStatus::CorruptUnrecoverable;
        res.headline = QCoreApplication::translate("Obscam", "No salvageable packets found");
        res.detail = readError
                         ? QCoreApplication::translate("Obscam", "Reading failed before any packet was recovered: %1").arg(readErrorMsg)
                         : QCoreApplication::translate("Obscam", "The file contains no readable audio or video packets.");
        return res;
    }
    if (readError) {
        needsRepair = true;
        reasons << QCoreApplication::translate("Obscam", "stream read error before EOF (%1)").arg(readErrorMsg);
    }
    if (corruptPackets > 0) {
        needsRepair = true;
        reasons << QCoreApplication::translate("Obscam", "%1 corrupt packet(s)").arg(corruptPackets);
    }
    if (dtsAnomaly) {
        needsRepair = true;
        reasons << QCoreApplication::translate("Obscam", "non-monotonic timestamps");
    }
    if (hdr.isMp4Family && hdr.mp4HasMoof && !readError && inCtx->duration == AV_NOPTS_VALUE) {
        reasons << QCoreApplication::translate("Obscam", "unfinalized fragmented MP4");
    }

    if (!needsRepair) {
        res.status = RecoveryStatus::Intact;
        res.headline = QCoreApplication::translate("Obscam", "File is intact — no repair needed");
        res.detail = QCoreApplication::translate("Obscam", "%1 (%2 packets verified). Original file was left untouched.")
                         .arg(describeStreams(inCtx, inFi.suffix(), res.durationMs))
                         .arg(scanCount);
        report(100, QCoreApplication::translate("Obscam", "Complete"));
        Log::info(kLogCategory, QStringLiteral("Inspect '%1': intact (%2 packets)").arg(res.inputPath).arg(scanCount));
        return res;
    }

    // Pass 2: reopen cleanly and stream-copy valid packets to a new file.
    avformat_close_input(&inCtx);
    report(60, QCoreApplication::translate("Obscam", "Remuxing salvageable streams..."));
    AVDictionary *reopenOpts = nullptr;
    av_dict_set(&reopenOpts, "err_detect", "ignore_err", 0);
    rc = avformat_open_input(&inCtx, inUtf8.c_str(), nullptr, &reopenOpts);
    av_dict_free(&reopenOpts);
    if (rc < 0 || !inCtx) {
        res.status = RecoveryStatus::CorruptUnrecoverable;
        res.headline = QCoreApplication::translate("Obscam", "Unable to reopen file for remux");
        res.detail = avErrStr(rc);
        return res;
    }
    inCtx->flags |= AVFMT_FLAG_GENPTS;
    if (avformat_find_stream_info(inCtx, nullptr) < 0 || inCtx->nb_streams == 0) {
        res.status = RecoveryStatus::CorruptUnrecoverable;
        res.headline = QCoreApplication::translate("Obscam", "No readable media streams");
        return res;
    }

    QString outExt = inFi.suffix().toLower();
    const char *muxName = nullptr;
    if (outExt == QLatin1String("mp4") || outExt == QLatin1String("m4v")) {
        outExt = QStringLiteral("mp4");
        muxName = "mp4";
    } else if (outExt == QLatin1String("avi")) {
        muxName = "avi";
    } else if (outExt == QLatin1String("mkv")) {
        muxName = "matroska";
    } else if (outExt == QLatin1String("mov")) {
        muxName = "mov";
    } else {
        outExt = QStringLiteral("mkv");
        muxName = "matroska";
    }

    const QString outPath = uniqueFixedPath(inFi, outExt);
    const std::string outUtf8 = outPath.toUtf8().toStdString();
    AVFormatContext *outCtx = nullptr;
    rc = avformat_alloc_output_context2(&outCtx, nullptr, muxName, outUtf8.c_str());
    if (rc < 0 || !outCtx) {
        res.status = RecoveryStatus::CorruptUnrecoverable;
        res.headline = QCoreApplication::translate("Obscam", "Failed to create output container");
        res.detail = avErrStr(rc);
        return res;
    }
    bool keepOutput = false;
    struct OutGuard {
        AVFormatContext **p;
        const QString *path;
        bool *keep;
        ~OutGuard()
        {
            if (p && *p) {
                if (!((*p)->oformat->flags & AVFMT_NOFILE) && (*p)->pb) {
                    avio_closep(&(*p)->pb);
                }
                avformat_free_context(*p);
                *p = nullptr;
            }
            if (keep && !*keep && path && !path->isEmpty()) {
                QFile::remove(*path);
            }
        }
    } outGuard{&outCtx, &outPath, &keepOutput};

    std::vector<int> streamMap(inCtx->nb_streams, -1);
    int outStreamIdx = 0;
    for (unsigned int i = 0; i < inCtx->nb_streams; ++i) {
        const AVStream *inSt = inCtx->streams[i];
        const AVMediaType mt = inSt->codecpar->codec_type;
        if (mt != AVMEDIA_TYPE_VIDEO && mt != AVMEDIA_TYPE_AUDIO) {
            continue;
        }
        AVStream *outSt = avformat_new_stream(outCtx, nullptr);
        if (!outSt) continue;
        if (avcodec_parameters_copy(outSt->codecpar, inSt->codecpar) < 0) continue;
        outSt->codecpar->codec_tag = 0;
        outSt->time_base = inSt->time_base;
        outSt->avg_frame_rate = inSt->avg_frame_rate;
        outSt->r_frame_rate = inSt->r_frame_rate;
        streamMap[i] = outStreamIdx++;
    }
    if (outStreamIdx == 0) {
        res.status = RecoveryStatus::CorruptUnrecoverable;
        res.headline = QCoreApplication::translate("Obscam", "No audio or video streams to recover");
        return res;
    }

    if (!(outCtx->oformat->flags & AVFMT_NOFILE)) {
        rc = avio_open(&outCtx->pb, outUtf8.c_str(), AVIO_FLAG_WRITE);
        if (rc < 0) {
            res.status = RecoveryStatus::OpenFailed;
            res.headline = QCoreApplication::translate("Obscam", "Unable to write output file");
            res.detail = avErrStr(rc);
            return res;
        }
    }

    AVDictionary *muxOpts = nullptr;
    if (outExt == QLatin1String("mp4") || outExt == QLatin1String("mov")) {
        av_dict_set(&muxOpts, "movflags", "+faststart", 0);
    }
    rc = avformat_write_header(outCtx, &muxOpts);
    av_dict_free(&muxOpts);
    if (rc < 0) {
        res.status = RecoveryStatus::CorruptUnrecoverable;
        res.headline = QCoreApplication::translate("Obscam", "Failed to write repaired header");
        res.detail = avErrStr(rc);
        return res;
    }

    std::vector<int64_t> prevOutDts(static_cast<size_t>(outStreamIdx), AV_NOPTS_VALUE);
    qint64 written = 0;
    qint64 copied = 0;
    while (true) {
        if (isCancelled(cancelFlag)) {
            res.status = RecoveryStatus::Cancelled;
            res.headline = QCoreApplication::translate("Obscam", "Cancelled");
            return res;
        }
        rc = av_read_frame(inCtx, pkt);
        if (rc < 0) {
            break;
        }
        ++copied;
        if (pkt->flags & AV_PKT_FLAG_CORRUPT) {
            av_packet_unref(pkt);
            continue;
        }
        const int inIdx = pkt->stream_index;
        if (inIdx < 0 || static_cast<unsigned int>(inIdx) >= streamMap.size() || streamMap[inIdx] < 0) {
            av_packet_unref(pkt);
            continue;
        }
        const int oIdx = streamMap[inIdx];
        const AVStream *inSt = inCtx->streams[inIdx];
        const AVStream *outSt = outCtx->streams[oIdx];

        pkt->stream_index = oIdx;
        av_packet_rescale_ts(pkt, inSt->time_base, outSt->time_base);
        if (pkt->dts == AV_NOPTS_VALUE && pkt->pts != AV_NOPTS_VALUE) {
            pkt->dts = pkt->pts;
        } else if (pkt->pts == AV_NOPTS_VALUE && pkt->dts != AV_NOPTS_VALUE) {
            pkt->pts = pkt->dts;
        } else if (pkt->dts == AV_NOPTS_VALUE) {
            pkt->dts = (prevOutDts[oIdx] == AV_NOPTS_VALUE) ? 0 : (prevOutDts[oIdx] + 1);
            pkt->pts = pkt->dts;
        }
        if (prevOutDts[oIdx] != AV_NOPTS_VALUE && pkt->dts <= prevOutDts[oIdx]) {
            const int64_t shift = (prevOutDts[oIdx] + 1) - pkt->dts;
            pkt->dts += shift;
            if (pkt->pts < pkt->dts) {
                pkt->pts = pkt->dts;
            }
        }
        if (pkt->pts < pkt->dts) {
            pkt->pts = pkt->dts;
        }
        prevOutDts[oIdx] = pkt->dts;
        pkt->pos = -1;

        if (av_interleaved_write_frame(outCtx, pkt) >= 0) {
            ++written;
        }
        av_packet_unref(pkt);

        if ((copied & 127) == 0 && scanCount > 0) {
            const int pct = 60 + static_cast<int>(qMin<qint64>(35, (copied * 35) / scanCount));
            report(pct, QCoreApplication::translate("Obscam", "Remuxing salvageable streams..."));
        }
    }

    report(96, QCoreApplication::translate("Obscam", "Finalizing container index..."));
    if (written == 0) {
        res.status = RecoveryStatus::CorruptUnrecoverable;
        res.headline = QCoreApplication::translate("Obscam", "No valid packets could be remuxed");
        res.detail = QCoreApplication::translate("Obscam", "All packets in the file were damaged or rejected by the muxer.");
        return res;
    }

    rc = av_write_trailer(outCtx);
    if (rc < 0) {
        res.status = RecoveryStatus::CorruptUnrecoverable;
        res.headline = QCoreApplication::translate("Obscam", "Failed to finalize repaired file");
        res.detail = avErrStr(rc);
        return res;
    }

    keepOutput = true;
    res.status = RecoveryStatus::Recovered;
    res.outputPath = outPath;
    res.packetsWritten = written;
    res.headline = QCoreApplication::translate("Obscam", "Recovered: %1").arg(QFileInfo(outPath).fileName());
    res.detail = QCoreApplication::translate("Obscam", "Detected %1. Saved %2 of %3 packets (%4) without modifying the original file.")
                     .arg(reasons.join(QStringLiteral(", ")))
                     .arg(written)
                     .arg(scanCount)
                     .arg(fmtDuration(res.durationMs));
    report(100, QCoreApplication::translate("Obscam", "Done"));
    Log::info(kLogCategory, QStringLiteral("Recovered '%1' -> '%2' (%3/%4 packets)")
                                .arg(res.inputPath, outPath).arg(written).arg(scanCount));
    return res;
}

} // namespace obscam::media
