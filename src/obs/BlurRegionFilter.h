#pragma once

namespace obscam {

// Custom libobs video filter ("obscam_region_blur") toggled from the rectangle
// frame toolbar to smoothly blur the captured video output (privacy blur).
class BlurRegionFilter {
public:
    static constexpr const char *kFilterId = "obscam_region_blur";
    static void registerFilter();
};

} // namespace obscam
