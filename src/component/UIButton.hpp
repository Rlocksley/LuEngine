#pragma once

#include "component/Transform2D.hpp"
#include "component/Text2D.hpp"
#include "ClickBox2D.hpp"
#include "UITheme.hpp"
#include <cstdint>
#include <functional>
#include <string>

namespace Lu {
namespace Component {

enum class UIButtonMode : uint8_t { Momentary, Toggle, Radio, Hold };

struct UIButton {
    flecs::entity mesh;
    flecs::entity meshPipeline;
    flecs::entity mesh2;
    flecs::entity meshPipeline2;
    flecs::entity font;
    flecs::entity fontPipeline;
    flecs::entity texture;
    glm::vec4 uvRect{0.f, 0.f, 1.f, 1.f};
    std::string text;
    glm::vec4 color{1.f, 1.f, 1.f, 1.f};
    glm::vec4 textColor{1.f, 1.f, 1.f, 1.f};
    float fontSize{-1.0f};
    glm::vec4 meshParams{0.f, 0.f, 0.f, 0.f};
    glm::vec4 mesh2Param{0.f, 0.f, 0.f, 0.f};
    glm::vec4 mesh2Color{0.f, 0.f, 0.f, 0.f};
    float lineSpacing{1.f};
    float maxWidth{0.f};
    Lu::TextAlign align{Lu::TextAlign::Center};

    Transform2D textTransform; // relative to the button's Transform2D; auto-centered when position == {0,0} and autoTextLayout == true

    bool selected{false};
    bool pressed{false};
    bool enabled{true};
    UIButtonMode mode{UIButtonMode::Momentary};
    uint32_t radioGroup{0};
    glm::vec2 size{160.f, 48.f};

    std::function<void(flecs::entity)> onClicked{};
    std::function<void(flecs::entity)> onHover{};
    std::function<void(flecs::entity)> onHoverEnter{};
    std::function<void(flecs::entity)> onHoverExit{};
    std::function<void(flecs::entity)> onRelease{};

    // ---- Extended AAA UIButton features ----
    bool useStyle{false};                  // auto-enabled when `mesh` is left unset (UITheme mode)
    UIStateStyle style{};                  // explicit state style (used when useStyle == true and customStyle == true)
    bool customStyle{false};               // false = resolve UITheme::buttonPrimary automatically
    ClickShape clickShape{ClickShape::Rect};
    glm::vec4 borderColor{0.f, 0.f, 0.f, 0.f}; // passed via Mesh2D::extra (rarity border on textured buttons)

    // Leading / centered icon + WoW/PoE action bar hotkey & stack badge
    flecs::entity iconTexture;
    glm::vec4 iconUvRect{0.f, 0.f, 1.f, 1.f};
    uint8_t iconKind{0u};
    glm::vec2 iconSize{22.f, 22.f};
    glm::vec4 iconColor{1.f, 1.f, 1.f, 1.f};
    std::string hotkeyText;                // top-right corner (e.g. "Q", "Shift+1")
    std::string badgeText;                 // bottom-right corner (e.g. "12")
    glm::vec4 badgeColor{0.96f, 0.92f, 0.72f, 1.f};

    std::function<void(flecs::entity, UIMouseModifiers)> onClickedEx{};
    std::function<void(flecs::entity, UIMouseModifiers)> onRightClicked{};
    std::function<void(flecs::entity)> onDoubleClicked{};
};

// Owned child handles for non-destructive UIButton lifecycle & zero-rebuild smooth state animation.
struct UIButtonState {
    flecs::entity glowTransform;
    flecs::entity glowMesh;
    flecs::entity bodyTransform;
    flecs::entity bodyMesh;
    flecs::entity iconTransform;
    flecs::entity iconMesh;
    flecs::entity hit;
    flecs::entity textTransform;
    flecs::entity textLeaf;
    flecs::entity hotkeyTransform;
    flecs::entity hotkeyLeaf;
    flecs::entity badgeTransform;
    flecs::entity badgeLeaf;

    bool styledMode{false};
    UISurface currentSurface{};
    bool hasAppliedSurface{false};
    std::string appliedText;
    std::string appliedBadge;
    std::string appliedHotkey;
};

} // namespace Component
} // namespace Lu
