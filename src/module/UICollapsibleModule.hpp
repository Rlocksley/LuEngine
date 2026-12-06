#pragma once

#include "flecs.h"
#include "UICollapsible.hpp"
#include "UIButton.hpp"
#include "UIAnchor.hpp"
#include "component/Transform2D.hpp"
#include "component/Transform2DGpu.hpp"
#include "component/Mesh2D.hpp"
#include "component/Clip2D.hpp"
#include <algorithm>
#include <cmath>
#include <vector>

namespace Lu {
namespace Module {

namespace UICollapsibleDetail {
    inline void destroyEntity(flecs::entity& e) {
        if (e.id() != 0 && e.is_alive()) e.destruct();
        e = flecs::entity{};
    }

    inline void destroyParts(Component::UICollapsibleState& s) {
        destroyEntity(s.headerBtn);
        destroyEntity(s.chevronTransform); s.chevronMesh = flecs::entity{};
        destroyEntity(s.bodyBgTransform);  s.bodyBgMesh = flecs::entity{};
        destroyEntity(s.bodyClip);
        s.body = flecs::entity{};
    }

    inline void buildParts(flecs::entity e, const Component::UICollapsible& col,
                           const Component::Transform2D& tr, Component::UICollapsibleState& state) {
        flecs::world w = e.world();
        const auto* th = UI::Style::tryGetTheme(w);
        state.appliedThemeVersion = th ? th->version : 0u;
        state.appliedExpanded = col.expanded;
        state.measuredContentH = (col.contentHeight > 0.f) ? col.contentHeight : 0.f;
        state.currentBodyH = col.expanded ? (state.measuredContentH > 0.f ? state.measuredContentH + col.bodyPadding * 2.f : 0.f) : 0.f;

        // Header button
        state.headerBtn = w.entity().set(flecs::Parent{e})
            .set<Component::Transform2D>({.position = {0.f, 0.f}, .positionZ = 2u})
            .add<Component::Transform2DGpu>()
            .set(Component::UIButton{
                .text = "    " + col.title,
                .fontSize = 14.f,
                .align = Lu::TextAlign::Left,
                .variant = Component::UIButtonVariant::Secondary,
                .badgeText = col.badgeText,
                .size = {col.width, col.headerHeight},
                .onClicked = [owner = e](flecs::entity) {
                    if (!owner.is_alive()) return;
                    if (auto* c = owner.try_get_mut<Component::UICollapsible>()) {
                        c->expanded = !c->expanded;
                        if (c->onToggled) c->onToggled(owner, c->expanded);
                    }
                }
            });

        // Left SDF chevron
        const flecs::entity quad = UI::Style::resolveMesh(w, {});
        const flecs::entity iconPipe = UI::Style::resolveSurfacePipeline(w, {}, 0.5f);
        if (quad.id() != 0 && iconPipe.id() != 0) {
            constexpr float cs = 15.f;
            state.chevronTransform = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.position = {12.f, (col.headerHeight - cs) * 0.5f}, .positionZ = 5u, .scale = {cs, cs}})
                .add<Component::Transform2DGpu>();
            state.chevronMesh = w.entity().set(flecs::Parent{state.chevronTransform})
                .set(Component::Mesh2D{
                    .mesh = quad, .pipeline = iconPipe,
                    .color = th ? th->accent : UI::srgb(0.24f, 0.76f, 0.98f, 1.f),
                    .params = {0.f, 2.2f, 0.f, static_cast<float>(col.expanded ? UI::IconKind::ChevronDown : UI::IconKind::ChevronRight) * 4.f}
                });
        }

        // Clipped body container
        glm::vec2 baseWorldPos = tr.position;
        glm::vec2 baseScale = tr.scale;
        if (const auto* wt = e.try_get<Component::WorldTransform2D>()) {
            baseWorldPos = wt->position;
            baseScale = wt->scale;
        }
        state.appliedClip = Component::Clip2D{
            baseWorldPos + glm::vec2(0.f, col.headerHeight) * baseScale,
            glm::vec2(col.width, state.currentBodyH) * baseScale,
            Component::Clip2DMode::Intersect
        };
        state.bodyClip = w.entity().set(flecs::Parent{e})
            .set<Component::Clip2D>(state.appliedClip);

