#pragma once

#include "Global.hpp"
#include "flecs.h"
#include "UITheme.hpp"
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
    Locked      = 0,
    Available   = 1,
    Allocated   = 2,
    Highlighted = 3
};

// Analytical SDF spline connector between two 2D entities (Path of Exile passive tree, Civ VI tech tree).
// Automatically computes a tight bounding quad and tracks endpoint movement.
struct UIGraphEdge {
    flecs::entity from;
    flecs::entity to;
    glm::vec2 fromOffset{0.f, 0.f};     // local offset from `from` (or auto-centered if autoCenter == true & offset == 0)
    glm::vec2 toOffset{0.f, 0.f};
    bool autoCenter{true};              // when offset is {0,0} and target has UIRect, connects to rect center
    UIEdgeCurve curve{UIEdgeCurve::Straight};
    float curveBend{0.f};               // perpendicular bend in pixels for QuadraticBezier
    float elbowSplit{0.5f};             // 0.1..0.9 elbow split ratio for OrthogonalH / OrthogonalV
    float thickness{3.f};
    UIEdgeVisualState state{UIEdgeVisualState::Locked};

    glm::vec4 color{0.30f, 0.36f, 0.44f, 0.85f};
    glm::vec4 activeColor{0.95f, 0.78f, 0.30f, 1.f};
    glm::vec4 glowColor{1.f, 0.82f, 0.35f, 0.55f};
    float pulseSpeed{1.2f};
    bool dashedWhenLocked{true};
    bool arrowHead{false};
};

struct UIGraphEdgeState {
    flecs::entity meshLeaf;
    glm::vec2 appliedP0{1e9f, 1e9f};
    glm::vec2 appliedP2{1e9f, 1e9f};
    UIEdgeVisualState appliedState{UIEdgeVisualState::Locked};
    UIEdgeCurve appliedCurve{UIEdgeCurve::Straight};
    float appliedBend{0.f};
    float appliedThickness{0.f};
    glm::vec4 appliedColor{0.f};
    glm::vec4 appliedGlow{0.f};
    bool appliedArrow{false};
    bool appliedDashed{true};
};

} // namespace Component
} // namespace Lu
