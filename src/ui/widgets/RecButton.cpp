#include "ui/widgets/RecButton.h"

#include <QPainter>
#include <QPointF>

namespace obscam::ui {

RecButton::RecButton(QWidget *parent)
    : QAbstractButton(parent)
{
    setFixedSize(66, 66);
    setCursor(Qt::PointingHandCursor);
    setAttribute(Qt::WA_TranslucentBackground, true);
}

void RecButton::setVisualState(VisualState state)
{
    if (m_state != state) {
        m_state = state;
        update();
    }
}

bool RecButton::hitButton(const QPoint &pos) const
{
    const QPointF center(width() / 2.0, height() / 2.0);
    const QPointF d = QPointF(pos) - center;
    return (d.x() * d.x() + d.y() * d.y()) <= (31.0 * 31.0);
}

void RecButton::enterEvent(QEnterEvent *event)
{
    m_hovered = true;
    update();
    QAbstractButton::enterEvent(event);
}

void RecButton::leaveEvent(QEvent *event)
{
    m_hovered = false;
    update();
    QAbstractButton::leaveEvent(event);
}

void RecButton::paintEvent(QPaintEvent * /*event*/)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    const QRectF disc(2.0, 2.0, 62.0, 62.0);

    // Subtle dark halo separating the disc from the nav strip overlap.
    p.setPen(QPen(QColor(10, 16, 24, 150), 2.5));
    p.setBrush(Qt::NoBrush);
    p.drawEllipse(disc.adjusted(0.5, 0.5, 0.5, 0.5));

    if (m_state == VisualState::Waiting) {
        p.setBrush(QColor(0x18, 0x22, 0x2e));
        p.setPen(QPen(QColor(0xf0, 0x24, 0x20), 4.0));
        p.drawEllipse(disc.adjusted(2.0, 2.0, -2.0, -2.0));

        QFont f(QStringLiteral("Segoe UI"), 14, QFont::Black);
        p.setFont(f);
        p.setPen(QColor(0x64, 0x74, 0x8b));
        p.drawText(disc, Qt::AlignCenter, QStringLiteral("REC"));
        return;
    }

    QColor fill(0xf7, 0x27, 0x23);
    if (isDown()) {
        fill = QColor(0xd9, 0x1c, 0x18);
    } else if (m_hovered && isEnabled()) {
        fill = QColor(0xff, 0x3b, 0x37);
    }

    p.setPen(Qt::NoPen);
    p.setBrush(fill);
    p.drawEllipse(disc);

    if (m_state == VisualState::Ready) {
        QFont f(QStringLiteral("Segoe UI"), 14, QFont::Black);
        p.setFont(f);
        p.setPen(Qt::white);
        p.drawText(disc, Qt::AlignCenter, QStringLiteral("REC"));
    } else {
        const QRectF sq(disc.center().x() - 8.5, disc.center().y() - 8.5, 17.0, 17.0);
        p.setBrush(Qt::white);
        p.drawRoundedRect(sq, 2.0, 2.0);
    }
}

} // namespace obscam::ui
