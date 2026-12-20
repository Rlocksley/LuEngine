#pragma once

#include "Global.hpp"
#include "flecs.h"
#include "component/Text2D.hpp"

#include <cstdint>
#include <string>

namespace Lu {

    enum class WorldUISpace : uint32_t {
        ScreenSpaceProjected     = 0, // 3D anchor projected to crisp 2D screen pixels (always upright)
        WorldBillboardSpherical  = 1, // Faces camera on all axes (true 3D sprite/text)
        WorldBillboardCylindricalY = 2, // Rotates around world +Y only (stays upright relative to world)
        WorldOriented3D          = 3  // Fixed 3D rotation from entity TransformGpu matrix
    };

    enum class WorldUIScaleMode : uint32_t {
        ConstantScreenSize = 0, // Uniform pixel size regardless of camera distance
        WorldMeters        = 1, // True physical size in world meters (shrinks with perspective)
        ClampedPerspective = 2  // Scales with distance, clamped between minScale and maxScale
    };

    enum class WorldUIDepthMode : uint32_t {
        DepthTested     = 0, // Occluded cleanly by 3D geometry via depthMaps[frameIndex]
        DepthTestedXRay = 1, // Visible behind walls at reduced xRayAlpha
        AlwaysOnTop     = 2  // Ignores 3D scene depth (nameplates / HUD markers)
    };

    enum class WorldSpriteKind : uint32_t {
        Texture         = 0, // Sample RGBA texture / emoji atlas / sprite sheet via uvRect
        SdfRoundedRect  = 1, // Crisp rounded rectangle / pill / border frame
        SdfCircle       = 2, // Solid or ringed circle / dot / ping indicator
        SdfProgressBar  = 3, // Horizontal bar with fillAmount + delayedFillAmount (damage trail)
        SdfRadialGauge  = 4, // Circular cooldown / stamina / awareness ring
        SdfQuestionMark = 5, // Analytical crisp '?' (NPC curious / investigating)
        SdfExclamation  = 6, // Analytical crisp '!' (NPC alerted / quest marker)
        SdfHeart        = 7, // Analytical heart icon
        SdfStar         = 8, // Analytical star / buff icon
        SdfDiamond      = 9, // Waypoint / objective diamond
        SdfArrow        = 10 // Directional chevron / pointer
    };

    enum class WorldAnimPreset : uint32_t {
        None            = 0,
        PopWobble       = 1, // Spring scale-up overshoot + damped Z-rotation wobble (NPC '?' / '!')
        PopBounce       = 2, // Squash-and-stretch elastic bounce in
        DamageNumberArc = 3, // Upward ballistic hop + punch scale + gravity fall + late fade
        PulseAlert      = 4, // Smooth breathing scale/glow pulse (looping while Active)
        FloatBob        = 5, // Gentle sinusoidal vertical hover (loot / quest icons)
        Shake           = 6, // High-frequency damped shake (critical hit / shield break)
        Typewriter      = 7, // Reveals WorldText3D glyphs left-to-right sequentially
        SlideFadeIn     = 8, // Subtle upward slide + alpha fade in
        ShrinkPopOut    = 9  // Anticipation swell -> quick shrink to 0 + fade out
    };

    enum class WorldAnimState : uint8_t {
        Hidden   = 0,
        Entering = 1,
        Active   = 2,
        Exiting  = 3,
        Finished = 4
    };

    namespace Component {

        // Shared spatial & display policy for world-space 2D UI.
        // May sit on the same entity as WorldText3D / WorldSprite3D OR on an ancestor entity.
        // REQUIREMENT: The entity (or nearest ancestor carrying WorldAnchor3D) MUST have both
        // Component::Transform and Component::TransformGpu. There is no inline worldPos fallback.
        struct WorldAnchor3D {
            glm::vec3 offset{0.0f, 2.0f, 0.0f};
            WorldUISpace space{WorldUISpace::WorldBillboardSpherical};
            WorldUIScaleMode scaleMode{WorldUIScaleMode::ConstantScreenSize};
            WorldUIDepthMode depthMode{WorldUIDepthMode::DepthTested};
            float xRayAlpha{0.25f};
            float minScale{0.5f};
            float maxScale{1.5f};
            float referenceDistance{10.0f};
            float fadeStartDistance{25.0f};
            float fadeEndDistance{40.0f};
            float maxDistance{45.0f};
            int32_t sortBias{0};
            bool clampToScreenEdge{false};
            float screenEdgeMargin{48.0f};
            bool visible{true};
            int32_t boneIndex{-1}; // Optional Skeleton node/bone index (-1 = entity root)
        };

