#pragma once

#include "flecs.h"
#include "UISplitPane.hpp"
#include "UIWindow.hpp"
#include "UITheme.hpp"
#include "ClickBox2D.hpp"
#include "component/Transform2D.hpp"
#include "component/Transform2DGpu.hpp"
#include "component/Mesh2D.hpp"
#include "component/Clip2D.hpp"
#include "component/InputState.hpp"
#include <algorithm>
#include <cmath>
#include <vector>

namespace Lu {
namespace Module {

namespace UISplitPaneDetail {

    inline void destroyIfAlive(flecs::entity& e) {
        if (e.id() != 0 && e.is_alive()) e.destruct();
        e = flecs::entity{};
    }

    inline void destroyParts(Component::UISplitPaneState& s) {
        destroyIfAlive(s.splitterHit);
        destroyIfAlive(s.gripM);
        destroyIfAlive(s.gripT);
        destroyIfAlive(s.splitterM);
        destroyIfAlive(s.splitterT);
        destroyIfAlive(s.secondSlot);
        destroyIfAlive(s.secondClip);
        destroyIfAlive(s.firstSlot);
        destroyIfAlive(s.firstClip);
        s = Component::UISplitPaneState{};
    }

    struct PaneLayout {
        glm::vec2 firstOrigin{0.f};
        glm::vec2 firstSize{0.f};
        glm::vec2 splitterOrigin{0.f};
        glm::vec2 splitterSize{0.f};
        glm::vec2 secondOrigin{0.f};
        glm::vec2 secondSize{0.f};
        float clampedRatio{0.5f};
    };

    inline PaneLayout computeLayout(const Component::UISplitPane& p) {
        PaneLayout out{};
        const glm::vec2 inner = glm::max(p.size - glm::vec2(p.padding * 2.f), glm::vec2(24.f));
        const bool horiz = (p.orientation == Component::UISplitOrientation::Horizontal);
        const float primary = horiz ? inner.x : inner.y;
        const float avail = std::max(8.f, primary - p.splitterThickness);

        float minF = std::min(p.minFirst, avail * 0.5f);
        float minS = std::min(p.minSecond, avail - minF);
        float firstExtent = std::clamp(avail * p.splitRatio, minF, std::max(minF, avail - minS));
        float secondExtent = std::max(0.f, avail - firstExtent);
        out.clampedRatio = (avail > 1e-3f) ? (firstExtent / avail) : 0.5f;

        if (horiz) {
            out.firstOrigin    = {p.padding, p.padding};
            out.firstSize      = {firstExtent, inner.y};
            out.splitterOrigin = {p.padding + firstExtent, p.padding};
            out.splitterSize   = {p.splitterThickness, inner.y};
            out.secondOrigin   = {p.padding + firstExtent + p.splitterThickness, p.padding};
            out.secondSize     = {secondExtent, inner.y};
        } else {
            out.firstOrigin    = {p.padding, p.padding};
            out.firstSize      = {inner.x, firstExtent};
            out.splitterOrigin = {p.padding, p.padding + firstExtent};
            out.splitterSize   = {inner.x, p.splitterThickness};
            out.secondOrigin   = {p.padding, p.padding + firstExtent + p.splitterThickness};
            out.secondSize     = {inner.x, secondExtent};
        }
        return out;
    }

