#include "ui/overlays/CountdownOverlay.h"

#include <QPainter>
#include <QPen>

namespace obscam::ui {

CountdownOverlay::CountdownOverlay(QWidget *parent)
    : QWidget(parent)
{
    setFixedSize(260, 260);
    setWindowFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint
                   | Qt::WindowTransparentForInput | Qt::WindowDoesNotAcceptFocus);
    setAttribute(Qt::WA_TranslucentBackground, true);
    setAttribute(Qt::WA_ShowWithoutActivating, true);
}

void CountdownOverlay::updateState(bool visible, int seconds, qreal progress, const QRect &targetDisplayRect)
{
    if (!visible) {
        if (isVisible()) {
            hide();
        }
        return;
    }
    m_seconds = qMax(1, seconds);
    m_progress = qBound<qreal>(0.0, progress, 1.0);
    if (!targetDisplayRect.isEmpty()) {
        move(targetDisplayRect.center().x() - width() / 2,
             targetDisplayRect.center().y() - height() / 2);
    }
    if (!isVisible()) {
        show();
    }
    raise();
    update();
}

void CountdownOverlay::paintEvent(QPaintEvent * /*event*/)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    const QRectF ringRect(28.0, 28.0, 204.0, 204.0);
    const QRectF innerDisc(44.0, 44.0, 172.0, 172.0);

    // Outer translucent track ring
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(QColor(180, 32, 24, 105), 10.0, Qt::SolidLine, Qt::RoundCap));
    p.drawEllipse(ringRect);

    // Growing red perimeter arc starting at 12 o'clock (90 deg) clockwise
    const int spanAngle = -qRound(m_progress * 360.0 * 16.0);
    p.setPen(QPen(QColor(0xf0, 0x35, 0x26, 235), 10.0, Qt::SolidLine, Qt::RoundCap));
    p.drawArc(ringRect, 90 * 16, spanAngle);

    // Inner solid red disc
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(0xeb, 0x36, 0x26, 242));
    p.drawEllipse(innerDisc);

    // Centered bold white numeral
    p.setFont(QFont(QStringLiteral("Segoe UI"), 78, QFont::Bold));
    p.setPen(Qt::white);
    p.drawText(innerDisc.adjusted(0, -4, 0, -4), Qt::AlignCenter, QString::number(m_seconds));
}

} // namespace obscam::ui
