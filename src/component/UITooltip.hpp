#pragma once

#include "Global.hpp"
#include "flecs.h"
#include "UITheme.hpp"
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace Lu {
namespace Component {

// Attach to ANY entity that has or owns a ClickBox2D (UIButton, UILabel, UISlider, slots, etc.).
// Supports auto-sized simple text cards, arbitrary rich content, Shift/Alt side-by-side comparison,
// and Civ6/CK3 timed or middle-click nested tooltip locking.
struct UITooltip {
    // Simple text mode (used when createContent is empty)
    std::string title;
    std::string subtitle;
    std::string body;
    glm::vec4 accentColor{0.f, 0.f, 0.f, 0.f}; // alpha 0 = use UITheme::accent
    float maxWidth{300.f};
    float titleFontSize{16.f};
    float bodyFontSize{14.f};

    // Rich generic mode & Shift/Alt comparison mode
    std::function<void(flecs::entity root)> createContent{};
    glm::vec2 customSize{0.f, 0.f};            // <= 0 auto-reads root UIRect / children
    std::function<void(flecs::entity compareRoot)> createCompareContent{};
    glm::vec2 compareSize{0.f, 0.f};

    // Timing & Civ6/CK3 nested tooltip locking
    float delay{0.25f};                        // seconds before tooltip appears
    float lockAfterSeconds{0.f};               // > 0 fills top lock bar and pins tooltip open for nested inspection
    bool allowMiddleClickLock{true};
    bool enabled{true};
};

// Singleton managing floating, comparison, and stacked locked tooltips in Layer::Tooltip.
struct UITooltipHost {
    struct CardInstance {
        flecs::entity target;
        flecs::entity root;
        flecs::entity panel;
        flecs::entity contentSlot;
        flecs::entity lockBarTransform;
        flecs::entity lockBarMesh;
        flecs::entity lockIconTransform;
        flecs::entity compareRoot;
        flecs::entity comparePanel;
        flecs::entity compareSlot;

        glm::vec2 pos{0.f, 0.f};
        glm::vec2 size{240.f, 80.f};
        glm::vec2 compareSize{240.f, 80.f};
        uint32_t layer{UI::Layer::Tooltip};
        bool locked{false};
        bool compareActive{false};
        float lockProgress{0.f};
        float outsideGrace{0.f};
    };

    flecs::entity hoveredTarget;
    float hoverElapsed{0.f};
    bool hasFloating{false};
    CardInstance floating{};
    std::vector<CardInstance> lockedStack{};
};

} // namespace Component
} // namespace Lu