    inline void applyGeometry(const Component::UISplitPane& p,
                              Component::UISplitPaneState& s,
                              const PaneLayout& lay,
                              const glm::vec2 worldPos,
                              const glm::vec2 worldScale) {
        s.firstSize = lay.firstSize;
        s.secondSize = lay.secondSize;

        if (s.firstSlot.is_alive()) {
            if (auto* t = s.firstSlot.try_get_mut<Component::Transform2D>()) t->position = lay.firstOrigin;
            s.firstSlot.set<Component::UIRect>({lay.firstSize});
        }
        if (s.secondSlot.is_alive()) {
            if (auto* t = s.secondSlot.try_get_mut<Component::Transform2D>()) t->position = lay.secondOrigin;
            s.secondSlot.set<Component::UIRect>({lay.secondSize});
        }

        if (s.splitterT.is_alive()) {
            if (auto* t = s.splitterT.try_get_mut<Component::Transform2D>()) {
                t->position = lay.splitterOrigin;
                t->scale = lay.splitterSize;
            }
        }
        if (s.gripT.is_alive()) {
            const bool horiz = (p.orientation == Component::UISplitOrientation::Horizontal);
            const glm::vec2 gSz = horiz ? glm::vec2(2.f, std::min(36.f, lay.splitterSize.y * 0.3f))
                                        : glm::vec2(std::min(36.f, lay.splitterSize.x * 0.3f), 2.f);
            if (auto* t = s.gripT.try_get_mut<Component::Transform2D>()) {
                t->position = lay.splitterOrigin + (lay.splitterSize - gSz) * 0.5f;
                t->scale = gSz;
            }
        }
        if (s.splitterHit.is_alive()) {
            if (auto* t = s.splitterHit.try_get_mut<Component::Transform2D>()) t->position = lay.splitterOrigin;
            if (auto* cb = s.splitterHit.try_get_mut<Component::ClickBox2D>()) {
                cb->size = lay.splitterSize;
                cb->enabled = p.resizable;
            }
        }

        if (p.clipPanes) {
            const Component::Clip2D c1{worldPos + lay.firstOrigin * worldScale, lay.firstSize * worldScale, Component::Clip2DMode::Intersect};
            if (s.firstClip.is_alive() && (c1.position != s.appliedFirstClip.position || c1.size != s.appliedFirstClip.size)) {
                s.appliedFirstClip = c1;
                if (auto* c = s.firstClip.try_get_mut<Component::Clip2D>()) {
                    c->position = c1.position;
                    c->size = c1.size;
                } else {
                    s.firstClip.set<Component::Clip2D>(c1);
                }
            }
            const Component::Clip2D c2{worldPos + lay.secondOrigin * worldScale, lay.secondSize * worldScale, Component::Clip2DMode::Intersect};
            if (s.secondClip.is_alive() && (c2.position != s.appliedSecondClip.position || c2.size != s.appliedSecondClip.size)) {
                s.appliedSecondClip = c2;
                if (auto* c = s.secondClip.try_get_mut<Component::Clip2D>()) {
                    c->position = c2.position;
                    c->size = c2.size;
                } else {
                    s.secondClip.set<Component::Clip2D>(c2);
                }
            }
        }
    }

    inline void buildParts(flecs::entity e,
                           const Component::UISplitPane& p,
                           const Component::Transform2D& tr) {
        if (auto* prev = e.try_get_mut<Component::UISplitPaneState>()) {
            destroyParts(*prev);
        }

        flecs::world w = e.world();
        const auto* th = UI::Style::tryGetTheme(w);
        const flecs::entity quad = UI::Style::resolveMesh(w, {});
        const flecs::entity pipe = UI::Style::resolveSurfacePipeline(w, {}, 0.5f);

        glm::vec2 worldPos = tr.position;
        glm::vec2 worldScale = tr.scale;
        if (const auto* wt = e.try_get<Component::WorldTransform2D>()) {
            worldPos = wt->position;
            worldScale = wt->scale;
        }

        const PaneLayout lay = computeLayout(p);
        Component::UISplitPaneState s{};
        s.appliedSize = p.size;
        s.appliedRatio = lay.clampedRatio;
        s.firstSize = lay.firstSize;
        s.secondSize = lay.secondSize;
        s.appliedThemeVersion = th ? th->version : 0u;

        // First pane
        flecs::entity firstParent = e;
        if (p.clipPanes) {
            s.appliedFirstClip = Component::Clip2D{worldPos + lay.firstOrigin * worldScale, lay.firstSize * worldScale, Component::Clip2DMode::Intersect};
            s.firstClip = w.entity().set(flecs::Parent{e}).set<Component::Clip2D>(s.appliedFirstClip);
            firstParent = s.firstClip;
        }
        s.firstSlot = w.entity().set(flecs::Parent{firstParent})
            .set<Component::Transform2D>({.position = lay.firstOrigin, .positionZ = 2u})
            .add<Component::Transform2DGpu>()
            .set<Component::UIRect>({lay.firstSize});

        // Second pane
        flecs::entity secondParent = e;
        if (p.clipPanes) {
            s.appliedSecondClip = Component::Clip2D{worldPos + lay.secondOrigin * worldScale, lay.secondSize * worldScale, Component::Clip2DMode::Intersect};
            s.secondClip = w.entity().set(flecs::Parent{e}).set<Component::Clip2D>(s.appliedSecondClip);
            secondParent = s.secondClip;
        }
        s.secondSlot = w.entity().set(flecs::Parent{secondParent})
            .set<Component::Transform2D>({.position = lay.secondOrigin, .positionZ = 2u})
            .add<Component::Transform2DGpu>()
            .set<Component::UIRect>({lay.secondSize});

        // Splitter bar + grip + hit box
        const glm::vec4 idleCol = th ? glm::vec4(glm::vec3(th->panel.border), 0.35f) : UI::srgb(0.30f, 0.36f, 0.44f, 0.35f);
        const glm::vec4 gripCol = th ? glm::vec4(glm::vec3(th->accent), 0.72f) : UI::srgb(0.84f, 0.68f, 0.30f, 0.72f);
        s.appliedSplitterColor = idleCol;

        if (quad.id() != 0 && pipe.id() != 0) {
            s.splitterT = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.position = lay.splitterOrigin, .positionZ = 10u, .scale = lay.splitterSize})
                .add<Component::Transform2DGpu>();
            s.splitterM = w.entity().set(flecs::Parent{s.splitterT})
                .set(Component::Mesh2D{.mesh = quad, .pipeline = pipe, .color = idleCol, .params = {2.f, 0.f, 0.f, 0.f}});

