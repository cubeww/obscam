#include "ui/overlays/DrawingOverlay.h"

#include "obs/ObsEngine.h"
#include "platform/DisplayInfo.h"
#include "platform/WindowUtils.h"

#include <QFont>
#include <QFontMetricsF>
#include <QImage>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QShowEvent>
#include <QtMath>
#include <cmath>

namespace obscam::ui {
namespace {

constexpr int kMaxUndoDepth = 80;

double pointToSegmentDist(const QPointF &p, const QPointF &a, const QPointF &b)
{
    const double dx = b.x() - a.x();
    const double dy = b.y() - a.y();
    const double lenSq = dx * dx + dy * dy;
    if (lenSq < 1e-6) {
        return std::hypot(p.x() - a.x(), p.y() - a.y());
    }
    const double t = qBound(0.0, ((p.x() - a.x()) * dx + (p.y() - a.y()) * dy) / lenSq, 1.0);
    const double px = a.x() + t * dx;
    const double py = a.y() + t * dy;
    return std::hypot(p.x() - px, p.y() - py);
}

} // namespace

DrawingOverlay::DrawingOverlay(ObsEngine *obsEngine, QWidget *parent)
    : QWidget(parent)
    , m_obs(obsEngine)
{
    setObjectName(QStringLiteral("DrawingOverlay"));
    setWindowTitle(QStringLiteral("Obscam Drawing Overlay"));
    setWindowFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint);
    setAttribute(Qt::WA_TranslucentBackground, true);
    setAttribute(Qt::WA_NoSystemBackground, true);
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
}

void DrawingOverlay::setActive(bool active, const QRect &physicalBounds)
{
    if (m_active == active) {
        if (active && physicalBounds.isValid()) {
            setBoundsPhysical(physicalBounds);
        }
        return;
    }
    m_active = active;
    commitInlineText(false);
    m_dragging = false;
    m_hasPreview = false;

    if (!m_active) {
        hide();
        if (m_obs && m_obs->isInitialized()) {
            m_obs->sceneGraph().clearOverlay(OverlayLayer::Annotation);
        }
        emit stateChanged();
        return;
    }

    if (physicalBounds.isValid() && physicalBounds.width() >= 16 && physicalBounds.height() >= 16) {
        m_physicalBounds = physicalBounds;
    }
    const QRect logical = platform::DisplayInfo::physicalToLogical(m_physicalBounds);
    setGeometry(logical);
    show();
    refreshClickThrough();
    publishToScene();
    update();
    emit stateChanged();
}

void DrawingOverlay::setBoundsPhysical(const QRect &physicalBounds)
{
    if (!physicalBounds.isValid() || physicalBounds.width() < 16 || physicalBounds.height() < 16) {
        return;
    }
    if (m_physicalBounds == physicalBounds) {
        return;
    }
    const QSize oldSize = m_physicalBounds.size();
    m_physicalBounds = physicalBounds;
    if (m_active) {
        setGeometry(platform::DisplayInfo::physicalToLogical(m_physicalBounds));
        if (oldSize != m_physicalBounds.size()) {
            publishToScene();
        }
        update();
    }
}

void DrawingOverlay::setTool(DrawingTool tool)
{
    if (m_tool == tool) {
        return;
    }
    commitInlineText(true);
    m_tool = tool;
    m_dragging = false;
    m_hasPreview = false;
    refreshClickThrough();
    update();
    emit stateChanged();
}

void DrawingOverlay::setWhiteboard(bool enabled)
{
    if (m_whiteboard == enabled) {
        return;
    }
    m_whiteboard = enabled;
    if (m_active) {
        publishToScene();
        update();
    }
    emit stateChanged();
}

void DrawingOverlay::setActiveColor(const QColor &color)
{
    if (!color.isValid()) return;
    if (m_tool == DrawingTool::Highlighter) {
        m_highlighterColor = color;
    } else {
        m_drawColor = color;
    }
    if (m_inlineEdit) {
        m_inlineEdit->setStyleSheet(QStringLiteral(
            "QLineEdit { background: rgba(255,255,255,0.65); color: %1; border: 1px dashed #2d92fe; "
            "font-family: \"Segoe UI\"; font-size: %2px; font-weight: 700; padding: 1px 4px; }")
                                        .arg(m_drawColor.name())
                                        .arg(qMax(12, qRound(m_fontSize / qMax<qreal>(1.0, devicePixelRatioF())))));
    }
    emit stateChanged();
}

