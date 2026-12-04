#pragma once

#include "Global.hpp"
#include "UITheme.hpp"
#include <cstdint>

namespace Lu {
namespace Component {

enum class UIAnchorPreset : uint8_t {
    TopLeft = 0, TopCenter, TopRight,
    MiddleLeft, Center, MiddleRight,
    BottomLeft, BottomCenter, BottomRight,
    StretchTop, StretchBottom, StretchLeft, StretchRight, StretchAll
};

// Responsive anchoring relative to parent UIRect (when matchParent == true) or screen viewport.
struct UIAnchor {
    UIAnchorPreset preset{UIAnchorPreset::TopLeft};
    glm::vec2 offset{0.f, 0.f};     // margin / offset from anchor point
    glm::vec2 size{0.f, 0.f};       // explicit size (or height/width/bottom-right inset for Stretch* presets)
    glm::vec2 pivot{-1.f, -1.f};    // normalized (0..1) origin on this widget; negative = auto-match preset
    bool matchParent{true};         // anchor to parent's UIRect when available; else screen viewport
};

// Layout sizing hints used by containers (UIStack, UIScrollList, etc.) and auto-reflow.
struct UILayoutItem {
    glm::vec2 size{0.f, 0.f};
    glm::vec2 minSize{0.f, 0.f};
    float flexWeight{0.f};
    glm::vec4 margin{0.f, 0.f, 0.f, 0.f}; // {top, right, bottom, left}
    bool visible{true};
};

} // namespace Component
} // namespace Lu