            const bool horiz = (p.orientation == Component::UISplitOrientation::Horizontal);
            const glm::vec2 gSz = horiz ? glm::vec2(2.f, std::min(36.f, lay.splitterSize.y * 0.3f))
                                        : glm::vec2(std::min(36.f, lay.splitterSize.x * 0.3f), 2.f);
            s.gripT = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.position = lay.splitterOrigin + (lay.splitterSize - gSz) * 0.5f, .positionZ = 11u, .scale = gSz})
                .add<Component::Transform2DGpu>();
            s.gripM = w.entity().set(flecs::Parent{s.gripT})
                .set(Component::Mesh2D{.mesh = quad, .pipeline = pipe, .color = gripCol, .params = {1.f, 0.f, 0.f, 0.f}});
        }

        s.splitterHit = w.entity().set(flecs::Parent{e})
            .set<Component::Transform2D>({.position = lay.splitterOrigin, .positionZ = 12u})
            .set<Component::ClickBox2D>({.size = lay.splitterSize, .enabled = p.resizable, .blockPointer = true});

        if (p.createFirst)  p.createFirst(s.firstSlot, lay.firstSize);
        if (p.createSecond) p.createSecond(s.secondSlot, lay.secondSize);

        e.set<Component::UISplitPaneState>(std::move(s));
        e.set<Component::UIRect>({p.size});
    }

} // namespace UISplitPaneDetail

