#pragma once

#include <QImage>
#include <QSize>
#include <QVector>
#include <QWidget>

class QEvent;
class QPushButton;

namespace obscam::ui {

// Main canvas of PlayerWindow: empty radial-gradient state with a centered
// "Open media" button, letterboxed video frame renderer, audio waveform view,
// or solid black blank state after a failed open (B279 / B315 / B323).
class VideoViewport final : public QWidget {
    Q_OBJECT

public:
    enum class Mode {
        Empty,
        Blank,
        Video,
        Audio,
    };

    explicit VideoViewport(QWidget *parent = nullptr);

    void setMode(Mode mode);
    Mode mode() const { return m_mode; }
    void setFrame(const QImage &frame);
    void clearFrame();
    void setWaveform(const QVector<float> &peaks);
    void setProgressFraction(double fraction); // 0..1 for subtle audio waveform tint
    void setDropHighlight(bool active);
    QSize physicalViewportSize() const;

signals:
    void openMediaRequested();
    void togglePlayRequested();
    void toggleFullscreenRequested();
    void viewportSizeChanged(const QSize &physicalSize);

protected:
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    bool event(QEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;

private:
    void layoutOpenButton();

    Mode m_mode = Mode::Empty;
    QImage m_frame;
    QVector<float> m_peaks;
    double m_progress = 0.0;
    bool m_dropHighlight = false;
    QPushButton *m_openBtn = nullptr;
};

} // namespace obscam::ui
