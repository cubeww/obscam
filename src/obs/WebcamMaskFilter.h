#pragma once

#include "core/Settings.h"

#include <QPainterPath>
#include <QRectF>
#include <QString>
#include <obs.h>

namespace obscam {

// Custom GPU video filter applying one of 16 unlocked webcam shapes, solid or
// faded borders, aspect-preserving center crop, optional soft-edge blur, and
// YCbCr chroma keying with transparent/solid/image background replacement.
class WebcamMaskFilter {
public:
    static constexpr const char *kFilterId = "obscam_webcam_mask";
    static constexpr int kShapeCount = 16;

    static void registerFilter();
    static void applySettings(obs_source_t *filter, const WebcamOverlaySettings &cfg);

    static QString shapeName(int shapeIndex);
    // Returns target width/height ratio for the shape, or nativeAspect for Original.
    static double shapeAspect(int shapeIndex, double nativeAspect);
    static QPainterPath buildShapePath(int shapeIndex, const QRectF &rect);
};

} // namespace obscam