QColor DrawingOverlay::activeColor() const
{
    return (m_tool == DrawingTool::Highlighter) ? m_highlighterColor : m_drawColor;
}

void DrawingOverlay::setActiveStrokeWidth(int px)
{
    const int clamped = qBound(1, px, 60);
    if (m_tool == DrawingTool::Highlighter) {
        m_highlighterWidth = clamped;
    } else {
        m_drawWidth = clamped;
    }
    emit stateChanged();
}

int DrawingOverlay::activeStrokeWidth() const
{
    return (m_tool == DrawingTool::Highlighter) ? m_highlighterWidth : m_drawWidth;
}

void DrawingOverlay::setFontSize(int px)
{
    m_fontSize = qBound(10, px, 72);
    emit stateChanged();
}

void DrawingOverlay::pushUndoSnapshot()
{
    m_undoStack.push_back(m_items);
    if (m_undoStack.size() > kMaxUndoDepth) {
        m_undoStack.removeFirst();
    }
    m_redoStack.clear();
}

void DrawingOverlay::undo()
{
    commitInlineText(false);
    if (m_undoStack.isEmpty()) return;
    m_redoStack.push_back(m_items);
    m_items = m_undoStack.takeLast();
    publishToScene();
    update();
    emit stateChanged();
}

void DrawingOverlay::redo()
{
    commitInlineText(false);
    if (m_redoStack.isEmpty()) return;
    m_undoStack.push_back(m_items);
    m_items = m_redoStack.takeLast();
    publishToScene();
    update();
    emit stateChanged();
}

void DrawingOverlay::clearAll()
{
    commitInlineText(false);
    if (m_items.isEmpty()) return;
    pushUndoSnapshot();
    m_items.clear();
    m_hasPreview = false;
    publishToScene();
    update();
    emit stateChanged();
}

int DrawingOverlay::nextNumber() const
{
    int maxNum = 0;
    for (const auto &it : m_items) {
        if (it.tool == DrawingTool::Numbering && it.number > maxNum) {
            maxNum = it.number;
        }
    }
    return maxNum + 1;
}

QPointF DrawingOverlay::localToPhysical(const QPointF &local) const
{
    const double sx = (width() > 0) ? (static_cast<double>(m_physicalBounds.width()) / width()) : 1.0;
    const double sy = (height() > 0) ? (static_cast<double>(m_physicalBounds.height()) / height()) : 1.0;
    return {local.x() * sx, local.y() * sy};
}

void DrawingOverlay::refreshClickThrough()
{
    if (!isVisible()) return;
    const bool passThrough = (m_tool == DrawingTool::Cursor);
    platform::setWindowClickThrough(this, passThrough);
    if (passThrough) {
        unsetCursor();
    } else if (m_tool == DrawingTool::Text) {
        setCursor(Qt::IBeamCursor);
    } else {
        setCursor(Qt::CrossCursor);
    }
}

