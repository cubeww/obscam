#include "ui/overlays/WindowPickerOverlay.h"

#include "platform/DisplayInfo.h"
#include "platform/WindowUtils.h"

#include <QCursor>
#include <QEvent>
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
#include <QTimer>
#include <QWidget>
#include <QWindow>
#include <QtMath>
#include <cstring>
#include <limits>

#ifdef _WIN32
#include <windows.h>
#endif

namespace obscam::ui {
namespace {

constexpr int kLensDiameter = 152;
constexpr int kLensZoom = 4;
constexpr int kMinAreaDim = 16;
constexpr int kMinDragThresholdPx = 5;

qint64 distSqToRect(const QRect &r, const QPoint &p)
{
    const qint64 dx = (p.x() < r.left()) ? (r.left() - p.x())
                                         : (p.x() > r.right() ? (p.x() - r.right()) : 0);
    const qint64 dy = (p.y() < r.top()) ? (r.top() - p.y())
                                        : (p.y() > r.bottom() ? (p.y() - r.bottom()) : 0);
    return dx * dx + dy * dy;
}

QVector<QImage> grabDisplaySnapshotsPhysical(const QVector<platform::DisplayDescriptor> &displays)
{
    QVector<QImage> snapshots;
    snapshots.reserve(displays.size());

#ifdef _WIN32
    HDC screenDc = GetDC(nullptr);
    HDC memDc = screenDc ? CreateCompatibleDC(screenDc) : nullptr;
    for (const platform::DisplayDescriptor &d : displays) {
        const QRect &bounds = d.physicalRect;
        QImage result;
        if (screenDc && memDc && bounds.width() > 0 && bounds.height() > 0) {
            BITMAPINFO bmi{};
            bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
            bmi.bmiHeader.biWidth = bounds.width();
            bmi.bmiHeader.biHeight = -bounds.height(); // top-down DIB
            bmi.bmiHeader.biPlanes = 1;
            bmi.bmiHeader.biBitCount = 32;
            bmi.bmiHeader.biCompression = BI_RGB;

            void *bits = nullptr;
            HBITMAP dib = CreateDIBSection(screenDc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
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
        }
        if (result.isNull()) {
            if (QScreen *s = platform::DisplayInfo::screenForDisplay(d)) {
                result = s->grabWindow(0).toImage().convertToFormat(QImage::Format_RGB32);
            }
        }
        snapshots.push_back(std::move(result));
    }
    if (memDc) {
        DeleteDC(memDc);
    }
    if (screenDc) {
        ReleaseDC(nullptr, screenDc);
    }
#else
    for (const platform::DisplayDescriptor &d : displays) {
        QImage result;
        if (QScreen *s = platform::DisplayInfo::screenForDisplay(d)) {
            result = s->grabWindow(0).toImage().convertToFormat(QImage::Format_RGB32);
        }
        snapshots.push_back(std::move(result));
    }
#endif
    return snapshots;
}

} // namespace

// Per-display frameless overlay pane so each monitor renders its 1:1 physical
// snapshot and crisp vector chrome at its own PerMonitorV2 DPI scale.
class WindowPickerOverlay::PickerPane final : public QWidget {
public:
    PickerPane(WindowPickerOverlay *owner,
               int displayIndex,
               const platform::DisplayDescriptor &display,
               bool activateOnShow)
        : QWidget(nullptr)
        , m_owner(owner)
        , m_displayIndex(displayIndex)
        , m_display(display)
    {
        setObjectName(QStringLiteral("WindowPickerPane"));
        setWindowTitle(QStringLiteral("Obscam Window Picker"));
        setWindowFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint);
        setAttribute(Qt::WA_NoSystemBackground, true);
        setAttribute(Qt::WA_OpaquePaintEvent, true);
        setAttribute(Qt::WA_ShowWithoutActivating, !activateOnShow);
        setMouseTracking(true);
        setFocusPolicy(Qt::StrongFocus);
        setCursor(Qt::CrossCursor);

        m_settleTimer = new QTimer(this);
        m_settleTimer->setSingleShot(true);
        m_settleTimer->setInterval(0);
        connect(m_settleTimer, &QTimer::timeout, this, [this]() {
            if (!isVisible() || m_repositioning) {
                return;
            }
            const bool corrected = ensureExactPhysicalGeometry(true);
            update();
            if (corrected && m_settleRetries < 2) {
                ++m_settleRetries;
                scheduleSettle();
            } else {
                m_settleRetries = 0;
            }
        });
    }

