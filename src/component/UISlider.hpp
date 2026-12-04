#pragma once

#include "Global.hpp"
#include "UITheme.hpp"
#include "flecs.h"
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace Lu {
namespace Component {

// Precision continuous or stepped numeric slider with ticks, knob glow, wheel/arrow nudge, and formatted readout.
struct UISlider {
    float min{0.f};
    float max{1.f};
    float value{0.5f};
    float step{0.f};              // 0 = continuous
    glm::vec2 size{240.f, 28.f};
    float trackHeight{8.f};
    float knobRadius{9.f};
    bool showTicks{false};
    bool showReadout{true};
    float readoutWidth{64.f};
    float wheelStep{0.05f};
    bool enabled{true};
    float fontSize{14.f};
    glm::vec4 fillColor{0.f, 0.f, 0.f, 0.f}; // alpha 0 = UITheme::accent

    std::function<std::string(float)> formatValue{};
    std::function<void(flecs::entity, float)> onChanged{};
    std::function<void(flecs::entity, float)> onChangeCommitted{};
};

struct UISliderState {
    flecs::entity hit{};
    flecs::entity trackTransform{};
    flecs::entity trackMesh{};
    flecs::entity fillTransform{};
    flecs::entity fillMesh{};
    std::vector<flecs::entity> tickTransforms{};
    flecs::entity knobGlowTransform{};
    flecs::entity knobGlowMesh{};
    flecs::entity knobTransform{};
    flecs::entity knobMesh{};
    flecs::entity readoutTransform{};
    flecs::entity readoutLeaf{};

    bool dragging{false};
    bool hovered{false};
    float appliedValue{-1e9f};
    float trackWidth{160.f};
    uint32_t appliedThemeVersion{0u};
};

struct UISliderDirty {};

} // namespace Component
} // namespace Lu
