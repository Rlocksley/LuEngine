#pragma once

#include "Global.hpp"
#include "flecs.h"
#include "UITheme.hpp"
#include "component/Transform2D.hpp"
#include "component/Clip2D.hpp"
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
    std::string title;
    flecs::entity iconTexture;
    uint8_t iconKind{0u};
    uint32_t badgeCount{0u};
    glm::vec4 colorAccent{0.f, 0.f, 0.f, 0.f}; // alpha > 0 overrides theme accent for indicator
    std::function<void(flecs::entity pageSlot, glm::vec2 contentSize)> createContent{};
    std::function<void(flecs::entity tabSlot, uint32_t index, glm::vec2 tabSize, bool active)> createTabHeader{};
};

// Multi-page container with Top/Bottom/Left/Right tab bar, animated SDF active indicator,
// optional page persistence (keepPagesAlive), and hierarchical Clip2D(Intersect).
struct UITabContainer {
    glm::vec2 size{600.f, 400.f};
    UITabPlacement tabPlacement{UITabPlacement::Top};
    glm::vec2 tabSize{128.f, 36.f};
    bool stretchTabs{false};
    float tabSpacing{4.f};
    float contentPadding{8.f};
    uint32_t activeTab{0u};
    bool keepPagesAlive{true};
    float indicatorSmoothTime{0.10f};
    float indicatorThickness{3.f};

    bool useThemePanel{true};
    glm::vec4 backgroundColor{0.f, 0.f, 0.f, 0.f};
    glm::vec4 backgroundBorder{0.f, 0.f, 0.f, 0.f};

    std::vector<UITabDef> tabs{};
    std::function<void(flecs::entity container, uint32_t tabIndex)> onTabChanged{};
};

struct UITabContainerState {
    flecs::entity backgroundTransform;
    flecs::entity backgroundMesh;
    flecs::entity tabBarTransform;
    flecs::entity indicatorTransform;
    flecs::entity indicatorMesh;
    flecs::entity pageHost;
    std::vector<flecs::entity> tabButtons;
    std::vector<flecs::entity> pages;
    std::vector<bool> pageBuilt;

    uint32_t appliedTab{0u};
    glm::vec2 contentOrigin{0.f, 0.f};
    glm::vec2 contentSize{0.f, 0.f};
    glm::vec2 resolvedTabSize{0.f, 0.f};
    float currentIndicatorPos{0.f};
    bool indicatorInitialized{false};
    Clip2D appliedHostClip{};
};

} // namespace Component
} // namespace Lu
