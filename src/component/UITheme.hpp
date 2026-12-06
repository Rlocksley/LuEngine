#pragma once

#include "Global.hpp"
#include "flecs.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace Lu {

namespace UI {

    // Standardized positionZ Layer Bands (see UIStrategy.md Section 3.2)
    namespace Layer {
        inline constexpr uint32_t CanvasBackdrop = 100u;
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
    }

    namespace DefaultAsset {
        inline constexpr const char* QuadMesh         = "Mesh2D::UIQuad";
        inline constexpr const char* CrispSurfacePipe = "Mesh2DPipe::UISurfaceCrisp";
        inline constexpr const char* GlassSurfacePipe = "Mesh2DPipe::UISurfaceGlass";
        inline constexpr const char* SoftPipe         = "Mesh2DPipe::UISoft";
        inline constexpr const char* ProgressPipe     = "Mesh2DPipe::UIProgress";
        inline constexpr const char* EdgePipe         = "Mesh2DPipe::UIEdge";
        inline constexpr const char* Font             = "Font::UIDefault";
        inline constexpr const char* FontPipe         = "FontPipe::UIDefault";
    }

    namespace ShapeKind {
        inline constexpr uint8_t RoundRect       = 0u;
        inline constexpr uint8_t TopRoundRect    = 16u;
        inline constexpr uint8_t BottomRoundRect = 17u;
        inline constexpr uint8_t LeftRoundRect   = 18u;
        inline constexpr uint8_t RightRoundRect  = 19u;
        inline constexpr uint8_t Chamfer         = 20u;
        inline constexpr uint8_t Hexagon         = 21u;
        inline constexpr uint8_t Diamond         = 22u;
        inline constexpr uint8_t Bracket         = 23u;
    }

    namespace IconKind {
        inline constexpr uint8_t None         = 0u;
        inline constexpr uint8_t Check        = 1u;
        inline constexpr uint8_t ChevronDown  = 2u;
        inline constexpr uint8_t ChevronUp    = 3u;
        inline constexpr uint8_t Cross        = 4u;
        inline constexpr uint8_t ChevronRight = 5u;
        inline constexpr uint8_t ChevronLeft  = 6u;
        inline constexpr uint8_t Plus         = 7u;
        inline constexpr uint8_t Minus        = 8u;
        inline constexpr uint8_t Search       = 9u;
        inline constexpr uint8_t Lock         = 10u;
        inline constexpr uint8_t Star         = 11u;
        inline constexpr uint8_t Gear         = 12u;
        inline constexpr uint8_t GripDots     = 13u;
        inline constexpr uint8_t SortAsc      = 14u;
        inline constexpr uint8_t SortDesc     = 15u;
    }

    // Converts sRGB 0..1 RGBA to linear RGBA for sRGB swapchain shaders.
    inline glm::vec4 srgb(const float r, const float g, const float b, const float a = 1.f) {
        auto toLin = [](const float c) {
            return (c <= 0.04045f) ? (c / 12.92f) : std::pow((c + 0.055f) / 1.055f, 2.4f);
        };
        return {toLin(r), toLin(g), toLin(b), a};
    }

} // namespace UI

namespace Component {

    // Computed pixel bounding box published by UI widgets for layout/anchoring.
    struct UIRect {
        glm::vec2 size{0.f, 0.f};
    };

    // Reusable SDF surface description.
    struct UISurface {
        glm::vec4 fill{0.025f, 0.045f, 0.080f, 1.f};    // alpha < 1.f auto-routes to Pass 2 transparentSurfacePipeline
        glm::vec4 border{0.10f, 0.18f, 0.28f, 1.f};
        glm::vec4 glow{0.04f, 0.48f, 0.85f, 0.f};       // alpha 0 = no glow layer
        float cornerRadius{8.f};
        float borderWidth{1.5f};
        float gradient{0.08f};                          // + raised bevel, - recessed inset
        float bevelStrength{0.20f};                     // 1 px inner top specular rim catch
        float glowSoftness{10.f};
        float glowMargin{12.f};
        float pulseSpeed{0.f};                          // > 0 enables camera.time breathing glow
        uint8_t shapeKind{UI::ShapeKind::RoundRect};    // 0=RoundRect, 20=Chamfer, 21=Hex, 22=Diamond, 23=Bracket
        float offsetY{0.f};                             // micro-interaction dip/lift
    };

