#pragma once

#include "flecs.h"
#include "UITabContainer.hpp"
#include "UIWindow.hpp"
#include "UIButton.hpp"
#include "UITheme.hpp"
#include "component/Transform2D.hpp"
#include "component/Transform2DGpu.hpp"
#include "component/Mesh2D.hpp"
#include "component/Clip2D.hpp"
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace Lu {
namespace Module {

namespace UITabDetail {
    inline void destroyEntity(flecs::entity& e) {
        if (e.id() != 0 && e.is_alive()) e.destruct();
        e = flecs::entity{};
    }

    inline void destroyParts(Component::UITabContainerState& s) {
        for (auto& b : s.tabButtons) destroyEntity(b);
        s.tabButtons.clear();
        for (auto& p : s.pages) destroyEntity(p);
        s.pages.clear();
        s.pageBuilt.clear();
        destroyEntity(s.backgroundTransform);  s.backgroundMesh = flecs::entity{};
        destroyEntity(s.railTransform);        s.railMesh = flecs::entity{};
        destroyEntity(s.contentWellTransform); s.contentWellMesh = flecs::entity{};
        destroyEntity(s.tabBarTransform);
        destroyEntity(s.indicatorTransform);   s.indicatorMesh = flecs::entity{};
        destroyEntity(s.pageHost);
    }

    inline Component::Clip2D hiddenClip() {
        return Component::Clip2D{{-1e6f, -1e6f}, {0.f, 0.f}, Component::Clip2DMode::Override};
    }

    inline Component::Clip2D visiblePageClip(const glm::vec2 hostWorldPos, const glm::vec2 contentSize, const glm::vec2 scale) {
        return Component::Clip2D{hostWorldPos, glm::max(contentSize, glm::vec2(0.f)) * scale, Component::Clip2DMode::Intersect};
    }

    inline Component::UIStateStyle makeTabButtonStyle(flecs::world w, const Component::UITabContainer& tc,
                                                      const glm::vec4 accent) {
        const auto* th = UI::Style::tryGetTheme(w);
        Component::UIStateStyle st = th ? th->buttonGhost : Component::UIStateStyle{};
        const Component::UISurface wellRef = th ? (tc.glass ? th->panelGlass : th->panel) : Component::UISurface{};

        if (tc.tabStyle == Component::UITabStyle::Attached) {
            uint8_t shape = UI::ShapeKind::TopRoundRect;
            if (tc.tabPlacement == Component::UITabPlacement::Bottom) shape = UI::ShapeKind::BottomRoundRect;
            if (tc.tabPlacement == Component::UITabPlacement::Left)   shape = UI::ShapeKind::LeftRoundRect;
            if (tc.tabPlacement == Component::UITabPlacement::Right)  shape = UI::ShapeKind::RightRoundRect;

            const float r = std::min(7.f, wellRef.cornerRadius);
            const glm::vec4 mutedFill = glm::vec4(glm::vec3(wellRef.fill) * 0.72f, tc.glass ? 0.35f : 0.78f);
            const glm::vec4 hoverFill = glm::vec4(glm::vec3(wellRef.fill) * 1.15f + glm::vec3(0.015f), tc.glass ? 0.55f : 0.92f);
            const glm::vec4 activeFill = glm::vec4(glm::vec3(wellRef.fill) * 1.28f + glm::vec3(0.015f), tc.glass ? 0.78f : 1.0f);

            st.idle = Component::UISurface{
                .fill = mutedFill, .border = glm::vec4(wellRef.border.r, wellRef.border.g, wellRef.border.b, 0.35f),
                .glow = {0.f, 0.f, 0.f, 0.f}, .cornerRadius = r, .borderWidth = 1.f,
                .gradient = 0.02f, .bevelStrength = 0.06f, .shapeKind = shape
            };
            st.hover = Component::UISurface{
                .fill = hoverFill, .border = glm::mix(wellRef.border, accent, 0.35f),
                .glow = {0.f, 0.f, 0.f, 0.f}, .cornerRadius = r, .borderWidth = 1.f,
                .gradient = 0.08f, .bevelStrength = 0.14f, .shapeKind = shape
            };
            st.pressed = st.hover;
            st.selected = Component::UISurface{
                .fill = activeFill, .border = glm::mix(wellRef.border, accent, 0.55f),
                .glow = {0.f, 0.f, 0.f, 0.f}, .cornerRadius = r, .borderWidth = 1.25f,
                .gradient = 0.12f, .bevelStrength = 0.22f, .shapeKind = shape
            };
        } else if (tc.tabStyle == Component::UITabStyle::Underline) {
            st.idle.fill = {0.f, 0.f, 0.f, 0.f};
            st.idle.border = {0.f, 0.f, 0.f, 0.f};
            st.idle.borderWidth = 0.f;
            st.idle.cornerRadius = 4.f;
            st.hover.fill = glm::vec4(accent.r, accent.g, accent.b, 0.10f);
            st.hover.border = {0.f, 0.f, 0.f, 0.f};
            st.hover.borderWidth = 0.f;
            st.hover.cornerRadius = 4.f;
            st.pressed = st.hover;
            st.selected.fill = glm::vec4(accent.r, accent.g, accent.b, 0.14f);
            st.selected.border = {0.f, 0.f, 0.f, 0.f};
            st.selected.borderWidth = 0.f;
            st.selected.cornerRadius = 4.f;
        } else {
            // Pill style: transparent buttons over the sliding pill indicator
            st.idle.fill = {0.f, 0.f, 0.f, 0.f};
            st.idle.border = {0.f, 0.f, 0.f, 0.f};
            st.idle.borderWidth = 0.f;
            st.hover.fill = glm::vec4(1.f, 1.f, 1.f, 0.05f);
            st.hover.border = {0.f, 0.f, 0.f, 0.f};
            st.hover.borderWidth = 0.f;
            st.hover.cornerRadius = 6.f;
            st.pressed = st.hover;
            st.selected.fill = {0.f, 0.f, 0.f, 0.f};
            st.selected.border = {0.f, 0.f, 0.f, 0.f};
            st.selected.borderWidth = 0.f;
        }
        return st;
    }

    inline void computeLayout(const Component::UITabContainer& tc, Component::UITabContainerState& state) {
        const uint32_t count = static_cast<uint32_t>(tc.tabs.size());
        const bool horizBar = (tc.tabPlacement == Component::UITabPlacement::Top ||
                               tc.tabPlacement == Component::UITabPlacement::Bottom);

        state.resolvedTabSize = tc.tabSize;
        if (horizBar && count > 0u) {
            const float maxFit = std::max(40.f, (tc.size.x - tc.tabSpacing * static_cast<float>(count - 1u)) / static_cast<float>(count));
            if (state.resolvedTabSize.x <= 0.f || (state.resolvedTabSize.x * static_cast<float>(count) + tc.tabSpacing * static_cast<float>(count - 1u)) > tc.size.x) {
                state.resolvedTabSize.x = maxFit;
            }
        }
        if (!horizBar && count > 0u) {
            const float maxFit = std::max(30.f, (tc.size.y - tc.tabSpacing * static_cast<float>(count - 1u)) / static_cast<float>(count));
            if (state.resolvedTabSize.y <= 0.f || (state.resolvedTabSize.y * static_cast<float>(count) + tc.tabSpacing * static_cast<float>(count - 1u)) > tc.size.y) {
                state.resolvedTabSize.y = maxFit;
            }
        }

        const float barGap = (tc.tabStyle == Component::UITabStyle::Attached) ? 0.f
                           : (tc.tabStyle == Component::UITabStyle::Underline) ? 4.f : 6.f;
        switch (tc.tabPlacement) {
            case Component::UITabPlacement::Top:
                state.pageOrigin = {tc.contentPadding.x, state.resolvedTabSize.y + barGap + tc.contentPadding.y};
                state.contentSize = {
                    std::max(20.f, tc.size.x - 2.f * tc.contentPadding.x),
                    std::max(20.f, tc.size.y - state.resolvedTabSize.y - barGap - 2.f * tc.contentPadding.y)
                };
                break;
            case Component::UITabPlacement::Bottom:
                state.pageOrigin = {tc.contentPadding.x, tc.contentPadding.y};
                state.contentSize = {
                    std::max(20.f, tc.size.x - 2.f * tc.contentPadding.x),
                    std::max(20.f, tc.size.y - state.resolvedTabSize.y - barGap - 2.f * tc.contentPadding.y)
                };
                break;
            case Component::UITabPlacement::Left:
                state.pageOrigin = {state.resolvedTabSize.x + barGap + tc.contentPadding.x, tc.contentPadding.y};
                state.contentSize = {
                    std::max(20.f, tc.size.x - state.resolvedTabSize.x - barGap - 2.f * tc.contentPadding.x),
                    std::max(20.f, tc.size.y - 2.f * tc.contentPadding.y)
                };
                break;
            case Component::UITabPlacement::Right:
                state.pageOrigin = {tc.contentPadding.x, tc.contentPadding.y};
                state.contentSize = {
                    std::max(20.f, tc.size.x - state.resolvedTabSize.x - barGap - 2.f * tc.contentPadding.x),
                    std::max(20.f, tc.size.y - 2.f * tc.contentPadding.y)
                };
                break;
        }
        state.appliedSize = tc.size;
    }

    inline void computeIndicatorTransform(const Component::UITabContainer& tc,
                                          const Component::UITabContainerState& state,
                                          const float posAlongBar,
                                          glm::vec2& outPos, glm::vec2& outScale) {
        if (tc.tabStyle == Component::UITabStyle::Pill) {
            const bool horizBar = (tc.tabPlacement == Component::UITabPlacement::Top ||
                                   tc.tabPlacement == Component::UITabPlacement::Bottom);
            glm::vec2 barOrigin{0.f, 0.f};
            if (tc.tabPlacement == Component::UITabPlacement::Bottom) barOrigin.y = tc.size.y - state.resolvedTabSize.y;
            if (tc.tabPlacement == Component::UITabPlacement::Right)  barOrigin.x = tc.size.x - state.resolvedTabSize.x;
            outPos = barOrigin + (horizBar ? glm::vec2(posAlongBar + 2.f, 2.f) : glm::vec2(2.f, posAlongBar + 2.f));
            outScale = glm::max(state.resolvedTabSize - glm::vec2(4.f), glm::vec2(8.f));
            return;
        }

        const float thick = std::max(2.f, tc.indicatorThickness);
        const bool isAttached = (tc.tabStyle == Component::UITabStyle::Attached);
        switch (tc.tabPlacement) {
            case Component::UITabPlacement::Top:
                outPos = {posAlongBar + (isAttached ? 4.f : 2.f), isAttached ? 1.f : (state.resolvedTabSize.y - thick)};
                outScale = {std::max(4.f, state.resolvedTabSize.x - (isAttached ? 8.f : 4.f)), thick};
                break;
            case Component::UITabPlacement::Bottom:
                outPos = {posAlongBar + (isAttached ? 4.f : 2.f), isAttached ? (tc.size.y - thick - 1.f) : (tc.size.y - state.resolvedTabSize.y)};
                outScale = {std::max(4.f, state.resolvedTabSize.x - (isAttached ? 8.f : 4.f)), thick};
                break;
            case Component::UITabPlacement::Left:
                outPos = {isAttached ? 1.f : (state.resolvedTabSize.x - thick), posAlongBar + (isAttached ? 4.f : 2.f)};
                outScale = {thick, std::max(4.f, state.resolvedTabSize.y - (isAttached ? 8.f : 4.f))};
                break;
            case Component::UITabPlacement::Right:
                outPos = {isAttached ? (tc.size.x - thick - 1.f) : (tc.size.x - state.resolvedTabSize.x), posAlongBar + (isAttached ? 4.f : 2.f)};
                outScale = {thick, std::max(4.f, state.resolvedTabSize.y - (isAttached ? 8.f : 4.f))};
                break;
        }
    }

    inline void ensurePageBuilt(flecs::world w, const Component::UITabContainer& tc,
                                Component::UITabContainerState& state, const uint32_t idx,
                                const glm::vec2 hostWorldPos, const glm::vec2 scale) {
        if (idx >= tc.tabs.size()) return;
        if (idx >= state.pages.size()) {
            state.pages.resize(tc.tabs.size());
            state.pageBuilt.resize(tc.tabs.size(), false);
        }
        if (state.pageBuilt[idx] && state.pages[idx].is_alive()) return;

        auto page = w.entity().set(flecs::Parent{state.pageHost})
            .set<Component::Transform2D>({.position = {0.f, 0.f}, .positionZ = 1u})
            .add<Component::Transform2DGpu>()
            .set<Component::Clip2D>(visiblePageClip(hostWorldPos, state.contentSize, scale))
            .set<Component::UIRect>({state.contentSize});
        state.pages[idx] = page;
        state.pageBuilt[idx] = true;

        if (tc.tabs[idx].createContent) {
            tc.tabs[idx].createContent(page, state.contentSize);
        }
    }

    inline void syncActivePage(flecs::world w, const Component::UITabContainer& tc,
                               Component::UITabContainerState& state,
                               const glm::vec2 hostWorldPos, const glm::vec2 scale) {
        const uint32_t count = static_cast<uint32_t>(tc.tabs.size());
        if (count == 0u) return;
        const uint32_t active = std::min(tc.activeTab, count - 1u);

        if (tc.keepPagesAlive) {
            ensurePageBuilt(w, tc, state, active, hostWorldPos, scale);
            for (uint32_t i = 0; i < state.pages.size(); ++i) {
                if (!state.pages[i].is_alive()) continue;
                state.pages[i].set<Component::Clip2D>(
                    (i == active) ? visiblePageClip(hostWorldPos, state.contentSize, scale) : hiddenClip());
            }
        } else {
            for (uint32_t i = 0; i < state.pages.size(); ++i) {
                if (i != active) {
                    destroyEntity(state.pages[i]);
                    if (i < state.pageBuilt.size()) state.pageBuilt[i] = false;
                }
            }
            ensurePageBuilt(w, tc, state, active, hostWorldPos, scale);
        }

        for (uint32_t i = 0; i < state.tabButtons.size(); ++i) {
            if (!state.tabButtons[i].is_alive()) continue;
            if (auto* btn = state.tabButtons[i].try_get_mut<Component::UIButton>()) {
                btn->selected = (i == active);
            }
        }

        if (state.indicatorMesh.is_alive()) {
            const auto* th = UI::Style::tryGetTheme(w);
            const glm::vec4 accent = tc.tabs[active].colorAccent.a > 0.01f
                ? tc.tabs[active].colorAccent
                : (th ? th->accent : UI::srgb(0.24f, 0.76f, 0.98f, 1.f));
            if (const auto* cur = state.indicatorMesh.try_get<Component::Mesh2D>()) {
                Component::Mesh2D nm = *cur;
                if (tc.tabStyle == Component::UITabStyle::Pill) {
                    nm.color = glm::vec4(accent.r, accent.g, accent.b, 0.24f);
                    nm.extra = glm::vec4(accent.r, accent.g, accent.b, 0.72f);
                } else {
                    nm.color = accent;
                }
                state.indicatorMesh.set<Component::Mesh2D>(nm);
            }
        }
    }

    inline void applyLiveResize(flecs::entity e, const Component::UITabContainer& tc,
                                Component::UITabContainerState& state,
                                const glm::vec2 wtPos, const glm::vec2 wtScale) {
        computeLayout(tc, state);
        const uint32_t count = static_cast<uint32_t>(tc.tabs.size());
        const bool horizBar = (tc.tabPlacement == Component::UITabPlacement::Top ||
                               tc.tabPlacement == Component::UITabPlacement::Bottom);

        if (state.backgroundTransform.is_alive()) {
            if (auto* t = state.backgroundTransform.try_get_mut<Component::Transform2D>()) t->scale = tc.size;
        }
        if (state.railTransform.is_alive()) {
            if (auto* t = state.railTransform.try_get_mut<Component::Transform2D>()) {
                if (tc.tabStyle == Component::UITabStyle::Pill) {
                    t->scale = horizBar ? glm::vec2(tc.size.x, state.resolvedTabSize.y)
                                        : glm::vec2(state.resolvedTabSize.x, tc.size.y);
                } else {
                    if (tc.tabPlacement == Component::UITabPlacement::Top) {
                        t->position = {0.f, state.resolvedTabSize.y};
                        t->scale = {tc.size.x, 1.f};
                    } else if (tc.tabPlacement == Component::UITabPlacement::Bottom) {
                        t->position = {0.f, tc.size.y - state.resolvedTabSize.y - 1.f};
                        t->scale = {tc.size.x, 1.f};
                    } else if (tc.tabPlacement == Component::UITabPlacement::Left) {
                        t->position = {state.resolvedTabSize.x, 0.f};
                        t->scale = {1.f, tc.size.y};
                    } else {
                        t->position = {tc.size.x - state.resolvedTabSize.x - 1.f, 0.f};
                        t->scale = {1.f, tc.size.y};
                    }
                }
            }
        }
        if (state.contentWellTransform.is_alive()) {
            if (auto* t = state.contentWellTransform.try_get_mut<Component::Transform2D>()) {
                const glm::vec2 wellPos = state.pageOrigin - tc.contentPadding;
                const glm::vec2 wellSz = state.contentSize + 2.f * tc.contentPadding;
                t->position = wellPos;
                t->scale = wellSz;
            }
        }

        glm::vec2 barOrigin{0.f, 0.f};
        if (tc.tabPlacement == Component::UITabPlacement::Bottom) barOrigin.y = tc.size.y - state.resolvedTabSize.y;
        if (tc.tabPlacement == Component::UITabPlacement::Right)  barOrigin.x = tc.size.x - state.resolvedTabSize.x;
        if (state.tabBarTransform.is_alive()) {
            if (auto* t = state.tabBarTransform.try_get_mut<Component::Transform2D>()) t->position = barOrigin;
        }

        for (uint32_t i = 0; i < state.tabButtons.size(); ++i) {
            if (!state.tabButtons[i].is_alive()) continue;
            const float offset = static_cast<float>(i) * ((horizBar ? state.resolvedTabSize.x : state.resolvedTabSize.y) + tc.tabSpacing);
            const glm::vec2 pos = horizBar ? glm::vec2(offset, 0.f) : glm::vec2(0.f, offset);
            if (auto* t = state.tabButtons[i].try_get_mut<Component::Transform2D>()) t->position = pos;
            if (auto* b = state.tabButtons[i].try_get_mut<Component::UIButton>()) {
                if (b->size != state.resolvedTabSize) {
                    b->size = state.resolvedTabSize;
                    state.tabButtons[i].add<Component::UIButtonDirty>();
                }
            }
        }

        const uint32_t active = (count > 0u) ? std::min(tc.activeTab, count - 1u) : 0u;
        const float step = (horizBar ? state.resolvedTabSize.x : state.resolvedTabSize.y) + tc.tabSpacing;
        state.indicatorPos = static_cast<float>(active) * step;
        if (state.indicatorTransform.is_alive()) {
            glm::vec2 indPos, indScale;
            computeIndicatorTransform(tc, state, state.indicatorPos, indPos, indScale);
            if (auto* t = state.indicatorTransform.try_get_mut<Component::Transform2D>()) {
                t->position = indPos;
                t->scale = indScale;
            }
        }

        if (state.pageHost.is_alive()) {
            if (auto* t = state.pageHost.try_get_mut<Component::Transform2D>()) t->position = state.pageOrigin;
            state.pageHost.set<Component::UIRect>({state.contentSize});
        }

        const glm::vec2 hostWorldPos = wtPos + state.pageOrigin * wtScale;
        state.appliedPageClip = visiblePageClip(hostWorldPos, state.contentSize, wtScale);
        for (uint32_t i = 0; i < state.pages.size(); ++i) {
            if (!state.pages[i].is_alive()) continue;
            state.pages[i].set<Component::UIRect>({state.contentSize});
            if (i == active) {
                state.pages[i].set<Component::Clip2D>(state.appliedPageClip);
            }
            if (tc.onPageResized) tc.onPageResized(e, i, state.contentSize);
        }
        e.set<Component::UIRect>({tc.size});
    }

    inline void buildParts(flecs::entity e, const Component::UITabContainer& tc,
                           const Component::Transform2D& tr, Component::UITabContainerState& state) {
        flecs::world w = e.world();
        const auto* th = UI::Style::tryGetTheme(w);
        state.appliedThemeVersion = th ? th->version : 0u;
        const flecs::entity quad = UI::Style::resolveMesh(w, {});
        const uint32_t count = static_cast<uint32_t>(tc.tabs.size());
        const bool horizBar = (tc.tabPlacement == Component::UITabPlacement::Top ||
                               tc.tabPlacement == Component::UITabPlacement::Bottom);

        computeLayout(tc, state);

        const Component::UISurface surf = th ? (tc.glass ? th->panelGlass : th->panel) : Component::UISurface{};
        const flecs::entity pipe = UI::Style::resolveSurfacePipeline(w, {}, surf.fill.a);
        const flecs::entity glassPipe = UI::Style::resolveSurfacePipeline(w, {}, 0.5f);

        // Optional outer container background
        if (tc.useThemePanel && quad.id() != 0 && pipe.id() != 0) {
            state.backgroundTransform = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.positionZ = 0u, .scale = tc.size})
                .add<Component::Transform2DGpu>();
            state.backgroundMesh = w.entity().set(flecs::Parent{state.backgroundTransform})
                .set(Component::Mesh2D{
                    .mesh = quad, .pipeline = pipe, .color = surf.fill,
                    .params = UI::Style::encodeSurfaceParams(surf), .extra = surf.border
                });
        }

        // Recessed content well (gives AAA visual separation between tab strip and container body without box-in-box borders)
        if (tc.insetContentWell && quad.id() != 0 && (glassPipe.id() != 0 || pipe.id() != 0)) {
            Component::UISurface well = surf;
            well.fill = glm::vec4(glm::vec3(surf.fill) * 0.72f, tc.glass ? 0.38f : 0.94f);
            well.border = glm::vec4(surf.border.r, surf.border.g, surf.border.b, 0.42f);
            well.borderWidth = 1.f;
            well.gradient = -0.06f; // recessed inset
            well.bevelStrength = 0.04f;
            well.cornerRadius = std::min(6.f, surf.cornerRadius);
            if (tc.tabStyle == Component::UITabStyle::Attached && tc.tabPlacement == Component::UITabPlacement::Top) {
                well.shapeKind = UI::ShapeKind::BottomRoundRect;
            }
            const flecs::entity wellPipe = UI::Style::resolveSurfacePipeline(w, {}, well.fill.a);
            const glm::vec2 wellPos = state.pageOrigin - tc.contentPadding;
            const glm::vec2 wellSz = state.contentSize + 2.f * tc.contentPadding;

            state.contentWellTransform = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.position = wellPos, .positionZ = 1u, .scale = wellSz})
                .add<Component::Transform2DGpu>();
            state.contentWellMesh = w.entity().set(flecs::Parent{state.contentWellTransform})
                .set(Component::Mesh2D{
                    .mesh = quad, .pipeline = wellPipe, .color = well.fill,
                    .params = UI::Style::encodeSurfaceParams(well), .extra = well.border
                });
        }

        // Tab bar origin & hairline/pill rail
        glm::vec2 barOrigin{0.f, 0.f};
        if (tc.tabPlacement == Component::UITabPlacement::Bottom) barOrigin.y = tc.size.y - state.resolvedTabSize.y;
        if (tc.tabPlacement == Component::UITabPlacement::Right)  barOrigin.x = tc.size.x - state.resolvedTabSize.x;

        if (quad.id() != 0 && (glassPipe.id() != 0 || pipe.id() != 0)) {
            if (tc.tabStyle == Component::UITabStyle::Pill) {
                const glm::vec2 railSz = horizBar ? glm::vec2(tc.size.x, state.resolvedTabSize.y)
                                                  : glm::vec2(state.resolvedTabSize.x, tc.size.y);
                state.railTransform = w.entity().set(flecs::Parent{e})
                    .set<Component::Transform2D>({.position = barOrigin, .positionZ = 1u, .scale = railSz})
                    .add<Component::Transform2DGpu>();
                state.railMesh = w.entity().set(flecs::Parent{state.railTransform})
                    .set(Component::Mesh2D{
                        .mesh = quad, .pipeline = glassPipe.id() != 0 ? glassPipe : pipe,
                        .color = glm::vec4(0.f, 0.f, 0.f, 0.30f),
                        .params = {8.f, 1.f, 0.f, -0.05f},
                        .extra = glm::vec4(surf.border.r, surf.border.g, surf.border.b, 0.35f)
                    });
            } else {
                glm::vec2 rPos{0.f, state.resolvedTabSize.y};
                glm::vec2 rSz{tc.size.x, 1.f};
                if (tc.tabPlacement == Component::UITabPlacement::Bottom) { rPos = {0.f, tc.size.y - state.resolvedTabSize.y - 1.f}; rSz = {tc.size.x, 1.f}; }
                if (tc.tabPlacement == Component::UITabPlacement::Left)   { rPos = {state.resolvedTabSize.x, 0.f}; rSz = {1.f, tc.size.y}; }
                if (tc.tabPlacement == Component::UITabPlacement::Right)  { rPos = {tc.size.x - state.resolvedTabSize.x - 1.f, 0.f}; rSz = {1.f, tc.size.y}; }
                state.railTransform = w.entity().set(flecs::Parent{e})
                    .set<Component::Transform2D>({.position = rPos, .positionZ = 2u, .scale = rSz})
                    .add<Component::Transform2DGpu>();
                state.railMesh = w.entity().set(flecs::Parent{state.railTransform})
                    .set(Component::Mesh2D{
                        .mesh = quad, .pipeline = glassPipe.id() != 0 ? glassPipe : pipe,
                        .color = glm::vec4(surf.border.r, surf.border.g, surf.border.b, 0.48f)
                    });
            }
        }

        state.tabBarTransform = w.entity().set(flecs::Parent{e})
            .set<Component::Transform2D>({.position = barOrigin, .positionZ = 3u})
            .add<Component::Transform2DGpu>();

        const uint32_t active = (count > 0u) ? std::min(tc.activeTab, count - 1u) : 0u;
        const glm::vec4 defaultAccent = th ? th->accent : UI::srgb(0.24f, 0.76f, 0.98f, 1.f);
        state.tabButtons.reserve(count);
        for (uint32_t i = 0; i < count; ++i) {
            const float offset = static_cast<float>(i) * ((horizBar ? state.resolvedTabSize.x : state.resolvedTabSize.y) + tc.tabSpacing);
            const glm::vec2 pos = horizBar ? glm::vec2(offset, 0.f) : glm::vec2(0.f, offset);
            auto btn = w.entity().set(flecs::Parent{state.tabBarTransform})
                .set<Component::Transform2D>({.position = pos, .positionZ = 1u})
                .add<Component::Transform2DGpu>();

            if (tc.tabs[i].createTabHeader) {
                tc.tabs[i].createTabHeader(btn, state.resolvedTabSize, i == active);
            } else {
                const glm::vec4 tabAccent = tc.tabs[i].colorAccent.a > 0.01f ? tc.tabs[i].colorAccent : defaultAccent;
                btn.set(Component::UIButton{
                    .text = tc.tabs[i].title,
                    .fontSize = 13.5f,
                    .align = horizBar ? Lu::TextAlign::Center : Lu::TextAlign::Left,
                    .customStyle = true,
                    .style = makeTabButtonStyle(w, tc, tabAccent),
                    .iconKind = tc.tabs[i].iconKind,
                    .iconSize = {15.f, 15.f},
                    .badgeText = tc.tabs[i].badgeCount > 0u ? std::to_string(tc.tabs[i].badgeCount) : "",
                    .selected = (i == active),
                    .size = state.resolvedTabSize,
                    .onClicked = [owner = e, i](flecs::entity) {
                        if (!owner.is_alive()) return;
                        if (auto* t = owner.try_get_mut<Component::UITabContainer>()) {
                            if (t->activeTab != i) {
                                t->activeTab = i;
                                if (t->onTabChanged) t->onTabChanged(owner, i);
                            }
                        }
                    }
                });
            }
            state.tabButtons.push_back(btn);
        }

        // Active tab SDF indicator bar / sliding pill
        if (count > 0u && quad.id() != 0) {
            const float step = (horizBar ? state.resolvedTabSize.x : state.resolvedTabSize.y) + tc.tabSpacing;
            state.indicatorPos = static_cast<float>(active) * step;
            glm::vec2 indPos, indScale;
            computeIndicatorTransform(tc, state, state.indicatorPos, indPos, indScale);
            const glm::vec4 accent = tc.tabs[active].colorAccent.a > 0.01f ? tc.tabs[active].colorAccent : defaultAccent;
            const bool isPill = (tc.tabStyle == Component::UITabStyle::Pill);
            const flecs::entity indPipe = UI::Style::resolveSurfacePipeline(w, {}, isPill ? 0.5f : 1.f);
            if (indPipe.id() != 0) {
                state.indicatorTransform = w.entity().set(flecs::Parent{e})
                    .set<Component::Transform2D>({.position = indPos, .positionZ = isPill ? 2u : 7u, .scale = indScale})
                    .add<Component::Transform2DGpu>();
                state.indicatorMesh = w.entity().set(flecs::Parent{state.indicatorTransform})
                    .set(Component::Mesh2D{
                        .mesh = quad, .pipeline = indPipe,
                        .color = isPill ? glm::vec4(accent.r, accent.g, accent.b, 0.24f) : accent,
                        .params = isPill ? glm::vec4(6.f, 1.2f, 0.f, 0.06f) : glm::vec4(1.5f, 0.f, 0.f, 0.f),
                        .extra = isPill ? glm::vec4(accent.r, accent.g, accent.b, 0.72f) : glm::vec4(0.f)
                    });
            }
        }

        // Page host
        state.pageHost = w.entity().set(flecs::Parent{e})
            .set<Component::Transform2D>({.position = state.pageOrigin, .positionZ = 4u})
            .add<Component::Transform2DGpu>()
            .set<Component::UIRect>({state.contentSize});

        state.pages.resize(count);
        state.pageBuilt.resize(count, false);
        state.appliedTab = active;

        glm::vec2 hostWorldPos = tr.position + state.pageOrigin * tr.scale;
        glm::vec2 hostScale = tr.scale;
        if (const auto* wt = e.try_get<Component::WorldTransform2D>()) {
            hostWorldPos = wt->position + state.pageOrigin * wt->scale;
            hostScale = wt->scale;
        }
        state.appliedPageClip = visiblePageClip(hostWorldPos, state.contentSize, hostScale);
        if (count > 0u) {
            ensurePageBuilt(w, tc, state, active, hostWorldPos, hostScale);
        }

        e.set<Component::UIRect>({tc.size});
    }
} // namespace UITabDetail

