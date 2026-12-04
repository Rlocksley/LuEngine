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

struct UITabDef {
    std::string title{};
    uint8_t iconKind{UI::IconKind::None};
    uint32_t badgeCount{0u};
    glm::vec4 colorAccent{0.f, 0.f, 0.f, 0.f}; // alpha 0 = UITheme::accent
    std::function<void(flecs::entity pageSlot, glm::vec2 contentSize)> createContent{};
    std::function<void(flecs::entity headerSlot, glm::vec2 tabSize, bool active)> createTabHeader{};
};

// Generic polymorphic tabbed container (Top / Bottom / Left / Right tabs + animated SDF indicator + page host).
struct UITabContainer {
    glm::vec2 size{760.f, 520.f};
    UITabPlacement tabPlacement{UITabPlacement::Top};
    glm::vec2 tabSize{140.f, 40.f};
    float tabSpacing{4.f};
    float indicatorThickness{3.f};
    float smoothTime{0.10f};
    uint32_t activeTab{0u};
    bool keepPagesAlive{true};
    bool useThemePanel{true};
    bool glass{false};

    std::vector<UITabDef> tabs{};
    std::function<void(flecs::entity, uint32_t tabIndex)> onTabChanged{};
};

struct UITabContainerState {
    flecs::entity backgroundTransform{};
    flecs::entity backgroundMesh{};
    flecs::entity tabBarTransform{};
    flecs::entity indicatorTransform{};
    flecs::entity indicatorMesh{};
    flecs::entity pageHost{};
    std::vector<flecs::entity> tabButtons{};
    std::vector<flecs::entity> pages{};
    std::vector<bool> pageBuilt{};

    glm::vec2 resolvedTabSize{140.f, 40.f};
    glm::vec2 pageOrigin{0.f, 0.f};
    glm::vec2 contentSize{0.f, 0.f};
    float indicatorPos{0.f};
    uint32_t appliedTab{UINT32_MAX};
    uint32_t appliedThemeVersion{0u};
    Clip2D appliedPageClip{};
};

struct UITabContainerDirty {};

} // namespace Component
} // namespace Lu
