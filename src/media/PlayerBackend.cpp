#include "media/PlayerBackend.h"

#include <QAudio>
#include <QAudioDevice>
#include <QAudioFormat>
#include <QAudioSink>
#include <QCoreApplication>
#include <QFileInfo>
#include <QIODevice>
#include <QMediaDevices>
#include <QMetaObject>
#include <QtGlobal>
#include <algorithm>
#include <cmath>
#include <cstring>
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

constexpr int kOutSampleRate = 48000;
constexpr int kOutChannels = 2;
constexpr int kOutBytesPerSample = 2; // Int16
constexpr int kMaxVideoQueue = 16;
constexpr int kMaxAudioBufferBytes = kOutSampleRate * kOutChannels * kOutBytesPerSample / 2; // ~0.5 s
constexpr int kMaxDecodeDim = 2560;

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

struct WorkerFfmpegState {
    AVFormatContext *fmt = nullptr;
    AVCodecContext *vDec = nullptr;
    AVCodecContext *aDec = nullptr;
    SwsContext *sws = nullptr;
    SwrContext *swr = nullptr;
    AVPacket *pkt = nullptr;
    AVFrame *frame = nullptr;
    AVFrame *holdFrame = nullptr;

    int videoIdx = -1;
    int audioIdx = -1;
    double baseStartSec = 0.0;
    double durationSec = 0.0;
    double frameDurSec = 1.0 / 30.0;
    double lastVideoPts = 0.0;

    int swsSrcW = 0;
    int swsSrcH = 0;
    int swsSrcFmt = AV_PIX_FMT_NONE;
    int swsDstW = 0;
    int swsDstH = 0;
    double swrConfiguredRate = 0.0;
    std::vector<uint8_t> pcmScratch;

    void closeInput()
    {
        if (swr) swr_free(&swr);
        if (sws) {
            sws_freeContext(sws);
            sws = nullptr;
        }
        if (aDec) avcodec_free_context(&aDec);
        if (vDec) avcodec_free_context(&vDec);
        if (fmt) avformat_close_input(&fmt);
        if (holdFrame) av_frame_unref(holdFrame);
        videoIdx = -1;
        audioIdx = -1;
        baseStartSec = 0.0;
        durationSec = 0.0;
        frameDurSec = 1.0 / 30.0;
        lastVideoPts = 0.0;
        swsSrcW = swsSrcH = swsDstW = swsDstH = 0;
        swsSrcFmt = AV_PIX_FMT_NONE;
        swrConfiguredRate = 0.0;
    }

    ~WorkerFfmpegState()
    {
        closeInput();
        if (holdFrame) av_frame_free(&holdFrame);
        if (frame) av_frame_free(&frame);
        if (pkt) av_packet_free(&pkt);
    }

    bool ensureBuffers()
    {
        if (!pkt) pkt = av_packet_alloc();
        if (!frame) frame = av_frame_alloc();
        if (!holdFrame) holdFrame = av_frame_alloc();
        return pkt && frame && holdFrame;
    }

    bool ensureSwr(double rate)
    {
        if (!aDec) {
            return false;
        }
        if (swr && std::fabs(swrConfiguredRate - rate) < 1e-4) {
            return true;
        }
        if (swr) {
            swr_free(&swr);
        }
        const int srcRate = qMax(1000, aDec->sample_rate);
        const int effInRate = qBound(1000, static_cast<int>(std::llround(srcRate * rate)), 384000);
        AVChannelLayout outLayout{};
        av_channel_layout_default(&outLayout, kOutChannels);
        AVChannelLayout inLayout{};
        if (aDec->ch_layout.nb_channels > 0) {
            av_channel_layout_copy(&inLayout, &aDec->ch_layout);
        } else {
            av_channel_layout_default(&inLayout, 2);
        }
        const int err = swr_alloc_set_opts2(&swr, &outLayout, AV_SAMPLE_FMT_S16, kOutSampleRate,
                                            &inLayout, aDec->sample_fmt, effInRate, 0, nullptr);
        av_channel_layout_uninit(&outLayout);
        av_channel_layout_uninit(&inLayout);
        if (err < 0 || !swr || swr_init(swr) < 0) {
            if (swr) swr_free(&swr);
            return false;
        }
        swrConfiguredRate = rate;
        return true;
    }

    QImage frameToImage(const AVFrame *f)
    {
        if (!f || f->width <= 0 || f->height <= 0 || f->format == AV_PIX_FMT_NONE) {
            return {};
        }
        QSize dst(f->width, f->height);
        if (dst.width() > kMaxDecodeDim || dst.height() > kMaxDecodeDim) {
            dst = dst.scaled(kMaxDecodeDim, kMaxDecodeDim, Qt::KeepAspectRatio);
        }
        if (!sws || swsSrcW != f->width || swsSrcH != f->height || swsSrcFmt != f->format
            || swsDstW != dst.width() || swsDstH != dst.height()) {
            if (sws) sws_freeContext(sws);
            sws = sws_getContext(f->width, f->height, static_cast<AVPixelFormat>(f->format),
                                 dst.width(), dst.height(), AV_PIX_FMT_RGBA,
                                 SWS_BILINEAR, nullptr, nullptr, nullptr);
            swsSrcW = f->width;
            swsSrcH = f->height;
            swsSrcFmt = f->format;
            swsDstW = dst.width();
            swsDstH = dst.height();
        }
        if (!sws) {
            return {};
        }
        QImage img(dst, QImage::Format_RGBA8888);
        if (img.isNull()) {
            return {};
        }
        uint8_t *dstData[4] = {img.bits(), nullptr, nullptr, nullptr};
        int dstLine[4] = {static_cast<int>(img.bytesPerLine()), 0, 0, 0};
        sws_scale(sws, f->data, f->linesize, 0, f->height, dstData, dstLine);
        return img;
    }

