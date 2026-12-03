#pragma once

#include "Global.hpp"
#include "flecs.h"
#include "UITheme.hpp"
#include <cstdint>
#include <string>

namespace Lu {
namespace Component {

// Linear progress / resource bar with delayed damage-lag trail, animated diagonal sheen,
// leading-edge glow spark, and vertical segment dividers (WoW health/cast, Civ6 production).
//
//      bar (Transform2D, Transform2DGpu, UIProgressBar, UIProgressBarState, UIRect)
//       |- background (Transform2D -> Mesh2D, recessed SDF frame)
//       |- trail      (Transform2D -> Mesh2D, slower-easing damage/heal delta bar)
//       |- fill       (Transform2D -> Mesh2D, mesh2d_ui_progress.frag mode 0)
//       `- text       (Transform2D -> Text2D)
struct UIProgressBar {
    float value{1.f};               // 0..1
    float trailSmoothTime{0.45f};   // seconds for damage/heal delta bar to catch up (0 disables)
    glm::vec2 size{220.f, 20.f};
    float cornerRadius{5.f};
    float borderWidth{1.5f};
    uint32_t segments{0u};          // >= 2 draws vertical segment dividers
    float shimmerSpeed{1.0f};       // > 0 animated diagonal energy sheen
    float leadingGlow{0.8f};

    glm::vec4 backgroundColor{0.04f, 0.06f, 0.10f, 1.f};
    glm::vec4 borderColor{0.22f, 0.30f, 0.42f, 1.f};
    glm::vec4 fillColor{0.76f, 0.16f, 0.20f, 1.f};
    glm::vec4 fillEndColor{0.94f, 0.32f, 0.26f, 1.f};
    glm::vec4 trailColor{0.96f, 0.78f, 0.28f, 0.85f};

    std::string label;
    glm::vec4 textColor{0.96f, 0.98f, 1.f, 1.f};
    float fontSize{14.f};
};

struct UIProgressBarState {
    flecs::entity bgTransform;
    flecs::entity bgMesh;
    flecs::entity trailTransform;
    flecs::entity trailMesh;
    flecs::entity fillTransform;
    flecs::entity fillMesh;
    flecs::entity textTransform;
    flecs::entity textLeaf;

    float trailValue{1.f};
    float appliedValue{1.f};
    float appliedTrail{1.f};
    std::string appliedLabel;
};

enum class UIRadialMode : uint8_t {
    Ring          = 1,  // Circular progress ring (Civ6 Next Turn wheel / cast ring)
    LiquidOrb     = 2,  // Animated dual-sine liquid meniscus globe (Path of Exile HP/Mana orbs)
    CooldownSweep = 3   // Clockwise translucent cooldown sweep + glowing arm (WoW/PoE action bars)
};

// Radial ring gauge, liquid orb, or cooldown clock-sweep overlay powered by mesh2d_ui_progress.frag.
//
//      gauge (Transform2D, Transform2DGpu, UIRadialGauge, UIRadialGaugeState, UIRect)
//       |- back     (Transform2D -> Mesh2D, dark orb/ring backdrop)
//       |- radial   (Transform2D -> Mesh2D, mesh2d_ui_progress.frag mode 1/2/3)
//       |- frame    (Transform2D -> Mesh2D, ornate circular SDF border)
//       `- text     (Transform2D -> Text2D)
struct UIRadialGauge {
    UIRadialMode mode{UIRadialMode::Ring};
    float value{0.f};               // 0..1 (for CooldownSweep: remaining fraction 1 -> 0)
    float radius{28.f};
    float thickness{6.f};           // Ring thickness px | CooldownSweep corner radius px
    float waveAmplitude{3.5f};      // LiquidOrb meniscus wave amplitude px
    float startAngle{-1.5707963f};  // -PI/2 = 12 o'clock
    bool clockwise{true};
    float animSpeed{2.2f};
    float glowIntensity{0.75f};

    glm::vec4 backColor{0.03f, 0.05f, 0.08f, 0.65f};
    glm::vec4 color{0.78f, 0.14f, 0.18f, 1.f};
    glm::vec4 secondaryColor{0.96f, 0.34f, 0.28f, 1.f};
    glm::vec4 frameColor{0.42f, 0.36f, 0.24f, 1.f};
    float frameWidth{2.f};
    uint32_t layerOffset{0u};       // set to 4 when composing CooldownSweep over a UIButton!

    std::string text;
    glm::vec4 textColor{0.96f, 0.98f, 1.f, 1.f};
    float fontSize{15.f};
};

struct UIRadialGaugeState {
    flecs::entity backTransform;
    flecs::entity backMesh;
    flecs::entity radialTransform;
    flecs::entity radialMesh;
    flecs::entity frameTransform;
    flecs::entity frameMesh;
    flecs::entity textTransform;
    flecs::entity textLeaf;

    float appliedValue{-1.f};
    std::string appliedText;
};

} // namespace Component
} // namespace Lu
