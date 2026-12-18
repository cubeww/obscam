#include "ui/widgets/LevelMeter.h"

#include <QPainter>
#include <QtMath>

namespace obscam::ui {

LevelMeter::LevelMeter(Orientation orientation, const QColor &activeColor, const QColor &inactiveColor, QWidget *parent)
    : QWidget(parent)
    , m_orientation(orientation)
    , m_activeColor(activeColor)
    , m_inactiveColor(inactiveColor)
{
    setAttribute(Qt::WA_TransparentForMouseEvents, true);
}

void LevelMeter::setLevels(float left, float right)
{
    const float cl = qBound(0.0f, left, 1.0f);
    const float cr = qBound(0.0f, right, 1.0f);
    if (!qFuzzyCompare(1.0f + cl, 1.0f + m_left) || !qFuzzyCompare(1.0f + cr, 1.0f + m_right)) {
        m_left = cl;
        m_right = cr;
        update();
    }
}

void LevelMeter::setMuted(bool muted)
{
    if (m_muted != muted) {
        m_muted = muted;
        update();
    }
}

void LevelMeter::paintEvent(QPaintEvent * /*event*/)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, false);

    const float effL = m_muted ? 0.0f : m_left;
    const float effR = m_muted ? 0.0f : m_right;

    if (m_orientation == Orientation::Vertical) {
        constexpr int kSegments = 10;
        const int segH = 2;
        const int gapY = 2;
        const int totalH = kSegments * segH + (kSegments - 1) * gapY;
        const int startY = (height() - totalH) / 2;
        const int segW = 2;
        const int gapX = 2;
        const int startX = (width() - (segW * 2 + gapX)) / 2;

        for (int i = 0; i < kSegments; ++i) {
            const float thresh = static_cast<float>(i + 1) / static_cast<float>(kSegments);
            const int y = startY + (kSegments - 1 - i) * (segH + gapY);
            p.fillRect(startX, y, segW, segH, effL >= thresh ? m_activeColor : m_inactiveColor);
            p.fillRect(startX + segW + gapX, y, segW, segH, effR >= thresh ? m_activeColor : m_inactiveColor);
        }
    } else {
        constexpr int kSegments = 14;
        const int segW = 2;
        const int gapX = 2;
        const int totalW = kSegments * segW + (kSegments - 1) * gapX;
        const int startX = (width() - totalW) / 2;
        const int segH = 5;
        const int gapY = 3;
        const int startY = (height() - (segH * 2 + gapY)) / 2;

        for (int i = 0; i < kSegments; ++i) {
            const float thresh = static_cast<float>(i + 1) / static_cast<float>(kSegments);
            const int x = startX + i * (segW + gapX);
            p.fillRect(x, startY, segW, segH, effL >= thresh ? m_activeColor : m_inactiveColor);
            p.fillRect(x, startY + segH + gapY, segW, segH, effR >= thresh ? m_activeColor : m_inactiveColor);
        }
    }
}

} // namespace obscam::ui
