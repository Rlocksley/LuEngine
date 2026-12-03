#pragma once

#include "Global.hpp"
#include "flecs.h"
#include "UITheme.hpp"
#include "component/Transform2D.hpp"
#include "component/Transform2DGpu.hpp"
#include "component/Clip2D.hpp"
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace Lu {
namespace Component {

// High-Z unclipped floating popup with screen-edge flip/clamp and outside-click / Escape dismissal.
struct UIPopup {
    glm::vec2 anchorPoint{0.f, 0.f};
    glm::vec4 anchorRect{0.f, 0.f, 0.f, 0.f}; // optional {x, y, w, h}; if w>0 & h>0, flips below/above rect
    glm::vec2 size{220.f, 180.f};
    uint32_t layer{UI::Layer::Popup};
    bool autoFlip{true};
    bool dismissOnOutsideClick{true};
    bool dismissOnEscape{true};
    bool destroyOnDismiss{true};
    bool useThemePanel{true};
    bool blockPointer{true};

    std::function<void(flecs::entity slot, glm::vec2 size)> createContent{};
    std::function<void(flecs::entity popup)> onDismiss{};
};

struct UIPopupState {
    flecs::entity panel;
    flecs::entity blocker;
    flecs::entity content;
    glm::vec2 resolvedPos{0.f, 0.f};
    bool armed{false}; // skips dismissal on the spawning frame
    bool dismissed{false};
};

// Context menu item (supports icons, shortcut hints, separators, and cascading submenus).
struct UIMenuItem {
    std::string label;
    flecs::entity iconTexture;
    uint8_t iconKind{0u};
    std::string shortcutHint;
    bool enabled{true};
    bool isSeparator{false};
    std::function<void()> onSelect{};
    std::vector<UIMenuItem> subItems{};
};

struct UIContextMenu {
    glm::vec2 position{0.f, 0.f};
    float width{220.f};
    float itemHeight{30.f};
    float separatorHeight{9.f};
    float padding{6.f};
    uint32_t layer{UI::Layer::Popup};
    std::vector<UIMenuItem> items{};
    flecs::entity parentMenu;
    std::function<void()> onDismiss{};
};

struct UIContextMenuState {
    flecs::entity panel;
    flecs::entity blocker;
    std::vector<flecs::entity> rowEntities;
    std::vector<flecs::entity> rowHits;
    std::vector<flecs::entity> rowBgMeshes;
    std::vector<uint32_t> rowItemIndices;
    flecs::entity activeSubmenu;
    int32_t activeSubmenuIndex{-1};
    glm::vec2 resolvedPos{0.f, 0.f};
    glm::vec2 resolvedSize{0.f, 0.f};
    bool armed{false};
};

struct UIModalAction {
    std::string label;
    bool primary{false};
    bool danger{false};
    bool closeOnClick{true};
    std::function<void(flecs::entity modal)> onClick{};
};

// Full-screen translucent Pass 2 modal scrim + centered dialog with optional countdown auto-revert bar.
struct UIModal {
    std::string title{"Confirm"};
    std::string message;
    glm::vec2 size{440.f, 220.f};
    float padding{18.f};
    float titleFontSize{20.f};
    float messageFontSize{16.f};
    bool dismissOnEscape{true};
    bool dismissOnScrimClick{false};
    bool destroyOnClose{true};

    // > 0 renders an auto-revert UIProgressBar and fires onTimeout when remaining reaches 0
    float countdownSeconds{0.f};
    std::string countdownPrefix{"Reverting in "};

    std::function<void(flecs::entity contentSlot, glm::vec2 contentSize)> createContent{};
    std::vector<UIModalAction> actions{};
    std::function<void(flecs::entity modal)> onTimeout{};
    std::function<void(flecs::entity modal)> onClosed{};
};

struct UIModalState {
    flecs::entity scrimTransform;
    flecs::entity scrimMesh;
    flecs::entity scrimHit;
    flecs::entity cardRoot;
    flecs::entity cardPanel;
    flecs::entity titleTransform;
    flecs::entity titleLeaf;
    flecs::entity contentSlot;
    flecs::entity countdownBar;
    std::vector<flecs::entity> actionButtons;

    glm::vec2 appliedScreenSize{0.f, 0.f};
    float remainingSeconds{0.f};
    bool armed{false};
    bool closed{false};
};

} // namespace Component

namespace UI {
    // Convenience helper to spawn a standalone right-click context menu at cursorPos.
    inline flecs::entity openContextMenu(flecs::world& world, glm::vec2 cursorPos,
                                         std::vector<Component::UIMenuItem> items,
                                         float width = 220.f) {
        return world.entity()
            .set<Component::Transform2D>({.position = cursorPos, .positionZ = Layer::Popup})
            .add<Component::Transform2DGpu>()
            .set<Component::UIContextMenu>({
                .position = cursorPos,
                .width = width,
                .layer = Layer::Popup,
                .items = std::move(items)
            });
    }
} // namespace UI

} // namespace Lu