    bool ensureExactPhysicalGeometry(bool visibleNow)
    {
        if (m_repositioning) {
            return false;
        }
        bool corrected = false;
        const QRect &pr = m_display.physicalRect;
        const QRect dispLog = m_display.logicalRect.isValid()
                                  ? m_display.logicalRect
                                  : platform::DisplayInfo::physicalToLogical(pr);
        QScreen *targetScreen = platform::DisplayInfo::screenForDisplay(m_display);

        m_repositioning = true;

#ifdef _WIN32
        HWND hwnd = reinterpret_cast<HWND>(winId());
        const UINT zFlags = visibleNow ? SWP_NOACTIVATE : (SWP_NOZORDER | SWP_NOACTIVATE);
        HWND insertAfter = visibleNow ? HWND_TOPMOST : nullptr;

        if (hwnd) {
            RECT wr{};
            bool crossMonitor = true;
            if (GetWindowRect(hwnd, &wr)) {
                const QPoint curCenter((wr.left + wr.right) / 2, (wr.top + wr.bottom) / 2);
                crossMonitor = !pr.contains(curCenter);
            }
            if (crossMonitor) {
                // Land a small probe rect on the target display first so Windows
                // switches this HWND's PerMonitorV2 DPI before we size it to the
                // full monitor rect.
                const int probeW = qMin(64, qMax(1, pr.width()));
                const int probeH = qMin(64, qMax(1, pr.height()));
                SetWindowPos(hwnd, insertAfter, pr.x(), pr.y(), probeW, probeH, zFlags);
                corrected = true;
            }
        }
#else
        Q_UNUSED(visibleNow)
#endif

        if (targetScreen) {
            if (!windowHandle()) {
                winId();
            }
            if (QWindow *wh = windowHandle(); wh && wh->screen() != targetScreen) {
                wh->setScreen(targetScreen);
                corrected = true;
            }
        }
        if (geometry() != dispLog) {
            setGeometry(dispLog);
            corrected = true;
        }
        if (QWindow *wh = windowHandle(); wh && wh->geometry() != dispLog) {
            wh->setGeometry(dispLog);
            corrected = true;
        }

#ifdef _WIN32
        if (hwnd) {
            RECT wr{};
            if (GetWindowRect(hwnd, &wr)) {
                const int curW = wr.right - wr.left;
                const int curH = wr.bottom - wr.top;
                if (wr.left != pr.x() || wr.top != pr.y()
                    || curW != pr.width() || curH != pr.height()) {
                    SetWindowPos(hwnd, insertAfter, pr.x(), pr.y(), pr.width(), pr.height(), zFlags);
                    corrected = true;
                }
            }
        }
#endif

        m_repositioning = false;
        return corrected;
    }

