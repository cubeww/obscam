#include "ui/overlays/AroundMouseTracker.h"

#include "core/AppState.h"
#include "platform/DisplayInfo.h"

#include <QCursor>
#include <QTimer>

#ifdef _WIN32
#include <windows.h>
#endif

namespace obscam::ui {
namespace {

QPoint queryPhysicalCursorPos()
{
#ifdef _WIN32
    POINT pt{};
    if (GetCursorPos(&pt)) {
        return QPoint(pt.x, pt.y);
    }
#endif
    return platform::DisplayInfo::logicalToPhysical(QCursor::pos());
}

} // namespace

AroundMouseTracker::AroundMouseTracker(AppState *state, QObject *parent)
    : QObject(parent)
    , m_state(state)
{
    m_timer = new QTimer(this);
    m_timer->setTimerType(Qt::PreciseTimer);
    m_timer->setInterval(16);
    connect(m_timer, &QTimer::timeout, this, &AroundMouseTracker::onTick);
}

void AroundMouseTracker::setActive(bool active)
{
    if (active) {
        m_lastCursorPhys = QPoint(INT_MIN, INT_MIN);
        m_lastSize = QSize();
        onTick();
        if (!m_timer->isActive()) {
            m_timer->start();
        }
    } else {
        m_timer->stop();
    }
}

bool AroundMouseTracker::isActive() const
{
    return m_timer && m_timer->isActive();
}

void AroundMouseTracker::recenterNow()
{
    m_lastCursorPhys = QPoint(INT_MIN, INT_MIN);
    if (m_timer && m_timer->isActive()) {
        onTick();
    }
}

void AroundMouseTracker::onTick()
{
    if (!m_state || m_state->mode() != CaptureMode::AroundMouse) {
        m_timer->stop();
        return;
    }

    const QPoint cursorPhys = queryPhysicalCursorPos();
    const QSize sz = m_state->settings().ui.aroundMouseSize.expandedTo(QSize(16, 16));
    if (cursorPhys == m_lastCursorPhys && sz == m_lastSize) {
        return;
    }
    m_lastCursorPhys = cursorPhys;
    m_lastSize = sz;

    const QRect raw(cursorPhys.x() - sz.width() / 2,
                    cursorPhys.y() - sz.height() / 2,
                    sz.width(),
                    sz.height());
    const QRect clamped = platform::DisplayInfo::clampRectToDisplay(raw, cursorPhys);

    if (clamped != m_state->target().regionRect) {
        CaptureTarget t = m_state->target();
        t.regionRect = clamped;
        m_state->setTarget(t);
        emit regionMoved(clamped);
    }
}

} // namespace obscam::ui
