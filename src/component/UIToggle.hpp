#pragma once

#include "Global.hpp"
#include "UITheme.hpp"
#include "flecs.h"
#include <cstdint>
#include <functional>
#include <string>

namespace Lu {
namespace Component {

enum class UIToggleStyle : uint8_t {
    Checkbox = 0,
    Switch,
    Radio
};

// Dedicated boolean control (Checkbox / Switch / Radio) for Settings menus, map lenses, and filters.
struct UIToggle {
    bool checked{false};
    bool enabled{true};
    std::string label{};
    UIToggleStyle style{UIToggleStyle::Checkbox};
    uint32_t radioGroup{0u};
    float fontSize{15.f};
    float smoothTime{0.10f};
    glm::vec4 accentColor{0.f, 0.f, 0.f, 0.f}; // alpha 0 = UITheme::accent
    glm::vec4 labelColor{0.f, 0.f, 0.f, 0.f};  // alpha 0 = UITheme::textPrimary

    flecs::entity font{};
    flecs::entity fontPipeline{};

    std::function<void(flecs::entity, bool)> onChanged{};
};

struct UIToggleState {
    flecs::entity hit{};
    flecs::entity trackTransform{};
    flecs::entity trackMesh{};
    flecs::entity indicatorTransform{};
    flecs::entity indicatorMesh{};
    flecs::entity labelTransform{};
    flecs::entity labelLeaf{};

    float animT{0.f};
    bool hovered{false};
    uint32_t appliedThemeVersion{0u};
};

struct UIToggleDirty {};

} // namespace Component
} // namespace Lu
