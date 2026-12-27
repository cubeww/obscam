#pragma once

#include <QByteArray>
#include <QElapsedTimer>
#include <QImage>
#include <QMetaType>
#include <QObject>
#include <QSize>
#include <QString>
#include <QTimer>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <thread>

class QAudioSink;
class QIODevice;

namespace obscam::media {

enum class PlaybackState {
    Closed,
    Stopped,
    Playing,
    Paused,
};

struct MediaDescriptor {
    QString filePath;
    QString fileName;
    bool hasVideo = false;
    bool hasAudio = false;
    int width = 0;
    int height = 0;
    double durationSec = 0.0;
    double frameDurationSec = 1.0 / 30.0;
};

// FFmpeg demux/decode backend driven by a dedicated worker thread with
// frame-accurate seeking, 10 playback rates (0.25x-3x), and a QAudioSink
// master clock (falling back cleanly to a monotonic wall clock for video-only
// clips, post-audio tails, or systems without an active audio endpoint).
class PlayerBackend final : public QObject {
    Q_OBJECT

public:
    explicit PlayerBackend(QObject *parent = nullptr);
    ~PlayerBackend() override;

    void shutdown();

    void openFile(const QString &filePath, bool autoPlay = true);
    void closeMedia();

    void play();
    void pause();
    void togglePlayPause();
    void stop();
    void seek(double targetSec);
    void stepBySeconds(double deltaSec);

    void setPlaybackRate(double rate);
    void setVolume(int volume); // 0..100
    void setMuted(bool muted);
    void toggleMute();
    void setTrimRange(bool active, double inSec, double outSec);
    void setViewportSize(const QSize &physicalSize);

    PlaybackState state() const { return m_state; }
    bool isLoaded() const { return m_state != PlaybackState::Closed; }
    const MediaDescriptor &descriptor() const { return m_desc; }
    double positionSec() const { return m_positionSec; }
    double durationSec() const { return m_desc.durationSec; }
    double playbackRate() const { return m_rate; }
    int volume() const { return m_muted ? 0 : m_volume; }
    bool isMuted() const { return m_muted; }

signals:
    void stateChanged(obscam::media::PlaybackState state);
    void mediaOpened(const obscam::media::MediaDescriptor &desc);
    void openFailed(const QString &filePath, const QString &message);
    void mediaClosed();
    void frameReady(const QImage &frame, double ptsSec);
    void positionChanged(double positionSec);
    void volumeChanged(int effectiveVolume, bool muted);
    void playbackRateChanged(double rate);

private:
    struct DecodedFrame {
        QImage image;
        double ptsSec = 0.0;
    };

    enum class CommandKind {
        None,
        Open,
        Seek,
        Close,
        Quit,
    };

    void workerLoop();
    void onTick();
    void onWorkerOpened(quint64 serial, const MediaDescriptor &desc, const QImage &firstFrame, double firstPts, bool autoPlay);
    void onWorkerOpenFailed(quint64 serial, const QString &filePath, const QString &message);
    void onWorkerSeeked(quint64 serial, double ptsSec, const QImage &frame, bool hasFrame);

    void setState(PlaybackState next);
    void ensureAudioSink();
    void destroyAudioSink();
    void resetAudioOutput(double anchorSourceSec);
    void applyAudioVolume();
    void feedAudioSink();
    void startPlaybackClock(double anchorSourceSec);
    double currentClockSec();
    double seekBoundsMin() const;
    double seekBoundsMax() const;
    void postCommand(CommandKind kind, const QString &path = {}, double targetSec = 0.0, bool autoPlay = false);

    PlaybackState m_state = PlaybackState::Closed;
    MediaDescriptor m_desc;
    double m_positionSec = 0.0;
    double m_pendingSeekTarget = 0.0;
    bool m_seeking = false;
    bool m_shuttingDown = false;
    bool m_trimActive = false;
    double m_trimInSec = 0.0;
    double m_trimOutSec = 0.0;

    double m_rate = 1.0;
    int m_volume = 100;
    int m_lastNonZeroVolume = 100;
    bool m_muted = false;
    quint64 m_serial = 0;
    qint64 m_lastEmittedPosMs = -1;

    // Clocks (UI thread only)
    double m_wallBaseSec = 0.0;
    QElapsedTimer m_wallTimer;
    double m_audioAnchorSec = 0.0;
    double m_audioAnchorRate = 1.0;
    qint64 m_audioBaseProcessedUs = 0;
    qint64 m_audioLastProcessedUs = 0;
    QElapsedTimer m_audioAdvanceTimer;
    bool m_audioClockValid = false;
    bool m_audioBytesWritten = false;

    std::unique_ptr<QAudioSink> m_audioSink;
    QIODevice *m_audioIo = nullptr;
    QTimer m_tickTimer;

    // Shared with worker thread
    std::mutex m_mutex;
    std::condition_variable m_cv;
    CommandKind m_cmdKind = CommandKind::None;
    quint64 m_cmdSerial = 0;
    QString m_cmdPath;
    double m_cmdSeekSec = 0.0;
    bool m_cmdAutoPlay = false;
    double m_workerRate = 1.0;
    bool m_workerRateDirty = false;
    bool m_workerTrimActive = false;
    double m_workerTrimOutSec = 0.0;

    std::deque<DecodedFrame> m_videoQueue;
    QByteArray m_audioBuffer;
    bool m_eof = false;
    std::atomic<bool> m_audioEof{false};
    std::atomic<double> m_playbackClockSec{-1.0};
    std::atomic<int> m_targetViewW{1920};
    std::atomic<int> m_targetViewH{1080};

    std::thread m_worker;
};

} // namespace obscam::media

Q_DECLARE_METATYPE(obscam::media::PlaybackState)
Q_DECLARE_METATYPE(obscam::media::MediaDescriptor)
