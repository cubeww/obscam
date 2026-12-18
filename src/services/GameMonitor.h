#pragma once

#include "platform/PresentFpsMonitor.h"
#include "platform/WindowTracker.h"

#include <QObject>
#include <QRect>
#include <QSize>
#include <QString>
#include <atomic>
#include <cstdint>

#include <callback/calldata.h>
#include <obs.h>

class QTimer;

namespace obscam {

class AppState;
class ObsEngine;

namespace ui {
class FpsHudOverlay;
}

// Tracks foreground DirectX/OpenGL/Vulkan windows while in Game Recording Mode,
// drives OBS's game_capture source without recreating it, enforces hooking
// filters and blocked-process rules, and updates both the external click-through
// FPS HUD and the optional top-layer OBS FPS text source.
class GameMonitor final : public QObject {
    Q_OBJECT

public:
    GameMonitor(AppState *state, ObsEngine *obsEngine, ui::FpsHudOverlay *hudOverlay, QObject *parent = nullptr);
    ~GameMonitor() override;

    void setActive(bool active);
    bool isActive() const { return m_active; }
    void refreshOverlays();

signals:
    void gameLost();

private:
    void poll();
    void ensureSourceAttached();
    void detachSource();
    void clearHookedTarget(bool emitLost);
    bool isProcessIgnored(const platform::WindowInfo &info) const;
    void updateOverlaysForState();

    static void onObsHooked(void *param, calldata_t *cd);
    static void onObsUnhooked(void *param, calldata_t *cd);

    void handleHooked(quint64 gen, const QString &title, const QString &cls, const QString &exe);
    void handleUnhooked(quint64 gen);

    AppState *m_state = nullptr;
    ObsEngine *m_obs = nullptr;
    ui::FpsHudOverlay *m_hud = nullptr;
    QTimer *m_timer = nullptr;

    bool m_active = false;
    obs_weak_source_t *m_attachedWeak = nullptr;
    std::atomic<quint64> m_attachGen{0};

    platform::WindowInfo m_pendingCandidate;
    QString m_pendingApi;

    bool m_hooked = false;
    quintptr m_hookedHwnd = 0;
    quint32 m_hookedPid = 0;
    QString m_hookedExe;
    QString m_hookedClass;
    QString m_hookedTitle;
    QString m_hookedApi;
    QRect m_hookedRect;
    QSize m_hookedSize;
    bool m_hookedMinimized = false;
    platform::PresentFpsMonitor m_fpsMonitor;
};

} // namespace obscam