    double videoPtsSec(const AVFrame *f)
    {
        if (f && videoIdx >= 0 && f->best_effort_timestamp != AV_NOPTS_VALUE) {
            const AVStream *vs = fmt->streams[videoIdx];
            const double p = qMax(0.0, static_cast<double>(f->best_effort_timestamp) * av_q2d(vs->time_base) - baseStartSec);
            lastVideoPts = p;
            return p;
        }
        const double p = lastVideoPts;
        lastVideoPts += frameDurSec;
        return p;
    }

    double audioPtsSec(const AVFrame *f, double fallback) const
    {
        if (f && audioIdx >= 0 && f->best_effort_timestamp != AV_NOPTS_VALUE) {
            const AVStream *as = fmt->streams[audioIdx];
            return qMax(0.0, static_cast<double>(f->best_effort_timestamp) * av_q2d(as->time_base) - baseStartSec);
        }
        return fallback;
    }

    QByteArray convertAudio(const AVFrame *f, double rate)
    {
        if (!f || f->nb_samples <= 0 || !ensureSwr(rate)) {
            return {};
        }
        const int maxOut = swr_get_out_samples(swr, f->nb_samples) + 64;
        if (maxOut <= 0) {
            return {};
        }
        const size_t needBytes = static_cast<size_t>(maxOut) * kOutChannels * kOutBytesPerSample;
        if (pcmScratch.size() < needBytes) {
            pcmScratch.resize(needBytes);
        }
        uint8_t *outPtr[1] = {pcmScratch.data()};
        const int got = swr_convert(swr, outPtr, maxOut,
                                    const_cast<const uint8_t **>(f->extended_data), f->nb_samples);
        if (got <= 0) {
            return {};
        }
        const int bytes = got * kOutChannels * kOutBytesPerSample;
        return QByteArray(reinterpret_cast<const char *>(pcmScratch.data()), bytes);
    }
};

} // namespace

PlayerBackend::PlayerBackend(QObject *parent)
    : QObject(parent)
{
    qRegisterMetaType<PlaybackState>("obscam::media::PlaybackState");
    qRegisterMetaType<MediaDescriptor>("obscam::media::MediaDescriptor");

    m_tickTimer.setTimerType(Qt::PreciseTimer);
    m_tickTimer.setInterval(12);
    connect(&m_tickTimer, &QTimer::timeout, this, &PlayerBackend::onTick);

    m_worker = std::thread(&PlayerBackend::workerLoop, this);
}

PlayerBackend::~PlayerBackend()
{
    shutdown();
}

void PlayerBackend::shutdown()
{
    if (m_shuttingDown) {
        return;
    }
    m_shuttingDown = true;
    m_tickTimer.stop();
    destroyAudioSink();
    postCommand(CommandKind::Quit);
    if (m_worker.joinable()) {
        m_worker.join();
    }
}

void PlayerBackend::postCommand(CommandKind kind, const QString &path, double targetSec, bool autoPlay)
{
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (m_cmdKind == CommandKind::Quit) {
            return;
        }
        ++m_serial;
        m_cmdKind = kind;
        m_cmdSerial = m_serial;
        m_cmdPath = path;
        m_cmdSeekSec = targetSec;
        m_cmdAutoPlay = autoPlay;
    }
    m_cv.notify_all();
}

void PlayerBackend::openFile(const QString &filePath, bool autoPlay)
{
    if (m_shuttingDown) {
        return;
    }
    m_tickTimer.stop();
    destroyAudioSink();
    m_desc = MediaDescriptor{};
    m_positionSec = 0.0;
    m_pendingSeekTarget = 0.0;
    m_lastEmittedPosMs = -1;
    m_seeking = true;
    m_trimActive = false;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_workerTrimActive = false;
        m_workerTrimOutSec = 0.0;
    }
    setState(PlaybackState::Closed);
    emit positionChanged(0.0);
    postCommand(CommandKind::Open, filePath, 0.0, autoPlay);
}

void PlayerBackend::closeMedia()
{
    if (m_shuttingDown) {
        return;
    }
    m_tickTimer.stop();
    destroyAudioSink();
    m_desc = MediaDescriptor{};
    m_positionSec = 0.0;
    m_pendingSeekTarget = 0.0;
    m_lastEmittedPosMs = -1;
    m_seeking = false;
    m_trimActive = false;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_workerTrimActive = false;
        m_workerTrimOutSec = 0.0;
    }
    setState(PlaybackState::Closed);
    emit positionChanged(0.0);
    emit mediaClosed();
    postCommand(CommandKind::Close);
}

