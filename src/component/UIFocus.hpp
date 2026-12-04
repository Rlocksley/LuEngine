#pragma once

#include "Global.hpp"
#include "flecs.h"
#include <cstdint>

namespace Lu {
namespace Component {

// Marks any UI widget entity as keyboard-focusable (Tab / Shift+Tab cycling, Escape blur, Enter/Space activate).
struct UIFocusable {
    int32_t tabOrder{0};
    bool enabled{true};
    bool showFocusRing{true};
};

// Tag present on the entity currently holding keyboard focus.
struct UIFocused {};

// One-frame tag added when Enter or Space is pressed while this entity has keyboard focus.
struct UIFocusActivated {};

// Singleton owning the animated Pass 2 SDF focus ring overlay.
struct UIFocusState {
    flecs::entity ringTransform{};
    flecs::entity ringMesh{};
    flecs::entity lastFocused{};
    bool ringVisible{false};
};

} // namespace Component
} // namespace Lu
