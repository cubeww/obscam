#include "ui/player/TrimTimeline.h"

#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QtGlobal>
#include <cmath>

namespace obscam::ui {

TrimTimeline::TrimTimeline(QWidget *parent)
    : QWidget(parent)
{
    setObjectName(QStringLiteral("TrimTimeline"));
    setFixedHeight(64);
    setMinimumWidth(160);
    setMouseTracking(true);
    setCursor(Qt::PointingHandCursor);
}

double TrimTimeline::minSpanSec() const
{
    if (m_durationSec <= 0.0) {
        return 0.0;
    }
    return qMin(m_durationSec, qMax(m_frameDurSec, 0.1));
}

void TrimTimeline::setMedia(double durationSec, double frameDurationSec, bool isVideo)
{
    m_durationSec = qMax(0.0, durationSec);
    m_frameDurSec = (frameDurationSec > 0.0) ? frameDurationSec : (1.0 / 30.0);
    m_isVideo = isVideo;
    m_inSec = 0.0;
    m_outSec = m_durationSec;
    m_positionSec = 0.0;
    m_drag = DragMode::None;
    update();
}

void TrimTimeline::resetRange()
{
    m_inSec = 0.0;
    m_outSec = m_durationSec;
    m_drag = DragMode::None;
    update();
    emit trimChanged(m_inSec, m_outSec);
}

void TrimTimeline::setRange(double inSec, double outSec)
{
    if (m_durationSec <= 0.0) {
        m_inSec = m_outSec = 0.0;
        update();
        return;
    }
    const double minSpan = minSpanSec();
    double a = qBound(0.0, inSec, m_durationSec);
    double b = qBound(0.0, outSec, m_durationSec);
    if (b - a < minSpan) {
        if (a + minSpan <= m_durationSec) {
            b = a + minSpan;
        } else {
            b = m_durationSec;
            a = qMax(0.0, b - minSpan);
        }
    }
    m_inSec = a;
    m_outSec = b;
    update();
    emit trimChanged(m_inSec, m_outSec);
}

void TrimTimeline::setPosition(double positionSec)
{
    m_positionSec = qBound(0.0, positionSec, m_durationSec);
    update();
}

void TrimTimeline::setFilmstripCount(int count)
{
    m_tiles.clear();
    if (count > 0) {
        m_tiles.resize(count);
    }
    update();
}

void TrimTimeline::setFilmstripTile(int index, const QImage &tile)
{
    if (index >= 0 && index < m_tiles.size()) {
        m_tiles[index] = tile;
        update();
    }
}

void TrimTimeline::setWaveform(const QVector<float> &peaks)
{
    m_peaks = peaks;
    update();
}

void TrimTimeline::clearVisuals()
{
    m_tiles.clear();
    m_peaks.clear();
    update();
}

QRect TrimTimeline::trackRect() const
{
    return rect().adjusted(kHandleW, 8, -kHandleW, -8);
}

int TrimTimeline::xForTime(double sec) const
{
    const QRect tr = trackRect();
    if (m_durationSec <= 0.0 || tr.width() <= 0) {
        return tr.left();
    }
    const double frac = qBound(0.0, sec / m_durationSec, 1.0);
    return tr.left() + static_cast<int>(std::lround(frac * tr.width()));
}

double TrimTimeline::timeForX(int x) const
{
    const QRect tr = trackRect();
    if (m_durationSec <= 0.0 || tr.width() <= 0) {
        return 0.0;
    }
    const double frac = qBound(0.0, static_cast<double>(x - tr.left()) / static_cast<double>(tr.width()), 1.0);
    return frac * m_durationSec;
}

QRect TrimTimeline::leftHandleRect() const
{
    const QRect tr = trackRect();
    const int xIn = xForTime(m_inSec);
    return QRect(xIn - kHandleW, tr.top(), kHandleW, tr.height());
}

QRect TrimTimeline::rightHandleRect() const
{
    const QRect tr = trackRect();
    const int xOut = xForTime(m_outSec);
    return QRect(xOut, tr.top(), kHandleW, tr.height());
}

void TrimTimeline::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    const QRect tr = trackRect();
    if (tr.width() <= 2 || tr.height() <= 2) {
        return;
    }

