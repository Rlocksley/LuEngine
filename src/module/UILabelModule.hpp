#pragma once

#include "flecs.h"
#include "UILabel.hpp"
#include "UIAnchor.hpp"
#include "AssetManager.hpp"
#include "component/Transform2D.hpp"
#include "component/Transform2DGpu.hpp"
#include "component/Mesh2D.hpp"
#include "component/Text2D.hpp"
#include <algorithm>

namespace Lu {
namespace Module {

namespace UILabelDetail {
    inline void destroyEntity(flecs::entity& e) {
        if (e.id() != 0 && e.is_alive()) e.destruct();
        e = flecs::entity{};
    }

    inline void destroyParts(Component::UILabelState& s) {
        destroyEntity(s.iconTransform);
        s.iconMesh = flecs::entity{};
        destroyEntity(s.shadowTransform);
        s.shadowLeaf = flecs::entity{};
        destroyEntity(s.textTransform);
        s.textLeaf = flecs::entity{};
    }

    inline void updateMeasuredRect(flecs::entity e, const Component::UILabel& label,
                                   flecs::entity font, Component::UILabelState& state) {
        const auto m = Core::GetAssetManager().measureText(font, label.text, label.fontSize, label.lineSpacing, label.maxWidth);
        const bool hasIcon = (label.iconTexture.id() != 0 || label.iconKind != 0u);
        const float iconExtra = hasIcon ? (label.iconSize.x + label.iconSpacing) : 0.f;
        state.measuredSize = glm::vec2(m.size.x + iconExtra, std::max(m.size.y, hasIcon ? label.iconSize.y : 0.f));
        e.set<Component::UIRect>({state.measuredSize});
        if (auto* item = e.try_get_mut<Component::UILayoutItem>()) {
            item->size = state.measuredSize;
        }
    }

    inline void buildParts(flecs::entity e, const Component::UILabel& label, Component::UILabelState& state) {
        flecs::world w = e.world();
        const flecs::entity font = UI::Style::resolveFont(w, label.font);
        const flecs::entity fontPipe = UI::Style::resolveFontPipeline(w, label.fontPipeline);
        const bool hasIcon = (label.iconTexture.id() != 0 || label.iconKind != 0u);
        const float textOffsetX = hasIcon ? (label.iconSize.x + label.iconSpacing) : 0.f;

        if (hasIcon) {
            const flecs::entity quad = UI::Style::resolveMesh(w, {});
            const flecs::entity pipe = UI::Style::resolveSurfacePipeline(w, {}, label.iconColor.a);
            if (quad.id() != 0 && pipe.id() != 0) {
                const float iconY = std::max(0.f, (label.fontSize - label.iconSize.y) * 0.5f);
                state.iconTransform = w.entity().set(flecs::Parent{e})
                    .set<Component::Transform2D>({.position = {0.f, iconY}, .positionZ = 2u, .scale = label.iconSize})
                    .add<Component::Transform2DGpu>();
                const glm::vec4 params = label.iconTexture.id() != 0
                    ? glm::vec4(0.f, 0.f, 0.f, 0.f)
                    : glm::vec4(0.f, label.iconStrokeWidth, 0.f, static_cast<float>(label.iconKind) * 4.f);
                state.iconMesh = w.entity().set(flecs::Parent{state.iconTransform})
                    .set(Component::Mesh2D{
                        .mesh = quad, .pipeline = pipe, .texture = label.iconTexture,
                        .color = label.iconColor, .uvRect = label.iconUvRect, .params = params
                    });
            }
        }

        if (font.id() != 0 && fontPipe.id() != 0) {
            const std::string shown = label.text.empty() ? std::string(" ") : label.text;
            if (label.dropShadow) {
                state.shadowTransform = w.entity().set(flecs::Parent{e})
                    .set<Component::Transform2D>({
                        .position = glm::vec2(textOffsetX, 0.f) + label.shadowOffset,
                        .positionZ = 2u})
                    .add<Component::Transform2DGpu>();
                state.shadowLeaf = w.entity().set(flecs::Parent{state.shadowTransform})
                    .set(Component::Text2D{
                        .text = shown, .font = font, .pipeline = fontPipe,
                        .color = label.shadowColor, .size = label.fontSize,
                        .lineSpacing = label.lineSpacing, .align = label.align, .maxWidth = label.maxWidth
                    });
            }

            state.textTransform = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.position = {textOffsetX, 0.f}, .positionZ = 3u})
                .add<Component::Transform2DGpu>();
            state.textLeaf = w.entity().set(flecs::Parent{state.textTransform})
                .set(Component::Text2D{
                    .text = shown, .font = font, .pipeline = fontPipe,
                    .color = label.color, .size = label.fontSize,
                    .lineSpacing = label.lineSpacing, .align = label.align, .maxWidth = label.maxWidth
                });
        }

