#pragma once

#include "Global.hpp"
#include "UITheme.hpp"
#include "component/Clip2D.hpp"
#include "flecs.h"
#include <cstdint>
#include <functional>

namespace Lu {
namespace Component {

enum class UISplitOrientation : uint8_t {
    Horizontal = 0, // Left pane | Right pane
    Vertical   = 1  // Top pane / Bottom pane
};

// Resizable two-pane container with draggable SDF splitter handle, per-pane Clip2D(Intersect),
// and automatic UIFillParent propagation into both panes.
struct UISplitPane {
    UISplitOrientation orientation{UISplitOrientation::Horizontal};
    glm::vec2 size{640.f, 400.f};
    float splitRatio{0.35f};              // [0..1] fraction allocated to first pane
    float minFirst{120.f};                // minimum pixel size of first pane
    float minSecond{160.f};               // minimum pixel size of second pane
    float splitterThickness{8.f};
    float padding{0.f};
    bool resizable{true};
    bool clipPanes{true};

    std::function<void(flecs::entity firstSlot, glm::vec2 firstSize)> createFirst{};
    std::function<void(flecs::entity secondSlot, glm::vec2 secondSize)> createSecond{};
    std::function<void(flecs::entity pane, float ratio, glm::vec2 firstSize, glm::vec2 secondSize)> onSplitChanged{};
};

struct UISplitPaneState {
    flecs::entity firstClip{};
    flecs::entity firstSlot{};
    flecs::entity secondClip{};
    flecs::entity secondSlot{};

    flecs::entity splitterT{};
    flecs::entity splitterM{};
    flecs::entity gripT{};
    flecs::entity gripM{};
    flecs::entity splitterHit{};

    glm::vec2 appliedSize{0.f, 0.f};
    float appliedRatio{-1.f};
    glm::vec2 firstSize{0.f, 0.f};
    glm::vec2 secondSize{0.f, 0.f};
    Clip2D appliedFirstClip{};
    Clip2D appliedSecondClip{};
    glm::vec4 appliedSplitterColor{0.f};
    uint32_t appliedThemeVersion{0u};
    bool dragging{false};
};

struct UISplitPaneDirty {};

} // namespace Component
} // namespace Lu