void PlayerBackend::play()
{
    if (!isLoaded() || m_state == PlaybackState::Playing) {
        return;
    }
    if (m_trimActive && (m_positionSec < m_trimInSec - 0.02 || m_positionSec >= m_trimOutSec - 0.02)) {
        setState(PlaybackState::Playing);
        seek(m_trimInSec);
        return;
    }
    if (!m_trimActive && m_desc.durationSec > 0.0 && m_positionSec >= m_desc.durationSec - m_desc.frameDurationSec * 0.5) {
        setState(PlaybackState::Playing);
        seek(0.0);
        return;
    }
    setState(PlaybackState::Playing);
    if (!m_seeking) {
        startPlaybackClock(m_positionSec);
        if (m_desc.hasAudio) {
            ensureAudioSink();
            if (m_audioSink && m_audioSink->state() == QAudio::SuspendedState) {
                m_audioSink->resume();
                m_audioAnchorSec = m_positionSec;
                m_audioAnchorRate = m_rate;
                m_audioBaseProcessedUs = m_audioSink->processedUSecs();
                m_audioLastProcessedUs = m_audioBaseProcessedUs;
                m_audioAdvanceTimer.restart();
                m_audioClockValid = false;
            } else {
                resetAudioOutput(m_positionSec);
            }
            feedAudioSink();
        }
        m_tickTimer.start();
    }
}

void PlayerBackend::pause()
{
    if (!isLoaded() || m_state != PlaybackState::Playing) {
        return;
    }
    if (!m_seeking) {
        m_positionSec = qBound(seekBoundsMin(), currentClockSec(), seekBoundsMax());
        emit positionChanged(m_positionSec);
    }
    m_tickTimer.stop();
    if (m_audioSink && m_audioSink->state() == QAudio::ActiveState) {
        m_audioSink->suspend();
    }
    setState(PlaybackState::Paused);
}

void PlayerBackend::togglePlayPause()
{
    if (!isLoaded()) {
        return;
    }
    if (m_state == PlaybackState::Playing) {
        pause();
    } else {
        play();
    }
}

void PlayerBackend::stop()
{
    if (!isLoaded()) {
        return;
    }
    m_tickTimer.stop();
    if (m_audioSink) {
        m_audioSink->stop();
        m_audioIo = nullptr;
    }
    setState(PlaybackState::Stopped);
    const double target = m_trimActive ? m_trimInSec : 0.0;
    seek(target);
}

void PlayerBackend::seek(double targetSec)
{
    if (!isLoaded() || m_shuttingDown) {
        return;
    }
    const double clamped = qBound(seekBoundsMin(), targetSec, seekBoundsMax());
    m_pendingSeekTarget = clamped;
    m_positionSec = clamped;
    m_seeking = true;
    m_tickTimer.stop();
    if (m_audioSink) {
        m_audioSink->stop();
        m_audioIo = nullptr;
    }
    m_lastEmittedPosMs = static_cast<qint64>(std::llround(clamped * 1000.0));
    emit positionChanged(clamped);
    postCommand(CommandKind::Seek, {}, clamped, false);
}

void PlayerBackend::stepBySeconds(double deltaSec)
{
    if (!isLoaded()) {
        return;
    }
    const double base = m_seeking ? m_pendingSeekTarget
                                  : (m_state == PlaybackState::Playing ? currentClockSec() : m_positionSec);
    const double target = qBound(seekBoundsMin(), base + deltaSec, seekBoundsMax());
    seek(target);
}

void PlayerBackend::setPlaybackRate(double rate)
{
    const double clamped = qBound(0.25, rate, 3.0);
    if (std::fabs(m_rate - clamped) < 1e-4) {
        return;
    }
    const double cur = (m_state == PlaybackState::Playing && !m_seeking) ? currentClockSec() : m_positionSec;
    m_rate = clamped;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_workerRate = clamped;
        m_workerRateDirty = true;
    }
    emit playbackRateChanged(m_rate);

    if (isLoaded() && !m_seeking) {
        if (m_desc.hasAudio) {
            seek(cur);
        } else if (m_state == PlaybackState::Playing) {
            startPlaybackClock(cur);
        }
    }
}

void PlayerBackend::setVolume(int volume)
{
    const int clamped = qBound(0, volume, 100);
    m_volume = clamped;
    if (clamped > 0) {
        m_lastNonZeroVolume = clamped;
        m_muted = false;
    } else {
        m_muted = true;
    }
    applyAudioVolume();
    emit volumeChanged(this->volume(), m_muted);
}

void PlayerBackend::setMuted(bool muted)
{
    if (m_muted == muted) {
        return;
    }
    if (muted) {
        if (m_volume > 0) {
            m_lastNonZeroVolume = m_volume;
        }
        m_muted = true;
    } else {
        m_muted = false;
        if (m_volume <= 0) {
            m_volume = qBound(1, m_lastNonZeroVolume, 100);
        }
    }
    applyAudioVolume();
    emit volumeChanged(this->volume(), m_muted);
}

void PlayerBackend::toggleMute()
{
    setMuted(!m_muted);
}

void PlayerBackend::setTrimRange(bool active, double inSec, double outSec)
{
    const double maxDur = qMax(0.0, m_desc.durationSec);
    m_trimActive = active;
    if (active) {
        const double lo = (maxDur > 0.0) ? qBound(0.0, inSec, maxDur) : qMax(0.0, inSec);
        const double hi = (maxDur > 0.0) ? qBound(lo, outSec, maxDur) : qMax(lo, outSec);
        m_trimInSec = lo;
        m_trimOutSec = hi;
    } else {
        m_trimInSec = 0.0;
        m_trimOutSec = 0.0;
    }
    std::lock_guard<std::mutex> lock(m_mutex);
    m_workerTrimActive = m_trimActive;
    m_workerTrimOutSec = m_trimOutSec;
}