    void scheduleSettle()
    {
        if (m_settleTimer && !m_settleTimer->isActive()) {
            m_settleTimer->start();
        }
    }

protected:
    void paintEvent(QPaintEvent * /*event*/) override
    {
        if (!m_owner) {
            return;
        }
        QPainter p(this);
        const QRect &pr = m_display.physicalRect;
        const qreal dpr = qMax<qreal>(1.0, devicePixelRatioF());
        const bool exactDprMatch = (pr.width() > 0 && pr.height() > 0
                                    && qAbs(static_cast<qreal>(width()) * dpr - pr.width()) <= 2.0
                                    && qAbs(static_cast<qreal>(height()) * dpr - pr.height()) <= 2.0);
        const qreal sx = exactDprMatch
                             ? (1.0 / dpr)
                             : ((pr.width() > 0) ? (static_cast<qreal>(width()) / pr.width()) : 1.0);
        const qreal sy = exactDprMatch
                             ? (1.0 / dpr)
                             : ((pr.height() > 0) ? (static_cast<qreal>(height()) / pr.height()) : 1.0);

        const QImage snapshot = (m_displayIndex >= 0 && m_displayIndex < m_owner->m_snapshots.size())
                                    ? m_owner->m_snapshots[m_displayIndex]
                                    : QImage();
        if (!snapshot.isNull()) {
            if (exactDprMatch && snapshot.size() == pr.size()) {
                QImage bg = snapshot;
                bg.setDevicePixelRatio(dpr);
                p.drawImage(QPointF(0.0, 0.0), bg);
            } else {
                p.drawImage(QRectF(rect()), snapshot);
            }
        } else {
            p.fillRect(rect(), Qt::black);
        }

        auto toLocalPt = [&](const QPoint &phys) -> QPointF {
            return QPointF((phys.x() - pr.x()) * sx,
                           (phys.y() - pr.y()) * sy);
        };
        auto toLocalRect = [&](const QRect &phys) -> QRectF {
            return QRectF((phys.x() - pr.x()) * sx,
                          (phys.y() - pr.y()) * sy,
                          phys.width() * sx,
                          phys.height() * sy);
        };

        const QColor accent(0x2d, 0x92, 0xfe);
        const PaintState st = m_owner->buildPaintState();
        const QRect clippedPhys = st.highlightPhys.isValid() ? st.highlightPhys.intersected(pr) : QRect();
        const bool hasClipped = clippedPhys.isValid() && !clippedPhys.isEmpty();

        if (st.dimOutside) {
            if (hasClipped) {
                QPainterPath outside;
                outside.addRect(QRectF(rect()));
                outside.addRect(toLocalRect(clippedPhys));
                outside.setFillRule(Qt::OddEvenFill);
                p.fillPath(outside, QColor(0, 0, 0, 82));
            } else {
                p.fillRect(rect(), QColor(0, 0, 0, 82));
            }
        } else if (hasClipped) {
            p.fillRect(toLocalRect(clippedPhys), QColor(0x2d, 0x92, 0xfe, 24));
        }

        if (hasClipped) {
            // Draw the full unclipped highlight rect in local coordinates so Qt
            // clips seamlessly at monitor borders without drawing a fake seam line.
            const QRectF hr = toLocalRect(st.highlightPhys);
            QPen pen(accent, 3.0);
            pen.setJoinStyle(Qt::MiterJoin);
            p.setPen(pen);
            p.setBrush(Qt::NoBrush);
            p.drawRect(st.insetBorder ? hr.adjusted(1.5, 1.5, -1.5, -1.5)
                                      : hr.adjusted(-1.5, -1.5, 1.5, 1.5));
        }

        // Crosshair lines across any display whose X or Y range contains the cursor.
        const QPoint &curPhys = m_owner->m_cursorPhys;
        const QPointF cur = toLocalPt(curPhys);
        const bool cursorOnThisPane = (m_owner->displayIndexContaining(curPhys) == m_displayIndex);

        p.setPen(QPen(QColor(0x2d, 0x92, 0xfe, 190), 1.0));
        if (curPhys.y() >= pr.top() && curPhys.y() <= pr.bottom()) {
            p.drawLine(QPointF(0.0, cur.y()), QPointF(width(), cur.y()));
        }
        if (curPhys.x() >= pr.left() && curPhys.x() <= pr.right()) {
            p.drawLine(QPointF(cur.x(), 0.0), QPointF(cur.x(), height()));
        }

        if (!cursorOnThisPane) {
            return;
        }

        QPen tickPen(accent, 2.0, Qt::DashLine);
        tickPen.setDashPattern({10.0, 8.0});
        p.setPen(tickPen);
        p.drawLine(QPointF(cur.x() - 78, cur.y()), QPointF(cur.x() + 78, cur.y()));
        p.drawLine(QPointF(cur.x(), cur.y() - 78), QPointF(cur.x(), cur.y() + 78));

        // Subtle top instruction banner centered on the display containing the cursor.
        QFont bannerFont(QStringLiteral("Segoe UI"), 10);
        p.setFont(bannerFont);
        const QFontMetrics bfm(bannerFont);
        const int bw = bfm.horizontalAdvance(st.bannerText) + 28;
        const QRect bannerRect(rect().center().x() - bw / 2, 18, bw, 30);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setPen(QPen(QColor(0x3a, 0x4b, 0x61), 1.0));
        p.setBrush(QColor(15, 23, 42, 224));
        p.drawRoundedRect(bannerRect, 15, 15);
        p.setPen(QColor(0xe2, 0xe8, 0xf0));
        p.drawText(bannerRect, Qt::AlignCenter, st.bannerText);

        // Circular magnified lens offset from cursor (flip left/up near screen edges).
        const int radius = kLensDiameter / 2;
        const int offset = 24;
        int lx = qRound(cur.x()) + offset;
        int ly = qRound(cur.y()) + offset;
        if (lx + kLensDiameter + 12 > width()) {
            lx = qRound(cur.x()) - offset - kLensDiameter;
        }
        if (ly + kLensDiameter + 54 > height()) {
            ly = qRound(cur.y()) - offset - kLensDiameter - 36;
        }
        lx = qBound(6, lx, qMax(6, width() - kLensDiameter - 6));
        ly = qBound(6, ly, qMax(6, height() - kLensDiameter - 6));
        const QRectF lensRect(lx, ly, kLensDiameter, kLensDiameter);

        const int sampleSpan = kLensDiameter / kLensZoom;
        const QRect srcPhys(curPhys.x() - sampleSpan / 2, curPhys.y() - sampleSpan / 2, sampleSpan, sampleSpan);

        p.save();
        QPainterPath circle;
        circle.addEllipse(lensRect);
        p.setClipPath(circle);
        p.setRenderHint(QPainter::SmoothPixmapTransform, false); // crisp nearest-neighbor pixel zoom
        p.fillRect(lensRect, Qt::black);
        if (!snapshot.isNull() && pr.contains(srcPhys)) {
            p.drawImage(lensRect, snapshot,
                        QRectF(srcPhys.x() - pr.x(), srcPhys.y() - pr.y(), sampleSpan, sampleSpan));
        } else {
            const QImage patch = m_owner->samplePhysicalRegion(srcPhys);
            if (!patch.isNull()) {
                p.drawImage(lensRect, patch);
            }
        }

        // Dashed crosshair inside magnified lens.
        QPen lensCross(accent, 1.8, Qt::DashLine);
        lensCross.setDashPattern({6.0, 5.0});
        p.setPen(lensCross);
        p.drawLine(QPointF(lensRect.left(), lensRect.center().y()),
                   QPointF(lensRect.right(), lensRect.center().y()));
        p.drawLine(QPointF(lensRect.center().x(), lensRect.top()),
                   QPointF(lensRect.center().x(), lensRect.bottom()));
        p.restore();

        p.setPen(QPen(accent, 2.2));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(lensRect);

        // Dark rounded dimension pill directly beneath the lens.
        QFont pillFont(QStringLiteral("Segoe UI"), 10, QFont::DemiBold);
        p.setFont(pillFont);
        const QFontMetrics pfm(pillFont);
        const int pw = qMax(92, pfm.horizontalAdvance(st.pillPrimary) + 24);
        const int pillX = qBound(6, lx + radius - pw / 2, qMax(6, width() - pw - 6));
        const int pillY = qBound(6, ly + kLensDiameter + 8, qMax(6, height() - 28));
        const QRect pillRect(pillX, pillY, pw, 24);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(10, 14, 20, 228));
        p.drawRoundedRect(pillRect, 12, 12);
        p.setPen(Qt::white);
        p.drawText(pillRect, Qt::AlignCenter, st.pillPrimary);

