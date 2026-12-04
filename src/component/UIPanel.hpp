#pragma once

#include "Global.hpp"
#include "UITheme.hpp"
#include "component/Text2D.hpp"
#include "flecs.h"
#include <string>

namespace Lu {
namespace Component {

// Universal styled SDF frame, glass backdrop, card, divider, badge, or textured icon container.
struct UIPanel {
    glm::vec2 size{240.f, 140.f};

    // When useThemeSurface == true, resolves surface from UITheme (panelGlass if glass == true, else panel).
    // Set useThemeSurface = false to use the custom `surface` directly.
    bool useThemeSurface{true};
    bool glass{false};
    UISurface surface{};
    float shadowOffsetY{3.f};

    // Optional texture + UV sub-rect (renders simultaneously with SDF border via Mesh2D::extra!)
    flecs::entity texture{};
    glm::vec4 uvRect{0.f, 0.f, 1.f, 1.f};

    // Optional explicit asset overrides (leave unset to auto-resolve from UITheme)
    flecs::entity mesh{};
    flecs::entity meshPipeline{};
    flecs::entity softPipeline{};

    // Input occlusion (active ClickBox2D covering panel bounds when true)
    bool blockPointer{true};

    // Optional header title text
    std::string title{};
    float titleSize{18.f};
    glm::vec2 titlePadding{16.f, 12.f};
    Lu::TextAlign titleAlign{Lu::TextAlign::Left};
    glm::vec4 titleColor{0.f, 0.f, 0.f, 0.f}; // alpha 0 = resolve from UITheme::textPrimary
    flecs::entity font{};
    flecs::entity fontPipeline{};
};

// Owned-part handles tracked by Module::UIPanel (non-destructive subtree composition).
struct UIPanelState {
    flecs::entity shadowTransform{};
    flecs::entity shadowMesh{};
    flecs::entity bodyTransform{};
    flecs::entity bodyMesh{};
    flecs::entity blocker{};
    flecs::entity titleTransform{};
    flecs::entity titleLeaf{};
    uint32_t appliedThemeVersion{0u};
};

struct UIPanelDirty {};

} // namespace Component
} // namespace Lu
