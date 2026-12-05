#pragma once

#include "Global.hpp"
#include "UITheme.hpp"
#include "flecs.h"
#include <cstdint>

namespace Lu {
namespace Component {

enum class UIEdgeCurve : uint8_t {
    Straight        = 0,
    QuadraticBezier = 1,
    OrthogonalH     = 2,
    OrthogonalV     = 3
};

enum class UIEdgeVisualState : uint8_t {
    Locked      = 0, // muted dashed line
    Available   = 1, // solid medium-bright line with subtle aura
    Allocated   = 2, // vibrant accent line with soft aura + gentle energy pulse
    Highlighted = 3, // bright attention-grabbing line with strong aura + fast pulse
    PathPreview = 4, // glowing hover-path preview (success/accent tint + pulse)
    Dimmed      = 5  // low-alpha background edge during search filtering
};

// Analytical SDF graph connector rendered via mesh2d_ui_edge.frag inside a tight dynamic bounding quad.
struct UIGraphEdge {
    flecs::entity from{};
    flecs::entity to{};
    glm::vec2 fromOffset{0.f, 0.f};
    glm::vec2 toOffset{0.f, 0.f};
    bool autoCenterEndpoints{true};         // when true and offset == (0,0), uses endpoint UIRect::size * 0.5

    glm::vec2 fromPos{0.f, 0.f};            // fallback local coords when from == 0
    glm::vec2 toPos{0.f, 0.f};              // fallback local coords when to == 0

    UIEdgeCurve curve{UIEdgeCurve::Straight};
    float curveBend{0.f};                   // perpendicular bend for QuadraticBezier (0 = auto 18% arc)
    float thickness{3.f};                   // base thickness in pixels
    bool scaleThicknessWithZoom{true};      // scales thickness gently with canvas zoom while staying crisp

    UIEdgeVisualState visualState{UIEdgeVisualState::Locked};
    bool arrowHead{false};
    float startInset{0.f};                  // optional extra trim from `from` along curve tangent (local units)
    float endInset{0.f};                    // optional extra trim from `to` along incoming tangent (local units)
    bool autoTrimArrowToBounds{true};       // when arrowHead == true, automatically trims tip to `to`'s UIRect outer rim
    float arrowRimGap{3.f};                 // small visual gap between arrowhead tip and target node border

    // Optional overrides (defaults are resolved automatically from UITheme + visualState)
    glm::vec4 customColor{0.f, 0.f, 0.f, 0.f}; // alpha > 0 overrides state color
    float customPulseSpeed{-1.f};              // >= 0 overrides state pulse speed
    float customGlowWidth{-1.f};               // >= 0 overrides state glow width
    float customGlowAlpha{-1.f};               // >= 0 overrides state glow alpha
    bool enabled{true};
};

struct UIGraphEdgeState {
    flecs::entity quadT{};
    flecs::entity quadM{};

    glm::vec2 appliedMin{1e9f, 1e9f};
    glm::vec2 appliedSize{0.f, 0.f};
    glm::vec4 appliedColor{0.f};
    glm::vec4 appliedUvRect{0.f};
    glm::vec4 appliedParams{0.f};
    glm::vec4 appliedExtra{0.f};
    uint32_t appliedThemeVersion{0u};
};

struct UIGraphEdgeDirty {};

} // namespace Component
} // namespace Lu
