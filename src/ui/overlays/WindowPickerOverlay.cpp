#include "ui/overlays/WindowPickerOverlay.h"

#include "platform/DisplayInfo.h"
#include "platform/WindowUtils.h"

#include <QCursor>
#include <QFont>
#include <QFontMetrics>
#include <QGuiApplication>
#include <QHideEvent>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScreen>
#include <QShowEvent>
#include <cstring>

#ifdef _WIN32
#include <windows.h>
#endif

namespace obscam::ui {
namespace {

constexpr int kLensDiameter = 152;
constexpr int kLensZoom = 4;
constexpr int kMinAreaDim = 16;
constexpr int kMinDragThresholdPx = 5;

QImage grabVirtualDesktopPhysical(const QRect &bounds)
{
    if (bounds.width() <= 0 || bounds.height() <= 0) {
        return {};
    }
#ifdef _WIN32
    HDC screenDc = GetDC(nullptr);
    if (screenDc) {
        HDC memDc = CreateCompatibleDC(screenDc);
        BITMAPINFO bmi{};
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = bounds.width();
        bmi.bmiHeader.biHeight = -bounds.height(); // top-down DIB
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;

        void *bits = nullptr;
        HBITMAP dib = CreateDIBSection(screenDc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
        QImage result;
        if (dib && bits) {
            HGDIOBJ old = SelectObject(memDc, dib);
            BitBlt(memDc, 0, 0, bounds.width(), bounds.height(), screenDc,
                   bounds.x(), bounds.y(), SRCCOPY | CAPTUREBLT);
            SelectObject(memDc, old);

            result = QImage(bounds.width(), bounds.height(), QImage::Format_RGB32);
            const size_t rowBytes = static_cast<size_t>(bounds.width()) * 4;
            const auto *src = static_cast<const uchar *>(bits);
            for (int y = 0; y < bounds.height(); ++y) {
                std::memcpy(result.scanLine(y), src + static_cast<size_t>(y) * rowBytes, rowBytes);
            }
        }
        if (dib) {
            DeleteObject(dib);
        }
        if (memDc) {
            DeleteDC(memDc);
        }
        ReleaseDC(nullptr, screenDc);
        if (!result.isNull()) {
            return result;
        }
    }
#endif
    if (QScreen *primary = QGuiApplication::primaryScreen()) {
        return primary->grabWindow(0, bounds.x(), bounds.y(), bounds.width(), bounds.height()).toImage();
    }
    return {};
}

} // namespace

WindowPickerOverlay::WindowPickerOverlay(QWidget *parent)
    : QWidget(parent)
{
    setObjectName(QStringLiteral("WindowPickerOverlay"));
    setWindowFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint);
    setAttribute(Qt::WA_NoSystemBackground, true);
    setAttribute(Qt::WA_OpaquePaintEvent, true);
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    setCursor(Qt::CrossCursor);
}

void WindowPickerOverlay::begin(Mode mode, quint32 excludePid)
{
    m_mode = mode;
    m_excludePid = (excludePid != 0) ? excludePid : platform::WindowTracker::currentProcessId();
    m_pressed = false;
    m_dragging = false;
    m_hoveredWindow = {};
    m_hoveredSnapRect = {};
    m_virtualPhys = platform::DisplayInfo::virtualPhysicalBounds();
    m_cursorPhys = queryPhysicalCursor();

    captureDesktopSnapshot();
    updateHoverWindow();

    const QRect logicalVirt(platform::DisplayInfo::physicalToLogical(m_virtualPhys.topLeft()),
                            platform::DisplayInfo::physicalToLogical(m_virtualPhys).size());
    setGeometry(logicalVirt);
    m_active = true;
    show();
    raise();
    activateWindow();
    setFocus(Qt::ActiveWindowFocusReason);
    update();
}

void WindowPickerOverlay::cancel()
{
    if (!m_active) {
        return;
    }
    m_active = false;
    m_pressed = false;
    m_dragging = false;
    hide();
    emit cancelled();
}

void WindowPickerOverlay::captureDesktopSnapshot()
{
    m_snapshot = grabVirtualDesktopPhysical(m_virtualPhys);
}

QPoint WindowPickerOverlay::queryPhysicalCursor() const
{
#ifdef _WIN32
    POINT pt{};
    if (GetCursorPos(&pt)) {
        return QPoint(pt.x, pt.y);
    }
#endif
    return platform::DisplayInfo::logicalToPhysical(QCursor::pos());
}

QPoint WindowPickerOverlay::queryMessagePhysicalCursor() const
{
#ifdef _WIN32
    const DWORD pos = GetMessagePos();
    return QPoint(static_cast<int>(static_cast<qint16>(LOWORD(pos))),
                  static_cast<int>(static_cast<qint16>(HIWORD(pos))));
#else
    return queryPhysicalCursor();
#endif
}

void WindowPickerOverlay::updateHoverWindow()
{
    if (m_mode == Mode::Area) {
        m_hoveredSnapRect = platform::WindowTracker::snapRectAtPoint(m_cursorPhys, m_excludePid, &m_hoveredWindow);
    } else {
        m_hoveredWindow = platform::WindowTracker::windowAtPoint(m_cursorPhys, m_excludePid);
        m_hoveredSnapRect = m_hoveredWindow.isValid() ? m_hoveredWindow.visibleRect : QRect();
    }
}

QRect WindowPickerOverlay::currentSelectionPhysical() const
{
    if (!m_dragging) {
        return {};
    }
    const int x1 = qMin(m_dragOriginPhys.x(), m_cursorPhys.x());
    const int y1 = qMin(m_dragOriginPhys.y(), m_cursorPhys.y());
    const int x2 = qMax(m_dragOriginPhys.x(), m_cursorPhys.x());
    const int y2 = qMax(m_dragOriginPhys.y(), m_cursorPhys.y());
    return QRect(x1, y1, x2 - x1 + 1, y2 - y1 + 1);
}

QRect WindowPickerOverlay::hoveredSnapRectPhysical() const
{
    if (!m_hoveredSnapRect.isValid()) {
        return {};
    }
    const QRect clipped = m_hoveredSnapRect.intersected(m_virtualPhys);
    if (clipped.width() < kMinAreaDim || clipped.height() < kMinAreaDim) {
        return {};
    }
    return clipped;
}

int WindowPickerOverlay::dragThresholdPhysical() const
{
    return qMax(kMinDragThresholdPx, qRound(4.0 * devicePixelRatioF()));
}

void WindowPickerOverlay::paintEvent(QPaintEvent * /*event*/)
{
    QPainter p(this);
    if (!m_snapshot.isNull()) {
        p.drawImage(rect(), m_snapshot);
    } else {
        p.fillRect(rect(), Qt::black);
    }

    const qreal sx = (m_virtualPhys.width() > 0) ? (static_cast<qreal>(width()) / m_virtualPhys.width()) : 1.0;
    const qreal sy = (m_virtualPhys.height() > 0) ? (static_cast<qreal>(height()) / m_virtualPhys.height()) : 1.0;

    auto toLocalPt = [&](const QPoint &phys) -> QPointF {
        return QPointF((phys.x() - m_virtualPhys.x()) * sx,
                       (phys.y() - m_virtualPhys.y()) * sy);
    };
    auto toLocalRect = [&](const QRect &phys) -> QRectF {
        return QRectF((phys.x() - m_virtualPhys.x()) * sx,
                      (phys.y() - m_virtualPhys.y()) * sy,
                      phys.width() * sx,
                      phys.height() * sy);
    };

    const QColor accent(0x2d, 0x92, 0xfe);
    QString pillPrimary;
    QString pillSecondary;

    auto drawWindowHighlight = [&](const QRect &physRect, const QString &title,
                                   bool inset = false, bool dimOutside = false) {
        const QRectF hr = toLocalRect(physRect);
        if (dimOutside) {
            QPainterPath outside;
            outside.addRect(QRectF(rect()));
            outside.addRect(hr);
            outside.setFillRule(Qt::OddEvenFill);
            p.fillPath(outside, QColor(0, 0, 0, 82));
        } else {
            p.fillRect(hr, QColor(0x2d, 0x92, 0xfe, 24));
        }
        QPen pen(accent, 3.0);
        pen.setJoinStyle(Qt::MiterJoin);
        p.setPen(pen);
        p.setBrush(Qt::NoBrush);
        p.drawRect(inset ? hr.adjusted(1.5, 1.5, -1.5, -1.5) : hr.adjusted(-1.5, -1.5, 1.5, 1.5));
        pillPrimary = QStringLiteral("%1x%2").arg(physRect.width()).arg(physRect.height());
        pillSecondary = title;
    };

    if (m_mode == Mode::Window) {
        if (m_hoveredWindow.isValid() && m_hoveredWindow.visibleRect.isValid()) {
            drawWindowHighlight(m_hoveredWindow.visibleRect, m_hoveredWindow.title);
        } else {
            pillPrimary = QStringLiteral("No window");
        }
    } else {
        const QRect sel = currentSelectionPhysical();
        if (m_dragging && sel.isValid()) {
            const QRectF sr = toLocalRect(sel);
            // Dim region outside the dragged selection.
            QPainterPath outside;
            outside.addRect(QRectF(rect()));
            outside.addRect(sr);
            outside.setFillRule(Qt::OddEvenFill);
            p.fillPath(outside, QColor(0, 0, 0, 82));

            QPen pen(accent, 3.0);
            pen.setJoinStyle(Qt::MiterJoin);
            p.setPen(pen);
            p.setBrush(Qt::NoBrush);
            p.drawRect(sr.adjusted(-1.5, -1.5, 1.5, 1.5));
            pillPrimary = QStringLiteral("%1x%2").arg(sel.width()).arg(sel.height());
        } else if (const QRect snap = hoveredSnapRectPhysical(); snap.isValid()) {
            const bool touchesEdge = (snap.left() <= m_virtualPhys.left() || snap.top() <= m_virtualPhys.top()
                                      || snap.right() >= m_virtualPhys.right() || snap.bottom() >= m_virtualPhys.bottom());
            drawWindowHighlight(snap, m_hoveredWindow.title, touchesEdge, true);
        } else {
            const platform::DisplayDescriptor disp = platform::DisplayInfo::displayContaining(m_cursorPhys);
            if (disp.physicalRect.isValid()) {
                drawWindowHighlight(disp.physicalRect, QStringLiteral("%1 · Fullscreen").arg(disp.label), true, true);
            } else {
                pillPrimary = QStringLiteral("%1, %2").arg(m_cursorPhys.x()).arg(m_cursorPhys.y());
            }
        }
    }

    // Full-screen crosshair lines + highlighted dashed inner ticks (matching Bandicam v3-target).
    const QPointF cur = toLocalPt(m_cursorPhys);
    p.setPen(QPen(QColor(0x2d, 0x92, 0xfe, 190), 1.0));
    p.drawLine(QPointF(0, cur.y()), QPointF(width(), cur.y()));
    p.drawLine(QPointF(cur.x(), 0), QPointF(cur.x(), height()));

    QPen tickPen(accent, 2.0, Qt::DashLine);
    tickPen.setDashPattern({10.0, 8.0});
    p.setPen(tickPen);
    p.drawLine(QPointF(cur.x() - 78, cur.y()), QPointF(cur.x() + 78, cur.y()));
    p.drawLine(QPointF(cur.x(), cur.y() - 78), QPointF(cur.x(), cur.y() + 78));

    // Subtle top instruction banner centered on the display containing the cursor.
    const QRect dispLocal = toLocalRect(platform::DisplayInfo::displayContaining(m_cursorPhys).physicalRect).toRect();
    const QString bannerText = (m_mode == Mode::Window)
                                   ? QStringLiteral("Click a target window to record  ·  Esc to cancel")
                                   : QStringLiteral("Click a window or screen, or drag to select an area  ·  Esc to cancel");
    QFont bannerFont(QStringLiteral("Segoe UI"), 10);
    p.setFont(bannerFont);
    const QFontMetrics bfm(bannerFont);
    const int bw = bfm.horizontalAdvance(bannerText) + 28;
    const QRect bannerRect(dispLocal.center().x() - bw / 2, dispLocal.top() + 18, bw, 30);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(QPen(QColor(0x3a, 0x4b, 0x61), 1.0));
    p.setBrush(QColor(15, 23, 42, 224));
    p.drawRoundedRect(bannerRect, 15, 15);
    p.setPen(QColor(0xe2, 0xe8, 0xf0));
    p.drawText(bannerRect, Qt::AlignCenter, bannerText);

    // Circular magnified lens offset from cursor (flip left/up near screen edges).
    const int radius = kLensDiameter / 2;
    const int offset = 24;
    int lx = qRound(cur.x()) + offset;
    int ly = qRound(cur.y()) + offset;
    if (lx + kLensDiameter + 12 > dispLocal.right()) {
        lx = qRound(cur.x()) - offset - kLensDiameter;
    }
    if (ly + kLensDiameter + 54 > dispLocal.bottom()) {
        ly = qRound(cur.y()) - offset - kLensDiameter - 36;
    }
    const QRectF lensRect(lx, ly, kLensDiameter, kLensDiameter);

    if (!m_snapshot.isNull()) {
        p.save();
        QPainterPath circle;
        circle.addEllipse(lensRect);
        p.setClipPath(circle);
        p.setRenderHint(QPainter::SmoothPixmapTransform, false); // crisp nearest-neighbor pixel zoom
        const int sampleSpan = kLensDiameter / kLensZoom;
        const int srcX = (m_cursorPhys.x() - m_virtualPhys.x()) - sampleSpan / 2;
        const int srcY = (m_cursorPhys.y() - m_virtualPhys.y()) - sampleSpan / 2;
        p.fillRect(lensRect, Qt::black);
        p.drawImage(lensRect, m_snapshot, QRectF(srcX, srcY, sampleSpan, sampleSpan));

        // Dashed crosshair inside magnified lens.
        QPen lensCross(accent, 1.8, Qt::DashLine);
        lensCross.setDashPattern({6.0, 5.0});
        p.setPen(lensCross);
        p.drawLine(QPointF(lensRect.left(), lensRect.center().y()),
                   QPointF(lensRect.right(), lensRect.center().y()));
        p.drawLine(QPointF(lensRect.center().x(), lensRect.top()),
                   QPointF(lensRect.center().x(), lensRect.bottom()));
        p.restore();
    }

    p.setPen(QPen(accent, 2.2));
    p.setBrush(Qt::NoBrush);
    p.drawEllipse(lensRect);

    // Dark rounded dimension pill directly beneath the lens.
    QFont pillFont(QStringLiteral("Segoe UI"), 10, QFont::DemiBold);
    p.setFont(pillFont);
    const QFontMetrics pfm(pillFont);
    const int pw = qMax(92, pfm.horizontalAdvance(pillPrimary) + 24);
    const QRect pillRect(lx + radius - pw / 2, ly + kLensDiameter + 8, pw, 24);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(10, 14, 20, 228));
    p.drawRoundedRect(pillRect, 12, 12);
    p.setPen(Qt::white);
    p.drawText(pillRect, Qt::AlignCenter, pillPrimary);

