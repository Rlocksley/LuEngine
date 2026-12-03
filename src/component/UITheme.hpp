#pragma once

#include "Global.hpp"
#include "flecs.h"
#include <array>
#include <cmath>
#include <cstdint>

namespace Lu {

namespace UI {

// Standardized positionZ layer bands (0..65535) for clean UI stacking and Pass 2 batch coherence.
namespace Layer {
    inline constexpr uint32_t CanvasBackdrop = 0u;
    inline constexpr uint32_t HUD            = 1000u;
    inline constexpr uint32_t Window         = 5000u;
    inline constexpr uint32_t WindowStride   = 200u;
    inline constexpr uint32_t ActiveWindow   = 20000u;
    inline constexpr uint32_t Popup          = 35000u;
    inline constexpr uint32_t DragLayer      = 40000u;
    inline constexpr uint32_t Tooltip        = 45000u;
    inline constexpr uint32_t TooltipStride  = 200u;
    inline constexpr uint32_t ModalScrim     = 50000u;
    inline constexpr uint32_t Modal          = 50100u;
    inline constexpr uint32_t Toast          = 60000u;
} // namespace Layer

// Analytical SDF shape / icon kinds matching shader/mesh2d_ui_surface.frag.
namespace ShapeKind {
    inline constexpr uint8_t RoundRect    = 0u;
    inline constexpr uint8_t Check        = 1u;
    inline constexpr uint8_t ChevronDown  = 2u;
    inline constexpr uint8_t ChevronUp    = 3u;
    inline constexpr uint8_t Cross        = 4u;
    inline constexpr uint8_t ChevronRight = 5u;
    inline constexpr uint8_t ChevronLeft  = 6u;
    inline constexpr uint8_t TopRound     = 7u;
    inline constexpr uint8_t BottomRound  = 8u;
    inline constexpr uint8_t Plus         = 9u;
    inline constexpr uint8_t Minus        = 10u;
    inline constexpr uint8_t Search       = 11u;
    inline constexpr uint8_t Lock         = 12u;
    inline constexpr uint8_t Star         = 13u;
    inline constexpr uint8_t Gear         = 14u;
    inline constexpr uint8_t GripDots     = 15u;
    inline constexpr uint8_t SortAsc      = 16u;
    inline constexpr uint8_t SortDesc     = 17u;
    inline constexpr uint8_t LeftRound    = 18u;
    inline constexpr uint8_t RightRound   = 19u;
    inline constexpr uint8_t Chamfer      = 20u;
    inline constexpr uint8_t Hexagon      = 21u;
    inline constexpr uint8_t Diamond      = 22u;
    inline constexpr uint8_t Bracket      = 23u;
    inline constexpr uint8_t Grid         = 24u;
} // namespace ShapeKind

// Canonical entity names registered by App::useDefaultUI / Lu::UI::registerDefaults.
namespace DefaultAsset {
    inline constexpr const char* QuadMesh         = "Mesh2D::UIQuad";
    inline constexpr const char* CrispSurfacePipe = "Mesh2DPipe::UISurface";
    inline constexpr const char* GlassSurfacePipe = "Mesh2DPipe::UISurfaceTransparent";
    inline constexpr const char* SoftPipe         = "Mesh2DPipe::UISoft";
    inline constexpr const char* ProgressPipe     = "Mesh2DPipe::UIProgress";
    inline constexpr const char* EdgePipe         = "Mesh2DPipe::UIEdge";
    inline constexpr const char* Font             = "Font::UIMain";
    inline constexpr const char* FontPipe         = "FontPipe::UIClip";
} // namespace DefaultAsset

} // namespace UI

namespace Component {

// Reusable analytical SDF surface description.
// fill.a >= 0.999 routes automatically to Pass 1 crispSurfacePipeline;
// fill.a <  0.999 routes automatically to Pass 2 transparentSurfacePipeline (glass / scrim).
struct UISurface {
    glm::vec4 fill{0.10f, 0.16f, 0.24f, 1.f};
    glm::vec4 border{0.24f, 0.36f, 0.50f, 1.f};
    glm::vec4 glow{0.22f, 0.72f, 0.95f, 0.f};     // alpha 0 = glow layer hidden
    float cornerRadius{8.f};
    float borderWidth{1.5f};
    float gradient{0.08f};                        // + raised bevel, - recessed inset shadow
    float bevelStrength{0.18f};                   // 1 px inner top specular rim catch
    float glowSoftness{10.f};
    float glowMargin{12.f};
    float pulseSpeed{0.f};                        // > 0 enables camera.time breathing glow
    uint8_t shapeKind{UI::ShapeKind::RoundRect};
    float offsetY{0.f};                           // tactile dip/lift (e.g. -1 hover, +2 press)
};

// State-driven SDF style interpolated smoothly by interactive widgets.
struct UIStateStyle {
    UISurface idle;
    UISurface hover;
    UISurface pressed;
    UISurface selected;
    UISurface disabled;
    UISurface focused;
    glm::vec4 textColor{0.92f, 0.95f, 0.98f, 1.f};
    glm::vec4 textDisabledColor{0.48f, 0.52f, 0.58f, 1.f};
    float transitionTime{0.08f};                  // exponential smoothing in seconds (0 = instant)
};

// Global UI theme & default GPU asset registry singleton.
struct UITheme {
    flecs::entity quadMesh;
    flecs::entity crispSurfacePipeline;
    flecs::entity transparentSurfacePipeline;
    flecs::entity softPipeline;
    flecs::entity progressPipeline;
    flecs::entity edgePipeline;
    flecs::entity font;
    flecs::entity fontPipeline;