double PlayerBackend::seekBoundsMin() const
{
    return m_trimActive ? m_trimInSec : 0.0;
}

double PlayerBackend::seekBoundsMax() const
{
    const double dur = qMax(0.0, m_desc.durationSec);
    return m_trimActive ? qMax(m_trimInSec, (dur > 0.0) ? qMin(m_trimOutSec, dur) : m_trimOutSec) : dur;
}

void PlayerBackend::setState(PlaybackState next)
{
    if (m_state != next) {
        m_state = next;
        emit stateChanged(next);
    }
}

void PlayerBackend::ensureAudioSink()
{
    if (m_audioSink || !m_desc.hasAudio) {
        return;
    }
    const QAudioDevice dev = QMediaDevices::defaultAudioOutput();
    if (dev.isNull()) {
        return;
    }
    QAudioFormat fmt;
    fmt.setSampleRate(kOutSampleRate);
    fmt.setChannelCount(kOutChannels);
    fmt.setSampleFormat(QAudioFormat::Int16);
    if (!dev.isFormatSupported(fmt)) {
        return;
    }
    m_audioSink = std::make_unique<QAudioSink>(dev, fmt);
    m_audioSink->setBufferSize(kOutSampleRate * kOutChannels * kOutBytesPerSample / 4); // 250 ms
    applyAudioVolume();
}

void PlayerBackend::destroyAudioSink()
{
    if (m_audioSink) {
        m_audioSink->stop();
        m_audioSink.reset();
    }
    m_audioIo = nullptr;
    m_audioClockValid = false;
    m_audioBytesWritten = false;
}

void PlayerBackend::resetAudioOutput(double anchorSourceSec)
{
    if (!m_desc.hasAudio) {
        return;
    }
    ensureAudioSink();
    if (!m_audioSink) {
        return;
    }
    m_audioSink->stop();
    applyAudioVolume();
    m_audioIo = m_audioSink->start();
    m_audioAnchorSec = anchorSourceSec;
    m_audioAnchorRate = m_rate;
    m_audioBaseProcessedUs = m_audioSink->processedUSecs();
    m_audioLastProcessedUs = m_audioBaseProcessedUs;
    m_audioAdvanceTimer.restart();
    m_audioClockValid = false;
    m_audioBytesWritten = false;
}

void PlayerBackend::applyAudioVolume()
{
    if (!m_audioSink) {
        return;
    }
    const qreal eff = m_muted ? 0.0 : (static_cast<qreal>(m_volume) / 100.0);
    const qreal linear = QAudio::convertVolume(eff, QAudio::LogarithmicVolumeScale, QAudio::LinearVolumeScale);
    m_audioSink->setVolume(linear);
}

void PlayerBackend::feedAudioSink()
{
    if (!m_audioSink || !m_audioIo || m_state != PlaybackState::Playing) {
        return;
    }
    const qsizetype freeBytes = m_audioSink->bytesFree();
    if (freeBytes <= 0) {
        return;
    }
    QByteArray chunk;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (m_audioBuffer.isEmpty()) {
            return;
        }
        const qsizetype take = qMin(freeBytes, m_audioBuffer.size());
        chunk = m_audioBuffer.left(take);
        m_audioBuffer.remove(0, take);
    }
    m_cv.notify_one();
    const qint64 written = m_audioIo->write(chunk);
    if (written > 0) {
        m_audioBytesWritten = true;
    }
}

void PlayerBackend::startPlaybackClock(double anchorSourceSec)
{
    m_wallBaseSec = anchorSourceSec;
    m_wallTimer.restart();
    m_audioClockValid = false;
}

double PlayerBackend::currentClockSec()
{
    if (m_desc.hasAudio && m_audioSink && m_audioBytesWritten
        && m_audioSink->state() == QAudio::ActiveState && !m_audioEof.load(std::memory_order_relaxed)) {
        const qint64 procUs = m_audioSink->processedUSecs();
        if (procUs > m_audioLastProcessedUs) {
            m_audioLastProcessedUs = procUs;
            m_audioAdvanceTimer.restart();
            m_audioClockValid = true;
        }
        if (m_audioClockValid && m_audioAdvanceTimer.elapsed() < 180) {
            const double delta = static_cast<double>(procUs - m_audioBaseProcessedUs) / 1000000.0;
            const double sec = m_audioAnchorSec + delta * m_audioAnchorRate;
            m_wallBaseSec = sec;
            m_wallTimer.restart();
            return sec;
        }
    }
    const double wallDelta = static_cast<double>(m_wallTimer.nsecsElapsed()) / 1000000000.0;
    return m_wallBaseSec + wallDelta * m_rate;
}