    // Track base background
    p.fillRect(tr, QColor(0x0b, 0x11, 0x1a));

    if (m_isVideo && !m_tiles.isEmpty()) {
        p.save();
        p.setClipRect(tr);
        p.setRenderHint(QPainter::SmoothPixmapTransform, true);
        const int n = static_cast<int>(m_tiles.size());
        const double tileW = static_cast<double>(tr.width()) / static_cast<double>(n);
        for (int i = 0; i < n; ++i) {
            const int x0 = tr.left() + static_cast<int>(std::floor(i * tileW));
            const int x1 = tr.left() + static_cast<int>(std::ceil((i + 1) * tileW));
            const QRect cell(x0, tr.top(), qMax(1, x1 - x0), tr.height());
            if (!m_tiles.at(i).isNull()) {
                p.drawImage(cell, m_tiles.at(i));
            } else {
                p.fillRect(cell, QColor(0x11, 0x1a, 0x28));
            }
        }
        p.restore();
    } else if (!m_isVideo) {
        const int midY = tr.center().y();
        p.setPen(QPen(QColor(0x47, 0x55, 0x69), 1.0));
        p.drawLine(tr.left(), midY, tr.right(), midY);
        if (!m_peaks.isEmpty()) {
            const int n = static_cast<int>(m_peaks.size());
            const int maxHalf = qMax(4, tr.height() / 2 - 4);
            for (int x = 0; x < tr.width(); x += 2) {
                const int b = qBound(0, static_cast<int>((static_cast<qint64>(x) * n) / tr.width()), n - 1);
                const float peak = m_peaks.at(b);
                if (peak <= 0.003f) continue;
                const int half = qMax(1, static_cast<int>(peak * maxHalf));
                p.fillRect(tr.left() + x, midY - half, 1, half * 2, QColor(0x94, 0xa3, 0xb8));
            }
        }
    }

    const int xIn = xForTime(m_inSec);
    const int xOut = xForTime(m_outSec);

    // Dim excluded segments
    if (xIn > tr.left()) {
        p.fillRect(QRect(tr.left(), tr.top(), xIn - tr.left(), tr.height()), QColor(0, 0, 0, 165));
    }
    if (xOut < tr.right()) {
        p.fillRect(QRect(xOut, tr.top(), tr.right() - xOut + 1, tr.height()), QColor(0, 0, 0, 165));
    }

    // Yellow selection top/bottom rails
    const QColor yellow(0xfa, 0xcc, 0x15);
    const int railH = 3;
    const int selW = qMax(1, xOut - xIn);
    p.fillRect(QRect(xIn, tr.top(), selW, railH), yellow);
    p.fillRect(QRect(xIn, tr.bottom() - railH + 1, selW, railH), yellow);

    // Left & right rounded yellow grip handles sitting strictly outside [xIn, xOut]
    auto drawHandle = [&](const QRect &hr, bool isLeft) {
        QPainterPath path;
        const qreal rad = 4.0;
        if (isLeft) {
            path.moveTo(hr.right() + 1, hr.top());
            path.lineTo(hr.left() + rad, hr.top());
            path.quadTo(hr.left(), hr.top(), hr.left(), hr.top() + rad);
            path.lineTo(hr.left(), hr.bottom() + 1 - rad);
            path.quadTo(hr.left(), hr.bottom() + 1, hr.left() + rad, hr.bottom() + 1);
            path.lineTo(hr.right() + 1, hr.bottom() + 1);
        } else {
            path.moveTo(hr.left(), hr.top());
            path.lineTo(hr.right() + 1 - rad, hr.top());
            path.quadTo(hr.right() + 1, hr.top(), hr.right() + 1, hr.top() + rad);
            path.lineTo(hr.right() + 1, hr.bottom() + 1 - rad);
            path.quadTo(hr.right() + 1, hr.bottom() + 1, hr.right() + 1 - rad, hr.bottom() + 1);
            path.lineTo(hr.left(), hr.bottom() + 1);
        }
        path.closeSubpath();
        p.fillPath(path, yellow);

        const int cx = hr.center().x();
        const int cy = hr.center().y();
        p.setPen(QPen(QColor(0x1e, 0x29, 0x3b), 1.0));
        p.drawLine(cx - 1, cy - 6, cx - 1, cy + 6);
        p.drawLine(cx + 2, cy - 6, cx + 2, cy + 6);
    };
    drawHandle(leftHandleRect(), true);
    drawHandle(rightHandleRect(), false);

