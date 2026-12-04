#pragma once

#include "Global.hpp"
#include "UITheme.hpp"
#include "UIAnchor.hpp"
#include "component/Transform2D.hpp"
#include "flecs.h"
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace Lu {
namespace Component {

// High-Z unclipped popup container anchored to a screen point or target entity, with screen-edge clamping,
// outside-click dismissal, and Escape dismissal.
struct UIPopup {
    glm::vec2 anchorPos{0.f, 0.f};     // screen position when anchorEntity is invalid
    flecs::entity anchorEntity{};       // optional anchor widget; popup opens below/above it
    glm::vec2 size{240.f, 180.f};       // 0 on an axis = auto-fit content UIRect
    bool autoFlip{true};
    bool dismissOnOutsideClick{true};
    bool ignoreAnchorOutsideClick{false}; // clicks inside anchorEntity do not dismiss (lets trigger button toggle cleanly)
    bool dismissOnEscape{true};
    bool destroyOnDismiss{true};
    uint32_t layerZ{UI::Layer::Popup};
    bool glass{false};

    std::function<bool(glm::vec2)> isPointInsideExtra{}; // optional extra hit area (e.g. cascading submenus)
    std::function<void(flecs::entity contentSlot, glm::vec2 size)> createContent{};
    std::function<void(flecs::entity)> onDismissed{};
};

struct UIPopupState {
    flecs::entity clip{};               // Clip2DMode::Unclipped
    flecs::entity shadowTransform{};
    flecs::entity shadowMesh{};
    flecs::entity bodyTransform{};
    flecs::entity bodyMesh{};
    flecs::entity blocker{};
    flecs::entity content{};
    glm::vec2 resolvedSize{0.f, 0.f};
    bool ignoreClickThisFrame{true};
    uint32_t appliedThemeVersion{0u};
};

struct UIPopupDirty {};

// Context menu item (supports separators, icons, shortcut hints, disabled state, and cascading submenus).
struct UIContextMenuItem {
    std::string label{};
    uint8_t iconKind{UI::IconKind::None};
    std::string shortcutHint{};
    bool enabled{true};
    bool isSeparator{false};
    std::function<void()> onSelect{};
    std::vector<UIContextMenuItem> subItems{};
};

// Active context menu component built on UIPopup + UIStack.
struct UIContextMenu {
    glm::vec2 cursorPos{0.f, 0.f};
    float width{210.f};
    float rowHeight{30.f};
    uint32_t layerZ{UI::Layer::Popup + 200u};
    bool autoFlip{true};
    std::vector<UIContextMenuItem> items{};
    std::function<void()> onClosed{};
};

struct UIContextMenuState {
    flecs::entity popupEntity{};
    flecs::entity activeSubMenu{};
    flecs::entity activeSubTrigger{};
    int activeSubIndex{-1};
    bool built{false};
};

struct UIContextMenuDirty {};

// Modal action button definition.
struct UIModalAction {
    std::string label{};
    bool isPrimary{false};
    bool isDanger{false};
    bool dismissOnClick{true};
    std::function<void(flecs::entity modal)> onClick{};
};

// Full-screen translucent Pass 2 scrim (Layer::ModalScrim) + centered dialog panel (Layer::Modal) +
// optional countdown auto-revert timer.
struct UIModal {
    std::string title{};
    std::string message{};              // simple body text (used when createContent is empty)
    glm::vec2 size{440.f, 220.f};
    bool dismissOnEscape{true};
    bool dismissOnScrimClick{false};
    bool destroyOnDismiss{true};
    float countdownSeconds{0.f};        // > 0 displays live countdown and invokes onTimeout when reaching 0

    std::function<void(flecs::entity contentSlot, glm::vec2 contentSize)> createContent{};
    std::vector<UIModalAction> actions{};
    std::function<void(flecs::entity)> onTimeout{};
    std::function<void(flecs::entity)> onDismissed{};
};

struct UIModalState {
    flecs::entity clip{};               // Clip2DMode::Unclipped
    flecs::entity scrimTransform{};
    flecs::entity scrimMesh{};
    flecs::entity scrimHit{};
    flecs::entity dialogTransform{};
    flecs::entity dialogShadowT{};
    flecs::entity dialogShadowM{};
    flecs::entity dialogBodyT{};
    flecs::entity dialogBodyM{};
    flecs::entity dialogBlocker{};
    flecs::entity titleTransform{};
    flecs::entity titleLeaf{};
    flecs::entity content{};
    flecs::entity countdownLabel{};
    flecs::entity countdownBarFillT{};
    flecs::entity countdownBarFillM{};
    flecs::entity actionsRow{};

    float remainingSeconds{0.f};
    bool hasCountdown{false};
    bool ignoreClickThisFrame{true};
    glm::vec2 lastViewport{0.f, 0.f};
    uint32_t appliedThemeVersion{0u};
};

struct UIModalDirty {};

} // namespace Component
} // namespace Lu