    // Automatic state-driven styling (zero callback boilerplate).
    struct UIStateStyle {
        UISurface idle;
        UISurface hover;
        UISurface pressed;
        UISurface selected;
        UISurface disabled;
        UISurface focused;
        glm::vec4 textColor{0.84f, 0.90f, 0.96f, 1.f};
        glm::vec4 textDisabledColor{0.20f, 0.24f, 0.30f, 1.f};
        float transitionTime{0.08f};                    // exponential smoothing in seconds (0 = instant)
    };

    // Global Singleton resolved automatically when widget assets/styles are left unset.
    struct UITheme {
        uint32_t version{1u};                           // bumped on theme switch for zero-rebuild widget refresh

        // Registered GPU assets (auto-populated by App::useDefaultUI / Lu::UI::registerDefaults)
        flecs::entity quadMesh;
        flecs::entity crispSurfacePipeline;             // Pass 1: alphaToCoverage = true
        flecs::entity transparentSurfacePipeline;       // Pass 2: Z-sorted translucent glass
        flecs::entity softPipeline;                     // Pass 2: shadows / glows
        flecs::entity progressPipeline;                 // Pass 2: bars / orbs / sweeps
        flecs::entity edgePipeline;                     // Pass 2: graph splines
        flecs::entity font;
        flecs::entity fontPipeline;                     // Pass 2: font_clip

        // Semantic style tokens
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

        // Text defaults
        glm::vec4 textPrimary{0.84f, 0.90f, 0.96f, 1.f};
        glm::vec4 textMuted{0.34f, 0.42f, 0.52f, 1.f};

        // Semantic palette
        glm::vec4 accent{0.04f, 0.48f, 0.85f, 1.f};
        glm::vec4 success{0.04f, 0.56f, 0.18f, 1.f};
        glm::vec4 warning{0.86f, 0.48f, 0.04f, 1.f};
        glm::vec4 danger{0.76f, 0.06f, 0.08f, 1.f};
        std::array<glm::vec4, 6> rarityColors{
            UI::srgb(0.68f, 0.72f, 0.76f, 1.f), // Common
            UI::srgb(0.24f, 0.82f, 0.36f, 1.f), // Uncommon
            UI::srgb(0.22f, 0.56f, 0.98f, 1.f), // Rare
            UI::srgb(0.68f, 0.32f, 0.96f, 1.f), // Epic
            UI::srgb(0.98f, 0.62f, 0.14f, 1.f), // Legendary
            UI::srgb(0.86f, 0.38f, 0.18f, 1.f)  // Unique
        };
    };

} // namespace Component

namespace UI {

namespace Style {

    inline const Component::UITheme* tryGetTheme(flecs::world w) {
        return w.try_get<Component::UITheme>();
    }

    inline flecs::entity resolveMesh(flecs::world w, flecs::entity overrideMesh) {
        if (overrideMesh.id() != 0) return overrideMesh;
        if (const auto* th = tryGetTheme(w)) {
            if (th->quadMesh.id() != 0) return th->quadMesh;
        }
        return w.lookup(DefaultAsset::QuadMesh);
    }

    // Automatic Pass 1 vs Pass 2 selection based on fill alpha!
    inline flecs::entity resolveSurfacePipeline(flecs::world w, flecs::entity overridePipe, const float fillAlpha) {
        if (overridePipe.id() != 0) return overridePipe;
        const bool translucent = (fillAlpha < 0.999f);
        if (const auto* th = tryGetTheme(w)) {
            if (translucent && th->transparentSurfacePipeline.id() != 0) return th->transparentSurfacePipeline;
            if (!translucent && th->crispSurfacePipeline.id() != 0) return th->crispSurfacePipeline;
        }
        return w.lookup(translucent ? DefaultAsset::GlassSurfacePipe : DefaultAsset::CrispSurfacePipe);
    }

    inline flecs::entity resolveSoftPipeline(flecs::world w, flecs::entity overridePipe) {
        if (overridePipe.id() != 0) return overridePipe;
        if (const auto* th = tryGetTheme(w)) {
            if (th->softPipeline.id() != 0) return th->softPipeline;
        }
        return w.lookup(DefaultAsset::SoftPipe);
    }

