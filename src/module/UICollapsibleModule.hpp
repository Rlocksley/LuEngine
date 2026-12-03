#pragma once

#include "flecs.h"
#include "UICollapsible.hpp"
#include "UITheme.hpp"
#include "UIAnchor.hpp"
#include "ClickBox2DModule.hpp"
#include "AssetManager.hpp"
#include "component/Transform2D.hpp"
#include "component/Transform2DGpu.hpp"
#include "component/Mesh2D.hpp"
#include "component/Text2D.hpp"
#include "component/Clip2D.hpp"
#include <algorithm>
#include <cmath>

namespace Lu {
namespace Module {

namespace UICollapsibleDetail {
    inline constexpr float kHalfPi = 1.57079632679f;

    inline void destroyEntity(flecs::entity& e) {
        if (e.id() != 0 && e.is_alive()) e.destruct();
        e = flecs::entity{};
    }

    inline void destroyParts(Component::UICollapsibleState& s) {
        destroyEntity(s.headerBgTransform); s.headerBgMesh = flecs::entity{};
        destroyEntity(s.headerHit);
        destroyEntity(s.chevronPivot);      s.chevronMesh = flecs::entity{};
        destroyEntity(s.titleTransform);    s.titleLeaf = flecs::entity{};
        destroyEntity(s.badgeTransform);    s.badgeLeaf = flecs::entity{};
        destroyEntity(s.bodyClip);          s.body = flecs::entity{};
    }

    inline float measureBodyHeight(const Component::UICollapsible& col, const Component::UICollapsibleState& state) {
        if (col.contentHeight > 0.f) return col.contentHeight + 2.f * col.contentPadding;
        float h = 0.f;
        if (state.body.id() != 0 && state.body.is_alive()) {
            if (const auto* r = state.body.try_get<Component::UIRect>(); r && r->size.y > 0.f) {
                h = r->size.y;
            } else {
                state.body.children([&](flecs::entity ch) {
                    float bottom = 0.f;
                    if (const auto* t = ch.try_get<Component::Transform2D>()) bottom += t->position.y;
                    if (const auto* li = ch.try_get<Component::UILayoutItem>(); li && li->size.y > 0.f) {
                        bottom += li->size.y;
                    } else if (const auto* r = ch.try_get<Component::UIRect>()) {
                        bottom += r->size.y;
                    }
                    h = std::max(h, bottom);
                });
            }
        }
        return h > 0.f ? (h + 2.f * col.contentPadding) : 0.f;
    }

    inline void buildParts(flecs::entity e, const Component::UICollapsible& col,
                           const Component::Transform2D& transform, Component::UICollapsibleState& state) {
        flecs::world w = e.world();
        const auto* th = UI::Style::tryGetTheme(w);
        const flecs::entity quad = UI::Style::resolveMesh(w, {});
        const flecs::entity crispPipe = UI::Style::resolveSurfacePipeline(w, {}, 1.0f);
        const flecs::entity iconPipe = UI::Style::resolveSurfacePipeline(w, {}, 0.85f);
        const flecs::entity font = UI::Style::resolveFont(w, {});
        const flecs::entity fontPipe = UI::Style::resolveFontPipeline(w, {});

        const Component::UIStateStyle st = th ? th->buttonSecondary : UI::Themes::ArcaneObsidian().buttonSecondary;
        const glm::vec4 accent = th ? th->accent : glm::vec4(0.22f, 0.74f, 0.96f, 1.f);

        if (quad.id() != 0 && crispPipe.id() != 0) {
            state.headerBgTransform = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.positionZ = 1u, .scale = {col.width, col.headerHeight}})
                .add<Component::Transform2DGpu>();
            state.headerBgMesh = w.entity().set(flecs::Parent{state.headerBgTransform})
                .set(Component::Mesh2D{
                    .mesh = quad, .pipeline = crispPipe, .color = st.idle.fill,
                    .params = UI::Style::encodeSurfaceParams(st.idle), .extra = st.idle.border
                });
        }

        state.headerHit = w.entity().set(flecs::Parent{e})
            .set<Component::ClickBox2D>({.size = {col.width, col.headerHeight}, .enabled = col.enabled, .blockPointer = true});

        // Rotating chevron centered on pivot
        if (quad.id() != 0 && iconPipe.id() != 0) {
            const float iconS = 14.f;
            state.currentChevronAngle = col.expanded ? kHalfPi : 0.f;
            state.appliedChevronAngle = state.currentChevronAngle;
            Component::Transform2D pivotT{.position = {18.f, col.headerHeight * 0.5f}, .positionZ = 3u};
            pivotT.setAngle(state.currentChevronAngle);
            state.chevronPivot = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>(pivotT)
                .add<Component::Transform2DGpu>();
            auto iconT = w.entity().set(flecs::Parent{state.chevronPivot})
                .set<Component::Transform2D>({.position = {-iconS * 0.5f, -iconS * 0.5f}, .scale = {iconS, iconS}})
                .add<Component::Transform2DGpu>();
            state.chevronMesh = w.entity().set(flecs::Parent{iconT})
                .set(Component::Mesh2D{
                    .mesh = quad, .pipeline = iconPipe, .color = accent,
                    .params = glm::vec4(0.f, 2.2f, 0.f, static_cast<float>(UI::ShapeKind::ChevronRight) * 4.f)
                });
        }

