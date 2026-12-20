#pragma once

#include "component/WorldUI.hpp"
#include "flecs.h"

#include <string>

namespace Lu {
    namespace WorldUI {

        // Attaches a crisp SDF nameplate (with optional pill backdrop) to an entity that has
        // Component::Transform + Component::TransformGpu (mandatory).
        inline flecs::entity attachNameplate(
            flecs::world& world,
            flecs::entity owner,
            const std::string& name,
            flecs::entity font,
            const glm::vec2 screenOffsetPx = {0.0f, -26.0f},
            const glm::vec4 color = {1.0f, 0.96f, 0.88f, 1.0f},
            const float fontSize = 18.0f,
            const bool showPill = false
        ) {
            Component::WorldText3D text{};
            text.text = name;
            text.font = font;
            text.color = color;
            text.outlineColor = {0.0f, 0.0f, 0.0f, 0.95f};
            text.outlineWidth = 0.12f;
            text.fontSize = fontSize;
            text.align = TextAlign::Center;
            text.screenOffsetPx = screenOffsetPx;
            text.showBackground = showPill;
            text.backgroundColor = {0.05f, 0.06f, 0.09f, 0.72f};
            text.backgroundPadding = {8.0f, 3.0f};
            text.backgroundCornerRadius = 6.0f;

            return world.entity().child_of(owner).set<Component::WorldText3D>(std::move(text));
        }

        // Attaches an SDF health bar with trailing delayed damage drain to an entity with TransformGpu.
        inline flecs::entity attachHealthBar(
            flecs::world& world,
            flecs::entity owner,
            const glm::vec2 size = {96.0f, 10.0f},
            const glm::vec2 screenOffsetPx = {0.0f, 0.0f},
            const glm::vec4 fillColor = {0.88f, 0.20f, 0.22f, 1.0f},
            const float initialFill = 1.0f
        ) {
            Component::WorldSprite3D bar{};
            bar.kind = WorldSpriteKind::SdfProgressBar;
            bar.size = size;
            bar.screenOffsetPx = screenOffsetPx;
            bar.color = fillColor;
            bar.secondaryColor = {0.10f, 0.10f, 0.14f, 0.85f};
            bar.borderColor = {0.02f, 0.02f, 0.03f, 0.95f};
            bar.fillAmount = initialFill;
            bar.delayedFillAmount = initialFill;
            bar.cornerRadius = 0.45f;
            bar.borderWidth = 0.08f;

            return world.entity().child_of(owner).set<Component::WorldSprite3D>(bar);
        }

        // Attaches a bottom-pivoted alert icon ('?' or '!') with smooth damped-spring PopWobble animation.
        inline flecs::entity attachAlertIcon(
            flecs::world& world,
            flecs::entity owner,
            const WorldSpriteKind kind = WorldSpriteKind::SdfQuestionMark,
            const glm::vec4 color = {1.0f, 0.85f, 0.15f, 1.0f},
            const glm::vec2 size = {44.0f, 44.0f},
            const glm::vec2 screenOffsetPx = {0.0f, -54.0f},
            const float holdDuration = 2.0f
        ) {
            Component::WorldSprite3D icon{};
            icon.kind = kind;
            icon.size = size;
            icon.pivot = {0.5f, 1.0f}; // bottom dot pivot for juicy wobble!
            icon.screenOffsetPx = screenOffsetPx;
            icon.color = color;
            icon.borderColor = {0.05f, 0.05f, 0.05f, 1.0f};
            icon.borderWidth = 0.06f;

            Component::WorldPopupAnim anim{};
            anim.preset = WorldAnimPreset::PopWobble;
            anim.state = WorldAnimState::Entering;
            anim.enterDuration = 0.45f;
            anim.holdDuration = holdDuration;
            anim.exitDuration = 0.25f;
            anim.amplitude = 0.38f;
            anim.frequency = 18.0f;
            anim.springStiffness = 240.0f;
            anim.springDamping = 13.0f;

            return world.entity()
                .child_of(owner)
                .set<Component::WorldSprite3D>(icon)
                .set<Component::WorldPopupAnim>(anim);
        }

        // Re-triggers a popup animation cleanly on an existing entity (zero respawn).
        inline void triggerPopup(flecs::entity e, const WorldAnimPreset preset) {
            if (!e.is_valid()) return;
            if (auto* anim = e.try_get_mut<Component::WorldPopupAnim>()) {
                anim->preset = preset;
                anim->state = WorldAnimState::Entering;
                anim->elapsed = 0.0f;
                ++anim->triggerCounter;
            }
        }

        inline void triggerPopup(flecs::entity e) {
            if (!e.is_valid()) return;
            if (auto* anim = e.try_get_mut<Component::WorldPopupAnim>()) {
                anim->state = WorldAnimState::Entering;
                anim->elapsed = 0.0f;
                ++anim->triggerCounter;
            }
        }

    } // namespace WorldUI
} // namespace Lu