    inline flecs::entity resolveProgressPipeline(flecs::world w, flecs::entity overridePipe) {
        if (overridePipe.id() != 0) return overridePipe;
        if (const auto* th = tryGetTheme(w)) {
            if (th->progressPipeline.id() != 0) return th->progressPipeline;
        }
        return w.lookup(DefaultAsset::ProgressPipe);
    }

    inline flecs::entity resolveEdgePipeline(flecs::world w, flecs::entity overridePipe) {
        if (overridePipe.id() != 0) return overridePipe;
        if (const auto* th = tryGetTheme(w)) {
            if (th->edgePipeline.id() != 0) return th->edgePipeline;
        }
        return w.lookup(DefaultAsset::EdgePipe);
    }

    inline flecs::entity resolveFont(flecs::world w, flecs::entity overrideFont) {
        if (overrideFont.id() != 0) return overrideFont;
        if (const auto* th = tryGetTheme(w)) {
            if (th->font.id() != 0) return th->font;
        }
        return w.lookup(DefaultAsset::Font);
    }

    inline flecs::entity resolveFontPipeline(flecs::world w, flecs::entity overridePipe) {
        if (overridePipe.id() != 0) return overridePipe;
        if (const auto* th = tryGetTheme(w)) {
            if (th->fontPipeline.id() != 0) return th->fontPipeline;
        }
        return w.lookup(DefaultAsset::FontPipe);
    }

    inline glm::vec4 encodeSurfaceParams(const Component::UISurface& s) {
        const float clampedGrad = std::clamp(s.gradient, -1.f, 1.f);
        return {
            s.cornerRadius,
            s.borderWidth,
            std::clamp(s.bevelStrength, 0.f, 1.f),
            static_cast<float>(s.shapeKind) * 4.f + clampedGrad
        };
    }

    // Encodes an analytical SDF vector icon (UI::IconKind 1..15) for mesh2d_ui_surface.frag.
    inline glm::vec4 encodeIconParams(const uint8_t iconKind, const float strokeWidth = 2.2f) {
        return {0.f, strokeWidth, 0.f, static_cast<float>(iconKind) * 4.f};
    }

    inline glm::vec4 encodeSoftParams(const Component::UISurface& s) {
        return {
            s.cornerRadius,
            s.glowMargin,
            std::max(s.glowSoftness, 1.f),
            static_cast<float>(s.shapeKind) * 4.f
        };
    }

    inline glm::vec4 encodeSoftExtra(const Component::UISurface& s, const float shadowOffsetY = 0.f) {
        return {s.pulseSpeed, shadowOffsetY, 0.55f, 0.f};
    }

    inline Component::UISurface lerpSurface(const Component::UISurface& a, const Component::UISurface& b, const float t) {
        Component::UISurface out = b;
        out.fill          = glm::mix(a.fill, b.fill, t);
        out.border        = glm::mix(a.border, b.border, t);
        out.glow          = glm::mix(a.glow, b.glow, t);
        out.cornerRadius  = glm::mix(a.cornerRadius, b.cornerRadius, t);
        out.borderWidth   = glm::mix(a.borderWidth, b.borderWidth, t);
        out.gradient      = glm::mix(a.gradient, b.gradient, t);
        out.bevelStrength = glm::mix(a.bevelStrength, b.bevelStrength, t);
        out.glowSoftness  = glm::mix(a.glowSoftness, b.glowSoftness, t);
        out.glowMargin    = glm::mix(a.glowMargin, b.glowMargin, t);
        out.pulseSpeed    = glm::mix(a.pulseSpeed, b.pulseSpeed, t);
        out.offsetY       = glm::mix(a.offsetY, b.offsetY, t);
        return out;
    }

} // namespace Style

namespace Themes {