struct UISplitPane {
    explicit UISplitPane(flecs::world& world) {
        world.component<Component::UISplitPane>();
        world.component<Component::UISplitPaneState>();
        world.component<Component::UISplitPaneDirty>();
        world.import<ClickBox2D>();

        world.observer<const Component::UISplitPane>()
            .with<Component::Transform2D>().filter()
            .event(flecs::OnSet)
            .each([](flecs::entity e, const Component::UISplitPane&) {
                if (!e.has<Component::UISplitPaneState>()) {
                    e.add<Component::UISplitPaneDirty>();
                }
            });

        world.observer()
            .with<Component::UISplitPane>().filter()
            .with<Component::Transform2D>()
            .event(flecs::OnAdd)
            .each([](flecs::entity e) {
                e.add<Component::UISplitPaneDirty>();
            });

        world.system<const Component::UISplitPane, const Component::Transform2D>("Build UISplitPane")
            .with<Component::UISplitPaneDirty>()
            .kind(flecs::PreUpdate)
            .immediate()
            .run([](flecs::iter& it) {
                struct Pending {
                    flecs::entity e;
                    Component::UISplitPane pane;
                    Component::Transform2D tr;
                };
                std::vector<Pending> batch;
                while (it.next()) {
                    auto panes = it.field<const Component::UISplitPane>(0);
                    auto trs = it.field<const Component::Transform2D>(1);
                    for (auto i : it) {
                        batch.push_back({it.entity(i), panes[i], trs[i]});
                    }
                }
                for (auto& item : batch) {
                    if (!item.e.is_alive() || !item.e.has<Component::UISplitPane>() || !item.e.has<Component::Transform2D>()) {
                        continue;
                    }
                    UISplitPaneDetail::buildParts(item.e, item.pane, item.tr);
                    item.e.remove<Component::UISplitPaneDirty>();
                }
            });

        world.observer<const Component::Transform2D, const Component::UISplitPane>()
            .event(flecs::OnRemove)
            .each([](flecs::entity e, const Component::Transform2D&, const Component::UISplitPane&) {
                if (auto* state = e.try_get_mut<Component::UISplitPaneState>()) {
                    UISplitPaneDetail::destroyParts(*state);
                }
                e.remove<Component::UISplitPaneState>();
                e.remove<Component::UISplitPaneDirty>();
            });

        world.system<const Component::WorldTransform2D, Component::UISplitPane,
                     Component::UISplitPaneState, const Component::InputState>("UISplitPane update")
            .each([](flecs::iter& it, size_t row, const Component::WorldTransform2D& wt,
                     Component::UISplitPane& p, Component::UISplitPaneState& s,
                     const Component::InputState& input) {
                flecs::entity e = it.entity(row);
                flecs::world w = e.world();
                const auto* th = UI::Style::tryGetTheme(w);

                // UIFillParent live resize
                if (const auto* fill = e.try_get<Component::UIFillParent>()) {
                    if (flecs::entity parent = e.parent(); parent.is_valid()) {
                        if (const auto* pr = parent.try_get<Component::UIRect>()) {
                            const glm::vec2 target = glm::max(pr->size - fill->inset * 2.f, glm::vec2(120.f, 80.f));
                            if (target != p.size) p.size = target;
                        }
                    }
                }

                // Splitter drag handling
                const auto* hit = (s.splitterHit.id() != 0 && s.splitterHit.is_alive())
                    ? s.splitterHit.try_get<Component::ClickBox2D>() : nullptr;
                s.dragging = p.resizable && hit && hit->pressed;

                if (s.dragging) {
                    const glm::vec2 local = glm::vec2(glm::inverse(wt.getMatrix()) *
                        glm::vec4(input.getCursorPosition(), 0.f, 1.f));
                    const bool horiz = (p.orientation == Component::UISplitOrientation::Horizontal);
                    const float innerPrimary = std::max(8.f, (horiz ? p.size.x : p.size.y) - p.padding * 2.f);
                    const float avail = std::max(8.f, innerPrimary - p.splitterThickness);
                    const float posOnAxis = (horiz ? local.x : local.y) - p.padding - p.splitterThickness * 0.5f;
                    p.splitRatio = std::clamp(posOnAxis / avail, 0.05f, 0.95f);
                }

                const auto lay = UISplitPaneDetail::computeLayout(p);
                p.splitRatio = lay.clampedRatio;

                const bool sizeChanged = (p.size != s.appliedSize);
                const bool ratioChanged = (std::fabs(lay.clampedRatio - s.appliedRatio) > 1e-4f);
                const bool clipChanged = p.clipPanes && (
                    (wt.position + lay.firstOrigin * wt.scale) != s.appliedFirstClip.position ||
                    (lay.firstSize * wt.scale) != s.appliedFirstClip.size);

                if (sizeChanged || ratioChanged || clipChanged) {
                    s.appliedSize = p.size;
                    s.appliedRatio = lay.clampedRatio;
                    UISplitPaneDetail::applyGeometry(p, s, lay, wt.position, wt.scale);
                    if (sizeChanged) e.set<Component::UIRect>({p.size});
                    if (ratioChanged && p.onSplitChanged) {
                        p.onSplitChanged(e, lay.clampedRatio, lay.firstSize, lay.secondSize);
                    }
                }

                // Splitter hover/active visual feedback + theme sync
                const glm::vec4 accent = th ? th->accent : UI::srgb(0.84f, 0.68f, 0.30f, 1.f);
                const glm::vec4 idleCol = th ? glm::vec4(glm::vec3(th->panel.border), 0.35f) : UI::srgb(0.30f, 0.36f, 0.44f, 0.35f);
                const glm::vec4 hoverCol = glm::vec4(glm::vec3(accent), 0.55f);
                const glm::vec4 dragCol = glm::vec4(glm::vec3(accent), 0.85f);
                const glm::vec4 targetCol = s.dragging ? dragCol : (hit && hit->hovered ? hoverCol : idleCol);

                if (s.splitterM.is_alive() && targetCol != s.appliedSplitterColor) {
                    s.appliedSplitterColor = targetCol;
                    if (auto* m = s.splitterM.try_get_mut<Component::Mesh2D>()) {
                        m->color = targetCol;
                        s.splitterM.add<Component::Mesh2DGpuDirty>();
                    }
                }
                if (th && th->version != s.appliedThemeVersion) {
                    s.appliedThemeVersion = th->version;
                    if (s.gripM.is_alive()) {
                        if (const auto* m = s.gripM.try_get<Component::Mesh2D>()) {
                            auto nextM = *m;
                            nextM.color = glm::vec4(glm::vec3(th->accent), 0.78f);
                            s.gripM.set<Component::Mesh2D>(nextM);
                        }
                    }
                }
            });
    }
};

} // namespace Module
} // namespace Lu
