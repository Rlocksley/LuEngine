#pragma once

#include "flecs.h"
#include "UITabContainer.hpp"
#include "UIButton.hpp"
#include "UITheme.hpp"
#include "UIAnchor.hpp"
#include "component/Transform2D.hpp"
#include "component/Transform2DGpu.hpp"
#include "component/Mesh2D.hpp"
#include "component/Clip2D.hpp"
#include <algorithm>
#include <cmath>
#include <string>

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
        destroyEntity(s.backgroundTransform); s.backgroundMesh = flecs::entity{};
        destroyEntity(s.tabBarTransform);
        destroyEntity(s.indicatorTransform);  s.indicatorMesh = flecs::entity{};
        destroyEntity(s.pageHost);
    }

    inline Component::Clip2D hiddenClip() {
        return Component::Clip2D{{-1e6f, -1e6f}, {0.f, 0.f}, Component::Clip2DMode::Override};
    }

    inline Component::Clip2D visiblePageClip(const glm::vec2 hostWorldPos, const glm::vec2 contentSize, const glm::vec2 scale) {
        return Component::Clip2D{hostWorldPos, glm::max(contentSize, glm::vec2(0.f)) * scale, Component::Clip2DMode::Intersect};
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
                if (state.pages[i].id() == 0 || !state.pages[i].is_alive()) continue;
                if (i == active) {
                    state.pages[i].set<Component::Clip2D>(visiblePageClip(hostWorldPos, state.contentSize, scale));
                } else {
                    state.pages[i].set<Component::Clip2D>(hiddenClip());
                }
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

        // Sync tab button selected state
        for (uint32_t i = 0; i < state.tabButtons.size(); ++i) {
            if (state.tabButtons[i].id() == 0 || !state.tabButtons[i].is_alive()) continue;
            if (auto* btn = state.tabButtons[i].try_get_mut<Component::UIButton>()) {
                btn->selected = (i == active);
            }
        }

        // Tint indicator with tab colorAccent (or theme accent)
        if (state.indicatorMesh.id() != 0 && state.indicatorMesh.is_alive()) {
            const auto* th = UI::Style::tryGetTheme(w);
            const glm::vec4 accent = tc.tabs[active].colorAccent.a > 0.01f
                ? tc.tabs[active].colorAccent
                : (th ? th->accent : glm::vec4(0.22f, 0.74f, 0.96f, 1.f));
            auto m = state.indicatorMesh.get<Component::Mesh2D>();
            m.color = accent;
            state.indicatorMesh.set<Component::Mesh2D>(m);
        }
    }

    inline void computeIndicatorTransform(const Component::UITabContainer& tc,
                                          const Component::UITabContainerState& state,
                                          const float posAlongBar,
                                          glm::vec2& outPos, glm::vec2& outScale) {
        const float thick = std::max(2.f, tc.indicatorThickness);
        switch (tc.tabPlacement) {
            case Component::UITabPlacement::Top:
                outPos = {posAlongBar, state.resolvedTabSize.y - thick};
                outScale = {state.resolvedTabSize.x, thick};
                break;
            case Component::UITabPlacement::Bottom:
                outPos = {posAlongBar, tc.size.y - state.resolvedTabSize.y};
                outScale = {state.resolvedTabSize.x, thick};
                break;
            case Component::UITabPlacement::Left:
                outPos = {state.resolvedTabSize.x - thick, posAlongBar};
                outScale = {thick, state.resolvedTabSize.y};
                break;
            case Component::UITabPlacement::Right:
                outPos = {tc.size.x - state.resolvedTabSize.x, posAlongBar};
                outScale = {thick, state.resolvedTabSize.y};
                break;
        }
    }

    inline void buildParts(flecs::entity e, const Component::UITabContainer& tc,
                           const Component::Transform2D& transform, Component::UITabContainerState& state) {
        flecs::world w = e.world();
        const auto* th = UI::Style::tryGetTheme(w);
        const flecs::entity quad = UI::Style::resolveMesh(w, {});
        const uint32_t count = static_cast<uint32_t>(tc.tabs.size());
        const bool horizBar = (tc.tabPlacement == Component::UITabPlacement::Top ||
                               tc.tabPlacement == Component::UITabPlacement::Bottom);

        // Resolve tab button dimensions
        state.resolvedTabSize = tc.tabSize;
        if (tc.stretchTabs && count > 0u) {
            if (horizBar) {
                state.resolvedTabSize.x = std::max(24.f, (tc.size.x - tc.tabSpacing * static_cast<float>(count - 1u)) / static_cast<float>(count));
            } else {
                state.resolvedTabSize.y = std::max(24.f, (tc.size.y - tc.tabSpacing * static_cast<float>(count - 1u)) / static_cast<float>(count));
            }
        }

        // Compute content rect
        glm::vec2 barOrigin{0.f, 0.f};
        switch (tc.tabPlacement) {
            case Component::UITabPlacement::Top:
                barOrigin = {0.f, 0.f};
                state.contentOrigin = {tc.contentPadding, state.resolvedTabSize.y + tc.contentPadding};
                state.contentSize = {
                    std::max(0.f, tc.size.x - 2.f * tc.contentPadding),
                    std::max(0.f, tc.size.y - state.resolvedTabSize.y - 2.f * tc.contentPadding)
                };
                break;
            case Component::UITabPlacement::Bottom:
                barOrigin = {0.f, tc.size.y - state.resolvedTabSize.y};
                state.contentOrigin = {tc.contentPadding, tc.contentPadding};
                state.contentSize = {
                    std::max(0.f, tc.size.x - 2.f * tc.contentPadding),
                    std::max(0.f, tc.size.y - state.resolvedTabSize.y - 2.f * tc.contentPadding)
                };
                break;
            case Component::UITabPlacement::Left:
                barOrigin = {0.f, 0.f};
                state.contentOrigin = {state.resolvedTabSize.x + tc.contentPadding, tc.contentPadding};
                state.contentSize = {
                    std::max(0.f, tc.size.x - state.resolvedTabSize.x - 2.f * tc.contentPadding),
                    std::max(0.f, tc.size.y - 2.f * tc.contentPadding)
                };
                break;
            case Component::UITabPlacement::Right:
                barOrigin = {tc.size.x - state.resolvedTabSize.x, 0.f};
                state.contentOrigin = {tc.contentPadding, tc.contentPadding};
                state.contentSize = {
                    std::max(0.f, tc.size.x - state.resolvedTabSize.x - 2.f * tc.contentPadding),
                    std::max(0.f, tc.size.y - 2.f * tc.contentPadding)
                };
                break;
        }

        // Optional background
        if (quad.id() != 0 && (tc.useThemePanel || tc.backgroundColor.a > 0.001f)) {
            Component::UISurface bgSurf = th ? th->panel : UI::Themes::ArcaneObsidian().panel;
            if (!tc.useThemePanel) {
                bgSurf.fill = tc.backgroundColor;
                bgSurf.border = tc.backgroundBorder;
                bgSurf.glow = glm::vec4(0.f);
            }
            const flecs::entity pipe = UI::Style::resolveSurfacePipeline(w, {}, bgSurf.fill.a);
            if (pipe.id() != 0) {
                state.backgroundTransform = w.entity().set(flecs::Parent{e})
                    .set<Component::Transform2D>({.positionZ = 0u, .scale = tc.size})
                    .add<Component::Transform2DGpu>();
                state.backgroundMesh = w.entity().set(flecs::Parent{state.backgroundTransform})
                    .set(Component::Mesh2D{
                        .mesh = quad, .pipeline = pipe, .color = bgSurf.fill,
                        .params = UI::Style::encodeSurfaceParams(bgSurf), .extra = bgSurf.border
                    });
            }
        }

        // Tab bar
        state.tabBarTransform = w.entity().set(flecs::Parent{e})
            .set<Component::Transform2D>({.position = barOrigin, .positionZ = 4u})
            .add<Component::Transform2DGpu>();

        const uint32_t active = count > 0u ? std::min(tc.activeTab, count - 1u) : 0u;
        state.appliedTab = active;

        const Component::UIStateStyle baseTabStyle = th ? th->buttonSecondary : UI::Themes::ArcaneObsidian().buttonSecondary;
        const uint8_t tabShape =
            tc.tabPlacement == Component::UITabPlacement::Top ? UI::ShapeKind::TopRound :
            tc.tabPlacement == Component::UITabPlacement::Bottom ? UI::ShapeKind::BottomRound :
            tc.tabPlacement == Component::UITabPlacement::Left ? UI::ShapeKind::LeftRound :
            UI::ShapeKind::RightRound;

        state.tabButtons.reserve(count);
        for (uint32_t i = 0; i < count; ++i) {
            const auto& def = tc.tabs[i];
            const glm::vec2 pos = horizBar
                ? glm::vec2(static_cast<float>(i) * (state.resolvedTabSize.x + tc.tabSpacing), 0.f)
                : glm::vec2(0.f, static_cast<float>(i) * (state.resolvedTabSize.y + tc.tabSpacing));
            auto tabEnt = w.entity().set(flecs::Parent{state.tabBarTransform})
                .set<Component::Transform2D>({.position = pos, .positionZ = 1u})
                .add<Component::Transform2DGpu>();
            state.tabButtons.push_back(tabEnt);

            if (def.createTabHeader) {
                def.createTabHeader(tabEnt, i, state.resolvedTabSize, i == active);
            } else {
                Component::UIStateStyle st = baseTabStyle;
                st.idle.shapeKind = tabShape;
                st.hover.shapeKind = tabShape;
                st.pressed.shapeKind = tabShape;
                st.selected.shapeKind = tabShape;
                st.disabled.shapeKind = tabShape;
                st.focused.shapeKind = tabShape;
                if (def.colorAccent.a > 0.01f) {
                    st.selected.border = def.colorAccent;
                    st.selected.glow = glm::vec4(def.colorAccent.r, def.colorAccent.g, def.colorAccent.b, 0.45f);
                }

                Component::UIButton btn{};
                btn.size = state.resolvedTabSize;
                btn.text = def.title;
                btn.iconTexture = def.iconTexture;
                btn.iconKind = def.iconKind;
                btn.badgeText = def.badgeCount > 0u ? std::to_string(def.badgeCount) : std::string{};
                btn.mode = Component::UIButtonMode::Momentary;
                btn.selected = (i == active);
                btn.useStyle = true;
                btn.customStyle = true;
                btn.style = st;
                btn.fontSize = 15.f;
                btn.onClicked = [e, i](flecs::entity) {
                    if (!e.is_alive()) return;
                    if (auto* comp = e.try_get_mut<Component::UITabContainer>()) {
                        if (comp->activeTab != i) {
                            comp->activeTab = i;
                            if (comp->onTabChanged) comp->onTabChanged(e, i);
                        }
                    }
                };
                tabEnt.set<Component::UIButton>(btn);
            }
        }

        // Animated SDF active indicator bar
        if (quad.id() != 0 && count > 0u) {
            const flecs::entity indPipe = UI::Style::resolveSurfacePipeline(w, {}, 1.0f);
            if (indPipe.id() != 0) {
                const float stride = horizBar ? (state.resolvedTabSize.x + tc.tabSpacing)
                                              : (state.resolvedTabSize.y + tc.tabSpacing);
                state.currentIndicatorPos = static_cast<float>(active) * stride;
                state.indicatorInitialized = true;
                glm::vec2 iPos, iScale;
                computeIndicatorTransform(tc, state, state.currentIndicatorPos, iPos, iScale);
                const glm::vec4 accent = tc.tabs[active].colorAccent.a > 0.01f
                    ? tc.tabs[active].colorAccent
                    : (th ? th->accent : glm::vec4(0.22f, 0.74f, 0.96f, 1.f));
                state.indicatorTransform = w.entity().set(flecs::Parent{e})
                    .set<Component::Transform2D>({.position = iPos, .positionZ = 8u, .scale = iScale})
                    .add<Component::Transform2DGpu>();
                state.indicatorMesh = w.entity().set(flecs::Parent{state.indicatorTransform})
                    .set(Component::Mesh2D{
                        .mesh = quad, .pipeline = indPipe, .color = accent,
                        .params = glm::vec4(2.f, 0.f, 0.f, 0.f)
                    });
            }
        }

        // Page host with Clip2D(Intersect)
        glm::vec2 basePos = transform.position;
        glm::vec2 baseScale = transform.scale;
        if (const auto* w2d = e.try_get<Component::WorldTransform2D>()) {
            basePos = w2d->position;
            baseScale = w2d->scale;
        }
        const glm::vec2 hostWorldPos = basePos + state.contentOrigin * baseScale;
        state.appliedHostClip = Component::Clip2D{hostWorldPos, state.contentSize * baseScale, Component::Clip2DMode::Intersect};
        state.pageHost = w.entity().set(flecs::Parent{e})
            .set<Component::Transform2D>({.position = state.contentOrigin, .positionZ = 2u})
            .add<Component::Transform2DGpu>()
            .set<Component::Clip2D>(state.appliedHostClip);

        state.pages.resize(count);
        state.pageBuilt.assign(count, false);
        syncActivePage(w, tc, state, hostWorldPos, baseScale);
        e.set<Component::UIRect>({tc.size});
    }
} // namespace UITabDetail