        if (!st.pillSecondary.isEmpty()) {
            QFont subFont(QStringLiteral("Segoe UI"), 8);
            p.setFont(subFont);
            const QFontMetrics sfm(subFont);
            const QString elided = sfm.elidedText(st.pillSecondary, Qt::ElideRight, 200);
            const int sw = sfm.horizontalAdvance(elided) + 18;
            const int subX = qBound(6, lx + radius - sw / 2, qMax(6, width() - sw - 6));
            const int subY = pillRect.bottom() + 4;
            if (subY + 20 <= height() - 2) {
                const QRect subRect(subX, subY, sw, 20);
                p.setPen(Qt::NoPen);
                p.setBrush(QColor(10, 14, 20, 210));
                p.drawRoundedRect(subRect, 10, 10);
                p.setPen(QColor(0xcb, 0xd5, 0xe1));
                p.drawText(subRect, Qt::AlignCenter, elided);
            }
        }
    }

    void mouseMoveEvent(QMouseEvent *event) override
    {
        if (m_owner) {
            m_owner->handleMouseMove(m_owner->queryMessagePhysicalCursor());
        }
        event->accept();
    }

    void mousePressEvent(QMouseEvent *event) override
    {
        if (m_owner) {
            m_owner->handleMousePress(event->button(), m_owner->queryMessagePhysicalCursor());
        }
        event->accept();
    }