    inline Component::UIStateStyle makeButtonStyle(const Component::UISurface& base,
                                                   const glm::vec4& accent,
                                                   const glm::vec4& textCol) {
        Component::UIStateStyle st{};
        st.idle = base;
        st.hover = base;
        st.hover.fill   = glm::vec4(glm::vec3(base.fill) * 1.25f + glm::vec3(accent) * 0.08f, base.fill.a);
        st.hover.border = glm::mix(base.border, accent, 0.55f);
        st.hover.glow   = glm::vec4(glm::vec3(accent), 0.35f);
        st.hover.offsetY = -1.f;

        st.pressed = base;
        st.pressed.fill = glm::vec4(glm::vec3(base.fill) * 0.78f, base.fill.a);
        st.pressed.border = accent;
        st.pressed.gradient = -std::abs(base.gradient) - 0.06f;
        st.pressed.glow = glm::vec4(glm::vec3(accent), 0.22f);
        st.pressed.offsetY = 1.5f;

        st.selected = st.hover;
        st.selected.border = accent;
        st.selected.glow = glm::vec4(glm::vec3(accent), 0.45f);
        st.selected.offsetY = 0.f;

        st.disabled = base;
        st.disabled.fill   = glm::vec4(glm::vec3(base.fill) * 0.55f, base.fill.a * 0.85f);
        st.disabled.border = glm::vec4(glm::vec3(base.border) * 0.45f, base.border.a * 0.65f);
        st.disabled.glow.a = 0.f;

        st.focused = base;
        st.focused.border = accent;
        st.focused.glow = glm::vec4(glm::vec3(accent), 0.40f);
        st.focused.pulseSpeed = 0.65f;

        st.textColor = textCol;
        st.textDisabledColor = glm::vec4(glm::vec3(textCol) * 0.42f, 0.75f);
        return st;
    }

    inline Component::UITheme ArcaneObsidian() {
        Component::UITheme t{};
        t.accent  = srgb(0.24f, 0.76f, 0.98f, 1.f);
        t.success = srgb(0.22f, 0.82f, 0.48f, 1.f);
        t.warning = srgb(0.96f, 0.74f, 0.20f, 1.f);
        t.danger  = srgb(0.92f, 0.28f, 0.32f, 1.f);
        t.textPrimary = srgb(0.93f, 0.96f, 0.99f, 1.f);
        t.textMuted   = srgb(0.58f, 0.68f, 0.78f, 1.f);

        t.panel = {
            .fill = srgb(0.09f, 0.12f, 0.18f, 1.f),
            .border = srgb(0.26f, 0.36f, 0.48f, 1.f),
            .glow = srgb(0.02f, 0.04f, 0.08f, 0.55f),
            .cornerRadius = 10.f, .borderWidth = 1.5f, .gradient = 0.07f, .bevelStrength = 0.24f,
            .glowSoftness = 14.f, .glowMargin = 14.f, .shapeKind = ShapeKind::RoundRect
        };
        t.panelGlass = t.panel;
        t.panelGlass.fill = srgb(0.10f, 0.15f, 0.24f, 0.72f);
        t.panelGlass.border = srgb(0.36f, 0.68f, 0.92f, 0.85f);
        t.panelGlass.glow = srgb(0.18f, 0.62f, 0.95f, 0.28f);

        t.panelElevated = t.panel;
        t.panelElevated.fill = srgb(0.12f, 0.16f, 0.24f, 1.f);
        t.panelElevated.border = srgb(0.34f, 0.48f, 0.64f, 1.f);

        t.windowFrame = t.panelElevated;
        t.windowFrame.cornerRadius = 12.f;

        t.tooltip = t.panelElevated;
        t.tooltip.fill = srgb(0.07f, 0.10f, 0.16f, 0.96f);
        t.tooltip.border = t.accent;
        t.tooltip.glow = srgb(0.12f, 0.55f, 0.85f, 0.32f);

        t.modalScrim = {.fill = srgb(0.02f, 0.03f, 0.06f, 0.68f), .cornerRadius = 0.f, .borderWidth = 0.f, .gradient = 0.f, .bevelStrength = 0.f};
        t.scrollTrack = {.fill = srgb(0.05f, 0.07f, 0.11f, 0.9f), .border = srgb(0.16f, 0.22f, 0.30f, 0.8f), .cornerRadius = 4.f, .borderWidth = 1.f, .gradient = -0.06f};

        Component::UISurface btnPrim = t.panelElevated;
        btnPrim.fill = srgb(0.14f, 0.28f, 0.44f, 1.f);
        btnPrim.border = srgb(0.32f, 0.64f, 0.90f, 1.f);
        btnPrim.cornerRadius = 8.f;
        t.buttonPrimary = makeButtonStyle(btnPrim, t.accent, t.textPrimary);

        Component::UISurface btnSec = t.panel;
        btnSec.fill = srgb(0.13f, 0.17f, 0.25f, 1.f);
        btnSec.cornerRadius = 8.f;
        t.buttonSecondary = makeButtonStyle(btnSec, t.accent, t.textPrimary);

        Component::UISurface btnDanger = btnPrim;
        btnDanger.fill = srgb(0.42f, 0.12f, 0.15f, 1.f);
        btnDanger.border = t.danger;
        t.buttonDanger = makeButtonStyle(btnDanger, t.danger, t.textPrimary);

        Component::UISurface btnGhost = btnSec;
        btnGhost.fill.a = 0.0f;
        btnGhost.border.a = 0.0f;
        t.buttonGhost = makeButtonStyle(btnGhost, t.accent, t.textPrimary);

        Component::UISurface slotSurf = t.panel;
        slotSurf.fill = srgb(0.06f, 0.09f, 0.14f, 1.f);
        slotSurf.gradient = -0.08f;
        slotSurf.cornerRadius = 6.f;
        t.slot = makeButtonStyle(slotSurf, t.accent, t.textPrimary);
        t.textInput = t.slot;
        t.toggle = t.buttonSecondary;
        t.scrollThumb = t.buttonSecondary;
        return t;
    }