bool DrawingOverlay::eraseAt(const QPointF &pt)
{
    for (int i = m_items.size() - 1; i >= 0; --i) {
        const auto &it = m_items[i];
        const double tol = qMax(10.0, it.width * 0.75 + 4.0);
        bool hit = false;

        if (it.tool == DrawingTool::Pen || it.tool == DrawingTool::Highlighter) {
            if (it.points.size() == 1) {
                hit = std::hypot(pt.x() - it.points[0].x(), pt.y() - it.points[0].y()) <= tol;
            } else {
                for (int k = 1; k < it.points.size(); ++k) {
                    if (pointToSegmentDist(pt, it.points[k - 1], it.points[k]) <= tol) {
                        hit = true;
                        break;
                    }
                }
            }
        } else if ((it.tool == DrawingTool::Line || it.tool == DrawingTool::Arrow) && it.points.size() >= 2) {
            hit = pointToSegmentDist(pt, it.points.first(), it.points.last()) <= tol;
        } else if (it.tool == DrawingTool::Box && it.points.size() >= 2) {
            const QRectF r = QRectF(it.points.first(), it.points.last()).normalized();
            hit = pointToSegmentDist(pt, r.topLeft(), r.topRight()) <= tol
                  || pointToSegmentDist(pt, r.topRight(), r.bottomRight()) <= tol
                  || pointToSegmentDist(pt, r.bottomRight(), r.bottomLeft()) <= tol
                  || pointToSegmentDist(pt, r.bottomLeft(), r.topLeft()) <= tol;
        } else if (it.tool == DrawingTool::Ellipse && it.points.size() >= 2) {
            const QRectF r = QRectF(it.points.first(), it.points.last()).normalized();
            const double rx = qMax(1.0, r.width() * 0.5);
            const double ry = qMax(1.0, r.height() * 0.5);
            const QPointF c = r.center();
            const double nx = (pt.x() - c.x()) / rx;
            const double ny = (pt.y() - c.y()) / ry;
            const double d = std::hypot(nx, ny);
            const double avgR = (rx + ry) * 0.5;
            hit = std::abs(d - 1.0) * avgR <= tol;
        } else if (it.tool == DrawingTool::Numbering && !it.points.isEmpty()) {
            const double rad = qMax(16.0, it.fontSize * 0.92);
            hit = std::hypot(pt.x() - it.points[0].x(), pt.y() - it.points[0].y()) <= rad + 4.0;
        } else if (it.tool == DrawingTool::Text && !it.points.isEmpty()) {
            QFont f(QStringLiteral("Segoe UI"));
            f.setPixelSize(it.fontSize);
            f.setBold(true);
            const QFontMetricsF fm(f);
            const QRectF br(it.points[0].x(), it.points[0].y(),
                            qMax(24.0, fm.horizontalAdvance(it.text)), fm.height());
            hit = br.adjusted(-6, -6, 6, 6).contains(pt);
        }

        if (hit) {
            if (!m_eraseSnapshotTaken) {
                pushUndoSnapshot();
                m_eraseSnapshotTaken = true;
            }
            m_items.removeAt(i);
            return true;
        }
    }
    return false;
}

void DrawingOverlay::beginInlineText(const QPointF &physPos, const QPoint &localPos)
{
    commitInlineText(true);
    m_inlinePhysPos = physPos;
    m_inlineEdit = new QLineEdit(this);
    m_inlineEdit->setObjectName(QStringLiteral("DrawingInlineText"));
    const int logPx = qMax(12, qRound(m_fontSize / qMax<qreal>(1.0, devicePixelRatioF())));
    m_inlineEdit->setStyleSheet(QStringLiteral(
        "QLineEdit { background: rgba(255,255,255,0.72); color: %1; border: 1px dashed #2d92fe; "
        "font-family: \"Segoe UI\"; font-size: %2px; font-weight: 700; padding: 1px 4px; }")
                                    .arg(m_drawColor.name())
                                    .arg(logPx));
    const int boxW = qMin(280, qMax(120, width() - localPos.x() - 12));
    const int boxH = logPx + 14;
    m_inlineEdit->setGeometry(qBound(4, localPos.x(), qMax(4, width() - boxW - 4)),
                              qBound(4, localPos.y(), qMax(4, height() - boxH - 4)),
                              boxW, boxH);
    connect(m_inlineEdit, &QLineEdit::returnPressed, this, [this]() { commitInlineText(true); });
    m_inlineEdit->show();
    m_inlineEdit->setFocus();
}

void DrawingOverlay::commitInlineText(bool accept)
{
    if (!m_inlineEdit) {
        return;
    }
    QLineEdit *ed = m_inlineEdit;
    m_inlineEdit = nullptr;
    const QString text = ed->text().trimmed();
    ed->hide();
    ed->deleteLater();

    if (accept && !text.isEmpty()) {
        pushUndoSnapshot();
        StrokeItem it;
        it.tool = DrawingTool::Text;
        it.color = m_drawColor;
        it.fontSize = m_fontSize;
        it.points << m_inlinePhysPos;
        it.text = text;
        m_items.push_back(it);
        publishToScene();
        update();
        emit stateChanged();
    }
}

