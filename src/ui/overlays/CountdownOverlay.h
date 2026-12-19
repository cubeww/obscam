#pragma once

#include <QWidget>

namespace obscam::ui {

// Target-centered translucent circular countdown overlay (up to 260x260,
// scaled down proportionally to fit inside smaller capture areas).
class CountdownOverlay final : public QWidget {
    Q_OBJECT

public:
    explicit CountdownOverlay(QWidget *parent = nullptr);

    void updateState(bool visible, int seconds, qreal progress, const QRect &targetRect);

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    int m_seconds = 3;
    qreal m_progress = 0.0;
};

} // namespace obscam::ui
