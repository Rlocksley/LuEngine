#pragma once

#include "Global.hpp"
#include "flecs.h"
#include "UITheme.hpp"
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace Lu {
namespace Component {

// Continuous or stepped numeric slider with SDF recessed track, active fill, glowing knob,
// tick marks, click-to-jump, drag, wheel nudge, keyboard arrow control, and live readout.
//
//      slider (Transform2D, Transform2DGpu, UISlider, UISliderState, UIRect)
//       |- hit      (ClickBox2D covering track + knob height)
//       |- track    (Transform2D -> Mesh2D, recessed SDF track)
//       |- ticks    (optional tick marks when step > 0 and showTicks == true)
//       |- fill     (Transform2D -> Mesh2D, active SDF progress fill)
//       |- knobGlow (Transform2D -> Mesh2D, Pass 2 soft SDF glow on hover/drag)
//       |- knob     (Transform2D -> Mesh2D, crisp circular/pill SDF thumb)
//       `- readout  (Transform2D -> Text2D when showReadout == true)
struct UISlider {
    float min{0.f};
    float max{1.f};
    float value{0.5f};
    float step{0.f};               // 0 = continuous, > 0 snaps to multiples of step
    float wheelStep{0.05f};        // normalized fraction or step increment per wheel notch

    glm::vec2 size{240.f, 28.f};
    float trackHeight{8.f};
    float knobSize{18.f};
    float readoutWidth{54.f};
    float readoutFontSize{15.f};
    bool showTicks{false};
    bool showReadout{true};
    bool enabled{true};

    glm::vec4 trackColor{0.05f, 0.08f, 0.13f, 1.f};
    glm::vec4 fillColor{0.f, 0.f, 0.f, 0.f};      // alpha 0 = use UITheme::accent
    glm::vec4 knobColor{0.92f, 0.96f, 1.f, 1.f};
    glm::vec4 textColor{0.86f, 0.92f, 0.98f, 1.f};

    std::function<std::string(float)> formatValue{};
    std::function<void(flecs::entity, float value)> onChanged{};
    std::function<void(flecs::entity, float value)> onChangeCommitted{};
};

struct UISliderState {
    flecs::entity hit;
    flecs::entity trackTransform;
    flecs::entity trackMesh;
    flecs::entity fillTransform;
    flecs::entity fillMesh;
    flecs::entity knobGlowTransform;
    flecs::entity knobGlowMesh;
    flecs::entity knobTransform;
    flecs::entity knobMesh;
    flecs::entity readoutTransform;
    flecs::entity readoutLeaf;
    std::vector<flecs::entity> tickTransforms;

    bool dragging{false};
    bool appliedHovered{false};
    float appliedValue{0.f};
    float trackWidth{0.f};
};

} // namespace Component
} // namespace Lu
