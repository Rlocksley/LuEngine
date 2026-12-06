#pragma once

#include "Global.hpp"
#include "UITheme.hpp"
#include "component/Text2D.hpp"
#include "flecs.h"
#include <string>

namespace Lu {
namespace Component {

// Single-entity ergonomic text widget backed by FontPackage::measureText for pixel-exact UIRect sizing.
// Mutating `text` or `color` updates only the cached Text2D leaves with zero subtree rebuilds.
struct UILabel {
    std::string text{};
    float fontSize{18.f};
    glm::vec4 color{0.f, 0.f, 0.f, 0.f}; // alpha 0 = resolve from UITheme::textPrimary
    Lu::TextAlign align{Lu::TextAlign::Left};
    float maxWidth{0.f};
    bool fitParentWidth{false};          // dynamically wraps to parent UIRect::size.x - localX - fitRightPadding
    float fitRightPadding{8.f};
    float lineSpacing{1.15f};
    bool dropShadow{true};
    glm::vec2 shadowOffset{1.5f, 1.5f};
    glm::vec4 shadowColor{0.f, 0.f, 0.f, 0.65f};

    // Optional leading icon (either texture or analytical SDF vector icon 1..15)
    flecs::entity iconTexture{};
    glm::vec4 iconUvRect{0.f, 0.f, 1.f, 1.f};
    uint8_t iconKind{UI::IconKind::None};
    glm::vec2 iconSize{18.f, 18.f};
    float iconSpacing{8.f};
    glm::vec4 iconColor{0.f, 0.f, 0.f, 0.f}; // alpha 0 = match resolved text color

    // Optional explicit asset overrides (leave unset to auto-resolve from UITheme)
    flecs::entity font{};
    flecs::entity fontPipeline{};
    flecs::entity mesh{};
    flecs::entity meshPipeline{};
};

// Owned-part handles tracked by Module::UILabel (non-destructive subtree composition).
struct UILabelState {
    flecs::entity iconTransform{};
    flecs::entity iconMesh{};
    flecs::entity shadowTransform{};
    flecs::entity shadowLeaf{};
    flecs::entity textTransform{};
    flecs::entity textLeaf{};

    // Cached values for zero-rebuild live mutation detection
    std::string appliedText{};
    glm::vec4 appliedColor{0.f};
    float appliedFontSize{0.f};
    float appliedMaxWidth{0.f};
    uint32_t appliedThemeVersion{0u};
    bool measuredWithFont{false};
};

struct UILabelDirty {};

} // namespace Component
} // namespace Lu
