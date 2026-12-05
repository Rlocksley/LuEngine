#pragma once

#include "Global.hpp"
#include "UITheme.hpp"
#include "flecs.h"
#include <cstdint>
#include <functional>
#include <string>

namespace Lu {
namespace Component {

// Linear SDF progress bar with slower-easing damage/heal trail, optional segment ticks,
// animated diagonal shimmer, leading-edge energy spark, and centered formatted label.
struct UIProgressBar {
    float value{1.f};                         // normalized [0, 1]
    glm::vec2 size{240.f, 22.f};
    float cornerRadius{6.f};
    float valueSmoothTime{0.06f};             // fast smoothing for primary fill (0 = instant)
    float trailSmoothTime{0.45f};             // slower smoothing for damage/heal delta trail (0 = off)

    glm::vec4 fillColor{0.f, 0.f, 0.f, 0.f};        // alpha 0 = UITheme::accent
    glm::vec4 fillEndColor{0.f, 0.f, 0.f, 0.f};     // alpha 0 = match fillColor
    glm::vec4 trailColor{0.96f, 0.78f, 0.24f, 0.90f};
    glm::vec4 backgroundColor{0.f, 0.f, 0.f, 0.f};  // alpha 0 = UITheme::slot.idle.fill
    glm::vec4 borderColor{0.f, 0.f, 0.f, 0.f};      // alpha 0 = UITheme::slot.idle.border

    uint32_t segments{0u};                    // >= 2 draws vertical segment divider ticks
    float shimmerSpeed{0.f};                  // > 0 animates diagonal sheen wave
    float leadingSpark{0.55f};                // leading-edge spark intensity (0 = off)
    bool showBorder{true};

    std::string label{};                      // static label (ignored when formatLabel is set)
    std::function<std::string(float)> formatLabel{};
    float fontSize{13.f};
    glm::vec4 labelColor{0.f, 0.f, 0.f, 0.f}; // alpha 0 = UITheme::textPrimary

    // Optional asset overrides (leave unset to resolve from UITheme)
    flecs::entity mesh{};
    flecs::entity surfacePipeline{};
    flecs::entity progressPipeline{};
    flecs::entity font{};
    flecs::entity fontPipeline{};
};

struct UIProgressBarState {
    flecs::entity bgTransform{};
    flecs::entity bgMesh{};
    flecs::entity trailTransform{};
    flecs::entity trailMesh{};
    flecs::entity fillTransform{};
    flecs::entity fillMesh{};
    flecs::entity textTransform{};
    flecs::entity textLeaf{};

    float displayedValue{1.f};
    float trailValue{1.f};
    float appliedValue{-1.f};
    float appliedTrail{-1.f};
    std::string appliedLabel{};
    uint32_t appliedThemeVersion{0u};
};

struct UIProgressBarDirty {};

enum class UIRadialMode : uint8_t {
    Ring = 0,
    LiquidOrb = 1,
    CooldownSweep = 2
};

// Analytical SDF radial gauge supporting:
// - Ring: angular sweep with rounded/crisp stroke (e.g. Civ VI Next-Turn wheel, circular XP)
// - LiquidOrb: Path of Exile-style life/mana globe with dual-sine animated meniscus, Fresnel rim & gloss
// - CooldownSweep: clockwise dark sector + glowing leading arm composable directly on a UIButton entity
struct UIRadialGauge {
    UIRadialMode mode{UIRadialMode::Ring};
    float value{1.f};                         // [0, 1] (for CooldownSweep: remaining fraction 1 -> 0)
    float radius{36.f};                       // used when size is {0, 0} -> {2*radius, 2*radius}
    glm::vec2 size{0.f, 0.f};                 // explicit bounding size (e.g. match UIButton size for CooldownSweep)

    float thickness{8.f};                     // Ring stroke thickness in px
    float startAngle{0.f};                    // radians, 0 = 12 o'clock
    bool clockwise{true};
    float waveAmplitude{0.038f};              // LiquidOrb meniscus wave amplitude
    float waveSpeed{2.4f};                    // LiquidOrb meniscus speed
    float rimGlowStrength{0.55f};             // LiquidOrb Fresnel rim / CooldownSweep leading arm glow
    float smoothTime{0.08f};                  // exponential smoothing (set 0 for exact CooldownSweep)

    glm::vec4 fillColor{0.f, 0.f, 0.f, 0.f};        // alpha 0 = theme accent (or dark scrim for CooldownSweep)
    glm::vec4 fillEndColor{0.f, 0.f, 0.f, 0.f};     // secondary gradient / meniscus / leading-arm glow
    glm::vec4 backColor{0.f, 0.f, 0.f, 0.f};        // alpha 0 = dark recessed backing
    glm::vec4 frameColor{0.f, 0.f, 0.f, 0.f};       // alpha 0 = theme border / accent rim
    bool showBack{true};
    bool showFrame{true};

    std::string label{};
    std::function<std::string(float)> formatLabel{};
    float fontSize{14.f};
    glm::vec4 labelColor{0.f, 0.f, 0.f, 0.f};

    uint32_t localZOffset{0u};                // CooldownSweep defaults internally to +5 if 0 so it overlays UIButton

    // Optional asset overrides
    flecs::entity mesh{};
    flecs::entity surfacePipeline{};
    flecs::entity progressPipeline{};
    flecs::entity font{};
    flecs::entity fontPipeline{};
};

struct UIRadialGaugeState {
    flecs::entity backTransform{};
    flecs::entity backMesh{};
    flecs::entity radialTransform{};
    flecs::entity radialMesh{};
    flecs::entity frameTransform{};
    flecs::entity frameMesh{};
    flecs::entity textTransform{};
    flecs::entity textLeaf{};

    float displayedValue{1.f};
    float appliedValue{-1.f};
    std::string appliedLabel{};
    uint32_t appliedThemeVersion{0u};
};

struct UIRadialGaugeDirty {};

} // namespace Component
} // namespace Lu
