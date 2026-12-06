#pragma once

#include "UITheme.hpp"
#include "ClickBox2D.hpp"
#include "component/Transform2D.hpp"
#include "component/Text2D.hpp"
#include <cstdint>
#include <functional>
#include <string>

namespace Lu {
namespace Component {

enum class UIButtonMode : uint8_t { Momentary, Toggle, Radio, Hold };

enum class UIButtonVariant : uint8_t { Primary = 0, Secondary, Danger, Ghost };

struct UIButton {
    // Optional explicit asset overrides (leave unset to auto-resolve from UITheme)
    flecs::entity mesh{};
    flecs::entity meshPipeline{};
    flecs::entity mesh2{};
    flecs::entity meshPipeline2{};
    flecs::entity font{};
    flecs::entity fontPipeline{};
    flecs::entity texture{};
    glm::vec4 uvRect{0.f, 0.f, 1.f, 1.f};

    std::string text{};
    glm::vec4 color{1.f, 1.f, 1.f, 1.f};
    glm::vec4 textColor{1.f, 1.f, 1.f, 1.f};
    float fontSize{-1.0f};
    glm::vec4 meshParams{0.f, 0.f, 0.f, 0.f};
    glm::vec4 mesh2Param{0.f, 0.f, 0.f, 0.f};
    glm::vec4 mesh2Color{0.f, 0.f, 0.f, 0.f};
    glm::vec4 borderColor{0.f, 0.f, 0.f, 0.f}; // optional explicit border override via Mesh2D::extra
    float lineSpacing{1.0f};
    float maxWidth{0.f}; // 0 = no word wrapping
    Lu::TextAlign align{Lu::TextAlign::Center};
    Transform2D textTransform{}; // relative to the button's Transform2D

    // Declarative SDF state styling (active automatically when mesh & meshPipeline are unset, or when useStyle == true)
    bool useStyle{false};
    bool customStyle{false};
    UIButtonVariant variant{UIButtonVariant::Primary};
    UIStateStyle style{};

    // Optional icon + hotkey (top-right) + stack/count badge (bottom-right)
    flecs::entity iconTexture{};
    glm::vec4 iconUvRect{0.f, 0.f, 1.f, 1.f};
    uint8_t iconKind{UI::IconKind::None};
    glm::vec2 iconSize{20.f, 20.f};
    glm::vec4 iconColor{0.94f, 0.96f, 0.99f, 1.f};

    std::string hotkeyText{};
    float hotkeyFontSize{11.f};
    glm::vec4 hotkeyColor{0.78f, 0.84f, 0.92f, 0.92f};

    std::string badgeText{};
    float badgeFontSize{12.f};
    glm::vec4 badgeColor{0.98f, 0.92f, 0.62f, 1.f};

    // Hit-testing & behavior
    ClickShape clickShape{ClickShape::Rect};
    bool blockPointer{true};
    bool passThroughHover{false};
    bool selected{false};
    bool pressed{false};
    bool enabled{true};
    UIButtonMode mode{UIButtonMode::Momentary};
    uint32_t radioGroup{0};
    glm::vec2 size{160.f, 48.f};

    // Callbacks
    std::function<void(flecs::entity)> onClicked{};
    std::function<void(flecs::entity, UIMouseModifiers)> onClickedWithModifiers{};
    std::function<void(flecs::entity, UIMouseModifiers)> onRightClicked{};
    std::function<void(flecs::entity)> onDoubleClicked{};
    std::function<void(flecs::entity)> onHover{};
    std::function<void(flecs::entity)> onHoverEnter{};
    std::function<void(flecs::entity)> onHoverExit{};
    std::function<void(flecs::entity)> onRelease{};
};

// Non-destructive owned-part handles and runtime transition state for Module::UIButton.
struct UIButtonState {
    flecs::entity glowTransform{};
    flecs::entity glowMesh{};
    flecs::entity bodyTransform{};
    flecs::entity bodyMesh{};
    flecs::entity iconTransform{};
    flecs::entity iconMesh{};
    flecs::entity hit{};
    flecs::entity textTransform{};
    flecs::entity textLeaf{};
    flecs::entity hotkeyTransform{};
    flecs::entity hotkeyLeaf{};
    flecs::entity badgeTransform{};
    flecs::entity badgeLeaf{};

    bool styledMode{false};
    bool hovered{false};
    UISurface currentSurface{};
    uint32_t appliedThemeVersion{0u};
    bool lastEnabled{true};
    uint8_t appliedIconKind{UI::IconKind::None};
    flecs::entity appliedIconTexture{};
    glm::vec4 appliedIconUvRect{0.f, 0.f, 1.f, 1.f};
    glm::vec4 appliedIconColor{0.f};
    glm::vec2 appliedIconSize{0.f};
};

struct UIButtonDirty {};

} // namespace Component
} // namespace Lu