    // Subtle outer frame on excluded edges
    p.setPen(QPen(QColor(0x33, 0x41, 0x55), 1.0));
    p.setBrush(Qt::NoBrush);
    if (xIn > tr.left()) {
        p.drawLine(tr.left(), tr.top(), xIn - kHandleW, tr.top());
        p.drawLine(tr.left(), tr.bottom(), xIn - kHandleW, tr.bottom());
    }
    if (xOut < tr.right()) {
        p.drawLine(xOut + kHandleW, tr.top(), tr.right(), tr.top());
        p.drawLine(xOut + kHandleW, tr.bottom(), tr.right(), tr.bottom());
    }

    // Playhead indicator
    if (m_durationSec > 0.0) {
        const int px = xForTime(m_positionSec);
        p.fillRect(QRect(px - 1, tr.top() - 4, 2, tr.height() + 8), QColor(0xf8, 0xfa, 0xfc));
    }
}

void TrimTimeline::mousePressEvent(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton || m_durationSec <= 0.0) {
        QWidget::mousePressEvent(event);
        return;
    }
    const QPoint pos = event->position().toPoint();
    const QRect lh = leftHandleRect().adjusted(-4, -2, 3, 2);
    const QRect rh = rightHandleRect().adjusted(-3, -2, 4, 2);
    if (lh.contains(pos) && (!rh.contains(pos) || pos.x() <= (lh.center().x() + rh.center().x()) / 2)) {
        m_drag = DragMode::LeftHandle;
        setCursor(Qt::SizeHorCursor);
    } else if (rh.contains(pos)) {
        m_drag = DragMode::RightHandle;
        setCursor(Qt::SizeHorCursor);
    } else {
        m_drag = DragMode::Playhead;
        const double t = qBound(m_inSec, timeForX(pos.x()), m_outSec);
        m_positionSec = t;
        update();
        emit seekRequested(t);
    }
    event->accept();
}

void TrimTimeline::mouseMoveEvent(QMouseEvent *event)
{
    const QPoint pos = event->position().toPoint();
    if (m_drag == DragMode::None) {
        const bool overHandle = leftHandleRect().adjusted(-4, -2, 3, 2).contains(pos)
                                || rightHandleRect().adjusted(-3, -2, 4, 2).contains(pos);
        setCursor(overHandle ? Qt::SizeHorCursor : Qt::PointingHandCursor);
        return;
    }
    if (m_durationSec <= 0.0) {
        return;
    }
    const double t = timeForX(pos.x());
    const double minSpan = minSpanSec();
    if (m_drag == DragMode::LeftHandle) {
        const double nextIn = qBound(0.0, t, qMax(0.0, m_outSec - minSpan));
        if (std::fabs(nextIn - m_inSec) > 1e-4) {
            m_inSec = nextIn;
            m_positionSec = qBound(m_inSec, m_inSec, m_outSec);
            update();
            emit trimChanged(m_inSec, m_outSec);
            emit seekRequested(m_inSec);
        }
    } else if (m_drag == DragMode::RightHandle) {
        const double nextOut = qBound(qMin(m_durationSec, m_inSec + minSpan), t, m_durationSec);
        if (std::fabs(nextOut - m_outSec) > 1e-4) {
            m_outSec = nextOut;
            m_positionSec = qBound(m_inSec, m_outSec, m_outSec);
            update();
            emit trimChanged(m_inSec, m_outSec);
            emit seekRequested(m_outSec);
        }
    } else if (m_drag == DragMode::Playhead) {
        const double nextPos = qBound(m_inSec, t, m_outSec);
        m_positionSec = nextPos;
        update();
        emit seekRequested(nextPos);
    }
    event->accept();
}

void TrimTimeline::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton && m_drag != DragMode::None) {
        m_drag = DragMode::None;
        setCursor(Qt::PointingHandCursor);
        event->accept();
        return;
    }
    QWidget::mouseReleaseEvent(event);
}

} // namespace obscam::ui