void PlayerBackend::onTick()
{
    if (m_shuttingDown || m_state != PlaybackState::Playing || m_seeking) {
        return;
    }

    feedAudioSink();
    const double clockSec = currentClockSec();

    if (m_trimActive && clockSec >= m_trimOutSec) {
        m_tickTimer.stop();
        if (m_audioSink) {
            m_audioSink->stop();
            m_audioIo = nullptr;
        }
        setState(PlaybackState::Paused);
        seek(m_trimOutSec);
        return;
    }

    bool haveFrame = false;
    DecodedFrame chosen;
    bool finished = false;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        while (!m_videoQueue.empty() && m_videoQueue.front().ptsSec <= clockSec + 0.004) {
            chosen = std::move(m_videoQueue.front());
            m_videoQueue.pop_front();
            haveFrame = true;
        }
        const bool videoDone = !m_desc.hasVideo || (m_eof && m_videoQueue.empty());
        const bool audioDone = !m_desc.hasAudio || (m_audioEof && m_audioBuffer.isEmpty()
                                                    && (!m_audioSink
                                                        || m_audioSink->state() != QAudio::ActiveState
                                                        || m_audioSink->bytesFree() >= m_audioSink->bufferSize() - 64));
        if (videoDone && audioDone && (clockSec >= m_desc.durationSec - 0.015 || m_desc.durationSec <= 0.0)) {
            finished = true;
        }
    }
    if (haveFrame) {
        m_cv.notify_one();
        emit frameReady(chosen.image, chosen.ptsSec);
    }

    const double clamped = qBound(seekBoundsMin(), clockSec, seekBoundsMax());
    m_positionSec = clamped;
    const qint64 posMs = static_cast<qint64>(std::llround(clamped * 1000.0));
    if (posMs != m_lastEmittedPosMs) {
        m_lastEmittedPosMs = posMs;
        emit positionChanged(clamped);
    }

    if (finished) {
        stop();
    }
}

void PlayerBackend::onWorkerOpened(quint64 serial,
                                   const MediaDescriptor &desc,
                                   const QImage &firstFrame,
                                   double firstPts,
                                   bool autoPlay)
{
    if (m_shuttingDown || serial != m_serial) {
        return;
    }
    m_seeking = false;
    m_desc = desc;
    m_positionSec = firstPts;
    m_lastEmittedPosMs = static_cast<qint64>(std::llround(firstPts * 1000.0));
    setState(PlaybackState::Paused);
    emit mediaOpened(desc);
    if (!firstFrame.isNull()) {
        emit frameReady(firstFrame, firstPts);
    }
    emit positionChanged(firstPts);
    if (autoPlay) {
        play();
    }
}

void PlayerBackend::onWorkerOpenFailed(quint64 serial, const QString &filePath, const QString &message)
{
    if (m_shuttingDown || serial != m_serial) {
        return;
    }
    m_seeking = false;
    m_desc = MediaDescriptor{};
    m_positionSec = 0.0;
    m_lastEmittedPosMs = 0;
    setState(PlaybackState::Closed);
    emit positionChanged(0.0);
    emit openFailed(filePath, message);
}

void PlayerBackend::onWorkerSeeked(quint64 serial, double ptsSec, const QImage &frame, bool hasFrame)
{
    if (m_shuttingDown || serial != m_serial) {
        return;
    }
    m_seeking = false;
    const double effectivePts = m_trimActive ? qBound(seekBoundsMin(), ptsSec, seekBoundsMax()) : ptsSec;
    m_positionSec = effectivePts;
    m_lastEmittedPosMs = static_cast<qint64>(std::llround(effectivePts * 1000.0));
    if (hasFrame && !frame.isNull()) {
        emit frameReady(frame, ptsSec);
    }
    emit positionChanged(effectivePts);
    if (m_state == PlaybackState::Playing) {
        startPlaybackClock(ptsSec);
        if (m_desc.hasAudio) {
            resetAudioOutput(ptsSec);
            feedAudioSink();
        }
        m_tickTimer.start();
    }
}