void DrawingOverlay::paintItem(QPainter &p, const StrokeItem &item) const
{
    if (item.points.isEmpty()) return;
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);

    if (item.tool == DrawingTool::Pen || item.tool == DrawingTool::Highlighter) {
        QColor c = item.color;
        if (item.tool == DrawingTool::Highlighter) {
            c.setAlpha(115);
        }
        p.setPen(QPen(c, item.width, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        if (item.points.size() == 1) {
            p.drawPoint(item.points[0]);
        } else {
            p.drawPolyline(item.points);
        }
    } else if (item.tool == DrawingTool::Line && item.points.size() >= 2) {
        p.setPen(QPen(item.color, item.width, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawLine(item.points.first(), item.points.last());
    } else if (item.tool == DrawingTool::Arrow && item.points.size() >= 2) {
        const QPointF a = item.points.first();
        const QPointF b = item.points.last();
        p.setPen(QPen(item.color, item.width, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawLine(a, b);
        const double angle = std::atan2(b.y() - a.y(), b.x() - a.x());
        const double headLen = qMax(14.0, item.width * 3.8);
        const double spread = qDegreesToRadians(28.0);
        QPolygonF head;
        head << b
             << QPointF(b.x() - headLen * std::cos(angle - spread), b.y() - headLen * std::sin(angle - spread))
             << QPointF(b.x() - headLen * std::cos(angle + spread), b.y() - headLen * std::sin(angle + spread));
        p.setPen(Qt::NoPen);
        p.setBrush(item.color);
        p.drawPolygon(head);
    } else if (item.tool == DrawingTool::Box && item.points.size() >= 2) {
        p.setPen(QPen(item.color, item.width, Qt::SolidLine, Qt::SquareCap, Qt::MiterJoin));
        p.setBrush(Qt::NoBrush);
        p.drawRect(QRectF(item.points.first(), item.points.last()).normalized());
    } else if (item.tool == DrawingTool::Ellipse && item.points.size() >= 2) {
        p.setPen(QPen(item.color, item.width, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(QRectF(item.points.first(), item.points.last()).normalized());
    } else if (item.tool == DrawingTool::Numbering) {
        const double rad = qMax(16.0, item.fontSize * 0.92);
        QColor fill = item.color;
        fill.setAlpha(210);
        p.setPen(Qt::NoPen);
        p.setBrush(fill);
        p.drawEllipse(item.points[0], rad, rad);
        QFont f(QStringLiteral("Segoe UI"));
        f.setPixelSize(qMax(12, qRound(rad * 1.05)));
        f.setBold(true);
        p.setFont(f);
        p.setPen(Qt::white);
        p.drawText(QRectF(item.points[0].x() - rad, item.points[0].y() - rad, rad * 2.0, rad * 2.0),
                   Qt::AlignCenter, QString::number(item.number));
    } else if (item.tool == DrawingTool::Text) {
        QFont f(QStringLiteral("Segoe UI"));
        f.setPixelSize(item.fontSize);
        f.setBold(true);
        p.setFont(f);
        const QFontMetricsF fm(f);
        const double baseline = item.points[0].y() + fm.ascent();
        p.setPen(item.color);
        p.drawText(QPointF(item.points[0].x(), baseline), item.text);
    }

    p.restore();
}

void DrawingOverlay::publishToScene()
{
    if (!m_obs || !m_obs->isInitialized()) {
        return;
    }
    if (!m_active || (!m_whiteboard && m_items.isEmpty() && !m_hasPreview)) {
        m_obs->sceneGraph().clearOverlay(OverlayLayer::Annotation);
        return;
    }
    const QSize sz = m_physicalBounds.size();
    if (sz.width() < 2 || sz.height() < 2) {
        return;
    }
    QImage img(sz, QImage::Format_ARGB32);
    img.fill(m_whiteboard ? Qt::white : Qt::transparent);
    {
        QPainter p(&img);
        for (const auto &it : m_items) {
            paintItem(p, it);
        }
        if (m_hasPreview) {
            paintItem(p, m_preview);
        }
    }
    m_obs->sceneGraph().setOverlayImage(OverlayLayer::Annotation, img, QPointF(0.0, 0.0));
}

void DrawingOverlay::paintEvent(QPaintEvent * /*event*/)
{
    QPainter p(this);
    if (m_whiteboard) {
        p.fillRect(rect(), Qt::white);
    } else if (m_tool != DrawingTool::Cursor) {
        // Alpha 1/255 is visually invisible yet ensures Win32 hit-testing delivers
        // mouse events to this layered window instead of passing through to desktop.
        p.fillRect(rect(), QColor(0, 0, 0, 1));
    } else {
        p.setCompositionMode(QPainter::CompositionMode_Source);
        p.fillRect(rect(), Qt::transparent);
        p.setCompositionMode(QPainter::CompositionMode_SourceOver);
    }

    const double sx = (m_physicalBounds.width() > 0) ? (static_cast<double>(width()) / m_physicalBounds.width()) : 1.0;
    const double sy = (m_physicalBounds.height() > 0) ? (static_cast<double>(height()) / m_physicalBounds.height()) : 1.0;
    p.scale(sx, sy);

    for (const auto &it : m_items) {
        paintItem(p, it);
    }
    if (m_hasPreview) {
        paintItem(p, m_preview);
    }
}

void DrawingOverlay::mousePressEvent(QMouseEvent *event)
{
    if (!m_active || m_tool == DrawingTool::Cursor || event->button() != Qt::LeftButton) {
        QWidget::mousePressEvent(event);
        return;
    }
    activateWindow();
    setFocus(Qt::MouseFocusReason);
    emit activated();

    const QPointF phys = localToPhysical(event->position());
    if (m_tool == DrawingTool::Text) {
        beginInlineText(phys, event->position().toPoint());
        event->accept();
        return;
    }
    commitInlineText(true);

    if (m_tool == DrawingTool::Numbering) {
        pushUndoSnapshot();
        StrokeItem it;
        it.tool = DrawingTool::Numbering;
        it.color = m_drawColor;
        it.fontSize = m_fontSize;
        it.number = nextNumber();
        it.points << phys;
        m_items.push_back(it);
        publishToScene();
        update();
        emit stateChanged();
        event->accept();
        return;
    }

    if (m_tool == DrawingTool::Eraser) {
        m_dragging = true;
        m_eraseSnapshotTaken = false;
        if (eraseAt(phys)) {
            publishToScene();
            update();
            emit stateChanged();
        }
        event->accept();
        return;
    }

    m_dragging = true;
    m_preview = StrokeItem{};
    m_preview.tool = m_tool;
    m_preview.color = activeColor();
    m_preview.width = activeStrokeWidth();
    m_preview.points << phys;
    if (m_tool != DrawingTool::Pen && m_tool != DrawingTool::Highlighter) {
        m_preview.points << phys;
    }
    m_hasPreview = true;
    publishToScene();
    update();
    event->accept();
}

void DrawingOverlay::mouseMoveEvent(QMouseEvent *event)
{
    if (!m_dragging) {
        return;
    }
    const QPointF phys = localToPhysical(event->position());
    if (m_tool == DrawingTool::Eraser) {
        if (eraseAt(phys)) {
            publishToScene();
            update();
            emit stateChanged();
        }
        event->accept();
        return;
    }
    if (m_tool == DrawingTool::Pen || m_tool == DrawingTool::Highlighter) {
        if (m_preview.points.isEmpty()
            || std::hypot(phys.x() - m_preview.points.last().x(), phys.y() - m_preview.points.last().y()) >= 1.5) {
            m_preview.points << phys;
        }
    } else if (m_preview.points.size() >= 2) {
        m_preview.points.last() = phys;
    }
    publishToScene();
    update();
    event->accept();
}

void DrawingOverlay::mouseReleaseEvent(QMouseEvent *event)
{
    if (!m_dragging || event->button() != Qt::LeftButton) {
        return;
    }
    m_dragging = false;
    if (m_tool == DrawingTool::Eraser) {
        m_eraseSnapshotTaken = false;
        event->accept();
        return;
    }
    if (m_hasPreview) {
        pushUndoSnapshot();
        m_items.push_back(m_preview);
        m_hasPreview = false;
        publishToScene();
        update();
        emit stateChanged();
    }
    event->accept();
}

void DrawingOverlay::keyPressEvent(QKeyEvent *event)
{
    if (event->key() == Qt::Key_Escape) {
        if (m_inlineEdit) {
            commitInlineText(false);
        } else {
            emit closeRequested();
        }
        event->accept();
        return;
    }
    if (event->modifiers().testFlag(Qt::ControlModifier)) {
        if (event->key() == Qt::Key_Z) {
            undo();
            event->accept();
            return;
        }
        if (event->key() == Qt::Key_Y) {
            redo();
            event->accept();
            return;
        }
    }
    QWidget::keyPressEvent(event);
}

void DrawingOverlay::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    platform::setWindowAlwaysOnTop(this, true);
    platform::setWindowExcludeFromCapture(this, true);
    refreshClickThrough();
}

} // namespace obscam::ui