    if (!pillSecondary.isEmpty()) {
        QFont subFont(QStringLiteral("Segoe UI"), 8);
        p.setFont(subFont);
        const QFontMetrics sfm(subFont);
        const QString elided = sfm.elidedText(pillSecondary, Qt::ElideRight, 200);
        const int sw = sfm.horizontalAdvance(elided) + 18;
        const QRect subRect(lx + radius - sw / 2, pillRect.bottom() + 4, sw, 20);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(10, 14, 20, 210));
        p.drawRoundedRect(subRect, 10, 10);
        p.setPen(QColor(0xcb, 0xd5, 0xe1));
        p.drawText(subRect, Qt::AlignCenter, elided);
    }
}

void WindowPickerOverlay::mouseMoveEvent(QMouseEvent *event)
{
    m_cursorPhys = queryMessagePhysicalCursor();
    if (m_mode == Mode::Area && m_pressed && !m_dragging) {
        const QPoint delta = m_cursorPhys - m_dragOriginPhys;
        if (qMax(qAbs(delta.x()), qAbs(delta.y())) >= dragThresholdPhysical()) {
            m_dragging = true;
        }
    } else if (!m_pressed && !m_dragging) {
        updateHoverWindow();
    }
    update();
    event->accept();
}

void WindowPickerOverlay::mousePressEvent(QMouseEvent *event)
{
    if (event->button() == Qt::RightButton) {
        cancel();
        event->accept();
        return;
    }
    if (event->button() != Qt::LeftButton) {
        return;
    }
    m_cursorPhys = queryMessagePhysicalCursor();
    updateHoverWindow();
    if (m_mode == Mode::Window) {
        if (m_hoveredWindow.isValid()) {
            const platform::WindowInfo picked = m_hoveredWindow;
            m_active = false;
            hide();
            emit windowPicked(picked);
        }
    } else {
        m_pressed = true;
        m_dragging = false;
        m_dragOriginPhys = m_cursorPhys;
        update();
    }
    event->accept();
}