void PlayerBackend::workerLoop()
{
    WorkerFfmpegState st;
    if (!st.ensureBuffers()) {
        return;
    }

    bool localEof = false;
    double activeRate = 1.0;

    auto hasNewCommand = [&]() -> bool {
        return m_cmdKind != CommandKind::None;
    };

    auto performSeek = [&](double targetSec, quint64 serial, QImage &outImg, bool &outHasFrame, double &outActualPts) -> bool {
        outImg = QImage();
        outHasFrame = false;
        outActualPts = qBound(0.0, targetSec, qMax(0.0, st.durationSec));
        localEof = false;
        bool trimActive = false;
        double trimOutSec = 0.0;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_videoQueue.clear();
            m_audioBuffer.clear();
            m_eof = false;
            m_audioEof = (st.audioIdx < 0);
            activeRate = m_workerRate;
            m_workerRateDirty = false;
            trimActive = m_workerTrimActive;
            trimOutSec = m_workerTrimOutSec;
        }
        if (!st.fmt) {
            return false;
        }

        const qint64 seekUs = (targetSec <= 0.0005)
                                  ? static_cast<qint64>(st.baseStartSec * static_cast<double>(AV_TIME_BASE))
                                  : static_cast<qint64>((st.baseStartSec + targetSec) * static_cast<double>(AV_TIME_BASE));
        av_seek_frame(st.fmt, -1, seekUs, AVSEEK_FLAG_BACKWARD);
        if (st.vDec) avcodec_flush_buffers(st.vDec);
        if (st.aDec) avcodec_flush_buffers(st.aDec);
        if (st.swr) {
            swr_free(&st.swr);
            st.swrConfiguredRate = 0.0;
        }

        if (st.videoIdx < 0) {
            // Audio-only: discard samples prior to targetSec.
            if (st.aDec) {
                QByteArray buffered;
                int reads = 0;
                while (reads < 2000) {
                    {
                        std::lock_guard<std::mutex> lock(m_mutex);
                        if (hasNewCommand()) return false;
                    }
                    const int r = av_read_frame(st.fmt, st.pkt);
                    if (r < 0) {
                        localEof = true;
                        break;
                    }
                    ++reads;
                    if (st.pkt->stream_index != st.audioIdx) {
                        av_packet_unref(st.pkt);
                        continue;
                    }
                    if (avcodec_send_packet(st.aDec, st.pkt) >= 0) {
                        while (avcodec_receive_frame(st.aDec, st.frame) == 0) {
                            const double pts = st.audioPtsSec(st.frame, targetSec);
                            const double dur = static_cast<double>(st.frame->nb_samples) / static_cast<double>(qMax(1, st.aDec->sample_rate));
                            if (pts + dur >= targetSec) {
                                QByteArray pcm = st.convertAudio(st.frame, activeRate);
                                if (pts < targetSec && !pcm.isEmpty()) {
                                    const double dropFrac = qBound(0.0, (targetSec - pts) / qMax(1e-6, dur), 1.0);
                                    int dropBytes = static_cast<int>(dropFrac * pcm.size());
                                    dropBytes -= dropBytes % (kOutChannels * kOutBytesPerSample);
                                    pcm.remove(0, dropBytes);
                                }
                                buffered.append(pcm);
                                av_frame_unref(st.frame);
                                av_packet_unref(st.pkt);
                                std::lock_guard<std::mutex> lock(m_mutex);
                                if (m_serial == serial) {
                                    m_audioBuffer.append(buffered);
                                }
                                return true;
                            }
                            av_frame_unref(st.frame);
                        }
                    }
                    av_packet_unref(st.pkt);
                }
                if (localEof) {
                    std::lock_guard<std::mutex> lock(m_mutex);
                    if (m_serial == serial) {
                        m_eof = true;
                        m_audioEof = true;
                    }
                }
            }
            return true;
        }

        // Video: decode forward to the first frame at or after targetSec,
        // holding the most recent frame so seeking past the end lands cleanly
        // on the exact last decoded frame (B290 / B298).
        bool haveHold = false;
        double holdPts = 0.0;
        bool reached = false;
        int decodedFrames = 0;
        QByteArray queuedAudio;
        std::deque<DecodedFrame> queuedExtraVideo;

        auto inspectVideoFrame = [&](AVFrame *f) {
            const double pts = st.videoPtsSec(f);
            ++decodedFrames;
            if (!reached) {
                if (trimActive && haveHold && pts > trimOutSec + 1e-4) {
                    reached = true;
                } else {
                    av_frame_unref(st.holdFrame);
                    av_frame_ref(st.holdFrame, f);
                    haveHold = true;
                    holdPts = pts;
                    if (pts >= targetSec - st.frameDurSec * 0.25) {
                        reached = true;
                    }
                }
            } else if (static_cast<int>(queuedExtraVideo.size()) < 4 && (!trimActive || pts <= trimOutSec + 1e-4)) {
                QImage extra = st.frameToImage(f);
                if (!extra.isNull()) {
                    queuedExtraVideo.push_back(DecodedFrame{std::move(extra), pts});
                }
            }
        };

        while (!reached && decodedFrames < 1200) {
            {
                std::lock_guard<std::mutex> lock(m_mutex);
                if (hasNewCommand()) return false;
            }
            const int r = av_read_frame(st.fmt, st.pkt);
            if (r < 0) {
                localEof = true;
                break;
            }
            if (st.pkt->stream_index == st.videoIdx && st.vDec) {
                const int sr = avcodec_send_packet(st.vDec, st.pkt);
                av_packet_unref(st.pkt);
                if (sr >= 0 || sr == AVERROR(EAGAIN)) {
                    while (avcodec_receive_frame(st.vDec, st.frame) == 0) {
                        inspectVideoFrame(st.frame);
                        av_frame_unref(st.frame);
                    }
                }
            } else if (st.pkt->stream_index == st.audioIdx && st.aDec) {
                if (avcodec_send_packet(st.aDec, st.pkt) >= 0) {
                    while (avcodec_receive_frame(st.aDec, st.frame) == 0) {
                        const double pts = st.audioPtsSec(st.frame, targetSec);
                        const double dur = static_cast<double>(st.frame->nb_samples) / static_cast<double>(qMax(1, st.aDec->sample_rate));
                        if (pts + dur >= targetSec && queuedAudio.size() < kMaxAudioBufferBytes / 2) {
                            queuedAudio.append(st.convertAudio(st.frame, activeRate));
                        }
                        av_frame_unref(st.frame);
                    }
                }
                av_packet_unref(st.pkt);
            } else {
                av_packet_unref(st.pkt);
            }
        }

        if (!reached && localEof && st.vDec) {
            if (avcodec_send_packet(st.vDec, nullptr) >= 0) {
                while (avcodec_receive_frame(st.vDec, st.frame) == 0) {
                    inspectVideoFrame(st.frame);
                    av_frame_unref(st.frame);
                }
            }
        }

        if (haveHold) {
            outImg = st.frameToImage(st.holdFrame);
            outHasFrame = !outImg.isNull();
            outActualPts = holdPts;
            av_frame_unref(st.holdFrame);
        }

        {
            std::lock_guard<std::mutex> lock(m_mutex);
            if (m_serial != serial) {
                return false;
            }
            for (auto &vf : queuedExtraVideo) {
                m_videoQueue.push_back(std::move(vf));
            }
            if (!queuedAudio.isEmpty()) {
                m_audioBuffer.append(queuedAudio);
            }
            if (localEof) {
                m_eof = true;
                m_audioEof = true;
            }
        }
        return true;
    };

    while (true) {
        CommandKind cmd = CommandKind::None;
        quint64 serial = 0;
        QString path;
        double seekSec = 0.0;
        bool autoPlay = false;

        {
            std::unique_lock<std::mutex> lock(m_mutex);
            m_cv.wait(lock, [&]() {
                if (hasNewCommand()) return true;
                if (!st.fmt || localEof) return false;
                if (st.videoIdx >= 0 && static_cast<int>(m_videoQueue.size()) >= kMaxVideoQueue * 3) return false;
                const bool needVideo = (st.videoIdx >= 0 && static_cast<int>(m_videoQueue.size()) < kMaxVideoQueue);
                const bool needAudio = (st.audioIdx >= 0 && m_audioBuffer.size() < kMaxAudioBufferBytes);
                return needVideo || needAudio;
            });
            if (hasNewCommand()) {
                cmd = m_cmdKind;
                serial = m_cmdSerial;
                path = m_cmdPath;
                seekSec = m_cmdSeekSec;
                autoPlay = m_cmdAutoPlay;
                m_cmdKind = CommandKind::None;
            }
            if (m_workerRateDirty) {
                activeRate = m_workerRate;
                m_workerRateDirty = false;
            }
        }

        if (cmd == CommandKind::Quit) {
            break;
        }
        if (cmd == CommandKind::Close) {
            st.closeInput();
            localEof = false;
            std::lock_guard<std::mutex> lock(m_mutex);
            m_videoQueue.clear();
            m_audioBuffer.clear();
            m_eof = false;
            m_audioEof = true;
            continue;
        }
        if (cmd == CommandKind::Open) {
            st.closeInput();
            localEof = false;
            {
                std::lock_guard<std::mutex> lock(m_mutex);
                m_videoQueue.clear();
                m_audioBuffer.clear();
                m_eof = false;
                m_audioEof = true;
            }

            const QByteArray utf8 = path.toUtf8();
            bool ok = (avformat_open_input(&st.fmt, utf8.constData(), nullptr, nullptr) == 0);
            if (ok) {
                ok = (avformat_find_stream_info(st.fmt, nullptr) >= 0);
            }
            if (ok) {
                st.videoIdx = findPrimaryVideoStream(st.fmt);
                st.audioIdx = av_find_best_stream(st.fmt, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);
                ok = (st.videoIdx >= 0 || st.audioIdx >= 0);
            }
            if (ok && st.videoIdx >= 0) {
                const AVStream *vs = st.fmt->streams[st.videoIdx];
                const AVCodec *vc = avcodec_find_decoder(vs->codecpar->codec_id);
                if (vc) {
                    st.vDec = avcodec_alloc_context3(vc);
                    if (st.vDec && avcodec_parameters_to_context(st.vDec, vs->codecpar) == 0) {
                        st.vDec->thread_count = 0;
                        st.vDec->thread_type = FF_THREAD_FRAME | FF_THREAD_SLICE;
                        if (avcodec_open2(st.vDec, vc, nullptr) < 0) {
                            avcodec_free_context(&st.vDec);
                        }
                    } else {
                        avcodec_free_context(&st.vDec);
                    }
                }
                if (!st.vDec) {
                    st.videoIdx = -1;
                }
            }
            if (ok && st.audioIdx >= 0) {
                const AVStream *as = st.fmt->streams[st.audioIdx];
                const AVCodec *ac = avcodec_find_decoder(as->codecpar->codec_id);
                if (ac) {
                    st.aDec = avcodec_alloc_context3(ac);
                    if (st.aDec && avcodec_parameters_to_context(st.aDec, as->codecpar) == 0) {
                        if (avcodec_open2(st.aDec, ac, nullptr) < 0) {
                            avcodec_free_context(&st.aDec);
                        }
                    } else {
                        avcodec_free_context(&st.aDec);
                    }
                }
                if (!st.aDec) {
                    st.audioIdx = -1;
                }
            }
            if (ok && st.videoIdx < 0 && st.audioIdx < 0) {
                ok = false;
            }

            if (!ok) {
                st.closeInput();
                QMetaObject::invokeMethod(
                    this,
                    [this, serial, path]() {
                        onWorkerOpenFailed(serial, path, QCoreApplication::translate("Obscam", "The input file cannot be opened."));
                    },
                    Qt::QueuedConnection);
                continue;
            }

            if (st.fmt->start_time != AV_NOPTS_VALUE) {
                st.baseStartSec = static_cast<double>(st.fmt->start_time) / static_cast<double>(AV_TIME_BASE);
            }
            if (st.fmt->duration != AV_NOPTS_VALUE && st.fmt->duration > 0) {
                st.durationSec = static_cast<double>(st.fmt->duration) / static_cast<double>(AV_TIME_BASE);
            } else {
                const int refIdx = (st.videoIdx >= 0) ? st.videoIdx : st.audioIdx;
                const AVStream *rs = st.fmt->streams[refIdx];
                if (rs->duration != AV_NOPTS_VALUE && rs->duration > 0) {
                    st.durationSec = static_cast<double>(rs->duration) * av_q2d(rs->time_base);
                }
            }

            MediaDescriptor desc;
            desc.filePath = path;
            desc.fileName = QFileInfo(path).fileName();
            desc.hasVideo = (st.videoIdx >= 0);
            desc.hasAudio = (st.audioIdx >= 0);
            desc.durationSec = st.durationSec;
            if (st.videoIdx >= 0) {
                AVStream *vs = st.fmt->streams[st.videoIdx];
                desc.width = st.vDec->width;
                desc.height = st.vDec->height;
                AVRational fr = av_guess_frame_rate(st.fmt, vs, nullptr);
                if (fr.num <= 0 || fr.den <= 0) fr = vs->avg_frame_rate;
                if (fr.num <= 0 || fr.den <= 0) fr = vs->r_frame_rate;
                if (fr.num > 0 && fr.den > 0) {
                    const double val = av_q2d(fr);
                    if (val >= 1.0 && val <= 480.0) {
                        st.frameDurSec = 1.0 / val;
                    }
                }
            } else {
                st.frameDurSec = 0.02;
            }
            desc.frameDurationSec = st.frameDurSec;

            QImage firstImg;
            bool hasFirst = false;
            double firstPts = 0.0;
            if (!performSeek(0.0, serial, firstImg, hasFirst, firstPts)) {
                continue;
            }

            QMetaObject::invokeMethod(
                this,
                [this, serial, desc, firstImg = std::move(firstImg), firstPts, autoPlay]() {
                    onWorkerOpened(serial, desc, firstImg, firstPts, autoPlay);
                },
                Qt::QueuedConnection);
            continue;
        }
        if (cmd == CommandKind::Seek) {
            QImage img;
            bool hasFrame = false;
            double actualPts = seekSec;
            if (!performSeek(seekSec, serial, img, hasFrame, actualPts)) {
                continue;
            }
            QMetaObject::invokeMethod(
                this,
                [this, serial, actualPts, img = std::move(img), hasFrame]() {
                    onWorkerSeeked(serial, actualPts, img, hasFrame);
                },
                Qt::QueuedConnection);
            continue;
        }

        // Normal packet read & decode step.
        if (!st.fmt || localEof) {
            continue;
        }
        const int r = av_read_frame(st.fmt, st.pkt);
        if (r < 0) {
            localEof = true;
            std::deque<DecodedFrame> tailVideo;
            QByteArray tailAudio;
            if (st.vDec && avcodec_send_packet(st.vDec, nullptr) >= 0) {
                while (avcodec_receive_frame(st.vDec, st.frame) == 0) {
                    const double pts = st.videoPtsSec(st.frame);
                    QImage img = st.frameToImage(st.frame);
                    if (!img.isNull()) {
                        tailVideo.push_back(DecodedFrame{std::move(img), pts});
                    }
                    av_frame_unref(st.frame);
                }
            }
            if (st.aDec && avcodec_send_packet(st.aDec, nullptr) >= 0) {
                while (avcodec_receive_frame(st.aDec, st.frame) == 0) {
                    tailAudio.append(st.convertAudio(st.frame, activeRate));
                    av_frame_unref(st.frame);
                }
            }
            std::lock_guard<std::mutex> lock(m_mutex);
            if (!hasNewCommand()) {
                for (auto &vf : tailVideo) m_videoQueue.push_back(std::move(vf));
                if (!tailAudio.isEmpty()) m_audioBuffer.append(tailAudio);
                m_eof = true;
                m_audioEof = true;
            }
            continue;
        }

        if (st.pkt->stream_index == st.videoIdx && st.vDec) {
            const int sr = avcodec_send_packet(st.vDec, st.pkt);
            av_packet_unref(st.pkt);
            if (sr >= 0 || sr == AVERROR(EAGAIN)) {
                while (avcodec_receive_frame(st.vDec, st.frame) == 0) {
                    const double pts = st.videoPtsSec(st.frame);
                    QImage img = st.frameToImage(st.frame);
                    av_frame_unref(st.frame);
                    if (!img.isNull()) {
                        std::lock_guard<std::mutex> lock(m_mutex);
                        if (!hasNewCommand()) {
                            m_videoQueue.push_back(DecodedFrame{std::move(img), pts});
                        }
                    }
                }
            }
        } else if (st.pkt->stream_index == st.audioIdx && st.aDec) {
            if (avcodec_send_packet(st.aDec, st.pkt) >= 0) {
                while (avcodec_receive_frame(st.aDec, st.frame) == 0) {
                    QByteArray pcm = st.convertAudio(st.frame, activeRate);
                    av_frame_unref(st.frame);
                    if (!pcm.isEmpty()) {
                        std::lock_guard<std::mutex> lock(m_mutex);
                        if (!hasNewCommand()) {
                            m_audioBuffer.append(pcm);
                        }
                    }
                }
            }
            av_packet_unref(st.pkt);
        } else {
            av_packet_unref(st.pkt);
        }
    }
}

} // namespace obscam::media
