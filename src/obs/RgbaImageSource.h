#pragma once

#include <QImage>
#include <obs.h>

namespace obscam {

// Reusable synchronous OBS video source backed by a thread-safe dynamic BGRA
// texture updated from QPainter-rendered QImages. Used for live drawing, mouse
// effects, keystroke badges, video logo overlays, and multi-item text overlays.
class RgbaImageSource {
public:
    static constexpr const char *kSourceId = "obscam_rgba_source";

    static void registerSource();

    // Submits a new frame (converted to Format_ARGB32 if needed). Passing a null
    // or empty QImage clears the source so nothing is drawn.
    static void submitImage(obs_source_t *source, const QImage &image);
};

// Lightweight pass-through input source referencing another obs_source_t via a
// weak reference so the raw webcam dshow_input can feed an independent MP4
// view while separate mirrors attach distinct mask/border filters.
class SourceMirror {
public:
    static constexpr const char *kSourceId = "obscam_source_mirror";

    static void registerSource();
    static void setTarget(obs_source_t *mirror, obs_source_t *target);
};

} // namespace obscam
