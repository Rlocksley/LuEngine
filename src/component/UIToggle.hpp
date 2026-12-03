#pragma once

#include "Global.hpp"
#include "flecs.h"
#include "UITheme.hpp"
#include <cstdint>
#include <functional>
#include <string>

namespace Lu {
namespace Component {

enum class UIToggleStyle : uint8_t {
    Checkbox = 0,  // Square SDF box with analytical SDF checkmark
    Switch   = 1,  // Animated pill track with smoothly sliding glowing knob
    Radio    = 2   // Circular SDF ring with inner glowing dot
};

// Boolean control for settings menus, map lenses, and filters.
//
//      toggle (Transform2D, Transform2DGpu, UIToggle, UIToggleState, UIRect)
//       |- hit       (ClickBox2D covering box + label)
//       |- track     (Transform2D -> Mesh2D, crisp SDF box/pill/circle)
//       |- indicator (Transform2D -> Mesh2D, SDF check / sliding knob / radio dot)
//       `- label     (Transform2D -> Text2D)
struct UIToggle {
    bool checked{false};
    bool enabled{true};
    UIToggleStyle visualStyle{UIToggleStyle::Switch};
    uint32_t radioGroup{0u};       // when visualStyle == Radio and radioGroup != 0, mutually exclusive

    std::string label;
    float fontSize{17.f};
    float smoothTime{0.10f};
    glm::vec2 controlSize{44.f, 24.f}; // for Checkbox/Radio, min(x,y) or explicit {22,22}
    float labelSpacing{10.f};

    UIStateStyle style{};
    bool customStyle{false};
    glm::vec4 indicatorColor{0.96f, 0.98f, 1.f, 1.f};

    std::function<void(flecs::entity, bool checked)> onChanged{};
};

struct UIToggleState {
    flecs::entity hit;
    flecs::entity trackTransform;
    flecs::entity trackMesh;
    flecs::entity indicatorTransform;
    flecs::entity indicatorMesh;
    flecs::entity labelTransform;
    flecs::entity labelLeaf;

    float animProgress{0.f};       // 0 = unchecked, 1 = checked
    bool appliedChecked{false};
    bool appliedHovered{false};
};

} // namespace Component
} // namespace Lu
