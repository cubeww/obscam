#pragma once

#include <QColor>
#include <QPoint>
#include <QSize>
#include <cstdint>

#include <obs.h>

namespace obscam {

struct MouseFxConfig {
    bool active = false;
    bool showCursor = false;
    int cursorSizePct = 100;

    bool addHighlight = false;
    int highlightSizePct = 100;
    QColor highlightColor{255, 255, 0};
    int highlightOpacityPct = 25;

    bool addClicks = false;
    int clickSizePct = 100;
    QColor leftClickColor{255, 0, 0};
    QColor rightClickColor{0, 120, 255};

    // Physical-pixel top-left of the captured region / display / window.
    QPoint origin{0, 0};
    QSize canvasSize{1920, 1080};
    // Non-zero in SpecificWindow mode so video_tick tracks live window movement
    // and hides the cursor/halo when another window covers the cursor.
    quintptr targetHwnd = 0;
};

// GPU-rendered custom OBS video source for mouse highlight halo, click ripples,
// and real-time OS cursor capture. Samples GetCursorInfo() directly inside
// libobs's video_tick callback (once per encoded frame) and renders effects via
// an analytic SDF shader with zero per-frame CPU rasterization or texture churn,
// keeping the cursor, halo, and click ripples pixel-locked at any movement speed.
class MouseFxSource {
public:
    static constexpr const char *kSourceId = "obscam_mouse_fx_source";

    static void registerSource();

    static void applyConfig(obs_source_t *source, const MouseFxConfig &cfg);
    static void setOrigin(obs_source_t *source, int physX, int physY);
    static void setCanvasSize(obs_source_t *source, int width, int height);
    static void clearRipples(obs_source_t *source);

    // Lock-free entry point safe to invoke directly from WH_MOUSE_LL.
    // button: 0 = left, 1 = right, 2 = middle; timeNs from monotonicNowNs().
    static void pushClick(int button, int physX, int physY, int64_t timeNs);
    static void discardPendingClicks();

    // High-resolution monotonic timestamp in nanoseconds (QPC on Windows).
    static int64_t monotonicNowNs();
};

} // namespace obscam
