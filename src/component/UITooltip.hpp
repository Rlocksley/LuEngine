#pragma once

#include "Global.hpp"
#include "UITheme.hpp"
#include "flecs.h"
#include <functional>
#include <string>

namespace Lu {
namespace Component {

// Attach to ANY entity that has or owns a ClickBox2D to display a rich or simple auto-sized tooltip
// in Layer::Tooltip (45,000+) with Clip2DMode::Unclipped and automatic screen-edge flip/clamp.
struct UITooltip {
    // Simple text mode (auto-sized via FontPackage::measureText)
    std::string title{};
    std::string subtitle{};
    std::string body{};
    glm::vec4 accentColor{0.f, 0.f, 0.f, 0.f}; // alpha 0 = UITheme::accent
    float maxWidth{300.f};

    // Timing & layout
    float delay{0.22f};
    float lockAfterSeconds{0.f};               // Phase 7: > 0 pins tooltip open for nested inspection
    glm::vec2 padding{14.f, 12.f};
    glm::vec2 customSize{0.f, 0.f};            // optional explicit size for createContent mode

    // Rich generic content callback (replaces simple text when set)
    std::function<void(flecs::entity root)> createContent{};
    // Phase 6: side-by-side comparison card when Shift/Alt is held
    glm::vec2 compareSize{240.f, 110.f};
    glm::vec4 compareAccentColor{0.f, 0.f, 0.f, 0.f}; // alpha 0 = UITheme::warning
    std::function<void(flecs::entity compareRoot)> createCompareContent{};
};

// Singleton host managing the active floating tooltip subtree (and optional comparison card).
struct UITooltipHost {
    flecs::entity hoveredTarget{};
    flecs::entity activeTarget{};
    float hoverTimer{0.f};

    flecs::entity root{};
    flecs::entity clip{};
    flecs::entity shadowT{};
    flecs::entity shadowM{};
    flecs::entity bodyT{};
    flecs::entity bodyM{};
    flecs::entity accentBarT{};
    flecs::entity accentBarM{};
    flecs::entity content{};
    glm::vec2 cardSize{240.f, 80.f};
    bool isCustomContent{false};

    // Comparison card (spawned alongside primary card when Shift/Alt is held)
    flecs::entity compareRoot{};
    flecs::entity compareShadowT{};
    flecs::entity compareBodyT{};
    flecs::entity compareAccentBarT{};
    flecs::entity compareContent{};
    glm::vec2 compareCardSize{240.f, 110.f};
    bool compareVisible{false};
};

} // namespace Component
} // namespace Lu