        if (font.id() != 0 && fontPipe.id() != 0 && !col.title.empty()) {
            const auto metrics = Core::GetAssetManager().measureText(font, col.title, col.fontSize, 1.f, 0.f);
            state.titleTransform = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({
                    .position = {34.f, std::max(0.f, (col.headerHeight - metrics.size.y) * 0.5f)},
                    .positionZ = 3u
                })
                .add<Component::Transform2DGpu>();
            state.titleLeaf = w.entity().set(flecs::Parent{state.titleTransform})
                .set(Component::Text2D{
                    .text = col.title, .font = font, .pipeline = fontPipe,
                    .color = st.textColor, .size = col.fontSize, .align = Lu::TextAlign::Left
                });
        }

        if (font.id() != 0 && fontPipe.id() != 0 && !col.badgeText.empty()) {
            const float bFont = std::max(11.f, col.fontSize - 3.f);
            const auto metrics = Core::GetAssetManager().measureText(font, col.badgeText, bFont, 1.f, 0.f);
            state.badgeTransform = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({
                    .position = {col.width - 12.f, std::max(0.f, (col.headerHeight - metrics.size.y) * 0.5f)},
                    .positionZ = 3u
                })
                .add<Component::Transform2DGpu>();
            state.badgeLeaf = w.entity().set(flecs::Parent{state.badgeTransform})
                .set(Component::Text2D{
                    .text = col.badgeText, .font = font, .pipeline = fontPipe,
                    .color = accent, .size = bFont, .align = Lu::TextAlign::Right
                });
        }

        // Body clip & slot
        glm::vec2 worldPos = transform.position;
        glm::vec2 worldScale = transform.scale;
        if (const auto* w2d = e.try_get<Component::WorldTransform2D>()) {
            worldPos = w2d->position;
            worldScale = w2d->scale;
        }
        state.bodyClip = w.entity().set(flecs::Parent{e})
            .set<Component::Clip2D>({worldPos + glm::vec2(0.f, col.headerHeight) * worldScale, {col.width * worldScale.x, 0.f},
                                     Component::Clip2DMode::Intersect});

        const float innerW = std::max(0.f, col.width - 2.f * col.contentPadding);
        state.body = w.entity().set(flecs::Parent{state.bodyClip})
            .set<Component::Transform2D>({.position = {col.contentPadding, col.headerHeight + col.contentPadding}, .positionZ = 1u})
            .add<Component::Transform2DGpu>();

        if (col.createContent) {
            col.createContent(state.body, innerW);
        }

        state.measuredContentHeight = measureBodyHeight(col, state);
        state.currentBodyHeight = col.expanded ? state.measuredContentHeight : 0.f;
        state.initialized = true;

        state.appliedBodyClip = Component::Clip2D{
            worldPos + glm::vec2(0.f, col.headerHeight) * worldScale,
            {col.width * worldScale.x, state.currentBodyHeight * worldScale.y},
            Component::Clip2DMode::Intersect
        };
        state.bodyClip.set<Component::Clip2D>(state.appliedBodyClip);

        const glm::vec2 totalSize{col.width, col.headerHeight + state.currentBodyHeight};
        e.set<Component::UIRect>({totalSize});
        if (auto* li = e.try_get_mut<Component::UILayoutItem>()) {
            li->size = totalSize;
        } else {
            e.set<Component::UILayoutItem>({.size = totalSize});
        }
    }
} // namespace UICollapsibleDetail