    void mouseReleaseEvent(QMouseEvent *event) override
    {
        if (m_owner) {
            m_owner->handleMouseRelease(event->button(), m_owner->queryMessagePhysicalCursor());
        }
        event->accept();
    }

    void keyPressEvent(QKeyEvent *event) override
    {
        if (event->key() == Qt::Key_Escape) {
            if (m_owner) {
                m_owner->cancel();
            }
            event->accept();
            return;
        }
        QWidget::keyPressEvent(event);
    }

    bool event(QEvent *event) override
    {
        const bool handled = QWidget::event(event);
        if (event
            && (event->type() == QEvent::DevicePixelRatioChange
                || event->type() == QEvent::ScreenChangeInternal)) {
            if (isVisible() && !m_repositioning) {
                m_settleRetries = 0;
                scheduleSettle();
            }
        }
        return handled;
    }

    void showEvent(QShowEvent *event) override
    {
        QWidget::showEvent(event);
        platform::setWindowAlwaysOnTop(this, true);
        m_settleRetries = 0;
        scheduleSettle();
    }

    void hideEvent(QHideEvent *event) override
    {
        if (m_settleTimer) {
            m_settleTimer->stop();
        }
        QWidget::hideEvent(event);
    }

private:
    QPointer<WindowPickerOverlay> m_owner;
    int m_displayIndex = 0;
    platform::DisplayDescriptor m_display;
    QTimer *m_settleTimer = nullptr;
    bool m_repositioning = false;
    int m_settleRetries = 0;
};

WindowPickerOverlay::WindowPickerOverlay(QObject *parent)
    : QObject(parent)
{
    setObjectName(QStringLiteral("WindowPickerOverlay"));
}

WindowPickerOverlay::~WindowPickerOverlay()
{
    teardownPanes(true);
}

void WindowPickerOverlay::begin(Mode mode, quint32 excludePid)
{
    teardownPanes(false);

    m_mode = mode;
    m_excludePid = (excludePid != 0) ? excludePid : platform::WindowTracker::currentProcessId();
    m_pressed = false;
    m_dragging = false;
    m_hoveredWindow = {};
    m_hoveredSnapRect = {};

    m_displays = platform::DisplayInfo::enumerate();
    if (m_displays.isEmpty()) {
        m_displays.push_back(platform::DisplayInfo::primaryDisplay());
    }
    m_virtualPhys = QRect();
    for (const platform::DisplayDescriptor &d : m_displays) {
        m_virtualPhys = m_virtualPhys.united(d.physicalRect);
    }
    if (m_virtualPhys.isEmpty()) {
        m_virtualPhys = platform::DisplayInfo::virtualPhysicalBounds();
    }

    m_cursorPhys = queryPhysicalCursor();

    // Capture all display snapshots BEFORE creating/showing any picker pane.
    m_snapshots = grabDisplaySnapshotsPhysical(m_displays);
    updateHoverWindow();

    const int activeIdx = displayIndexContaining(m_cursorPhys);
    m_panes.reserve(m_displays.size());
    for (int i = 0; i < m_displays.size(); ++i) {
        auto *pane = new PickerPane(this, i, m_displays[i], i == activeIdx);
        pane->ensureExactPhysicalGeometry(false);
        m_panes.push_back(pane);
    }

    m_active = true;

    // Show non-active panes first, then show & activate the cursor's pane so it
    // cleanly holds keyboard focus for Escape cancellation.
    for (int i = 0; i < m_panes.size(); ++i) {
        if (i != activeIdx && m_panes[i]) {
            m_panes[i]->show();
            m_panes[i]->ensureExactPhysicalGeometry(true);
        }
    }
    if (activeIdx >= 0 && activeIdx < m_panes.size() && m_panes[activeIdx]) {
        PickerPane *activePane = m_panes[activeIdx];
        activePane->show();
        activePane->ensureExactPhysicalGeometry(true);
        activePane->raise();
        activePane->activateWindow();
        activePane->setFocus(Qt::ActiveWindowFocusReason);
        activePane->grabKeyboard();
        m_keyboardGrabPane = activePane;
    }
    updateAllPanes();
}