        // Subtle recessed body backdrop inside bodyClip
        const flecs::entity bodyPipe = UI::Style::resolveSurfacePipeline(w, {}, 0.75f);
        if (quad.id() != 0 && bodyPipe.id() != 0) {
            Component::UISurface bgSurf{};
            bgSurf.fill = UI::srgb(0.05f, 0.08f, 0.12f, 0.65f);
            bgSurf.border = th ? th->panel.border : UI::srgb(0.22f, 0.30f, 0.40f, 0.6f);
            bgSurf.cornerRadius = 6.f;
            bgSurf.borderWidth = 1.f;
            bgSurf.shapeKind = UI::ShapeKind::BottomRoundRect;
            state.bodyBgTransform = w.entity().set(flecs::Parent{state.bodyClip})
                .set<Component::Transform2D>({.position = {0.f, col.headerHeight}, .positionZ = 1u, .scale = {col.width, state.currentBodyH}})
                .add<Component::Transform2DGpu>();
            state.bodyBgMesh = w.entity().set(flecs::Parent{state.bodyBgTransform})
                .set(Component::Mesh2D{
                    .mesh = quad, .pipeline = bodyPipe, .color = bgSurf.fill,
                    .params = UI::Style::encodeSurfaceParams(bgSurf), .extra = bgSurf.border
                });
        }

        const float innerW = std::max(20.f, col.width - col.bodyPadding * 2.f);
        state.body = w.entity().set(flecs::Parent{state.bodyClip})
            .set<Component::Transform2D>({.position = {col.bodyPadding, col.headerHeight + col.bodyPadding}, .positionZ = 2u})
            .add<Component::Transform2DGpu>();

        if (col.createContent) {
            col.createContent(state.body, innerW);
        }

        const glm::vec2 totalSz{col.width, col.headerHeight + state.currentBodyH};
        e.set<Component::UIRect>({totalSz});
        if (auto* li = e.try_get_mut<Component::UILayoutItem>()) {
            li->size = totalSz;
        }
    }
} // namespace UICollapsibleDetail

