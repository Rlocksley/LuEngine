#pragma once

#include "flecs.h"
#include "UIPanel.hpp"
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

    inline Component::UISurface resolveSurface(flecs::world w, const Component::UIPanel& panel) {
        if (panel.useThemeSurface) {
            if (const auto* theme = UI::Style::tryGetTheme(w)) {
                return panel.glass ? theme->panelGlass : theme->panel;
            }
        }
        return panel.surface;
    }

    inline glm::vec4 resolveTitleColor(flecs::world w, const Component::UIPanel& panel) {
        if (panel.titleColor.a > 0.001f) return panel.titleColor;
        if (const auto* theme = UI::Style::tryGetTheme(w)) return theme->textPrimary;
        return {0.93f, 0.96f, 0.99f, 1.f};
    }

    // Strictly deferred-safe: never reads back newly created child components inside OnSet.
    inline void buildParts(flecs::entity e, const Component::UIPanel& panel, Component::UIPanelState& state) {
        flecs::world w = e.world();
        const auto* theme = UI::Style::tryGetTheme(w);
        state.appliedThemeVersion = theme ? theme->version : 0u;

        const Component::UISurface surf = resolveSurface(w, panel);
        const flecs::entity mesh = UI::Style::resolveMesh(w, panel.mesh);
        const flecs::entity bodyPipe = UI::Style::resolveSurfacePipeline(w, panel.meshPipeline, surf.fill.a);
        const flecs::entity softPipe = UI::Style::resolveSoftPipeline(w, panel.softPipeline);

        // Layer +0: soft elevation shadow / glow (Pass 2 transparent)
        if (mesh.id() != 0 && softPipe.id() != 0 && (surf.glow.a > 0.001f || panel.useThemeSurface)) {
            const float m = surf.glowMargin;
            state.shadowTransform = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({
                    .position = glm::vec2(-m),
                    .positionZ = 0u,
                    .scale = panel.size + glm::vec2(2.f * m)
                })
                .add<Component::Transform2DGpu>();
            state.shadowMesh = w.entity().set(flecs::Parent{state.shadowTransform})
                .set(Component::Mesh2D{
                    .mesh = mesh,
                    .pipeline = softPipe,
                    .color = surf.glow,
                    .params = UI::Style::encodeSoftParams(surf),
                    .extra = UI::Style::encodeSoftExtra(surf, panel.shadowOffsetY)
                });
        }

        // Layer +1: body surface (Pass 1 crisp or Pass 2 glass SDF; border via Mesh2D::extra)
        if (mesh.id() != 0 && bodyPipe.id() != 0) {
            state.bodyTransform = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.positionZ = 1u, .scale = panel.size})
                .add<Component::Transform2DGpu>();
            state.bodyMesh = w.entity().set(flecs::Parent{state.bodyTransform})
                .set(Component::Mesh2D{
                    .mesh = mesh,
                    .pipeline = bodyPipe,
                    .texture = panel.texture,
                    .color = surf.fill,
                    .uvRect = panel.uvRect,
                    .params = UI::Style::encodeSurfaceParams(surf),
                    .extra = surf.border
                });
        }

        // Pointer blocker
        if (panel.blockPointer) {
            state.blocker = w.entity().set(flecs::Parent{e})
                .set<Component::ClickBox2D>({.size = panel.size, .enabled = true});
        }

        // Layer +3: optional header title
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
                        .text = panel.title,
                        .font = font,
                        .pipeline = fontPipe,
                        .color = resolveTitleColor(w, panel),
                        .size = panel.titleSize,
                        .lineSpacing = 1.0f,
                        .align = panel.titleAlign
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
        world.component<Component::UIPanelDirty>();

        // Order-independent, deferred-safe dirty-tag observer pair (matches Mesh2DModule / Text2DModule):
        // Never builds until BOTH UIPanel and Transform2D exist; never rebuilds on subsequent Transform2D updates.
        world.observer<const Component::UIPanel>()
            .with<Component::Transform2D>().filter()
            .event(flecs::OnSet)
            .each([](flecs::entity e, const Component::UIPanel&) {
                e.add<Component::UIPanelDirty>();
            });

        world.observer()
            .with<Component::UIPanel>().filter()
            .with<Component::Transform2D>()
            .event(flecs::OnAdd)
            .each([](flecs::entity e) {
                e.add<Component::UIPanelDirty>();
            });

        world.system<const Component::UIPanel, const Component::Transform2D>("Build UIPanel")
            .with<Component::UIPanelDirty>()
            .kind(flecs::PreUpdate)
            .immediate()
            .run([](flecs::iter& it) {
                struct Pending { flecs::entity e; Component::UIPanel panel; };
                std::vector<Pending> batch;
                while (it.next()) {
                    auto panels = it.field<const Component::UIPanel>(0);
                    for (size_t i = 0; i < it.count(); ++i) {
                        batch.push_back({it.entity(i), panels[i]});
                    }
                }
                for (auto& item : batch) {
                    if (!item.e.is_alive()) continue;
                    Component::UIPanelState state;
                    if (auto* prev = item.e.try_get_mut<Component::UIPanelState>()) {
                        UIPanelDetail::destroyParts(*prev);
                    }
                    UIPanelDetail::buildParts(item.e, item.panel, state);
                    item.e.set<Component::UIPanelState>(state);
                    item.e.remove<Component::UIPanelDirty>();
                }
            });

        world.observer<const Component::Transform2D, const Component::UIPanel>()
            .event(flecs::OnRemove)
            .each([](flecs::entity e, const Component::Transform2D&, const Component::UIPanel&) {
                if (auto* state = e.try_get_mut<Component::UIPanelState>()) {
                    UIPanelDetail::destroyParts(*state);
                }
                e.remove<Component::UIPanelState>();
                e.remove<Component::UIPanelDirty>();
            });

        // Zero-rebuild live theme refresh: updates cached leaf components when UITheme::version changes.
        world.system<const Component::UIPanel, Component::UIPanelState>("UIPanel Theme Sync")
            .each([](flecs::entity e, const Component::UIPanel& panel, Component::UIPanelState& state) {
                flecs::world w = e.world();
                const auto* theme = UI::Style::tryGetTheme(w);
                if (!theme || theme->version == state.appliedThemeVersion) return;
                state.appliedThemeVersion = theme->version;

                if (panel.useThemeSurface) {
                    const Component::UISurface surf = UIPanelDetail::resolveSurface(w, panel);
                    if (state.bodyMesh.id() != 0 && state.bodyMesh.is_alive()) {
                        if (const auto* cur = state.bodyMesh.try_get<Component::Mesh2D>()) {
                            Component::Mesh2D next = *cur;
                            next.pipeline = UI::Style::resolveSurfacePipeline(w, panel.meshPipeline, surf.fill.a);
                            next.color = surf.fill;
                            next.params = UI::Style::encodeSurfaceParams(surf);
                            next.extra = surf.border;
                            state.bodyMesh.set<Component::Mesh2D>(next);
                        }
                    }
                    if (state.shadowTransform.id() != 0 && state.shadowTransform.is_alive()) {
                        const float m = surf.glowMargin;
                        state.shadowTransform.set<Component::Transform2D>({
                            .position = glm::vec2(-m),
                            .positionZ = 0u,
                            .scale = panel.size + glm::vec2(2.f * m)
                        });
                    }
                    if (state.shadowMesh.id() != 0 && state.shadowMesh.is_alive()) {
                        if (const auto* cur = state.shadowMesh.try_get<Component::Mesh2D>()) {
                            Component::Mesh2D next = *cur;
                            next.color = surf.glow;
                            next.params = UI::Style::encodeSoftParams(surf);
                            next.extra = UI::Style::encodeSoftExtra(surf, panel.shadowOffsetY);
                            state.shadowMesh.set<Component::Mesh2D>(next);
                        }
                    }
                }

                if (panel.titleColor.a <= 0.001f && state.titleLeaf.id() != 0 && state.titleLeaf.is_alive()) {
                    if (const auto* cur = state.titleLeaf.try_get<Component::Text2D>()) {
                        Component::Text2D next = *cur;
                        next.color = UIPanelDetail::resolveTitleColor(w, panel);
                        state.titleLeaf.set<Component::Text2D>(next);
                    }
                }
            });
    }
};

} // namespace Module
} // namespace Lu
