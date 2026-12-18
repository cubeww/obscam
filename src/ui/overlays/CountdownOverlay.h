#pragma once

#include <QWidget>

namespace obscam::ui {

// Display-centered 260x260 translucent circular countdown overlay (B160, B224-B226).
class CountdownOverlay final : public QWidget {
    Q_OBJECT

public:
    explicit CountdownOverlay(QWidget *parent = nullptr);

    void updateState(bool visible, int seconds, qreal progress, const QRect &targetDisplayRect);

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    int m_seconds = 3;
    qreal m_progress = 0.0;
};

} // namespace obscam::ui
