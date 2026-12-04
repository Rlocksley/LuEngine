#pragma once

#include "flecs.h"
#include "UITabContainer.hpp"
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
                nm.color = accent;
                state.indicatorMesh.set<Component::Mesh2D>(nm);
            }
        }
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

        state.resolvedTabSize = tc.tabSize;
        if (horizBar && state.resolvedTabSize.x <= 0.f && count > 0u) {
            state.resolvedTabSize.x = std::max(40.f, (tc.size.x - tc.tabSpacing * static_cast<float>(count - 1u)) / static_cast<float>(count));
        }
        if (!horizBar && state.resolvedTabSize.y <= 0.f && count > 0u) {
            state.resolvedTabSize.y = std::max(32.f, (tc.size.y - tc.tabSpacing * static_cast<float>(count - 1u)) / static_cast<float>(count));
        }

        // Compute pageOrigin & contentSize
        const float barPad = 8.f;
        switch (tc.tabPlacement) {
            case Component::UITabPlacement::Top:
                state.pageOrigin = {0.f, state.resolvedTabSize.y + barPad};
                state.contentSize = {tc.size.x, std::max(20.f, tc.size.y - state.resolvedTabSize.y - barPad)};
                break;
            case Component::UITabPlacement::Bottom:
                state.pageOrigin = {0.f, 0.f};
                state.contentSize = {tc.size.x, std::max(20.f, tc.size.y - state.resolvedTabSize.y - barPad)};
                break;
            case Component::UITabPlacement::Left:
                state.pageOrigin = {state.resolvedTabSize.x + barPad, 0.f};
                state.contentSize = {std::max(20.f, tc.size.x - state.resolvedTabSize.x - barPad), tc.size.y};
                break;
            case Component::UITabPlacement::Right:
                state.pageOrigin = {0.f, 0.f};
                state.contentSize = {std::max(20.f, tc.size.x - state.resolvedTabSize.x - barPad), tc.size.y};
                break;
        }

        // Optional container background
        if (tc.useThemePanel && quad.id() != 0) {
            const Component::UISurface surf = th ? (tc.glass ? th->panelGlass : th->panel) : Component::UISurface{};
            const flecs::entity pipe = UI::Style::resolveSurfacePipeline(w, {}, surf.fill.a);
            if (pipe.id() != 0) {
                state.backgroundTransform = w.entity().set(flecs::Parent{e})
                    .set<Component::Transform2D>({.positionZ = 0u, .scale = tc.size})
                    .add<Component::Transform2DGpu>();
                state.backgroundMesh = w.entity().set(flecs::Parent{state.backgroundTransform})
                    .set(Component::Mesh2D{
                        .mesh = quad, .pipeline = pipe, .color = surf.fill,
                        .params = UI::Style::encodeSurfaceParams(surf), .extra = surf.border
                    });
            }
        }

        // Tab bar origin
        glm::vec2 barOrigin{0.f, 0.f};
        if (tc.tabPlacement == Component::UITabPlacement::Bottom) barOrigin.y = tc.size.y - state.resolvedTabSize.y;
        if (tc.tabPlacement == Component::UITabPlacement::Right)  barOrigin.x = tc.size.x - state.resolvedTabSize.x;

        state.tabBarTransform = w.entity().set(flecs::Parent{e})
            .set<Component::Transform2D>({.position = barOrigin, .positionZ = 2u})
            .add<Component::Transform2DGpu>();

        const uint32_t active = (count > 0u) ? std::min(tc.activeTab, count - 1u) : 0u;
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
                btn.set(Component::UIButton{
                    .text = tc.tabs[i].title,
                    .fontSize = 14.f,
                    .align = horizBar ? Lu::TextAlign::Center : Lu::TextAlign::Left,
                    .variant = Component::UIButtonVariant::Secondary,
                    .iconKind = tc.tabs[i].iconKind,
                    .iconSize = {16.f, 16.f},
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

        // Active tab SDF indicator bar
        if (count > 0u && quad.id() != 0) {
            const float step = (horizBar ? state.resolvedTabSize.x : state.resolvedTabSize.y) + tc.tabSpacing;
            state.indicatorPos = static_cast<float>(active) * step;
            glm::vec2 indPos, indScale;
            computeIndicatorTransform(tc, state, state.indicatorPos, indPos, indScale);
            const glm::vec4 accent = tc.tabs[active].colorAccent.a > 0.01f
                ? tc.tabs[active].colorAccent
                : (th ? th->accent : UI::srgb(0.24f, 0.76f, 0.98f, 1.f));
            const flecs::entity pipe = UI::Style::resolveSurfacePipeline(w, {}, 1.f);
            if (pipe.id() != 0) {
                state.indicatorTransform = w.entity().set(flecs::Parent{e})
                    .set<Component::Transform2D>({.position = indPos, .positionZ = 6u, .scale = indScale})
                    .add<Component::Transform2DGpu>();
                state.indicatorMesh = w.entity().set(flecs::Parent{state.indicatorTransform})
                    .set(Component::Mesh2D{.mesh = quad, .pipeline = pipe, .color = accent, .params = {1.5f, 0.f, 0.f, 0.f}});
            }
        }

        // Page host
        state.pageHost = w.entity().set(flecs::Parent{e})
            .set<Component::Transform2D>({.position = state.pageOrigin, .positionZ = 2u})
            .add<Component::Transform2DGpu>()
            .set<Component::UIRect>({state.contentSize});

        state.pages.resize(count);
        state.pageBuilt.resize(count, false);
        state.appliedTab = active;

        // Build initial active page right away (we are inside .immediate().run(...) so leaf builders see it same frame!)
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

        // Runtime tab switch, smooth indicator slide, theme refresh, and page clip sync
        world.system<const Component::WorldTransform2D, const Component::UITabContainer, Component::UITabContainerState>("UITabContainer Update")
            .each([](flecs::iter& it, size_t row, const Component::WorldTransform2D& wt,
                     const Component::UITabContainer& tc, Component::UITabContainerState& state) {
                flecs::entity e = it.entity(row);
                flecs::world w = e.world();
                const uint32_t count = static_cast<uint32_t>(tc.tabs.size());
                if (count == 0u) return;

                const uint32_t active = std::min(tc.activeTab, count - 1u);
                const glm::vec2 hostWorldPos = wt.position + state.pageOrigin * wt.scale;
                const Component::Clip2D curClip = UITabDetail::visiblePageClip(hostWorldPos, state.contentSize, wt.scale);

                const auto* th = UI::Style::tryGetTheme(w);
                const uint32_t themeVer = th ? th->version : 0u;

                if (active != state.appliedTab || themeVer != state.appliedThemeVersion) {
                    state.appliedTab = active;
                    state.appliedThemeVersion = themeVer;
                    UITabDetail::syncActivePage(w, tc, state, hostWorldPos, wt.scale);
                    if (th && tc.useThemePanel && state.backgroundMesh.is_alive()) {
                        const Component::UISurface surf = tc.glass ? th->panelGlass : th->panel;
                        if (const auto* cur = state.backgroundMesh.try_get<Component::Mesh2D>()) {
                            Component::Mesh2D nm = *cur;
                            nm.pipeline = UI::Style::resolveSurfacePipeline(w, {}, surf.fill.a);
                            nm.color = surf.fill;
                            nm.params = UI::Style::encodeSurfaceParams(surf);
                            nm.extra = surf.border;
                            state.backgroundMesh.set<Component::Mesh2D>(nm);
                        }
                    }
                } else if (curClip.position != state.appliedPageClip.position || curClip.size != state.appliedPageClip.size) {
                    state.appliedPageClip = curClip;
                    if (active < state.pages.size() && state.pages[active].is_alive()) {
                        state.pages[active].set<Component::Clip2D>(curClip);
                    }
                }

                // Smoothly slide active indicator bar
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