struct UICollapsible {
    explicit UICollapsible(flecs::world& world) {
        world.component<Component::UICollapsible>();
        world.component<Component::UICollapsibleState>();
        world.import<ClickBox2D>();

        world.observer<const Component::UICollapsible>()
            .with<Component::Transform2D>().filter()
            .event(flecs::OnSet)
            .each([](flecs::entity e, const Component::UICollapsible& col) {
                Component::UICollapsibleState state;
                if (auto* prev = e.try_get_mut<Component::UICollapsibleState>()) {
                    UICollapsibleDetail::destroyParts(*prev);
                }
                UICollapsibleDetail::buildParts(e, col, e.get<Component::Transform2D>(), state);
                e.set<Component::UICollapsibleState>(state);
            });

        world.observer<const Component::Transform2D>()
            .with<Component::UICollapsible>().filter()
            .without<Component::UICollapsibleState>()
            .event(flecs::OnAdd)
            .each([](flecs::entity e, const Component::Transform2D& t) {
                if (const auto* col = e.try_get<Component::UICollapsible>()) {
                    Component::UICollapsibleState state;
                    UICollapsibleDetail::buildParts(e, *col, t, state);
                    e.set<Component::UICollapsibleState>(state);
                }
            });

        world.observer<const Component::UICollapsible>()
            .event(flecs::OnRemove)
            .each([](flecs::entity e, const Component::UICollapsible&) {
                if (auto* state = e.try_get_mut<Component::UICollapsibleState>()) {
                    UICollapsibleDetail::destroyParts(*state);
                }
                e.remove<Component::UICollapsibleState>();
            });

        world.system<const Component::WorldTransform2D, Component::UICollapsible, Component::UICollapsibleState>("UICollapsible update")
            .each([](flecs::iter& it, size_t row, const Component::WorldTransform2D& world2D,
                     Component::UICollapsible& col, Component::UICollapsibleState& state) {
                const flecs::entity e = it.entity(row);
                flecs::world w = e.world();
                const float dt = std::clamp(it.delta_time(), 0.f, 0.1f);

                if (col.enabled && state.headerHit.id() != 0 && state.headerHit.is_alive() &&
                    state.headerHit.has<Component::ClickBox2DClicked>()) {
                    col.expanded = !col.expanded;
                    if (col.onToggled) col.onToggled(e, col.expanded);
                }

                // Auto-measure live body height (e.g. if body holds a UIStack that finished reflowing)
                state.measuredContentHeight = UICollapsibleDetail::measureBodyHeight(col, state);
                const float targetH = col.expanded ? state.measuredContentHeight : 0.f;
                const float targetAngle = col.expanded ? UICollapsibleDetail::kHalfPi : 0.f;

                if (col.smoothTime > 0.f) {
                    const float a = 1.f - std::exp(-dt / col.smoothTime);
                    state.currentBodyHeight += (targetH - state.currentBodyHeight) * a;
                    state.currentChevronAngle += (targetAngle - state.currentChevronAngle) * a;
                    if (std::fabs(state.currentBodyHeight - targetH) < 0.25f) state.currentBodyHeight = targetH;
                    if (std::fabs(state.currentChevronAngle - targetAngle) < 0.01f) state.currentChevronAngle = targetAngle;
                } else {
                    state.currentBodyHeight = targetH;
                    state.currentChevronAngle = targetAngle;
                }

                // Update chevron rotation
                if (state.chevronPivot.id() != 0 && state.chevronPivot.is_alive() &&
                    std::fabs(state.currentChevronAngle - state.appliedChevronAngle) > 0.005f) {
                    state.appliedChevronAngle = state.currentChevronAngle;
                    auto t = state.chevronPivot.get<Component::Transform2D>();
                    t.setAngle(state.currentChevronAngle);
                    state.chevronPivot.set<Component::Transform2D>(t);
                }

                // Header hover tint
                if (state.headerBgMesh.id() != 0 && state.headerBgMesh.is_alive()) {
                    const auto* hb = state.headerHit.is_alive() ? state.headerHit.try_get<Component::ClickBox2D>() : nullptr;
                    const float targetHover = (hb && hb->hovered) ? 1.f : 0.f;
                    const float prevHover = state.hoverT;
                    state.hoverT += (targetHover - state.hoverT) * (1.f - std::exp(-dt / 0.07f));
                    if (std::fabs(state.hoverT - prevHover) > 0.005f) {
                        const auto* th = UI::Style::tryGetTheme(w);
                        const Component::UIStateStyle st = th ? th->buttonSecondary : UI::Themes::ArcaneObsidian().buttonSecondary;
                        const Component::UISurface surf = UI::Style::lerpSurface(st.idle, st.hover, state.hoverT);
                        auto m = state.headerBgMesh.get<Component::Mesh2D>();
                        m.color = surf.fill;
                        m.params = UI::Style::encodeSurfaceParams(surf);
                        m.extra = surf.border;
                        state.headerBgMesh.set<Component::Mesh2D>(m);
                    }
                }

                // Keep bodyClip synced (zero height when collapsed cleanly clips visuals & blocks clicks!)
                const Component::Clip2D clip{
                    world2D.position + glm::vec2(0.f, col.headerHeight) * world2D.scale,
                    {col.width * world2D.scale.x, std::max(0.f, state.currentBodyHeight) * world2D.scale.y},
                    Component::Clip2DMode::Intersect
                };
                if (state.bodyClip.id() != 0 && state.bodyClip.is_alive() &&
                    (std::fabs(clip.position.x - state.appliedBodyClip.position.x) > 0.05f ||
                     std::fabs(clip.position.y - state.appliedBodyClip.position.y) > 0.05f ||
                     std::fabs(clip.size.x - state.appliedBodyClip.size.x) > 0.05f ||
                     std::fabs(clip.size.y - state.appliedBodyClip.size.y) > 0.05f)) {
                    state.appliedBodyClip = clip;
                    state.bodyClip.set<Component::Clip2D>(clip);
                }

                // Publish live size for parent UIStack / UIScrollList reflow
                const glm::vec2 totalSize{col.width, col.headerHeight + state.currentBodyHeight};
                if (auto* rect = e.try_get_mut<Component::UIRect>()) {
                    rect->size = totalSize;
                }
                if (auto* li = e.try_get_mut<Component::UILayoutItem>()) {
                    li->size = totalSize;
                }
            });
    }
};

} // namespace Module
} // namespace Lu