struct UITabContainer {
    explicit UITabContainer(flecs::world& world) {
        world.component<Component::UITabContainer>();
        world.component<Component::UITabContainerState>();
        world.component<Component::UITabContainerDirty>();

        world.observer<const Component::UITabContainer>().with<Component::Transform2D>().filter().event(flecs::OnSet)
            .each([](flecs::entity e, const Component::UITabContainer&) { e.add<Component::UITabContainerDirty>(); });
        world.observer().with<Component::UITabContainer>().filter().with<Component::Transform2D>().event(flecs::OnAdd)
            .each([](flecs::entity e) { e.add<Component::UITabContainerDirty>(); });

        world.system<const Component::UITabContainer, const Component::Transform2D>("Build UITabContainer")
            .with<Component::UITabContainerDirty>()
            .kind(flecs::PreUpdate)
            .immediate()
            .run([](flecs::iter& it) {
                struct Pending { flecs::entity e; Component::UITabContainer tc; Component::Transform2D tr; };
                std::vector<Pending> batch;
                while (it.next()) {
                    auto tcs = it.field<const Component::UITabContainer>(0);
                    auto trs = it.field<const Component::Transform2D>(1);
                    for (size_t i = 0; i < it.count(); ++i) batch.push_back({it.entity(i), tcs[i], trs[i]});
                }
                for (auto& item : batch) {
                    if (!item.e.is_alive()) continue;
                    Component::UITabContainerState state;
                    if (auto* prev = item.e.try_get_mut<Component::UITabContainerState>()) {
                        UITabDetail::destroyParts(*prev);
                    }
                    UITabDetail::buildParts(item.e, item.tc, item.tr, state);
                    item.e.set<Component::UITabContainerState>(state);
                    item.e.remove<Component::UITabContainerDirty>();
                }
            });

        world.observer<const Component::Transform2D, const Component::UITabContainer>().event(flecs::OnRemove)
            .each([](flecs::entity e, const Component::Transform2D&, const Component::UITabContainer&) {
                if (auto* st = e.try_get_mut<Component::UITabContainerState>()) UITabDetail::destroyParts(*st);
                e.remove<Component::UITabContainerState>();
                e.remove<Component::UITabContainerDirty>();
            });

        // Runtime tab switch, live resize, smooth indicator slide, theme refresh, and page clip sync
        world.system<const Component::WorldTransform2D, Component::UITabContainer, Component::UITabContainerState>("UITabContainer Update")
            .each([](flecs::iter& it, size_t row, const Component::WorldTransform2D& wt,
                     Component::UITabContainer& tc, Component::UITabContainerState& state) {
                flecs::entity e = it.entity(row);
                flecs::world w = e.world();
                const uint32_t count = static_cast<uint32_t>(tc.tabs.size());
                if (count == 0u) return;

                // Optional UIFillParent auto-sizing from parent UIRect
                if (const auto* fill = e.try_get<Component::UIFillParent>()) {
                    if (flecs::entity p = e.parent(); p.is_valid()) {
                        if (const auto* pr = p.try_get<Component::UIRect>()) {
                            const glm::vec2 target = glm::max(pr->size - fill->inset * 2.f, glm::vec2(60.f, 40.f));
                            if (target != tc.size) tc.size = target;
                        }
                    }
                }

                if (tc.size != state.appliedSize) {
                    UITabDetail::applyLiveResize(e, tc, state, wt.position, wt.scale);
                }

                const uint32_t active = std::min(tc.activeTab, count - 1u);
                const glm::vec2 hostWorldPos = wt.position + state.pageOrigin * wt.scale;
                const Component::Clip2D curClip = UITabDetail::visiblePageClip(hostWorldPos, state.contentSize, wt.scale);

                const auto* th = UI::Style::tryGetTheme(w);
                const uint32_t themeVer = th ? th->version : 0u;

                if (active != state.appliedTab || themeVer != state.appliedThemeVersion) {
                    const bool themeChanged = (themeVer != state.appliedThemeVersion);
                    state.appliedTab = active;
                    state.appliedThemeVersion = themeVer;
                    UITabDetail::syncActivePage(w, tc, state, hostWorldPos, wt.scale);
                    if (th && themeChanged) {
                        const Component::UISurface surf = tc.glass ? th->panelGlass : th->panel;
                        if (tc.useThemePanel && state.backgroundMesh.is_alive()) {
                            if (const auto* cur = state.backgroundMesh.try_get<Component::Mesh2D>()) {
                                Component::Mesh2D nm = *cur;
                                nm.pipeline = UI::Style::resolveSurfacePipeline(w, {}, surf.fill.a);
                                nm.color = surf.fill;
                                nm.params = UI::Style::encodeSurfaceParams(surf);
                                nm.extra = surf.border;
                                state.backgroundMesh.set<Component::Mesh2D>(nm);
                            }
                        }
                        if (tc.insetContentWell && state.contentWellMesh.is_alive()) {
                            Component::UISurface well = surf;
                            well.fill = glm::vec4(glm::vec3(surf.fill) * 0.72f, tc.glass ? 0.38f : 0.94f);
                            well.border = glm::vec4(surf.border.r, surf.border.g, surf.border.b, 0.42f);
                            well.borderWidth = 1.f;
                            well.gradient = -0.06f;
                            well.bevelStrength = 0.04f;
                            well.cornerRadius = std::min(6.f, surf.cornerRadius);
                            if (tc.tabStyle == Component::UITabStyle::Attached && tc.tabPlacement == Component::UITabPlacement::Top) {
                                well.shapeKind = UI::ShapeKind::BottomRoundRect;
                            }
                            if (const auto* cur = state.contentWellMesh.try_get<Component::Mesh2D>()) {
                                Component::Mesh2D nm = *cur;
                                nm.pipeline = UI::Style::resolveSurfacePipeline(w, {}, well.fill.a);
                                nm.color = well.fill;
                                nm.params = UI::Style::encodeSurfaceParams(well);
                                nm.extra = well.border;
                                state.contentWellMesh.set<Component::Mesh2D>(nm);
                            }
                        }
                        for (uint32_t i = 0; i < state.tabButtons.size(); ++i) {
                            if (!state.tabButtons[i].is_alive()) continue;
                            if (auto* btn = state.tabButtons[i].try_get_mut<Component::UIButton>()) {
                                const glm::vec4 tabAccent = (i < tc.tabs.size() && tc.tabs[i].colorAccent.a > 0.01f)
                                    ? tc.tabs[i].colorAccent : th->accent;
                                btn->style = UITabDetail::makeTabButtonStyle(w, tc, tabAccent);
                            }
                        }
                    }
                } else if (curClip.position != state.appliedPageClip.position || curClip.size != state.appliedPageClip.size) {
                    state.appliedPageClip = curClip;
                    if (active < state.pages.size() && state.pages[active].is_alive()) {
                        state.pages[active].set<Component::Clip2D>(curClip);
                    }
                }

                // Smoothly slide active indicator bar / pill
                const bool horizBar = (tc.tabPlacement == Component::UITabPlacement::Top ||
                                       tc.tabPlacement == Component::UITabPlacement::Bottom);
                const float step = (horizBar ? state.resolvedTabSize.x : state.resolvedTabSize.y) + tc.tabSpacing;
                const float targetPos = static_cast<float>(active) * step;
                const float alpha = (tc.smoothTime <= 1e-4f) ? 1.f : (1.f - std::exp(-it.delta_time() / tc.smoothTime));
                const float nextPos = state.indicatorPos + (targetPos - state.indicatorPos) * alpha;
                if (std::fabs(nextPos - state.indicatorPos) > 0.05f) {
                    state.indicatorPos = (std::fabs(targetPos - nextPos) < 0.25f) ? targetPos : nextPos;
                    if (state.indicatorTransform.is_alive()) {
                        glm::vec2 indPos, indScale;
                        UITabDetail::computeIndicatorTransform(tc, state, state.indicatorPos, indPos, indScale);
                        if (auto* t = state.indicatorTransform.try_get_mut<Component::Transform2D>()) {
                            t->position = indPos;
                            t->scale = indScale;
                        }
                    }
                }
            });
    }
};

} // namespace Module
} // namespace Lu
