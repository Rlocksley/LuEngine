#pragma once

#include "Global.hpp"
#include "UITheme.hpp"
#include "component/Clip2D.hpp"
#include "flecs.h"
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace Lu {
namespace Component {

enum class UITabPlacement : uint8_t {
    Top = 0,
    Bottom,
    Left,
    Right
};

// AAA visual style for the tab strip:
//   Attached  - Folder/Window tabs fused flush into a recessed content well with glowing top/leading accent edge
//   Underline - Borderless modern/chat tabs along a 1 px hairline rail with smoothly sliding glowing underline
//   Pill      - Recessed pill track with smoothly sliding elevated pill behind the active tab
enum class UITabStyle : uint8_t {
    Attached = 0,
    Underline = 1,
    Pill = 2
};

struct UITabDef {
    std::string title{};
    uint8_t iconKind{UI::IconKind::None};
    uint32_t badgeCount{0u};
    glm::vec4 colorAccent{0.f, 0.f, 0.f, 0.f}; // alpha 0 = UITheme::accent
    std::function<void(flecs::entity pageSlot, glm::vec2 contentSize)> createContent{};
    std::function<void(flecs::entity headerSlot, glm::vec2 tabSize, bool active)> createTabHeader{};
};

// Generic polymorphic tabbed container (Top / Bottom / Left / Right tabs + AAA tab styles + page host).
struct UITabContainer {
    glm::vec2 size{760.f, 520.f};
    UITabPlacement tabPlacement{UITabPlacement::Top};
    UITabStyle tabStyle{UITabStyle::Attached};
    glm::vec2 tabSize{140.f, 36.f};
    float tabSpacing{2.f};
    float indicatorThickness{2.5f};
    float smoothTime{0.10f};
    uint32_t activeTab{0u};
    bool keepPagesAlive{true};
    bool useThemePanel{true};
    bool insetContentWell{true};
    glm::vec2 contentPadding{0.f, 0.f};
    bool glass{false};

    std::vector<UITabDef> tabs{};
    std::function<void(flecs::entity, uint32_t tabIndex)> onTabChanged{};
    std::function<void(flecs::entity, uint32_t tabIndex, glm::vec2 newContentSize)> onPageResized{};
};

struct UITabContainerState {
    flecs::entity backgroundTransform{};
    flecs::entity backgroundMesh{};
    flecs::entity railTransform{};
    flecs::entity railMesh{};
    flecs::entity contentWellTransform{};
    flecs::entity contentWellMesh{};
    flecs::entity tabBarTransform{};
    flecs::entity indicatorTransform{};
    flecs::entity indicatorMesh{};
    flecs::entity pageHost{};
    std::vector<flecs::entity> tabButtons{};
    std::vector<flecs::entity> pages{};
    std::vector<bool> pageBuilt{};

    glm::vec2 resolvedTabSize{140.f, 36.f};
    glm::vec2 pageOrigin{0.f, 0.f};
    glm::vec2 contentSize{0.f, 0.f};
    glm::vec2 appliedSize{0.f, 0.f};
    float indicatorPos{0.f};
    uint32_t appliedTab{UINT32_MAX};
    uint32_t appliedThemeVersion{0u};
    Clip2D appliedPageClip{};
};

struct UITabContainerDirty {};

} // namespace Component
} // namespace Lu