void WindowPickerOverlay::mouseReleaseEvent(QMouseEvent *event)
{
    if (m_mode == Mode::Area && m_pressed && event->button() == Qt::LeftButton) {
        m_cursorPhys = queryMessagePhysicalCursor();
        if (!m_dragging) {
            const QPoint delta = m_cursorPhys - m_dragOriginPhys;
            if (qMax(qAbs(delta.x()), qAbs(delta.y())) >= dragThresholdPhysical()) {
                m_dragging = true;
            }
        }
        const bool wasDragging = m_dragging;
        const QRect dragSel = wasDragging ? currentSelectionPhysical() : QRect();
        const QRect snapSel = wasDragging ? QRect() : hoveredSnapRectPhysical();
        const platform::DisplayDescriptor disp = (!wasDragging && !snapSel.isValid())
                                                     ? platform::DisplayInfo::displayContaining(m_cursorPhys)
                                                     : platform::DisplayDescriptor{};
        m_pressed = false;
        m_dragging = false;
        m_active = false;
        hide();
        if (wasDragging) {
            if (dragSel.width() >= kMinAreaDim && dragSel.height() >= kMinAreaDim) {
                emit areaPicked(dragSel);
            } else {
                emit cancelled();
            }
        } else if (snapSel.width() >= kMinAreaDim && snapSel.height() >= kMinAreaDim) {
            emit areaPicked(snapSel);
        } else if (disp.physicalRect.width() >= kMinAreaDim && disp.physicalRect.height() >= kMinAreaDim) {
            emit displayPicked(disp);
        } else {
            emit cancelled();
        }
        event->accept();
        return;
    }
    QWidget::mouseReleaseEvent(event);
}

void WindowPickerOverlay::keyPressEvent(QKeyEvent *event)
{
    if (event->key() == Qt::Key_Escape) {
        cancel();
        event->accept();
        return;
    }
    QWidget::keyPressEvent(event);
}

void WindowPickerOverlay::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    platform::setWindowAlwaysOnTop(this, true);
    if (!m_keyboardGrabbed) {
        grabKeyboard();
        m_keyboardGrabbed = true;
    }
}

void WindowPickerOverlay::hideEvent(QHideEvent *event)
{
    if (m_keyboardGrabbed) {
        releaseKeyboard();
        m_keyboardGrabbed = false;
    }
    m_pressed = false;
    m_dragging = false;
    m_snapshot = QImage();
    QWidget::hideEvent(event);
}

} // namespace obscam::ui
