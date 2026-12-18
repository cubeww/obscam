#include "media/MediaProbe.h"

#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QImageReader>
#include <QtGlobal>
#include <cmath>
#include <cstring>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/avutil.h>
#include <libavutil/error.h>
#include <libavutil/rational.h>
}

namespace obscam::media {
namespace {

QString avErrString(int err)
{
    char buf[AV_ERROR_MAX_STRING_SIZE]{};
    av_strerror(err, buf, sizeof(buf));
    return QString::fromUtf8(buf);
}

QString formatByteSizeCompact(qint64 bytes)
{
    if (bytes < 0) {
        return QStringLiteral("0.0KB");
    }
    const double kb = static_cast<double>(bytes) / 1024.0;
    if (kb < 1024.0) {
        return QString::number(kb, 'f', 1) + QStringLiteral("KB");
    }
    const double mb = kb / 1024.0;
    if (mb < 1024.0) {
        return QString::number(mb, 'f', 1) + QStringLiteral("MB");
    }
    return QString::number(mb / 1024.0, 'f', 1) + QStringLiteral("GB");
}

QString formatRoundedHms(qint64 ms)
{
    const qint64 sec = (qMax<qint64>(0, ms) + 500) / 1000;
    const qint64 h = sec / 3600;
    const qint64 m = (sec % 3600) / 60;
    const qint64 s = sec % 60;
    return QStringLiteral("%1:%2:%3")
        .arg(h, 2, 10, QLatin1Char('0'))
        .arg(m, 2, 10, QLatin1Char('0'))
        .arg(s, 2, 10, QLatin1Char('0'));
}

QString normalizeCodecName(AVCodecID id)
{
    switch (id) {
    case AV_CODEC_ID_NONE:
        return {};
    case AV_CODEC_ID_H264:
        return QStringLiteral("H264");
    case AV_CODEC_ID_HEVC:
        return QStringLiteral("HEVC");
    case AV_CODEC_ID_MPEG4:
        return QStringLiteral("MPEG4");
    case AV_CODEC_ID_MJPEG:
        return QStringLiteral("MJPEG");
    case AV_CODEC_ID_RAWVIDEO:
        return QStringLiteral("RAW");
    case AV_CODEC_ID_VP8:
        return QStringLiteral("VP8");
    case AV_CODEC_ID_VP9:
        return QStringLiteral("VP9");
    case AV_CODEC_ID_AV1:
        return QStringLiteral("AV1");
    case AV_CODEC_ID_MP3:
        return QStringLiteral("MP3");
    case AV_CODEC_ID_MP2:
        return QStringLiteral("MP2");
    case AV_CODEC_ID_AAC:
        return QStringLiteral("AAC");
    case AV_CODEC_ID_FLAC:
        return QStringLiteral("FLAC");
    case AV_CODEC_ID_OPUS:
        return QStringLiteral("OPUS");
    case AV_CODEC_ID_VORBIS:
        return QStringLiteral("VORBIS");
    default: {
        const char *name = avcodec_get_name(id);
        if (!name || !*name) {
            return {};
        }
        const QString qname = QString::fromLatin1(name);
        if (qname.startsWith(QLatin1String("pcm_"), Qt::CaseInsensitive)) {
            return QStringLiteral("PCM");
        }
        return qname.toUpper();
    }
    }
}

int detectImageBitDepth(const QString &filePath, const QByteArray &fmt, QImage::Format qfmt)
{
    const QByteArray lower = fmt.toLower();
    if (lower == "png") {
        QFile f(filePath);
        if (f.open(QIODevice::ReadOnly)) {
            const QByteArray hdr = f.read(26);
            static constexpr unsigned char kSig[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
            if (hdr.size() >= 26
                && std::memcmp(hdr.constData(), kSig, 8) == 0
                && std::memcmp(hdr.constData() + 12, "IHDR", 4) == 0) {
                const int bpc = static_cast<unsigned char>(hdr[24]);
                const int colorType = static_cast<unsigned char>(hdr[25]);
                int channels = 0;
                switch (colorType) {
                case 0: channels = 1; break; // grayscale
                case 2: channels = 3; break; // RGB
                case 3: channels = 1; break; // indexed
                case 4: channels = 2; break; // grayscale + alpha
                case 6: channels = 4; break; // RGBA
                default: break;
                }
                if (bpc > 0 && channels > 0) {
                    return bpc * channels;
                }
            }
        }
    } else if (lower == "bmp") {
        QFile f(filePath);
        if (f.open(QIODevice::ReadOnly)) {
            const QByteArray hdr = f.read(30);
            if (hdr.size() >= 30 && hdr[0] == 'B' && hdr[1] == 'M') {
                const auto *u = reinterpret_cast<const unsigned char *>(hdr.constData());
                const int bpp = static_cast<int>(u[28]) | (static_cast<int>(u[29]) << 8);
                if (bpp > 0) {
                    return bpp;
                }
            }
        }
    } else if (lower == "jpeg" || lower == "jpg") {
        if (qfmt == QImage::Format_Grayscale8) {
            return 8;
        }
        return 24;
    }

    switch (qfmt) {
    case QImage::Format_Mono:
    case QImage::Format_MonoLSB:
        return 1;
    case QImage::Format_Indexed8:
    case QImage::Format_Grayscale8:
        return 8;
    case QImage::Format_Grayscale16:
    case QImage::Format_RGB16:
        return 16;
    case QImage::Format_RGB888:
    case QImage::Format_BGR888:
    case QImage::Format_RGB32:
        return 24;
    case QImage::Format_ARGB32:
    case QImage::Format_ARGB32_Premultiplied:
    case QImage::Format_RGBA8888:
    case QImage::Format_RGBA8888_Premultiplied:
        return 32;
    case QImage::Format_RGBX8888:
        return 24;
    case QImage::Format_RGBA64:
    case QImage::Format_RGBA64_Premultiplied:
        return 64;
    default:
        return 24;
    }
}

MediaInfo probeImage(const QString &filePath)
{
    MediaInfo info;
    info.probed = true;
    info.kind = MediaKind::Image;

    const QString ext = QFileInfo(filePath).suffix().toUpper();
    info.formatLabel = (ext == QLatin1String("JPEG")) ? QStringLiteral("JPG") : ext;

    QImageReader reader(filePath);
    reader.setAutoTransform(true);
    const QByteArray fmt = reader.format();
    if (!fmt.isEmpty()) {
        QString label = QString::fromLatin1(fmt).toUpper();
        if (label == QLatin1String("JPEG")) {
            label = QStringLiteral("JPG");
        }
        info.formatLabel = label;
    }

    QSize sz = reader.size();
    const QImage::Format qfmt = reader.imageFormat();
    if (!sz.isValid()) {
        const QImage img = reader.read();
        if (img.isNull()) {
            info.valid = false;
            info.error = reader.errorString();
            return info;
        }
        sz = img.size();
        info.bitDepth = detectImageBitDepth(filePath, fmt, img.format());
    } else {
        info.bitDepth = detectImageBitDepth(filePath, fmt, qfmt);
    }

    info.width = sz.width();
    info.height = sz.height();
    info.valid = (info.width > 0 && info.height > 0);
    if (!info.valid) {
        info.error = QCoreApplication::translate("Obscam", "Invalid image dimensions.");
    }
    return info;
}

struct FormatGuard {
    AVFormatContext *ctx = nullptr;
    ~FormatGuard()
    {
        if (ctx) {
            avformat_close_input(&ctx);
        }
    }
};

MediaInfo probeAv(const QString &filePath, MediaKind kind)
{
    MediaInfo info;
    info.probed = true;
    info.kind = kind;

    const QFileInfo fi(filePath);
    const QString ext = fi.suffix().toUpper();
    info.formatLabel = ext;

    FormatGuard guard;
    guard.ctx = avformat_alloc_context();
    if (!guard.ctx) {
        info.error = QCoreApplication::translate("Obscam", "Out of memory.");
        return info;
    }
    guard.ctx->probesize = 2 * 1024 * 1024;
    guard.ctx->max_analyze_duration = 1500000;

    const QByteArray utf8Path = filePath.toUtf8();
    const int openErr = avformat_open_input(&guard.ctx, utf8Path.constData(), nullptr, nullptr);
    if (openErr < 0) {
        info.error = avErrString(openErr);
        return info;
    }

    const int streamErr = avformat_find_stream_info(guard.ctx, nullptr);
    if (streamErr < 0) {
        info.error = avErrString(streamErr);
        return info;
    }

    // Prefer a real video stream over embedded album art.
    int videoIdx = -1;
    for (unsigned i = 0; i < guard.ctx->nb_streams; ++i) {
        const AVStream *st = guard.ctx->streams[i];
        if (st && st->codecpar && st->codecpar->codec_type == AVMEDIA_TYPE_VIDEO
            && (st->disposition & AV_DISPOSITION_ATTACHED_PIC) == 0) {
            videoIdx = static_cast<int>(i);
            break;
        }
    }
    if (videoIdx < 0 && kind == MediaKind::Video) {
        videoIdx = av_find_best_stream(guard.ctx, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
    }
    const int audioIdx = av_find_best_stream(guard.ctx, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);

    if (videoIdx >= 0) {
        AVStream *vs = guard.ctx->streams[videoIdx];
        const AVCodecParameters *vp = vs->codecpar;
        info.width = vp->width;
        info.height = vp->height;
        info.videoCodec = normalizeCodecName(vp->codec_id);

        AVRational fr = av_guess_frame_rate(guard.ctx, vs, nullptr);
        if (fr.num <= 0 || fr.den <= 0) {
            fr = vs->avg_frame_rate;
        }
        if (fr.num <= 0 || fr.den <= 0) {
            fr = vs->r_frame_rate;
        }
        if (fr.num > 0 && fr.den > 0) {
            const double val = av_q2d(fr);
            if (val > 0.0 && val < 10000.0) {
                info.fps = val;
            }
        }
    }

    if (audioIdx >= 0) {
        const AVStream *as = guard.ctx->streams[audioIdx];
        const AVCodecParameters *ap = as->codecpar;
        info.hasAudio = true;
        info.audioCodec = normalizeCodecName(ap->codec_id);
        info.sampleRate = ap->sample_rate;
        info.channels = ap->ch_layout.nb_channels;
    }

    if (guard.ctx->duration != AV_NOPTS_VALUE && guard.ctx->duration > 0) {
        info.durationMs = av_rescale_q(guard.ctx->duration, AV_TIME_BASE_Q, AVRational{1, 1000});
    } else {
        const int refIdx = (kind == MediaKind::Video && videoIdx >= 0) ? videoIdx : audioIdx;
        if (refIdx >= 0) {
            const AVStream *rs = guard.ctx->streams[refIdx];
            if (rs->duration != AV_NOPTS_VALUE && rs->duration > 0) {
                info.durationMs = av_rescale_q(rs->duration, rs->time_base, AVRational{1, 1000});
            }
        }
    }

    info.bitrateBps = 0;
    if (kind == MediaKind::Audio && audioIdx >= 0 && guard.ctx->streams[audioIdx]->codecpar->bit_rate > 0) {
        info.bitrateBps = guard.ctx->streams[audioIdx]->codecpar->bit_rate;
    }
    if (info.bitrateBps <= 0) {
        info.bitrateBps = guard.ctx->bit_rate;
    }
    if (info.bitrateBps <= 0 && info.durationMs > 0) {
        const qint64 bytes = fi.size();
        if (bytes > 0) {
            info.bitrateBps = (bytes * 8LL * 1000LL) / info.durationMs;
        }
    }

    if (guard.ctx->iformat && guard.ctx->iformat->name && info.formatLabel.isEmpty()) {
        const QString name = QString::fromLatin1(guard.ctx->iformat->name);
        info.formatLabel = name.section(QLatin1Char(','), 0, 0).toUpper();
    }

    info.valid = (kind == MediaKind::Video) ? (videoIdx >= 0 && info.width > 0 && info.height > 0)
                                            : (audioIdx >= 0);
    if (!info.valid && info.error.isEmpty()) {
        info.error = (kind == MediaKind::Video)
                         ? QCoreApplication::translate("Obscam", "No readable video stream.")
                         : QCoreApplication::translate("Obscam", "No readable audio stream.");
    }
    return info;
}

} // namespace

QString MediaInfo::formatInspectorText(qint64 fileSizeBytes) const
{
    if (!probed) {
        return QCoreApplication::translate("Obscam", "Loading...");
    }
    if (!valid) {
        return QCoreApplication::translate("Obscam", "Unable to read media info");
    }

    QStringList lines;
    if (kind == MediaKind::Video) {
        QString line1;
        if (width > 0 && height > 0) {
            line1 = QStringLiteral("%1x%2").arg(width).arg(height);
        }
        if (!videoCodec.isEmpty()) {
            line1 = line1.isEmpty() ? videoCodec : (line1 + QStringLiteral(", ") + videoCodec);
        }
        if (!line1.isEmpty()) {
            lines.append(line1);
        }

        QStringList rateParts;
        if (bitrateBps >= 100000) {
            rateParts.append(QString::number(static_cast<double>(bitrateBps) / 1000000.0, 'f', 1) + QStringLiteral("Mbps"));
        } else if (bitrateBps > 0) {
            rateParts.append(QString::number(qMax<qint64>(1, bitrateBps / 1000)) + QStringLiteral("kbps"));
        }
        if (fps > 0.0) {
            const double rounded = std::round(fps);
            if (std::abs(fps - rounded) < 0.05) {
                rateParts.append(QString::number(static_cast<int>(rounded)) + QStringLiteral("fps"));
            } else {
                rateParts.append(QString::number(fps, 'f', 2) + QStringLiteral("fps"));
            }
        }
        if (!rateParts.isEmpty()) {
            lines.append(rateParts.join(QStringLiteral(", ")));
        }
        lines.append(formatRoundedHms(durationMs));
    } else if (kind == MediaKind::Audio) {
        QStringList parts;
        if (sampleRate > 0) {
            parts.append(QString::number(static_cast<double>(sampleRate) / 1000.0, 'f', 1) + QStringLiteral("khz"));
        }
        if (channels > 0) {
            parts.append(QStringLiteral("%1ch").arg(channels));
        }
        if (!audioCodec.isEmpty()) {
            parts.append(audioCodec);
        }
        if (!parts.isEmpty()) {
            lines.append(parts.join(QStringLiteral(", ")));
        }
        if (bitrateBps > 0 && audioCodec != QLatin1String("PCM")) {
            lines.append(QString::number(qMax<qint64>(1, bitrateBps / 1000)) + QStringLiteral("kbps"));
        }
        lines.append(formatRoundedHms(durationMs));
    } else {
        QString line1;
        if (width > 0 && height > 0) {
            line1 = QStringLiteral("%1x%2").arg(width).arg(height);
        }
        if (bitDepth > 0) {
            const QString depthStr = QStringLiteral("%1bit").arg(bitDepth);
            line1 = line1.isEmpty() ? depthStr : (line1 + QStringLiteral(", ") + depthStr);
        }
        if (!line1.isEmpty()) {
            lines.append(line1);
        }
        if (!formatLabel.isEmpty()) {
            lines.append(formatLabel);
        }
        lines.append(formatByteSizeCompact(fileSizeBytes));
    }

    return lines.isEmpty() ? QStringLiteral("-") : lines.join(QLatin1Char('\n'));
}

bool MediaProbe::classifyExtension(const QString &pathOrExt, MediaKind *outKind)
{
    QString ext = pathOrExt;
    const int dot = ext.lastIndexOf(QLatin1Char('.'));
    if (dot >= 0) {
        ext = ext.mid(dot + 1);
    }
    ext = ext.toLower();
    if (ext.isEmpty()) {
        return false;
    }

    if (ext == QLatin1String("mp4") || ext == QLatin1String("avi")
        || ext == QLatin1String("m4v") || ext == QLatin1String("mov")
        || ext == QLatin1String("mkv")) {
        if (outKind) {
            *outKind = MediaKind::Video;
        }
        return true;
    }
    if (ext == QLatin1String("mp3") || ext == QLatin1String("wav")) {
        if (outKind) {
            *outKind = MediaKind::Audio;
        }
        return true;
    }
    if (ext == QLatin1String("png") || ext == QLatin1String("jpg")
        || ext == QLatin1String("jpeg") || ext == QLatin1String("bmp")) {
        if (outKind) {
            *outKind = MediaKind::Image;
        }
        return true;
    }
    return false;
}

QStringList MediaProbe::supportedExtensionsFor(MediaKind kind)
{
    switch (kind) {
    case MediaKind::Video:
        return {QStringLiteral("mp4"), QStringLiteral("avi"), QStringLiteral("m4v"),
                QStringLiteral("mov"), QStringLiteral("mkv")};
    case MediaKind::Audio:
        return {QStringLiteral("mp3"), QStringLiteral("wav")};
    case MediaKind::Image:
        return {QStringLiteral("png"), QStringLiteral("jpg"), QStringLiteral("jpeg"),
                QStringLiteral("bmp")};
    }
    return {};
}

MediaInfo MediaProbe::probe(const QString &filePath, MediaKind kind)
{
    if (filePath.isEmpty()) {
        MediaInfo empty;
        empty.probed = true;
        empty.kind = kind;
        return empty;
    }
    if (kind == MediaKind::Image) {
        return probeImage(filePath);
    }
    return probeAv(filePath, kind);
}

bool MediaProbe::verifyDecodableFile(const QString &filePath,
                                     bool requireVideo,
                                     bool requireAudio,
                                     QString *errorOut)
{
    auto fail = [&](const QString &msg) -> bool {
        if (errorOut) *errorOut = msg;
        return false;
    };

    const QFileInfo fi(filePath);
    if (filePath.isEmpty() || !fi.exists() || fi.size() <= 0) {
        return fail(QCoreApplication::translate("Obscam", "Recorded file is missing or empty."));
    }

    FormatGuard guard;
    guard.ctx = avformat_alloc_context();
    if (!guard.ctx) {
        return fail(QCoreApplication::translate("Obscam", "Out of memory verifying recorded file."));
    }
    guard.ctx->probesize = 2 * 1024 * 1024;
    guard.ctx->max_analyze_duration = 1500000;

    const QByteArray utf8 = filePath.toUtf8();
    int rc = avformat_open_input(&guard.ctx, utf8.constData(), nullptr, nullptr);
    if (rc < 0) {
        return fail(QCoreApplication::translate("Obscam", "Recorded file could not be opened (%1).").arg(avErrString(rc)));
    }
    rc = avformat_find_stream_info(guard.ctx, nullptr);
    if (rc < 0 || guard.ctx->nb_streams == 0) {
        return fail(QCoreApplication::translate("Obscam", "Recorded file contains no media streams."));
    }

    int vIdx = -1;
    int aIdx = -1;
    for (unsigned i = 0; i < guard.ctx->nb_streams; ++i) {
        const AVStream *st = guard.ctx->streams[i];
        if (!st || !st->codecpar) continue;
        if (vIdx < 0 && st->codecpar->codec_type == AVMEDIA_TYPE_VIDEO
            && (st->disposition & AV_DISPOSITION_ATTACHED_PIC) == 0) {
            vIdx = static_cast<int>(i);
        } else if (aIdx < 0 && st->codecpar->codec_type == AVMEDIA_TYPE_AUDIO) {
            aIdx = static_cast<int>(i);
        }
    }

    if (requireVideo && vIdx < 0) {
        return fail(QCoreApplication::translate("Obscam", "Recorded video file contains no video stream."));
    }
    if (requireAudio && aIdx < 0) {
        return fail(QCoreApplication::translate("Obscam", "Recorded audio file contains no audio stream."));
    }

    AVCodecContext *vDec = nullptr;
    AVCodecContext *aDec = nullptr;
    AVPacket *pkt = av_packet_alloc();
    AVFrame *frame = av_frame_alloc();
    auto cleanup = [&]() {
        if (frame) av_frame_free(&frame);
        if (pkt) av_packet_free(&pkt);
        if (aDec) avcodec_free_context(&aDec);
        if (vDec) avcodec_free_context(&vDec);
    };
    if (!pkt || !frame) {
        cleanup();
        return fail(QCoreApplication::translate("Obscam", "Out of memory verifying recorded file."));
    }

    if (requireVideo) {
        const AVStream *vs = guard.ctx->streams[vIdx];
        const AVCodec *vc = avcodec_find_decoder(vs->codecpar->codec_id);
        if (!vc) {
            cleanup();
            return fail(QCoreApplication::translate("Obscam", "Unsupported video codec in recorded file."));
        }
        vDec = avcodec_alloc_context3(vc);
        if (!vDec || avcodec_parameters_to_context(vDec, vs->codecpar) < 0 || avcodec_open2(vDec, vc, nullptr) < 0) {
            cleanup();
            return fail(QCoreApplication::translate("Obscam", "Failed to initialize video decoder for verification."));
        }
    }
    if (requireAudio) {
        const AVStream *as = guard.ctx->streams[aIdx];
        const AVCodec *ac = avcodec_find_decoder(as->codecpar->codec_id);
        if (!ac) {
            cleanup();
            return fail(QCoreApplication::translate("Obscam", "Unsupported audio codec in recorded file."));
        }
        aDec = avcodec_alloc_context3(ac);
        if (!aDec || avcodec_parameters_to_context(aDec, as->codecpar) < 0 || avcodec_open2(aDec, ac, nullptr) < 0) {
            cleanup();
            return fail(QCoreApplication::translate("Obscam", "Failed to initialize audio decoder for verification."));
        }
    }

    bool gotVideo = !requireVideo;
    bool gotAudio = !requireAudio;
    int packetsRead = 0;
    while (!(gotVideo && gotAudio) && packetsRead < 512) {
        const int r = av_read_frame(guard.ctx, pkt);
        if (r < 0) {
            break;
        }
        ++packetsRead;
        if (!gotVideo && pkt->stream_index == vIdx) {
            if (avcodec_send_packet(vDec, pkt) >= 0) {
                if (avcodec_receive_frame(vDec, frame) == 0) {
                    gotVideo = true;
                    av_frame_unref(frame);
                }
            }
        } else if (!gotAudio && pkt->stream_index == aIdx) {
            if (avcodec_send_packet(aDec, pkt) >= 0) {
                if (avcodec_receive_frame(aDec, frame) == 0) {
                    gotAudio = true;
                    av_frame_unref(frame);
                }
            }
        }
        av_packet_unref(pkt);
    }

    if (!gotVideo && vDec && avcodec_send_packet(vDec, nullptr) >= 0) {
        if (avcodec_receive_frame(vDec, frame) == 0) {
            gotVideo = true;
            av_frame_unref(frame);
        }
    }
    if (!gotAudio && aDec && avcodec_send_packet(aDec, nullptr) >= 0) {
        if (avcodec_receive_frame(aDec, frame) == 0) {
            gotAudio = true;
            av_frame_unref(frame);
        }
    }

    cleanup();
    if (!gotVideo) {
        return fail(QCoreApplication::translate("Obscam", "Recorded file contains no decodable video frames."));
    }
    if (!gotAudio) {
        return fail(QCoreApplication::translate("Obscam", "Recorded file contains no decodable audio frames."));
    }
    return true;
}

} // namespace obscam::media
