#pragma once

#include "Global.hpp"
#include "flecs.h"
#include <cstdint>

namespace Lu {
namespace Component {

// Marks any 2D widget as keyboard-focusable for Tab / Shift+Tab / Enter / Escape navigation.
struct UIFocusable {
    int32_t tabOrder{0};
    glm::vec2 ringSize{0.f, 0.f};   // <= 0 falls back to entity's UIRect::size
    bool enabled{true};
    bool showFocusRing{true};
};

// Singleton tracking keyboard focus and rendering the animated SDF focus ring.
struct UIFocusContext {
    flecs::entity focused;
    bool navigatedByKeyboard{false};
    flecs::entity ringTransform;
    flecs::entity ringMesh;
};

} // namespace Component
} // namespace Lu
