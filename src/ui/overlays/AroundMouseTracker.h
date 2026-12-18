#pragma once

#include <QObject>
#include <QPoint>
#include <QRect>
#include <QSize>
#include <climits>

class QTimer;

namespace obscam {
class AppState;
}

namespace obscam::ui {

// Tracks the desktop cursor at ~60 Hz while Around Mouse mode is active,
// centering the configured capture size on the cursor and clamping it cleanly
// inside the display containing the cursor.
class AroundMouseTracker final : public QObject {
    Q_OBJECT

public:
    explicit AroundMouseTracker(AppState *state, QObject *parent = nullptr);

    void setActive(bool active);
    bool isActive() const;
    void recenterNow();

signals:
    void regionMoved(const QRect &physicalRect);

private:
    void onTick();

    AppState *m_state = nullptr;
    QTimer *m_timer = nullptr;
    QPoint m_lastCursorPhys{INT_MIN, INT_MIN};
    QSize m_lastSize;
};

} // namespace obscam::ui
