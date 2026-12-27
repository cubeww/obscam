#include "ui/player/VideoViewport.h"

#include <QEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QRadialGradient>
#include <QtGlobal>
#include <QtMath>

namespace obscam::ui {

VideoViewport::VideoViewport(QWidget *parent)
    : QWidget(parent)
{
    setObjectName(QStringLiteral("VideoViewport"));
    setAttribute(Qt::WA_OpaquePaintEvent, true);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    setMinimumSize(320, 180);

    m_openBtn = new QPushButton(tr("Open media"), this);
    m_openBtn->setObjectName(QStringLiteral("PlayerCenterOpenBtn"));
    m_openBtn->setFixedSize(192, 42);
    m_openBtn->setCursor(Qt::PointingHandCursor);
    m_openBtn->setStyleSheet(QStringLiteral(
        "QPushButton#PlayerCenterOpenBtn {"
        "  background-color: #2563c8;"
        "  color: #f8fafc;"
        "  border: none;"
        "  border-radius: 5px;"
        "  font-family: \"Segoe UI\", sans-serif;"
        "  font-size: 13.5px;"
        "  font-weight: 600;"
        "}"
        "QPushButton#PlayerCenterOpenBtn:hover { background-color: #2d77eb; }"
        "QPushButton#PlayerCenterOpenBtn:pressed { background-color: #1d4fa3; }"));
    connect(m_openBtn, &QPushButton::clicked, this, &VideoViewport::openMediaRequested);
    layoutOpenButton();
}

void VideoViewport::setMode(Mode mode)
{
    if (m_mode == mode) {
        return;
    }
    m_mode = mode;
    m_openBtn->setVisible(m_mode == Mode::Empty);
    if (m_mode == Mode::Empty || m_mode == Mode::Blank) {
        m_frame = QImage();
        m_peaks.clear();
        m_progress = 0.0;
    }
    update();
}

void VideoViewport::setFrame(const QImage &frame)
{
    m_frame = frame;
    if (m_mode == Mode::Video) {
        update();
    }
}

void VideoViewport::clearFrame()
{
    m_frame = QImage();
    update();
}

void VideoViewport::setWaveform(const QVector<float> &peaks)
{
    m_peaks = peaks;
    if (m_mode == Mode::Audio) {
        update();
    }
}

void VideoViewport::setProgressFraction(double fraction)
{
    const double clamped = qBound(0.0, fraction, 1.0);
    if (qAbs(m_progress - clamped) < 0.001) {
        return;
    }
    m_progress = clamped;
    if (m_mode == Mode::Audio) {
        update();
    }
}

void VideoViewport::setDropHighlight(bool active)
{
    if (m_dropHighlight == active) {
        return;
    }
    m_dropHighlight = active;
    update();
}

QSize VideoViewport::physicalViewportSize() const
{
    const qreal dpr = qMax<qreal>(1.0, devicePixelRatioF());
    return {qMax(320, qRound(width() * dpr)), qMax(180, qRound(height() * dpr))};
}

void VideoViewport::layoutOpenButton()
{
    if (!m_openBtn) {
        return;
    }
    m_openBtn->move((width() - m_openBtn->width()) / 2, (height() - m_openBtn->height()) / 2);
}

void VideoViewport::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    layoutOpenButton();
    emit viewportSizeChanged(physicalViewportSize());
}

bool VideoViewport::event(QEvent *event)
{
    const bool handled = QWidget::event(event);
    if (event
        && (event->type() == QEvent::DevicePixelRatioChange
            || event->type() == QEvent::ScreenChangeInternal)) {
        emit viewportSizeChanged(physicalViewportSize());
    }
    return handled;
}

void VideoViewport::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    const QRect r = rect();

    auto paintDropOverlay = [&]() {
        if (!m_dropHighlight) {
            return;
        }
        p.fillRect(r, QColor(0x2d, 0x92, 0xfe, 28));
        p.setPen(QPen(QColor(0x38, 0xbd, 0xf8), 2.0));
        p.setBrush(Qt::NoBrush);
        p.drawRect(r.adjusted(1, 1, -2, -2));
    };

    if (m_mode == Mode::Empty) {
        p.fillRect(r, QColor(0x03, 0x07, 0x0e));
        QRadialGradient grad(QPointF(r.center().x(), r.center().y() - r.height() * 0.06),
                             qMax(r.width(), r.height()) * 0.62);
        grad.setColorAt(0.0, QColor(14, 34, 62, 165));
        grad.setColorAt(1.0, Qt::transparent);
        p.fillRect(r, grad);
        paintDropOverlay();
        return;
    }

    if (m_mode == Mode::Blank) {
        p.fillRect(r, QColor(0x00, 0x00, 0x00));
        paintDropOverlay();
        return;
    }

    if (m_mode == Mode::Video) {
        p.fillRect(r, QColor(0x00, 0x00, 0x00));
        if (!m_frame.isNull()) {
            const qreal dpr = qMax<qreal>(1.0, devicePixelRatioF());
            const QSize fitted = m_frame.size().scaled(r.size(), Qt::KeepAspectRatio);
            const QRect dst((r.width() - fitted.width()) / 2,
                            (r.height() - fitted.height()) / 2,
                            fitted.width(),
                            fitted.height());
            const bool exactFit = (qAbs(m_frame.width() - qRound(dst.width() * dpr)) <= 2
                                   && qAbs(m_frame.height() - qRound(dst.height() * dpr)) <= 2);
            p.setRenderHint(QPainter::SmoothPixmapTransform, !exactFit);
            p.drawImage(dst, m_frame);
        }
        paintDropOverlay();
        return;
    }

    // Mode::Audio
    p.fillRect(r, QColor(0x06, 0x0b, 0x12));
    const int marginX = 20;
    const int waveW = qMax(10, r.width() - marginX * 2);
    const int midY = r.height() / 2;
    const int maxHalfH = qMax(12, static_cast<int>(r.height() * 0.34));

    p.setPen(QPen(QColor(0x33, 0x41, 0x55), 1.0));
    p.drawLine(marginX, midY, marginX + waveW, midY);

    if (!m_peaks.isEmpty()) {
        const int n = static_cast<int>(m_peaks.size());
        const int splitX = marginX + static_cast<int>(waveW * m_progress);
        for (int x = 0; x < waveW; x += 2) {
            const int b = qBound(0, static_cast<int>((static_cast<qint64>(x) * n) / waveW), n - 1);
            const float peak = m_peaks.at(b);
            if (peak <= 0.002f) {
                continue;
            }
            const int half = qMax(1, static_cast<int>(peak * maxHalfH));
            const int px = marginX + x;
            p.fillRect(px, midY - half, 1, half * 2,
                       (px <= splitX) ? QColor(0x38, 0xbd, 0xf8) : QColor(0x64, 0x74, 0x8b));
        }
    }
    paintDropOverlay();
}

void VideoViewport::mousePressEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton && (m_mode == Mode::Video || m_mode == Mode::Audio)) {
        emit togglePlayRequested();
        event->accept();
        return;
    }
    QWidget::mousePressEvent(event);
}

void VideoViewport::mouseDoubleClickEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton && (m_mode == Mode::Video || m_mode == Mode::Audio)) {
        emit toggleFullscreenRequested();
        event->accept();
        return;
    }
    QWidget::mouseDoubleClickEvent(event);
}

} // namespace obscam::ui
