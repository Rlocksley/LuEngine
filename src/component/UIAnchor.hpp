#pragma once

#include "Global.hpp"
#include <cstdint>

namespace Lu {
namespace Component {

enum class UIAnchorPreset : uint8_t {
    TopLeft = 0,
    TopCenter,
    TopRight,
    MiddleLeft,
    Center,
    MiddleRight,
    BottomLeft,
    BottomCenter,
    BottomRight,
    StretchTop,
    StretchBottom,
    StretchLeft,
    StretchRight,
    StretchAll
};

// Published by sized UI widgets/containers so anchored children and layout containers can query bounds.
struct UIRect {
    glm::vec2 size{0.f, 0.f};
};

// Sizing and flex layout hint for slots/children inside UIStack, UIScrollList, and UITable.
struct UILayoutItem {
    glm::vec2 size{0.f, 0.f};
    glm::vec2 minSize{0.f, 0.f};
    float flexWeight{0.f};          // > 0 stretches along parent UIStack main axis
    glm::vec4 margin{0.f};          // {top, right, bottom, left}
    bool visible{true};
};

// Responsive anchoring relative to parent UIRect (when matchParent == true and parent has UIRect)
// or the window viewport size. Automatically updates Transform2D::position (and UIRect on Stretch presets).
struct UIAnchor {
    UIAnchorPreset preset{UIAnchorPreset::TopLeft};
    glm::vec2 offset{0.f, 0.f};     // margin / offset from anchor point
    glm::vec2 size{0.f, 0.f};       // explicit size (or margin inset for Stretch* presets)
    glm::vec2 pivot{-1.f, -1.f};    // normalized 0..1 origin on widget; negative = auto-match preset
    bool matchParent{true};
};

} // namespace Component
} // namespace Lu
