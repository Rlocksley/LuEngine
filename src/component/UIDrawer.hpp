#pragma once

#include "Global.hpp"
#include "UITheme.hpp"
#include "component/Clip2D.hpp"
#include "flecs.h"
#include <cstdint>
#include <functional>
#include <string>

namespace Lu {
namespace Component {

enum class UIDrawerEdge : uint8_t {
    Left   = 0,
    Right  = 1,
    Top    = 2,
    Bottom = 3
};

// Screen-edge slide-out drawer (e.g. Civ VI/VII City Production, Diplomacy, Map Lenses).
// Smoothly animates between closed and open along its docked edge, supports exclusiveGroup
// mutual exclusion, optional scrim, pinned mode, and UIFillParent content sizing.
struct UIDrawer {
    UIDrawerEdge edge{UIDrawerEdge::Right};
    float extent{360.f};                  // width for Left/Right, height for Top/Bottom
    float crossLength{0.f};               // <= 0 spans full viewport minus margins
    float marginStart{0.f};               // top margin for Left/Right; left margin for Top/Bottom
    float marginEnd{0.f};                 // bottom margin for Left/Right; right margin for Top/Bottom

    std::string title{};
    std::string subtitle{};
    uint8_t titleIconKind{UI::IconKind::None};
    float headerHeight{40.f};             // <= 0 hides header bar
    glm::vec2 contentPadding{10.f, 10.f};

    bool open{false};
    bool pinned{false};
    bool showPinButton{true};
    bool showCloseButton{true};
    bool glass{false};                    // false = Pass 1 opaque windowFrame, true = Pass 2 panelGlass
    bool showScrim{false};
    bool dismissOnEscape{true};
    bool dismissOnOutsideClick{false};
    float smoothTime{0.12f};              // exponential slide time in seconds (0 = instant)

    std::string exclusiveGroup{};         // opening closes other non-pinned drawers in same group
    uint32_t layerZ{UI::Layer::ActiveWindow + 5000u}; // above HUD & active windows, below popups/tooltips
    glm::vec4 accentColor{0.f, 0.f, 0.f, 0.f};

    std::function<void(flecs::entity contentSlot, glm::vec2 contentSize)> createContent{};
    std::function<void(flecs::entity drawer, bool isOpen)> onOpenChanged{};
    std::function<void(flecs::entity drawer, bool isPinned)> onPinChanged{};
};

struct UIDrawerState {
    flecs::entity scrimT{};
    flecs::entity scrimM{};
    flecs::entity scrimHit{};

    flecs::entity panelRoot{};            // slides smoothly along edge
    flecs::entity shadowT{};
    flecs::entity shadowM{};
    flecs::entity frameT{};
    flecs::entity frameM{};
    flecs::entity accentStripT{};
    flecs::entity accentStripM{};
    flecs::entity blockerHit{};

    flecs::entity headerT{};
    flecs::entity headerM{};
    flecs::entity titleIconT{};
    flecs::entity titleIconM{};
    flecs::entity titleLabelT{};
    flecs::entity titleLabelLeaf{};
    flecs::entity subtitleLabelT{};
    flecs::entity subtitleLabelLeaf{};
    flecs::entity pinBtn{};
    flecs::entity closeBtn{};
    flecs::entity headerDividerT{};
    flecs::entity headerDividerM{};

    flecs::entity contentClip{};
    flecs::entity content{};

    float openProgress{0.f};              // 0 = fully closed off-screen, 1 = fully open
    bool appliedOpen{false};
    bool appliedPinned{false};
    bool notifiedOpen{false};
    glm::vec2 panelSize{360.f, 600.f};
    glm::vec2 contentSize{340.f, 540.f};
    glm::vec2 appliedViewport{0.f, 0.f};
    Clip2D appliedContentClip{};
    uint32_t appliedThemeVersion{0u};
    std::string appliedTitle{};
    std::string appliedSubtitle{};
};

struct UIDrawerDirty {};

} // namespace Component

namespace UI {
    inline void openDrawer(flecs::entity drawer) {
        if (!drawer.is_alive()) return;
        if (auto* d = drawer.try_get_mut<Component::UIDrawer>()) d->open = true;
    }
    inline void closeDrawer(flecs::entity drawer) {
        if (!drawer.is_alive()) return;
        if (auto* d = drawer.try_get_mut<Component::UIDrawer>()) d->open = false;
    }
    inline void toggleDrawer(flecs::entity drawer) {
        if (!drawer.is_alive()) return;
        if (auto* d = drawer.try_get_mut<Component::UIDrawer>()) d->open = !d->open;
    }
} // namespace UI

} // namespace Lu
