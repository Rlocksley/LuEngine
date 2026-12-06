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

// Attach to ANY entity that has or owns a ClickBox2D to display a rich or simple auto-sized tooltip
// in Layer::Tooltip (45,000+) with Clip2DMode::Unclipped and automatic screen-edge flip/clamp.
// Supports Phase 6 comparison cards (Shift/Alt) and Phase 7.2 Civ VII / CK3-style lockable nested inspection.
struct UITooltip {
    // Simple text mode (auto-sized via FontPackage::measureText)
    std::string title{};
    std::string subtitle{};
    std::string body{};
    glm::vec4 accentColor{0.f, 0.f, 0.f, 0.f}; // alpha 0 = UITheme::accent
    float maxWidth{300.f};

    // Timing & layout
    float delay{0.22f};
    float lockAfterSeconds{0.f};               // > 0 pins tooltip open after hovering for this duration (or middle-click)
    glm::vec2 padding{14.f, 12.f};
    glm::vec2 customSize{0.f, 0.f};            // optional explicit size for createContent mode

    // Rich generic content callback (replaces simple text when set)
    std::function<void(flecs::entity root)> createContent{};
    // Phase 6: side-by-side comparison card when Shift/Alt is held
    glm::vec2 compareSize{240.f, 110.f};
    glm::vec4 compareAccentColor{0.f, 0.f, 0.f, 0.f}; // alpha 0 = UITheme::warning
    std::function<void(flecs::entity compareRoot)> createCompareContent{};

    // Phase 7.2: allow middle-click to lock even if lockAfterSeconds == 0
    bool allowMiddleClickLock{true};
};

// Runtime record for one tooltip layer in the nested stack (depth 0, 1, 2...).
struct UITooltipLayer {
    flecs::entity target{};
    flecs::entity root{};
    flecs::entity clip{};
    flecs::entity shadowT{};
    flecs::entity shadowM{};
    flecs::entity bodyT{};
    flecs::entity bodyM{};
    flecs::entity accentBarT{};
    flecs::entity accentBarM{};
    flecs::entity lockBarT{};
    flecs::entity lockBarM{};
    flecs::entity lockIconT{};
    flecs::entity lockIconM{};
    flecs::entity content{};

    glm::vec2 cardPos{0.f, 0.f};
    glm::vec2 cardSize{240.f, 80.f};
    glm::vec4 accentColor{0.24f, 0.76f, 0.98f, 1.f};
    bool isCustomContent{false};
    bool locked{false};
    float lockTimer{0.f};
    float lockDuration{0.f};
    uint32_t depth{0u};
};

// Singleton host managing the active floating tooltip, nested locked tooltip stack, and comparison card.
struct UITooltipHost {
    flecs::entity hoveredTarget{};
    flecs::entity activeTarget{};
    float hoverTimer{0.f};

    // Active (unlocked) top tooltip layer
    UITooltipLayer activeLayer{};

    // Stack of locked parent tooltips (stepping by UI::Layer::TooltipStride = +200 Z per depth)
    std::vector<UITooltipLayer> lockedStack{};
    float outsideLockedTimer{0.f};
    float outsideGraceSeconds{0.24f};

    // Legacy mirror handles (kept synced with activeLayer for any external callers)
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