    inline Component::UITheme ImperialGold() {
        Component::UITheme t = ArcaneObsidian();
        t.accent  = srgb(0.84f, 0.68f, 0.30f, 1.f);
        t.success = srgb(0.32f, 0.76f, 0.44f, 1.f);
        t.warning = srgb(0.95f, 0.68f, 0.22f, 1.f);
        t.danger  = srgb(0.82f, 0.24f, 0.22f, 1.f);
        t.textPrimary = srgb(0.96f, 0.93f, 0.85f, 1.f);
        t.textMuted   = srgb(0.72f, 0.66f, 0.54f, 1.f);

        t.panel = {
            .fill = srgb(0.08f, 0.12f, 0.20f, 1.f),
            .border = srgb(0.78f, 0.64f, 0.29f, 1.f),
            .glow = srgb(0.03f, 0.02f, 0.01f, 0.62f),
            .cornerRadius = 11.f, .borderWidth = 2.0f, .gradient = 0.09f, .bevelStrength = 0.32f,
            .glowSoftness = 14.f, .glowMargin = 14.f, .shapeKind = ShapeKind::Chamfer
        };
        t.panelGlass = t.panel;
        t.panelGlass.fill = srgb(0.09f, 0.14f, 0.24f, 0.74f);
        t.panelGlass.glow = srgb(0.84f, 0.68f, 0.30f, 0.28f);

        t.panelElevated = t.panel;
        t.panelElevated.fill = srgb(0.11f, 0.16f, 0.26f, 1.f);
        t.windowFrame = t.panelElevated;
        t.tooltip = t.panelElevated;
        t.tooltip.fill = srgb(0.07f, 0.10f, 0.17f, 0.96f);

        Component::UISurface btnPrim = t.panelElevated;
        btnPrim.fill = srgb(0.18f, 0.24f, 0.36f, 1.f);
        btnPrim.cornerRadius = 8.f;
        t.buttonPrimary = makeButtonStyle(btnPrim, t.accent, t.textPrimary);
        t.buttonSecondary = makeButtonStyle(t.panel, t.accent, t.textPrimary);
        t.slot = makeButtonStyle(t.panel, t.accent, t.textPrimary);
        t.slot.idle.gradient = -0.09f;
        t.textInput = t.slot;
        t.toggle = t.buttonSecondary;
        t.scrollThumb = t.buttonPrimary;
        return t;
    }

