#pragma once

#include "Global.hpp"
#include "UITheme.hpp"
#include "UIAnchor.hpp"
#include "component/Clip2D.hpp"
#include "flecs.h"
#include <cstdint>
#include <functional>
#include <string>

namespace Lu {
namespace Component {

// Collapsible accordion section with header button, switching SDF chevron, right-side badge,
// and smoothly eased Clip2D(Intersect) body that updates UILayoutItem::size.y / UIRect::size.y for parent UIStack reflow.
struct UICollapsible {
    std::string title{};
    std::string badgeText{};
    float width{460.f};
    float headerHeight{36.f};
    float contentHeight{0.f};         // 0 = auto-measure from body child UIRect
    float bodyPadding{10.f};
    bool expanded{true};
    float smoothTime{0.12f};

    std::function<void(flecs::entity bodySlot, float innerWidth)> createContent{};
    std::function<void(flecs::entity, bool expanded)> onToggled{};
};

struct UICollapsibleState {
    flecs::entity headerBtn{};
    flecs::entity chevronTransform{};
    flecs::entity chevronMesh{};
    flecs::entity bodyBgTransform{};
    flecs::entity bodyBgMesh{};
    flecs::entity bodyClip{};
    flecs::entity body{};

    float measuredContentH{0.f};
    float currentBodyH{0.f};
    bool appliedExpanded{true};
    Clip2D appliedClip{};
    uint32_t appliedThemeVersion{0u};
};

struct UICollapsibleDirty {};

} // namespace Component
} // namespace Lu
