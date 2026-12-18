#include "ui/overlays/FpsHudOverlay.h"

#include "core/PixelFpsFont.h"
#include "platform/DisplayInfo.h"
#include "platform/WindowUtils.h"

#include <QPainter>
#include <QShowEvent>

namespace obscam::ui {
namespace {

constexpr int kInsetX = 16;
constexpr int kInsetY = 4;

} // namespace

FpsHudOverlay::FpsHudOverlay(QWidget *parent)
    : QWidget(parent)
{
    setObjectName(QStringLiteral("FpsHudOverlay"));
    setWindowTitle(QStringLiteral("Obscam FPS Overlay"));
    setWindowFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint);
    setAttribute(Qt::WA_TranslucentBackground, true);
    setAttribute(Qt::WA_TransparentForMouseEvents, true);
    setAttribute(Qt::WA_ShowWithoutActivating, true);
    setFocusPolicy(Qt::NoFocus);
}

void FpsHudOverlay::updateOverlay(bool visible, const QRect &physicalGameRect, int anchorIndex,
                                  const QString &text, bool recording, bool paused)
{
    if (!visible || !physicalGameRect.isValid() || physicalGameRect.width() < 32
        || physicalGameRect.height() < 32 || text.isEmpty()) {
        hideOverlay();
        return;
    }

    const QSize sz = pixel_fps::measure(text);
    if (sz.isEmpty()) {
        hideOverlay();
        return;
    }
    const int w = sz.width();
    const int h = sz.height();

    const QRect logical = platform::DisplayInfo::physicalToLogical(physicalGameRect);
    const int idx = qBound(0, anchorIndex, 5);
    const int col = idx % 3;
    const int row = idx / 3;

    int x = logical.left() + kInsetX;
    if (col == 1) {
        x = logical.left() + (logical.width() - w) / 2;
    } else if (col == 2) {
        x = logical.left() + logical.width() - w - kInsetX;
    }

    int y = logical.top() + kInsetY;
    if (row == 1) {
        y = logical.top() + logical.height() - h - kInsetY;
    }

    const QRect nextGeom(x, y, w, h);
    const bool visualChanged = (text != m_text || recording != m_recording || paused != m_paused);
    m_text = text;
    m_recording = recording;
    m_paused = paused;

    if (geometry() != nextGeom) {
        setGeometry(nextGeom);
    }
    if (!isVisible()) {
        show();
    } else if (visualChanged) {
        update();
    }
}

void FpsHudOverlay::hideOverlay()
{
    if (isVisible()) {
        hide();
    }
}

void FpsHudOverlay::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    platform::setWindowAlwaysOnTop(this, true);
    platform::setWindowClickThrough(this, true);
    platform::setWindowExcludeFromCapture(this, true);
}

void FpsHudOverlay::paintEvent(QPaintEvent * /*event*/)
{
    if (m_text.isEmpty()) {
        return;
    }
    QPainter p(this);
    const QColor fill = pixel_fps::statusColor(m_recording, m_paused);
    pixel_fps::draw(&p, QPoint(0, 0), m_text, fill);
}

} // namespace obscam::ui
