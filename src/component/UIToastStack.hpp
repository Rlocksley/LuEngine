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

enum class UIToastStyle : uint8_t {
    Banner = 0,
    StrategyBadge = 1
};

enum class UIToastSeverity : uint8_t {
    Info = 0,
    Success = 1,
    Warning = 2,
    Danger = 3
};

struct UIToastDef {
    UIToastStyle style{UIToastStyle::Banner};
    UIToastSeverity severity{UIToastSeverity::Info};
    std::string title{};
    std::string body{};
    uint8_t iconKind{UI::IconKind::Star};
    float duration{4.5f};                     // <= 0 = persistent until clicked / right-click dismissed
    bool dismissOnClick{true};
    glm::vec4 accentColor{0.f, 0.f, 0.f, 0.f}; // alpha 0 = resolve from severity via UITheme
    std::function<void()> onClick{};
    std::function<void()> onDismiss{};
};

// Anchored notification stack supporting timed Banner Toasts (with slide-in UITween & SDF expiry bar)
// and Civ VI-style Circular Strategy Badges (hover-expand pill, left-click act, right-click dismiss).
struct UIToastStack {
    float width{320.f};                       // Banner toast width
    float badgeDiameter{50.f};                // StrategyBadge circle diameter
    float badgePillWidth{220.f};              // StrategyBadge hover-expand pill width
    float spacing{10.f};
    bool growUpward{true};                    // true = stack upward from anchor; false = stack downward
    uint32_t maxVisible{6u};
    uint32_t layerZ{UI::Layer::Toast};
    bool pauseOnHover{true};

    // Pending toasts queued via Lu::UI::pushToast(...) and consumed cleanly in OnUpdate
    std::vector<UIToastDef> pendingQueue{};
};

struct UIToastItemRuntime {
    flecs::entity root{};
    flecs::entity clip{};
    flecs::entity shadowT{};
    flecs::entity shadowM{};
    flecs::entity bodyT{};
    flecs::entity bodyM{};
    flecs::entity accentT{};
    flecs::entity accentM{};
    flecs::entity iconT{};
    flecs::entity iconM{};
    flecs::entity progressT{};
    flecs::entity progressM{};
    flecs::entity hit{};
    flecs::entity titleT{};
    flecs::entity titleLeaf{};
    flecs::entity bodyTextT{};
    flecs::entity bodyTextLeaf{};

    // StrategyBadge hover-expand pill
    flecs::entity pillT{};
    flecs::entity pillM{};
    flecs::entity pillTitleT{};
    flecs::entity pillTitleLeaf{};
    flecs::entity pillBodyT{};
    flecs::entity pillBodyLeaf{};

    UIToastDef def{};
    float elapsed{0.f};
    float itemWidth{320.f};
    float itemHeight{68.f};
    float currentY{0.f};
    float hoverExpandT{0.f};
    bool initializedY{false};
};

struct UIToastStackState {
    std::vector<UIToastItemRuntime> active{};
};

} // namespace Component
} // namespace Lu