void WindowPickerOverlay::cancel()
{
    if (!m_active) {
        return;
    }
    m_active = false;
    teardownPanes(false);
    emit cancelled();
}

void WindowPickerOverlay::hide()
{
    m_active = false;
    teardownPanes(false);
}

void WindowPickerOverlay::teardownPanes(bool immediateDelete)
{
    if (m_keyboardGrabPane) {
        m_keyboardGrabPane->releaseKeyboard();
        m_keyboardGrabPane = nullptr;
    }
    for (QPointer<PickerPane> &pane : m_panes) {
        if (pane) {
            pane->hide();
            if (immediateDelete) {
                delete pane.data();
            } else {
                pane->deleteLater();
            }
        }
    }
    m_panes.clear();
    m_snapshots.clear();
    m_displays.clear();
    m_pressed = false;
    m_dragging = false;
}

void WindowPickerOverlay::updateAllPanes()
{
    for (QPointer<PickerPane> &pane : m_panes) {
        if (pane) {
            pane->update();
        }
    }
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

int WindowPickerOverlay::displayIndexContaining(const QPoint &physicalPoint) const
{
    if (m_displays.isEmpty()) {
        return -1;
    }
    for (int i = 0; i < m_displays.size(); ++i) {
        if (m_displays[i].physicalRect.contains(physicalPoint)) {
            return i;
        }
    }
    int best = 0;
    qint64 bestDist = std::numeric_limits<qint64>::max();
    for (int i = 0; i < m_displays.size(); ++i) {
        const qint64 dist = distSqToRect(m_displays[i].physicalRect, physicalPoint);
        if (dist < bestDist) {
            bestDist = dist;
            best = i;
        }
    }
    return best;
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
    qreal scale = 1.0;
    const int idx = displayIndexContaining(m_pressed ? m_dragOriginPhys : m_cursorPhys);
    if (idx >= 0 && idx < m_displays.size() && m_displays[idx].scaleFactor > 0.0) {
        scale = m_displays[idx].scaleFactor;
    }
    return qMax(kMinDragThresholdPx, qRound(4.0 * scale));
}

WindowPickerOverlay::PaintState WindowPickerOverlay::buildPaintState() const
{
    PaintState st;
    st.bannerText = (m_mode == Mode::Window)
                        ? tr("Click a target window to record  ·  Esc to cancel")
                        : tr("Click a window or screen, or drag to select an area  ·  Esc to cancel");

    if (m_mode == Mode::Window) {
        if (m_hoveredWindow.isValid() && m_hoveredWindow.visibleRect.isValid()) {
            st.highlightPhys = m_hoveredWindow.visibleRect;
            st.pillPrimary = QStringLiteral("%1x%2")
                                 .arg(m_hoveredWindow.visibleRect.width())
                                 .arg(m_hoveredWindow.visibleRect.height());
            st.pillSecondary = m_hoveredWindow.title;
        } else {
            st.pillPrimary = tr("No window");
        }
        return st;
    }

    const QRect sel = currentSelectionPhysical();
    if (m_dragging && sel.isValid()) {
        st.highlightPhys = sel;
        st.dimOutside = true;
        st.pillPrimary = QStringLiteral("%1x%2").arg(sel.width()).arg(sel.height());
        return st;
    }

    if (const QRect snap = hoveredSnapRectPhysical(); snap.isValid()) {
        st.highlightPhys = snap;
        st.dimOutside = true;
        const int idx = displayIndexContaining(snap.center());
        const QRect refRect = (idx >= 0 && idx < m_displays.size()) ? m_displays[idx].physicalRect : m_virtualPhys;
        st.insetBorder = (snap.left() <= refRect.left() || snap.top() <= refRect.top()
                          || snap.right() >= refRect.right() || snap.bottom() >= refRect.bottom());
        st.pillPrimary = QStringLiteral("%1x%2").arg(snap.width()).arg(snap.height());
        st.pillSecondary = m_hoveredWindow.title;
        return st;
    }

    const int idx = displayIndexContaining(m_cursorPhys);
    if (idx >= 0 && idx < m_displays.size() && m_displays[idx].physicalRect.isValid()) {
        const platform::DisplayDescriptor &disp = m_displays[idx];
        st.highlightPhys = disp.physicalRect;
        st.dimOutside = true;
        st.insetBorder = true;
        st.pillPrimary = QStringLiteral("%1x%2").arg(disp.physicalRect.width()).arg(disp.physicalRect.height());
        st.pillSecondary = tr("%1 · Fullscreen").arg(disp.label);
    } else {
        st.pillPrimary = QStringLiteral("%1, %2").arg(m_cursorPhys.x()).arg(m_cursorPhys.y());
    }
    return st;
}

QImage WindowPickerOverlay::samplePhysicalRegion(const QRect &srcPhys) const
{
    if (srcPhys.width() <= 0 || srcPhys.height() <= 0) {
        return {};
    }
    QImage out(srcPhys.size(), QImage::Format_RGB32);
    out.fill(Qt::black);
    QPainter p(&out);
    for (int i = 0; i < m_displays.size() && i < m_snapshots.size(); ++i) {
        if (m_snapshots[i].isNull()) {
            continue;
        }
        const QRect &pr = m_displays[i].physicalRect;
        const QRect inter = srcPhys.intersected(pr);
        if (!inter.isEmpty()) {
            const QRect srcSub(inter.x() - pr.x(), inter.y() - pr.y(), inter.width(), inter.height());
            const QPoint dstPos(inter.x() - srcPhys.x(), inter.y() - srcPhys.y());
            p.drawImage(dstPos, m_snapshots[i], srcSub);
        }
    }
    return out;
}

void WindowPickerOverlay::handleMouseMove(const QPoint &cursorPhys)
{
    if (!m_active) {
        return;
    }
    m_cursorPhys = cursorPhys;
    if (m_mode == Mode::Area && m_pressed && !m_dragging) {
        const QPoint delta = m_cursorPhys - m_dragOriginPhys;
        if (qMax(qAbs(delta.x()), qAbs(delta.y())) >= dragThresholdPhysical()) {
            m_dragging = true;
        }
    } else if (!m_pressed && !m_dragging) {
        updateHoverWindow();
    }
    updateAllPanes();
}

void WindowPickerOverlay::handleMousePress(Qt::MouseButton button, const QPoint &cursorPhys)
{
    if (!m_active) {
        return;
    }
    if (button == Qt::RightButton) {
        cancel();
        return;
    }
    if (button != Qt::LeftButton) {
        return;
    }
    m_cursorPhys = cursorPhys;
    updateHoverWindow();
    if (m_mode == Mode::Window) {
        if (m_hoveredWindow.isValid()) {
            const platform::WindowInfo picked = m_hoveredWindow;
            m_active = false;
            teardownPanes(false);
            emit windowPicked(picked);
        }
    } else {
        m_pressed = true;
        m_dragging = false;
        m_dragOriginPhys = m_cursorPhys;
        updateAllPanes();
    }
}

void WindowPickerOverlay::handleMouseRelease(Qt::MouseButton button, const QPoint &cursorPhys)
{
    if (!m_active) {
        return;
    }
    if (m_mode == Mode::Area && m_pressed && button == Qt::LeftButton) {
        m_cursorPhys = cursorPhys;
        if (!m_dragging) {
            const QPoint delta = m_cursorPhys - m_dragOriginPhys;
            if (qMax(qAbs(delta.x()), qAbs(delta.y())) >= dragThresholdPhysical()) {
                m_dragging = true;
            }
        }
        const bool wasDragging = m_dragging;
        const QRect dragSel = wasDragging ? currentSelectionPhysical() : QRect();
        const QRect snapSel = wasDragging ? QRect() : hoveredSnapRectPhysical();
        platform::DisplayDescriptor disp;
        if (!wasDragging && !snapSel.isValid()) {
            const int idx = displayIndexContaining(m_cursorPhys);
            if (idx >= 0 && idx < m_displays.size()) {
                disp = m_displays[idx];
            } else {
                disp = platform::DisplayInfo::displayContaining(m_cursorPhys);
            }
        }
        m_active = false;
        teardownPanes(false);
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
    }
}

} // namespace obscam::ui
