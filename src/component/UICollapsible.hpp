#pragma once

#include "Global.hpp"
#include "flecs.h"
#include "UITheme.hpp"
#include "UIAnchor.hpp"
#include "component/Transform2D.hpp"
#include "component/Clip2D.hpp"
#include <functional>
#include <string>

namespace Lu {
namespace Component {

// Animated accordion / collapsible section that smoothly eases bodyClip height and rotates
// its SDF chevron, publishing live UILayoutItem::size.y for seamless sibling reflow in UIStack / UIScrollList.
struct UICollapsible {
    std::string title;
    std::string badgeText;
    float width{320.f};
    float headerHeight{36.f};
    float contentHeight{0.f};       // <= 0 auto-measures from child UIRect / UIStack
    float contentPadding{8.f};
    bool expanded{true};
    bool enabled{true};
    float smoothTime{0.14f};
    float fontSize{16.f};

    std::function<void(flecs::entity bodySlot, float innerWidth)> createContent{};
    std::function<void(flecs::entity collapsible, bool expanded)> onToggled{};
};

struct UICollapsibleState {
    flecs::entity headerBgTransform;
    flecs::entity headerBgMesh;
    flecs::entity headerHit;
    flecs::entity chevronPivot;
    flecs::entity chevronMesh;
    flecs::entity titleTransform;
    flecs::entity titleLeaf;
    flecs::entity badgeTransform;
    flecs::entity badgeLeaf;
    flecs::entity bodyClip;
    flecs::entity body;

    float currentBodyHeight{0.f};
    float measuredContentHeight{0.f};
    float currentChevronAngle{0.f};
    float appliedChevronAngle{-10.f};
    float hoverT{0.f};
    bool initialized{false};
    Clip2D appliedBodyClip{};
};

} // namespace Component
} // namespace Lu