        // Texture/emoji or analytical SDF 2D object anchored in 3D space via mandatory TransformGpu.
        struct WorldSprite3D {
            WorldSpriteKind kind{WorldSpriteKind::SdfRoundedRect};
            flecs::entity texture{};
            glm::vec4 uvRect{0.0f, 0.0f, 1.0f, 1.0f};
            glm::vec2 size{1.0f, 1.0f};
            glm::vec2 pivot{0.5f, 0.5f};
            glm::vec2 screenOffsetPx{0.0f, 0.0f};
            glm::vec4 color{1.0f, 1.0f, 1.0f, 1.0f};
            glm::vec4 secondaryColor{0.12f, 0.12f, 0.15f, 0.85f};
            glm::vec4 borderColor{0.0f, 0.0f, 0.0f, 0.9f};
            float fillAmount{1.0f};
            float delayedFillAmount{1.0f};
            float cornerRadius{0.2f};
            float borderWidth{0.04f};
            float rotationRad{0.0f};
        };

        // Crisp SDF text anchored in 3D space via mandatory TransformGpu.
        struct WorldText3D {
            std::string text;
            flecs::entity font{};
            glm::vec4 color{1.0f, 1.0f, 1.0f, 1.0f};
            glm::vec4 outlineColor{0.0f, 0.0f, 0.0f, 0.95f};
            float outlineWidth{0.12f};
            glm::vec4 shadowColor{0.0f, 0.0f, 0.0f, 0.55f};
            glm::vec2 shadowOffsetPx{1.5f, 1.5f};
            float fontSize{20.0f};
            float lineSpacing{1.1f};
            TextAlign align{TextAlign::Center};
            float maxWidth{0.0f};
            glm::vec2 pivot{0.5f, 0.5f};
            glm::vec2 screenOffsetPx{0.0f, 0.0f};
            float rotationRad{0.0f};
            bool showBackground{false};
            glm::vec4 backgroundColor{0.06f, 0.07f, 0.10f, 0.72f};
            glm::vec2 backgroundPadding{10.0f, 4.0f};
            float backgroundCornerRadius{6.0f};
        };

        // Composable spring / wobble / arc / typewriter popup animation component.
        struct WorldPopupAnim {
            WorldAnimPreset preset{WorldAnimPreset::PopWobble};
            WorldAnimState state{WorldAnimState::Entering};
            float enterDuration{0.45f};
            float holdDuration{0.0f}; // 0 = stay Active indefinitely; >0 = auto-exit
            float exitDuration{0.25f};
            float elapsed{0.0f};
            float amplitude{1.0f};
            float frequency{14.0f};
            float springStiffness{220.0f};
            float springDamping{14.0f};
            glm::vec2 arcVelocity{0.8f, 2.6f};
            bool autoDestroyOnFinish{false};
            uint32_t triggerCounter{0};
        };

        // Internal runtime evaluation output maintained by WorldUIModule.
        // Keeps WorldText3D / WorldSprite3D immutable so animations replay cleanly.
        struct WorldUIAnimRuntime {
            glm::vec2 scaleMul{1.0f, 1.0f};
            float rotationOffset{0.0f};
            glm::vec3 offsetDelta{0.0f, 0.0f, 0.0f};
            glm::vec2 screenOffsetDelta{0.0f, 0.0f};
            float alphaMul{1.0f};
            uint32_t revealCount{UINT32_MAX};
            uint32_t lastTrigger{0};
            bool dirty{false};
        };

        struct WorldSpriteGpuDirty {};
        struct WorldTextGpuDirty {};

    } // namespace Component
} // namespace Lu