struct UICollapsible {
    explicit UICollapsible(flecs::world& world) {
        world.component<Component::UICollapsible>();
        world.component<Component::UICollapsibleState>();
        world.component<Component::UICollapsibleDirty>();

        world.observer<const Component::UICollapsible>().with<Component::Transform2D>().filter().event(flecs::OnSet)
            .each([](flecs::entity e, const Component::UICollapsible&) { e.add<Component::UICollapsibleDirty>(); });
        world.observer().with<Component::UICollapsible>().filter().with<Component::Transform2D>().event(flecs::OnAdd)
            .each([](flecs::entity e) { e.add<Component::UICollapsibleDirty>(); });

        world.system<const Component::UICollapsible, const Component::Transform2D>("Build UICollapsible")
            .with<Component::UICollapsibleDirty>()
            .kind(flecs::PreUpdate)
            .immediate()
            .run([](flecs::iter& it) {
                struct Pending { flecs::entity e; Component::UICollapsible col; Component::Transform2D tr; };
                std::vector<Pending> batch;
                while (it.next()) {
                    auto cols = it.field<const Component::UICollapsible>(0);
                    auto trs  = it.field<const Component::Transform2D>(1);
                    for (size_t i = 0; i < it.count(); ++i) batch.push_back({it.entity(i), cols[i], trs[i]});
                }
                for (auto& item : batch) {
                    if (!item.e.is_alive()) continue;
                    Component::UICollapsibleState state;
                    if (auto* prev = item.e.try_get_mut<Component::UICollapsibleState>()) {
                        UICollapsibleDetail::destroyParts(*prev);
                    }
                    UICollapsibleDetail::buildParts(item.e, item.col, item.tr, state);
                    item.e.set<Component::UICollapsibleState>(state);
                    item.e.remove<Component::UICollapsibleDirty>();
                }
            });

        world.observer<const Component::Transform2D, const Component::UICollapsible>().event(flecs::OnRemove)
            .each([](flecs::entity e, const Component::Transform2D&, const Component::UICollapsible&) {
                if (auto* st = e.try_get_mut<Component::UICollapsibleState>()) UICollapsibleDetail::destroyParts(*st);
                e.remove<Component::UICollapsibleState>();
                e.remove<Component::UICollapsibleDirty>();
            });

        // Smooth expand/collapse height easing + auto-measurement + UIRect/UILayoutItem sync for parent UIStack reflow
        world.system<const Component::WorldTransform2D, const Component::UICollapsible, Component::UICollapsibleState>("UICollapsible Update")
            .each([](flecs::iter& it, size_t row, const Component::WorldTransform2D& wt,
                     const Component::UICollapsible& col, Component::UICollapsibleState& state) {
                flecs::entity e = it.entity(row);

                // Auto-measure body content height when contentHeight == 0
                float contentH = col.contentHeight;
                if (contentH <= 0.f && state.body.is_alive()) {
                    if (const auto* br = state.body.try_get<Component::UIRect>()) {
                        contentH = br->size.y;
                    }
                }
                const float fullBodyH = (contentH > 0.f) ? (contentH + col.bodyPadding * 2.f) : 0.f;
                const bool firstMeasure = (state.measuredContentH <= 0.f && contentH > 0.f);
                state.measuredContentH = contentH;

                const float targetH = col.expanded ? fullBodyH : 0.f;
                const float alpha = (col.smoothTime <= 1e-4f || firstMeasure)
                    ? 1.f
                    : (1.f - std::exp(-it.delta_time() / col.smoothTime));
                const float nextH = state.currentBodyH + (targetH - state.currentBodyH) * alpha;
                const bool heightChanged = std::fabs(nextH - state.currentBodyH) > 0.05f || firstMeasure;

                if (heightChanged) {
                    state.currentBodyH = (std::fabs(targetH - nextH) < 0.4f) ? targetH : nextH;
                    const glm::vec2 totalSz{col.width, col.headerHeight + state.currentBodyH};
                    if (auto* rect = e.try_get_mut<Component::UIRect>()) rect->size = totalSz;
                    else e.set<Component::UIRect>({totalSz});
                    if (auto* li = e.try_get_mut<Component::UILayoutItem>()) li->size = totalSz;
                    if (state.bodyBgTransform.is_alive()) {
                        if (auto* t = state.bodyBgTransform.try_get_mut<Component::Transform2D>()) {
                            t->scale.y = state.currentBodyH;
                        }
                    }
                }

                // Chevron orientation
                if (col.expanded != state.appliedExpanded) {
                    state.appliedExpanded = col.expanded;
                    if (state.chevronMesh.is_alive()) {
                        if (auto* cur = state.chevronMesh.try_get_mut<Component::Mesh2D>()) {
                            cur->params.w = static_cast<float>(col.expanded ? UI::IconKind::ChevronDown : UI::IconKind::ChevronRight) * 4.f;
                            state.chevronMesh.add<Component::Mesh2DGpuDirty>();
                        }
                    }
                }

                // Sync bodyClip in world pixels (in-place mutation avoids per-frame Clip2DSubtreeDirty rebind churn)
                if (state.bodyClip.is_alive()) {
                    const Component::Clip2D clip{
                        wt.position + glm::vec2(0.f, col.headerHeight) * wt.scale,
                        glm::vec2(col.width, state.currentBodyH) * wt.scale,
                        Component::Clip2DMode::Intersect
                    };
                    if (clip.position != state.appliedClip.position || clip.size != state.appliedClip.size) {
                        state.appliedClip = clip;
                        if (auto* c = state.bodyClip.try_get_mut<Component::Clip2D>()) {
                            c->position = clip.position;
                            c->size = clip.size;
                        } else {
                            state.bodyClip.set<Component::Clip2D>(clip);
                        }
                    }
                }
            });
    }
};

} // namespace Module
} // namespace Lu
