#pragma once

#include <QImage>
#include <QVector>
#include <QWidget>

namespace obscam::ui {

// Filmstrip / waveform trim timeline with independent, non-crossing yellow
// in/out handles clamped to at least min(duration, max(frameDuration, 0.1s))
// and a crisp white playhead (B149-B151, B310-B318, normalized per spec).
class TrimTimeline final : public QWidget {
    Q_OBJECT

public:
    explicit TrimTimeline(QWidget *parent = nullptr);

    void setMedia(double durationSec, double frameDurationSec, bool isVideo);
    void resetRange();
    void setRange(double inSec, double outSec);
    void setPosition(double positionSec);

    void setFilmstripCount(int count);
    void setFilmstripTile(int index, const QImage &tile);
    void setWaveform(const QVector<float> &peaks);
    void clearVisuals();

    double inSec() const { return m_inSec; }
    double outSec() const { return m_outSec; }
    double durationSec() const { return m_durationSec; }
    double minSpanSec() const;

signals:
    void trimChanged(double inSec, double outSec);
    void seekRequested(double positionSec);

protected:
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;

private:
    enum class DragMode { None, LeftHandle, RightHandle, Playhead };

    QRect trackRect() const;
    int xForTime(double sec) const;
    double timeForX(int x) const;
    QRect leftHandleRect() const;
    QRect rightHandleRect() const;

    static constexpr int kHandleW = 12;

    double m_durationSec = 0.0;
    double m_frameDurSec = 1.0 / 30.0;
    double m_inSec = 0.0;
    double m_outSec = 0.0;
    double m_positionSec = 0.0;
    bool m_isVideo = true;
    DragMode m_drag = DragMode::None;

    QVector<QImage> m_tiles;
    QVector<float> m_peaks;
};

} // namespace obscam::ui
