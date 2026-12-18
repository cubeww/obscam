#pragma once

#include <QString>
#include <QStringList>
#include <obs.h>

namespace obscam {

// Records the raw webcam dshow_input to an independent video-only MP4 file via
// a dedicated offscreen obs_view_t and ffmpeg_output, mirroring start/pause/stop.
class WebcamRecorder final {
public:
    WebcamRecorder() = default;
    ~WebcamRecorder();

    WebcamRecorder(const WebcamRecorder &) = delete;
    WebcamRecorder &operator=(const WebcamRecorder &) = delete;

    bool start(obs_source_t *rawWebcamSource, const QStringList &availableEncoders,
               int fpsNum, int fpsDen, const QString &outputPath, QString *errorMessage = nullptr);
    void setPaused(bool paused);
    void stop(bool wait = false);
    bool isActive() const { return m_output != nullptr && obs_output_active(m_output); }
    QString outputPath() const { return m_outputPath; }
    void release();

private:
    obs_view_t *m_view = nullptr;
    obs_output_t *m_output = nullptr;
    QString m_outputPath;
};

} // namespace obscam