        state.appliedText = label.text;
        state.appliedColor = label.color;
        updateMeasuredRect(e, label, font, state);
    }
} // namespace UILabelDetail

struct UILabel {
    explicit UILabel(flecs::world& world) {
        world.component<Component::UILabel>();
        world.component<Component::UILabelState>();

        world.observer<const Component::UILabel>()
            .with<Component::Transform2D>().filter()
            .event(flecs::OnSet)
            .each([](flecs::entity e, const Component::UILabel& label) {
                Component::UILabelState state;
                if (auto* prev = e.try_get_mut<Component::UILabelState>()) {
                    UILabelDetail::destroyParts(*prev);
                }
                UILabelDetail::buildParts(e, label, state);
                e.set<Component::UILabelState>(state);
            });

        world.observer<const Component::Transform2D>()
            .with<Component::UILabel>().filter()
            .without<Component::UILabelState>()
            .event(flecs::OnAdd)
            .each([](flecs::entity e, const Component::Transform2D&) {
                if (const auto* label = e.try_get<Component::UILabel>()) {
                    Component::UILabelState state;
                    UILabelDetail::buildParts(e, *label, state);
                    e.set<Component::UILabelState>(state);
                }
            });

        world.observer<const Component::UILabel>()
            .event(flecs::OnRemove)
            .each([](flecs::entity e, const Component::UILabel&) {
                if (auto* state = e.try_get_mut<Component::UILabelState>()) {
                    UILabelDetail::destroyParts(*state);
                }
                e.remove<Component::UILabelState>();
            });

        // Zero-rebuild live updates when mutating label.text or label.color in place.
        world.system<const Component::UILabel, Component::UILabelState>("UILabel sync")
            .kind(flecs::OnUpdate)
            .each([](flecs::entity e, const Component::UILabel& label, Component::UILabelState& state) {
                const bool textChanged = (label.text != state.appliedText);
                const bool colorChanged = (label.color != state.appliedColor);
                if (!textChanged && !colorChanged) return;

                const std::string shown = label.text.empty() ? std::string(" ") : label.text;
                if (state.textLeaf.id() != 0 && state.textLeaf.is_alive()) {
                    auto t = state.textLeaf.get<Component::Text2D>();
                    t.text = shown;
                    t.color = label.color;
                    state.textLeaf.set<Component::Text2D>(t);
                }
                if (textChanged && state.shadowLeaf.id() != 0 && state.shadowLeaf.is_alive()) {
                    auto s = state.shadowLeaf.get<Component::Text2D>();
                    s.text = shown;
                    state.shadowLeaf.set<Component::Text2D>(s);
                }
                state.appliedText = label.text;
                state.appliedColor = label.color;
                if (textChanged) {
                    const flecs::entity font = UI::Style::resolveFont(e.world(), label.font);
                    UILabelDetail::updateMeasuredRect(e, label, font, state);
                }
            });
    }
};

} // namespace Module
} // namespace Lu
