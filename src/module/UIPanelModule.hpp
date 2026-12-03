#pragma once

#include "flecs.h"
#include "UIPanel.hpp"
#include "UIAnchor.hpp"
#include "ClickBox2D.hpp"
#include "component/Transform2D.hpp"
#include "component/Transform2DGpu.hpp"
#include "component/Mesh2D.hpp"
#include "component/Text2D.hpp"

namespace Lu {
namespace Module {

namespace UIPanelDetail {
    inline void destroyEntity(flecs::entity& e) {
        if (e.id() != 0 && e.is_alive()) e.destruct();
        e = flecs::entity{};
    }

    inline void destroyParts(Component::UIPanelState& s) {
        destroyEntity(s.shadowTransform);
        s.shadowMesh = flecs::entity{};
        destroyEntity(s.bodyTransform);
        s.bodyMesh = flecs::entity{};
        destroyEntity(s.blocker);
        destroyEntity(s.titleTransform);
        s.titleLeaf = flecs::entity{};
    }

    inline void buildParts(flecs::entity e, const Component::UIPanel& panel, Component::UIPanelState& state) {
        flecs::world w = e.world();
        Component::UISurface surf = panel.surface;
        if (panel.useThemePanel) {
            if (const auto* theme = UI::Style::tryGetTheme(w)) {
                surf = panel.glass ? theme->panelGlass : theme->panel;
            }
        }

        const flecs::entity mesh = UI::Style::resolveMesh(w, panel.mesh);
        const flecs::entity bodyPipe = UI::Style::resolveSurfacePipeline(w, panel.meshPipeline, surf.fill.a);
        const flecs::entity softPipe = UI::Style::resolveSoftPipeline(w, panel.softPipeline);

        if (mesh.id() != 0 && softPipe.id() != 0 && surf.glow.a > 0.001f) {
            const float m = surf.glowMargin;
            state.shadowTransform = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.position = glm::vec2(-m), .positionZ = 0u,
                                              .scale = panel.size + glm::vec2(2.f * m)})
                .add<Component::Transform2DGpu>();
            state.shadowMesh = w.entity().set(flecs::Parent{state.shadowTransform})
                .set(Component::Mesh2D{
                    .mesh = mesh, .pipeline = softPipe,
                    .color = surf.glow,
                    .params = UI::Style::encodeSoftParams(surf),
                    .extra = UI::Style::encodeSoftExtra(surf, panel.shadowOffsetY)
                });
        }

        if (mesh.id() != 0 && bodyPipe.id() != 0) {
            state.bodyTransform = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.positionZ = 1u, .scale = panel.size})
                .add<Component::Transform2DGpu>();
            state.bodyMesh = w.entity().set(flecs::Parent{state.bodyTransform})
                .set(Component::Mesh2D{
                    .mesh = mesh, .pipeline = bodyPipe, .texture = panel.texture,
                    .color = surf.fill, .uvRect = panel.uvRect,
                    .params = UI::Style::encodeSurfaceParams(surf),
                    .extra = surf.border
                });
        }

        if (panel.blockPointer) {
            state.blocker = w.entity().set(flecs::Parent{e})
                .set<Component::ClickBox2D>({.size = panel.size, .enabled = true, .blockPointer = true});
        }

        if (!panel.title.empty()) {
            const flecs::entity font = UI::Style::resolveFont(w, panel.font);
            const flecs::entity fontPipe = UI::Style::resolveFontPipeline(w, panel.fontPipeline);
            if (font.id() != 0 && fontPipe.id() != 0) {
                float tx = panel.titlePadding.x;
                if (panel.titleAlign == Lu::TextAlign::Center) tx = panel.size.x * 0.5f;
                else if (panel.titleAlign == Lu::TextAlign::Right) tx = panel.size.x - panel.titlePadding.x;
                state.titleTransform = w.entity().set(flecs::Parent{e})
                    .set<Component::Transform2D>({.position = {tx, panel.titlePadding.y}, .positionZ = 3u})
                    .add<Component::Transform2DGpu>();
                state.titleLeaf = w.entity().set(flecs::Parent{state.titleTransform})
                    .set(Component::Text2D{
                        .text = panel.title, .font = font, .pipeline = fontPipe,
                        .color = panel.titleColor, .size = panel.titleSize,
                        .lineSpacing = 1.0f, .align = panel.titleAlign
                    });
            }
        }

        e.set<Component::UIRect>({panel.size});
    }
} // namespace UIPanelDetail

struct UIPanel {
    explicit UIPanel(flecs::world& world) {
        world.component<Component::UIPanel>();
        world.component<Component::UIPanelState>();

        world.observer<const Component::UIPanel>()
            .with<Component::Transform2D>().filter()
            .event(flecs::OnSet)
            .each([](flecs::entity e, const Component::UIPanel& panel) {
                Component::UIPanelState state;
                if (auto* prev = e.try_get_mut<Component::UIPanelState>()) {
                    UIPanelDetail::destroyParts(*prev);
                }
                UIPanelDetail::buildParts(e, panel, state);
                e.set<Component::UIPanelState>(state);
            });

        world.observer<const Component::Transform2D>()
            .with<Component::UIPanel>().filter()
            .without<Component::UIPanelState>()
            .event(flecs::OnAdd)
            .each([](flecs::entity e, const Component::Transform2D&) {
                if (const auto* panel = e.try_get<Component::UIPanel>()) {
                    Component::UIPanelState state;
                    UIPanelDetail::buildParts(e, *panel, state);
                    e.set<Component::UIPanelState>(state);
                }
            });

        world.observer<const Component::UIPanel>()
            .event(flecs::OnRemove)
            .each([](flecs::entity e, const Component::UIPanel&) {
                if (auto* state = e.try_get_mut<Component::UIPanelState>()) {
                    UIPanelDetail::destroyParts(*state);
                }
                e.remove<Component::UIPanelState>();
            });
    }
};

} // namespace Module
} // namespace Lu