    UIStateStyle buttonPrimary;
    UIStateStyle buttonSecondary;
    UIStateStyle buttonDanger;
    UIStateStyle buttonGhost;
    UIStateStyle slot;
    UIStateStyle textInput;
    UIStateStyle toggle;
    UISurface panel;
    UISurface panelGlass;
    UISurface panelElevated;
    UISurface windowFrame;
    UISurface tooltip;
    UISurface modalScrim;
    UISurface scrollTrack;
    UIStateStyle scrollThumb;

    glm::vec4 accent{0.22f, 0.72f, 0.95f, 1.f};
    glm::vec4 success{0.20f, 0.78f, 0.45f, 1.f};
    glm::vec4 warning{0.95f, 0.72f, 0.18f, 1.f};
    glm::vec4 danger{0.88f, 0.24f, 0.28f, 1.f};
    // Common, Uncommon, Rare, Epic, Legendary, Unique
    std::array<glm::vec4, 6> rarityColors{{
        {0.76f, 0.78f, 0.82f, 1.f},
        {0.20f, 0.78f, 0.36f, 1.f},
        {0.22f, 0.56f, 0.96f, 1.f},
        {0.68f, 0.32f, 0.94f, 1.f},
        {0.98f, 0.62f, 0.14f, 1.f},
        {0.82f, 0.46f, 0.24f, 1.f}
    }};
};

} // namespace Component

namespace UI {

namespace Style {

inline glm::vec4 encodeSurfaceParams(const Component::UISurface& s) {
    return glm::vec4(
        s.cornerRadius,
        s.borderWidth,
        s.bevelStrength,
        static_cast<float>(s.shapeKind) * 4.0f + s.gradient
    );
}

inline glm::vec4 encodeSoftParams(const Component::UISurface& s) {
    return glm::vec4(
        s.cornerRadius + s.glowMargin * 0.4f,
        s.glowMargin,
        s.glowSoftness,
        static_cast<float>(s.shapeKind) * 4.0f
    );
}

inline glm::vec4 encodeSoftExtra(const Component::UISurface& s, const float shadowOffsetY = 0.0f) {
    return glm::vec4(
        s.pulseSpeed,
        s.pulseSpeed > 0.001f ? 0.28f : 0.0f,
        shadowOffsetY,
        0.0f
    );
}

inline Component::UISurface lerpSurface(const Component::UISurface& a, const Component::UISurface& b, const float t) {
    Component::UISurface r = b;
    r.fill          = glm::mix(a.fill, b.fill, t);
    r.border        = glm::mix(a.border, b.border, t);
    r.glow          = glm::mix(a.glow, b.glow, t);
    r.cornerRadius  = glm::mix(a.cornerRadius, b.cornerRadius, t);
    r.borderWidth   = glm::mix(a.borderWidth, b.borderWidth, t);
    r.gradient      = glm::mix(a.gradient, b.gradient, t);
    r.bevelStrength = glm::mix(a.bevelStrength, b.bevelStrength, t);
    r.glowSoftness  = glm::mix(a.glowSoftness, b.glowSoftness, t);
    r.glowMargin    = glm::mix(a.glowMargin, b.glowMargin, t);
    r.offsetY       = glm::mix(a.offsetY, b.offsetY, t);
    return r;
}

inline bool surfaceApproxEqual(const Component::UISurface& a, const Component::UISurface& b, const float eps = 1e-3f) {
    auto eq4 = [&](const glm::vec4& u, const glm::vec4& v) {
        return std::fabs(u.x - v.x) <= eps && std::fabs(u.y - v.y) <= eps &&
               std::fabs(u.z - v.z) <= eps && std::fabs(u.w - v.w) <= eps;
    };
    return eq4(a.fill, b.fill) && eq4(a.border, b.border) && eq4(a.glow, b.glow) &&
           std::fabs(a.cornerRadius - b.cornerRadius) <= eps &&
           std::fabs(a.borderWidth - b.borderWidth) <= eps &&
           std::fabs(a.gradient - b.gradient) <= eps &&
           std::fabs(a.bevelStrength - b.bevelStrength) <= eps &&
           std::fabs(a.offsetY - b.offsetY) <= eps &&
           a.shapeKind == b.shapeKind;
}

inline Component::UIStateStyle makeStateStyle(
    const Component::UISurface& idle,
    const glm::vec4 hoverFill,
    const glm::vec4 pressFill,
    const glm::vec4 selectedFill,
    const glm::vec4 accentBorder,
    const glm::vec4 glowColor,
    const float transitionTime = 0.08f
) {
    Component::UIStateStyle st{};
    st.idle = idle;

    st.hover = idle;
    st.hover.fill = hoverFill;
    st.hover.border = glm::mix(idle.border, accentBorder, 0.65f);
    st.hover.gradient = idle.gradient + 0.08f;
    st.hover.glow = glm::vec4(glowColor.r, glowColor.g, glowColor.b, 0.38f);
    st.hover.offsetY = -1.0f;

    st.pressed = idle;
    st.pressed.fill = pressFill;
    st.pressed.border = accentBorder;
    st.pressed.gradient = -0.20f;
    st.pressed.glow = glm::vec4(glowColor.r, glowColor.g, glowColor.b, 0.72f);
    st.pressed.offsetY = 2.0f;

    st.selected = idle;
    st.selected.fill = selectedFill;
    st.selected.border = accentBorder;
    st.selected.gradient = -0.10f;
    st.selected.glow = glm::vec4(glowColor.r, glowColor.g, glowColor.b, 0.55f);
    st.selected.offsetY = 0.0f;

    st.disabled = idle;
    st.disabled.fill = idle.fill * glm::vec4(0.65f, 0.65f, 0.65f, 0.65f);
    st.disabled.border = idle.border * glm::vec4(0.55f, 0.55f, 0.55f, 0.65f);
    st.disabled.glow = glm::vec4(0.f);
    st.disabled.gradient = 0.0f;

    st.focused = st.hover;
    st.focused.border = accentBorder;
    st.focused.glow = glm::vec4(glowColor.r, glowColor.g, glowColor.b, 0.70f);
    st.focused.pulseSpeed = 3.2f;
    st.focused.offsetY = 0.0f;

    st.transitionTime = transitionTime;
    return st;
}

inline const Component::UITheme* tryGetTheme(flecs::world w) {
    return w.try_get<Component::UITheme>();
}

inline flecs::entity resolveMesh(flecs::world w, flecs::entity explicitMesh) {
    if (explicitMesh.id() != 0) return explicitMesh;
    if (const auto* t = tryGetTheme(w); t && t->quadMesh.id() != 0) return t->quadMesh;
    return w.lookup(DefaultAsset::QuadMesh);
}

inline flecs::entity resolveSurfacePipeline(flecs::world w, flecs::entity explicitPipe, const float alpha = 1.0f) {
    if (explicitPipe.id() != 0) return explicitPipe;
    if (const auto* t = tryGetTheme(w)) {
        if (alpha < 0.999f && t->transparentSurfacePipeline.id() != 0) return t->transparentSurfacePipeline;
        if (t->crispSurfacePipeline.id() != 0) return t->crispSurfacePipeline;
    }
    if (alpha < 0.999f) {
        if (auto p = w.lookup(DefaultAsset::GlassSurfacePipe)) return p;
    }
    return w.lookup(DefaultAsset::CrispSurfacePipe);
}

inline flecs::entity resolveSoftPipeline(flecs::world w, flecs::entity explicitPipe) {
    if (explicitPipe.id() != 0) return explicitPipe;
    if (const auto* t = tryGetTheme(w); t && t->softPipeline.id() != 0) return t->softPipeline;
    return w.lookup(DefaultAsset::SoftPipe);
}

inline flecs::entity resolveProgressPipeline(flecs::world w, flecs::entity explicitPipe) {
    if (explicitPipe.id() != 0) return explicitPipe;
    if (const auto* t = tryGetTheme(w); t && t->progressPipeline.id() != 0) return t->progressPipeline;
    return w.lookup(DefaultAsset::ProgressPipe);
}

inline flecs::entity resolveEdgePipeline(flecs::world w, flecs::entity explicitPipe) {
    if (explicitPipe.id() != 0) return explicitPipe;
    if (const auto* t = tryGetTheme(w); t && t->edgePipeline.id() != 0) return t->edgePipeline;
    return w.lookup(DefaultAsset::EdgePipe);
}

inline flecs::entity resolveFont(flecs::world w, flecs::entity explicitFont) {
    if (explicitFont.id() != 0) return explicitFont;
    if (const auto* t = tryGetTheme(w); t && t->font.id() != 0) return t->font;
    return w.lookup(DefaultAsset::Font);
}

inline flecs::entity resolveFontPipeline(flecs::world w, flecs::entity explicitPipe) {
    if (explicitPipe.id() != 0) return explicitPipe;
    if (const auto* t = tryGetTheme(w); t && t->fontPipeline.id() != 0) return t->fontPipeline;
    return w.lookup(DefaultAsset::FontPipe);
}

} // namespace Style

namespace Themes {

// 1. World of Warcraft / Modern Arcane Fantasy
inline Component::UITheme ArcaneObsidian() {
    Component::UITheme t{};
    t.accent  = {0.22f, 0.74f, 0.96f, 1.f};
    t.success = {0.18f, 0.78f, 0.48f, 1.f};
    t.warning = {0.96f, 0.72f, 0.20f, 1.f};
    t.danger  = {0.88f, 0.22f, 0.28f, 1.f};

    Component::UISurface btnIdle{
        .fill = {0.09f, 0.14f, 0.22f, 1.f}, .border = {0.22f, 0.34f, 0.48f, 1.f},
        .cornerRadius = 9.f, .borderWidth = 1.5f, .gradient = 0.10f, .bevelStrength = 0.22f,
        .shapeKind = ShapeKind::RoundRect
    };
    t.buttonPrimary = Style::makeStateStyle(btnIdle,
        {0.14f, 0.24f, 0.36f, 1.f}, {0.10f, 0.46f, 0.64f, 1.f}, {0.14f, 0.34f, 0.50f, 1.f},
        t.accent, t.accent);

    Component::UISurface btnSec = btnIdle;
    btnSec.fill = {0.07f, 0.10f, 0.16f, 1.f};
    btnSec.border = {0.18f, 0.25f, 0.34f, 1.f};
    t.buttonSecondary = Style::makeStateStyle(btnSec,
        {0.12f, 0.17f, 0.26f, 1.f}, {0.16f, 0.24f, 0.36f, 1.f}, {0.14f, 0.26f, 0.40f, 1.f},
        {0.46f, 0.62f, 0.80f, 1.f}, {0.42f, 0.65f, 0.92f, 1.f});

    Component::UISurface btnDanger = btnIdle;
    btnDanger.fill = {0.30f, 0.09f, 0.12f, 1.f};
    btnDanger.border = {0.68f, 0.22f, 0.26f, 1.f};
    t.buttonDanger = Style::makeStateStyle(btnDanger,
        {0.46f, 0.12f, 0.16f, 1.f}, {0.64f, 0.14f, 0.18f, 1.f}, {0.52f, 0.14f, 0.18f, 1.f},
        {1.f, 0.36f, 0.40f, 1.f}, {1.f, 0.26f, 0.32f, 1.f});

    Component::UISurface btnGhost = btnIdle;
    btnGhost.fill = {0.10f, 0.15f, 0.22f, 0.01f};
    btnGhost.border = {0.f, 0.f, 0.f, 0.f};
    btnGhost.gradient = 0.f;
    t.buttonGhost = Style::makeStateStyle(btnGhost,
        {0.16f, 0.24f, 0.36f, 0.55f}, {0.14f, 0.36f, 0.50f, 0.75f}, {0.16f, 0.30f, 0.44f, 0.65f},
        t.accent, t.accent);

    Component::UISurface slotIdle{
        .fill = {0.04f, 0.07f, 0.11f, 1.f}, .border = {0.18f, 0.26f, 0.36f, 1.f},
        .cornerRadius = 7.f, .borderWidth = 1.5f, .gradient = -0.14f, .bevelStrength = 0.08f
    };
    t.slot = Style::makeStateStyle(slotIdle,
        {0.08f, 0.14f, 0.22f, 1.f}, {0.10f, 0.22f, 0.32f, 1.f}, {0.12f, 0.26f, 0.38f, 1.f},
        t.accent, t.accent);

    t.textInput = Style::makeStateStyle(slotIdle,
        {0.06f, 0.10f, 0.16f, 1.f}, {0.06f, 0.12f, 0.20f, 1.f}, {0.07f, 0.18f, 0.28f, 1.f},
        t.accent, t.accent);
    t.textInput.focused.fill = {0.07f, 0.16f, 0.25f, 1.f};

    t.toggle = Style::makeStateStyle(slotIdle,
        {0.10f, 0.18f, 0.28f, 1.f}, {0.12f, 0.36f, 0.52f, 1.f}, {0.14f, 0.52f, 0.72f, 1.f},
        t.accent, t.accent);

    t.panel = {
        .fill = {0.05f, 0.08f, 0.13f, 1.f}, .border = {0.18f, 0.27f, 0.38f, 1.f},
        .glow = {0.0f, 0.0f, 0.0f, 0.45f}, .cornerRadius = 11.f, .borderWidth = 1.5f,
        .gradient = 0.04f, .bevelStrength = 0.16f, .glowSoftness = 14.f, .glowMargin = 14.f
    };
    t.panelGlass = t.panel;
    t.panelGlass.fill = {0.05f, 0.09f, 0.15f, 0.78f};
    t.panelGlass.border = {0.30f, 0.48f, 0.66f, 0.65f};

    t.panelElevated = t.panel;
    t.panelElevated.fill = {0.08f, 0.12f, 0.19f, 1.f};
    t.panelElevated.glow = {0.0f, 0.0f, 0.0f, 0.62f};
    t.panelElevated.glowSoftness = 18.f;
    t.panelElevated.glowMargin = 18.f;

    t.windowFrame = t.panelElevated;
    t.windowFrame.border = {0.26f, 0.40f, 0.56f, 1.f};
    t.windowFrame.borderWidth = 2.0f;

    t.tooltip = t.panelElevated;
    t.tooltip.fill = {0.04f, 0.06f, 0.10f, 0.94f};
    t.tooltip.border = {0.32f, 0.50f, 0.70f, 0.90f};
    t.tooltip.cornerRadius = 8.f;

    t.modalScrim = {
        .fill = {0.01f, 0.02f, 0.04f, 0.68f}, .border = {0.f, 0.f, 0.f, 0.f},
        .cornerRadius = 0.f, .borderWidth = 0.f, .gradient = 0.f, .bevelStrength = 0.f
    };
    t.scrollTrack = {
        .fill = {1.f, 1.f, 1.f, 0.07f}, .border = {0.f, 0.f, 0.f, 0.f},
        .cornerRadius = 4.f, .borderWidth = 0.f, .gradient = 0.f, .bevelStrength = 0.f
    };
    Component::UISurface thumbIdle{
        .fill = {0.42f, 0.54f, 0.70f, 1.f}, .border = {0.f, 0.f, 0.f, 0.f},
        .cornerRadius = 4.f, .borderWidth = 0.f, .gradient = 0.06f, .bevelStrength = 0.1f
    };
    t.scrollThumb = Style::makeStateStyle(thumbIdle,
        {0.58f, 0.72f, 0.88f, 1.f}, {0.78f, 0.88f, 1.f, 1.f}, {0.65f, 0.80f, 0.95f, 1.f},
        t.accent, t.accent);
    return t;
}

// 2. Civilization VI / Imperial Gold & Marble Strategy
inline Component::UITheme ImperialGold() {
    Component::UITheme t = ArcaneObsidian();
    const glm::vec4 gold{0.78f, 0.62f, 0.26f, 1.f};
    const glm::vec4 brightGold{0.96f, 0.80f, 0.38f, 1.f};
    t.accent  = brightGold;
    t.success = {0.26f, 0.72f, 0.42f, 1.f};
    t.warning = {0.95f, 0.74f, 0.22f, 1.f};
    t.danger  = {0.82f, 0.22f, 0.22f, 1.f};

    Component::UISurface btnIdle{
        .fill = {0.08f, 0.11f, 0.17f, 1.f}, .border = gold,
        .cornerRadius = 8.f, .borderWidth = 1.75f, .gradient = 0.12f, .bevelStrength = 0.26f,
        .shapeKind = ShapeKind::Chamfer
    };
    t.buttonPrimary = Style::makeStateStyle(btnIdle,
        {0.14f, 0.19f, 0.28f, 1.f}, {0.32f, 0.24f, 0.10f, 1.f}, {0.24f, 0.20f, 0.11f, 1.f},
        brightGold, gold);
    t.buttonPrimary.textColor = {0.96f, 0.93f, 0.84f, 1.f};

    Component::UISurface slotIdle{
        .fill = {0.05f, 0.07f, 0.11f, 1.f}, .border = {0.52f, 0.42f, 0.20f, 1.f},
        .cornerRadius = 6.f, .borderWidth = 1.5f, .gradient = -0.14f, .bevelStrength = 0.10f,
        .shapeKind = ShapeKind::Chamfer
    };
    t.slot = Style::makeStateStyle(slotIdle,
        {0.10f, 0.13f, 0.20f, 1.f}, {0.22f, 0.18f, 0.09f, 1.f}, {0.20f, 0.17f, 0.10f, 1.f},
        brightGold, gold);
    t.textInput = t.slot;
    t.toggle = Style::makeStateStyle(slotIdle,
        {0.12f, 0.16f, 0.24f, 1.f}, {0.42f, 0.32f, 0.12f, 1.f}, {0.56f, 0.44f, 0.16f, 1.f},
        brightGold, gold);

    t.panel = {
        .fill = {0.06f, 0.09f, 0.14f, 1.f}, .border = gold,
        .glow = {0.0f, 0.0f, 0.0f, 0.55f}, .cornerRadius = 10.f, .borderWidth = 2.0f,
        .gradient = 0.06f, .bevelStrength = 0.24f, .glowSoftness = 16.f, .glowMargin = 16.f,
        .shapeKind = ShapeKind::Chamfer
    };
    t.panelGlass = t.panel;
    t.panelGlass.fill = {0.06f, 0.09f, 0.14f, 0.84f};
    t.windowFrame = t.panel;
    t.windowFrame.border = brightGold;
    t.tooltip = t.panelGlass;
    t.tooltip.fill = {0.05f, 0.07f, 0.11f, 0.95f};
    return t;
}

// 3. Path of Exile / Grim Dark Iron & Crimson ARPG
inline Component::UITheme GrimIron() {
    Component::UITheme t = ArcaneObsidian();
    const glm::vec4 bronze{0.54f, 0.42f, 0.28f, 1.f};
    const glm::vec4 ember{0.88f, 0.34f, 0.18f, 1.f};
    t.accent  = ember;
    t.success = {0.26f, 0.66f, 0.32f, 1.f};
    t.warning = {0.92f, 0.62f, 0.16f, 1.f};
    t.danger  = {0.82f, 0.14f, 0.16f, 1.f};

    Component::UISurface btnIdle{
        .fill = {0.09f, 0.08f, 0.08f, 1.f}, .border = bronze,
        .cornerRadius = 6.f, .borderWidth = 1.75f, .gradient = 0.10f, .bevelStrength = 0.20f,
        .shapeKind = ShapeKind::Chamfer
    };
    t.buttonPrimary = Style::makeStateStyle(btnIdle,
        {0.16f, 0.13f, 0.12f, 1.f}, {0.34f, 0.12f, 0.10f, 1.f}, {0.28f, 0.14f, 0.10f, 1.f},
        ember, ember);
    t.buttonPrimary.textColor = {0.90f, 0.85f, 0.76f, 1.f};

    Component::UISurface slotIdle{
        .fill = {0.04f, 0.04f, 0.05f, 1.f}, .border = {0.36f, 0.30f, 0.24f, 1.f},
        .cornerRadius = 4.f, .borderWidth = 1.5f, .gradient = -0.18f, .bevelStrength = 0.06f,
        .shapeKind = ShapeKind::Chamfer
    };
    t.slot = Style::makeStateStyle(slotIdle,
        {0.10f, 0.09f, 0.09f, 1.f}, {0.26f, 0.12f, 0.09f, 1.f}, {0.22f, 0.14f, 0.10f, 1.f},
        ember, ember);
    t.textInput = t.slot;
    t.toggle = Style::makeStateStyle(slotIdle,
        {0.12f, 0.10f, 0.10f, 1.f}, {0.42f, 0.16f, 0.10f, 1.f}, {0.58f, 0.22f, 0.12f, 1.f},
        ember, ember);

    t.panel = {
        .fill = {0.05f, 0.05f, 0.06f, 1.f}, .border = bronze,
        .glow = {0.0f, 0.0f, 0.0f, 0.68f}, .cornerRadius = 8.f, .borderWidth = 2.0f,
        .gradient = 0.04f, .bevelStrength = 0.18f, .glowSoftness = 18.f, .glowMargin = 18.f,
        .shapeKind = ShapeKind::Chamfer
    };
    t.panelGlass = t.panel;
    t.panelGlass.fill = {0.05f, 0.04f, 0.05f, 0.86f};
    t.windowFrame = t.panel;
    t.tooltip = t.panelGlass;
    t.tooltip.fill = {0.03f, 0.03f, 0.04f, 0.96f};
    return t;
}

// 4. Sci-Fi / Tactical Carbon & Telemetry Teal
inline Component::UITheme TacticalSlate() {
    Component::UITheme t = ArcaneObsidian();
    const glm::vec4 teal{0.16f, 0.86f, 0.78f, 1.f};
    t.accent  = teal;
    t.success = {0.16f, 0.86f, 0.56f, 1.f};
    t.warning = {0.98f, 0.68f, 0.14f, 1.f};
    t.danger  = {0.94f, 0.24f, 0.28f, 1.f};

    Component::UISurface btnIdle{
        .fill = {0.07f, 0.09f, 0.11f, 1.f}, .border = {0.22f, 0.34f, 0.38f, 1.f},
        .cornerRadius = 3.f, .borderWidth = 1.25f, .gradient = 0.05f, .bevelStrength = 0.12f,
        .shapeKind = ShapeKind::RoundRect
    };
    t.buttonPrimary = Style::makeStateStyle(btnIdle,
        {0.10f, 0.17f, 0.20f, 1.f}, {0.10f, 0.42f, 0.42f, 1.f}, {0.10f, 0.32f, 0.34f, 1.f},
        teal, teal);

    Component::UISurface slotIdle{
        .fill = {0.04f, 0.06f, 0.08f, 1.f}, .border = {0.18f, 0.28f, 0.32f, 1.f},
        .cornerRadius = 2.f, .borderWidth = 1.0f, .gradient = -0.10f, .bevelStrength = 0.05f
    };
    t.slot = Style::makeStateStyle(slotIdle,
        {0.08f, 0.14f, 0.17f, 1.f}, {0.10f, 0.28f, 0.30f, 1.f}, {0.10f, 0.24f, 0.28f, 1.f},
        teal, teal);
    t.textInput = t.slot;
    t.toggle = Style::makeStateStyle(slotIdle,
        {0.08f, 0.16f, 0.18f, 1.f}, {0.12f, 0.48f, 0.46f, 1.f}, {0.14f, 0.62f, 0.58f, 1.f},
        teal, teal);

    t.panel = {
        .fill = {0.05f, 0.07f, 0.09f, 1.f}, .border = {0.20f, 0.34f, 0.38f, 1.f},
        .glow = {0.0f, 0.0f, 0.0f, 0.50f}, .cornerRadius = 4.f, .borderWidth = 1.25f,
        .gradient = 0.02f, .bevelStrength = 0.10f, .glowSoftness = 12.f, .glowMargin = 12.f
    };
    t.panelGlass = t.panel;
    t.panelGlass.fill = {0.04f, 0.07f, 0.10f, 0.76f};
    t.panelGlass.shapeKind = ShapeKind::Bracket;
    t.panelGlass.border = teal;
    t.windowFrame = t.panel;
    t.tooltip = t.panel;
    t.tooltip.fill = {0.03f, 0.05f, 0.07f, 0.94f};
    return t;
}

} // namespace Themes

} // namespace UI
} // namespace Lu