struct UITabContainer {
    explicit UITabContainer(flecs::world& world) {
        world.component<Component::UITabContainer>();
        world.component<Component::UITabContainerState>();

        world.observer<const Component::UITabContainer>()
            .with<Component::Transform2D>().filter()
            .event(flecs::OnSet)
            .each([](flecs::entity e, const Component::UITabContainer& tc) {
                Component::UITabContainerState state;
                if (auto* prev = e.try_get_mut<Component::UITabContainerState>()) {
                    UITabDetail::destroyParts(*prev);
                }
                UITabDetail::buildParts(e, tc, e.get<Component::Transform2D>(), state);
                e.set<Component::UITabContainerState>(state);
            });

        world.observer<const Component::Transform2D>()
            .with<Component::UITabContainer>().filter()
            .without<Component::UITabContainerState>()
            .event(flecs::OnAdd)
            .each([](flecs::entity e, const Component::Transform2D& t) {
                if (const auto* tc = e.try_get<Component::UITabContainer>()) {
                    Component::UITabContainerState state;
                    UITabDetail::buildParts(e, *tc, t, state);
                    e.set<Component::UITabContainerState>(state);
                }
            });

        world.observer<const Component::UITabContainer>()
            .event(flecs::OnRemove)
            .each([](flecs::entity e, const Component::UITabContainer&) {
                if (auto* state = e.try_get_mut<Component::UITabContainerState>()) {
                    UITabDetail::destroyParts(*state);
                }
                e.remove<Component::UITabContainerState>();
            });

        world.system<const Component::WorldTransform2D, Component::UITabContainer, Component::UITabContainerState>("UITabContainer update")
            .each([](flecs::iter& it, size_t row, const Component::WorldTransform2D& world2D,
                     Component::UITabContainer& tc, Component::UITabContainerState& state) {
                const flecs::entity e = it.entity(row);
                flecs::world w = e.world();
                const uint32_t count = static_cast<uint32_t>(tc.tabs.size());
                if (count == 0u) return;

                tc.activeTab = std::min(tc.activeTab, count - 1u);
                const glm::vec2 hostWorldPos = world2D.position + state.contentOrigin * world2D.scale;

                // Keep pageHost clip & active page clip synced to world transform
                const Component::Clip2D hostClip{hostWorldPos, state.contentSize * world2D.scale, Component::Clip2DMode::Intersect};
                const bool clipChanged = (hostClip.position != state.appliedHostClip.position ||
                                          hostClip.size != state.appliedHostClip.size);
                if (clipChanged && state.pageHost.id() != 0 && state.pageHost.is_alive()) {
                    state.appliedHostClip = hostClip;
                    state.pageHost.set<Component::Clip2D>(hostClip);
                }

                if (tc.activeTab != state.appliedTab) {
                    state.appliedTab = tc.activeTab;
                    UITabDetail::syncActivePage(w, tc, state, hostWorldPos, world2D.scale);
                } else if (clipChanged && tc.activeTab < state.pages.size() &&
                           state.pages[tc.activeTab].id() != 0 && state.pages[tc.activeTab].is_alive()) {
                    state.pages[tc.activeTab].set<Component::Clip2D>(hostClip);
                }

                // Animate SDF active indicator
                if (state.indicatorTransform.id() != 0 && state.indicatorTransform.is_alive()) {
                    const bool horizBar = (tc.tabPlacement == Component::UITabPlacement::Top ||
                                           tc.tabPlacement == Component::UITabPlacement::Bottom);
                    const float stride = horizBar ? (state.resolvedTabSize.x + tc.tabSpacing)
                                                  : (state.resolvedTabSize.y + tc.tabSpacing);
                    const float targetPos = static_cast<float>(tc.activeTab) * stride;
                    if (!state.indicatorInitialized || tc.indicatorSmoothTime <= 0.f) {
                        state.currentIndicatorPos = targetPos;
                        state.indicatorInitialized = true;
                    } else {
                        const float dt = std::clamp(it.delta_time(), 0.f, 0.1f);
                        const float a = 1.f - std::exp(-dt / tc.indicatorSmoothTime);
                        state.currentIndicatorPos += (targetPos - state.currentIndicatorPos) * a;
                        if (std::fabs(state.currentIndicatorPos - targetPos) < 0.1f) {
                            state.currentIndicatorPos = targetPos;
                        }
                    }

                    glm::vec2 iPos, iScale;
                    UITabDetail::computeIndicatorTransform(tc, state, state.currentIndicatorPos, iPos, iScale);
                    auto t = state.indicatorTransform.get<Component::Transform2D>();
                    if (std::fabs(t.position.x - iPos.x) > 0.05f || std::fabs(t.position.y - iPos.y) > 0.05f ||
                        std::fabs(t.scale.x - iScale.x) > 0.05f || std::fabs(t.scale.y - iScale.y) > 0.05f) {
                        t.position = iPos;
                        t.scale = iScale;
                        state.indicatorTransform.set<Component::Transform2D>(t);
                    }
                }
            });
    }
};

} // namespace Module
} // namespace Lu
