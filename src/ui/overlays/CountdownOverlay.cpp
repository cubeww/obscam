#include "ui/overlays/CountdownOverlay.h"

#include <QGuiApplication>
#include <QPainter>
#include <QPen>
#include <QScreen>
#include <QtMath>

namespace obscam::ui {
namespace {

constexpr int kBaseSize = 260;
constexpr int kMinSize = 72;

} // namespace

CountdownOverlay::CountdownOverlay(QWidget *parent)
    : QWidget(parent)
{
    setWindowTitle(QStringLiteral("Obscam Countdown"));
    setFixedSize(kBaseSize, kBaseSize);
    setWindowFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint
                   | Qt::WindowTransparentForInput | Qt::WindowDoesNotAcceptFocus);
    setAttribute(Qt::WA_TranslucentBackground, true);
    setAttribute(Qt::WA_ShowWithoutActivating, true);
}

void CountdownOverlay::updateState(bool visible, int seconds, qreal progress, const QRect &targetRect)
{
    if (!visible) {
        if (isVisible()) {
            hide();
        }
        return;
    }
    m_seconds = qMax(1, seconds);
    m_progress = qBound<qreal>(0.0, progress, 1.0);
    if (!targetRect.isEmpty()) {
        const int minDim = qMin(targetRect.width(), targetRect.height());
        const int side = qBound(kMinSize, qRound(static_cast<qreal>(minDim) * 0.75), kBaseSize);
        if (width() != side || height() != side) {
            setFixedSize(side, side);
        }
        int x = targetRect.x() + (targetRect.width() - side) / 2;
        int y = targetRect.y() + (targetRect.height() - side) / 2;
        QScreen *scr = QGuiApplication::screenAt(targetRect.center());
        if (!scr) {
            scr = QGuiApplication::primaryScreen();
        }
        if (scr) {
            const QRect bounds = scr->virtualGeometry();
            x = qBound(bounds.left(), x, qMax(bounds.left(), bounds.right() - side + 1));
            y = qBound(bounds.top(), y, qMax(bounds.top(), bounds.bottom() - side + 1));
        }
        if (pos() != QPoint(x, y)) {
            move(x, y);
        }
    }
    if (!isVisible()) {
        show();
        raise();
    }
    update();
}

void CountdownOverlay::paintEvent(QPaintEvent * /*event*/)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::TextAntialiasing, true);
    if (width() != kBaseSize || height() != kBaseSize) {
        const qreal s = static_cast<qreal>(qMin(width(), height())) / static_cast<qreal>(kBaseSize);
        p.scale(s, s);
    }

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