    inline Component::UITheme GrimIron() {
        Component::UITheme t = ArcaneObsidian();
        t.accent  = srgb(0.82f, 0.34f, 0.20f, 1.f);
        t.success = srgb(0.30f, 0.72f, 0.34f, 1.f);
        t.warning = srgb(0.90f, 0.62f, 0.18f, 1.f);
        t.danger  = srgb(0.84f, 0.16f, 0.18f, 1.f);
        t.textPrimary = srgb(0.90f, 0.87f, 0.82f, 1.f);
        t.textMuted   = srgb(0.58f, 0.54f, 0.49f, 1.f);

        t.panel = {
            .fill = srgb(0.10f, 0.09f, 0.09f, 1.f),
            .border = srgb(0.46f, 0.36f, 0.26f, 1.f),
            .glow = srgb(0.02f, 0.01f, 0.01f, 0.70f),
            .cornerRadius = 9.f, .borderWidth = 2.0f, .gradient = 0.06f, .bevelStrength = 0.26f,
            .glowSoftness = 14.f, .glowMargin = 14.f, .shapeKind = ShapeKind::Chamfer
        };
        t.panelGlass = t.panel;
        t.panelGlass.fill = srgb(0.12f, 0.10f, 0.10f, 0.74f);
        t.panelGlass.glow = srgb(0.82f, 0.34f, 0.20f, 0.26f);

        t.panelElevated = t.panel;
        t.panelElevated.fill = srgb(0.14f, 0.12f, 0.11f, 1.f);
        t.windowFrame = t.panelElevated;
        t.tooltip = t.panelElevated;

        Component::UISurface btnPrim = t.panelElevated;
        btnPrim.fill = srgb(0.28f, 0.12f, 0.10f, 1.f);
        btnPrim.border = srgb(0.74f, 0.46f, 0.26f, 1.f);
        t.buttonPrimary = makeButtonStyle(btnPrim, t.accent, t.textPrimary);
        t.buttonSecondary = makeButtonStyle(t.panel, t.accent, t.textPrimary);
        t.slot = makeButtonStyle(t.panel, t.accent, t.textPrimary);
        t.slot.idle.fill = srgb(0.06f, 0.05f, 0.05f, 1.f);
        t.slot.idle.gradient = -0.10f;
        t.textInput = t.slot;
        t.toggle = t.buttonSecondary;
        t.scrollThumb = t.buttonSecondary;
        return t;
    }

    inline Component::UITheme TacticalSlate() {
        Component::UITheme t = ArcaneObsidian();
        t.accent  = srgb(0.16f, 0.86f, 0.76f, 1.f);
        t.success = srgb(0.24f, 0.86f, 0.56f, 1.f);
        t.warning = srgb(0.98f, 0.68f, 0.16f, 1.f);
        t.danger  = srgb(0.96f, 0.28f, 0.30f, 1.f);
        t.textPrimary = srgb(0.92f, 0.96f, 0.96f, 1.f);
        t.textMuted   = srgb(0.54f, 0.62f, 0.64f, 1.f);

        t.panel = {
            .fill = srgb(0.08f, 0.10f, 0.11f, 1.f),
            .border = srgb(0.24f, 0.34f, 0.36f, 1.f),
            .glow = srgb(0.01f, 0.03f, 0.04f, 0.50f),
            .cornerRadius = 3.f, .borderWidth = 1.2f, .gradient = 0.04f, .bevelStrength = 0.16f,
            .glowSoftness = 10.f, .glowMargin = 10.f, .shapeKind = ShapeKind::RoundRect
        };
        t.panelGlass = t.panel;
        t.panelGlass.fill = srgb(0.09f, 0.12f, 0.14f, 0.68f);
        t.panelGlass.border = t.accent;
        t.panelGlass.glow = srgb(0.16f, 0.86f, 0.76f, 0.24f);
        t.panelGlass.shapeKind = ShapeKind::Bracket;

        t.panelElevated = t.panel;
        t.panelElevated.fill = srgb(0.11f, 0.14f, 0.16f, 1.f);
        t.windowFrame = t.panelElevated;
        t.tooltip = t.panelElevated;

        Component::UISurface btnPrim = t.panelElevated;
        btnPrim.fill = srgb(0.10f, 0.26f, 0.26f, 1.f);
        btnPrim.border = t.accent;
        t.buttonPrimary = makeButtonStyle(btnPrim, t.accent, t.textPrimary);
        t.buttonSecondary = makeButtonStyle(t.panel, t.accent, t.textPrimary);
        t.slot = makeButtonStyle(t.panel, t.accent, t.textPrimary);
        t.slot.idle.gradient = -0.06f;
        t.textInput = t.slot;
        t.toggle = t.buttonSecondary;
        t.scrollThumb = t.buttonPrimary;
        return t;
    }

} // namespace Themes

} // namespace UI
} // namespace Lu
