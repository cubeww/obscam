#pragma once

#include <QColor>
#include <QWidget>

namespace obscam::ui {

// Segmented dual-channel LED audio level meter matching the toolbar meters.
class LevelMeter final : public QWidget {
    Q_OBJECT

public:
    enum class Orientation {
        Vertical,
        Horizontal,
    };

    explicit LevelMeter(Orientation orientation, const QColor &activeColor, const QColor &inactiveColor, QWidget *parent = nullptr);

    void setLevels(float left, float right);
    void setMuted(bool muted);

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    Orientation m_orientation;
    QColor m_activeColor;
    QColor m_inactiveColor;
    float m_left = 0.0f;
    float m_right = 0.0f;
    bool m_muted = false;
};

} // namespace obscam::ui
