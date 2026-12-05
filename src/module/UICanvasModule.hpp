#pragma once

#include "flecs.h"
#include "UICanvas.hpp"
#include "UITheme.hpp"
#include "UIWindow.hpp"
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

namespace UICanvasDetail {
    inline void destroyEntity(flecs::entity& e) {
        if (e.id() != 0 && e.is_alive()) e.destruct();
        e = flecs::entity{};
    }

    inline void destroyParts(Component::UICanvasState& s) {
        destroyEntity(s.backgroundT); s.backgroundM = flecs::entity{};
        destroyEntity(s.gridT);       s.gridM = flecs::entity{};
        destroyEntity(s.scrollHit);
        destroyEntity(s.panHit);
        destroyEntity(s.viewport);
        s.world = flecs::entity{};
        s.backdropLayer = flecs::entity{};
        s.edgeLayer = flecs::entity{};
        s.nodeLayer = flecs::entity{};
        s.overlayLayer = flecs::entity{};
    }

    inline Component::UISurface resolveBackgroundSurface(const Component::UICanvas& c, const Component::UITheme* th) {
        if (!c.useThemeBackground) return c.backgroundSurface;
        if (th) {
            Component::UISurface s = th->panel;
            s.fill = glm::vec4(glm::vec3(s.fill) * 0.62f, 1.f);
            s.gradient = -0.04f;
            s.bevelStrength = 0.08f;
            s.cornerRadius = 6.f;
            s.borderWidth = 1.25f;
            return s;
        }
        return c.backgroundSurface;
    }

    inline glm::vec4 resolveGridColor(const Component::UICanvas& c, const Component::UITheme* th) {
        if (c.gridColor.a > 0.001f) return c.gridColor;
        if (th) {
            return glm::vec4(glm::mix(glm::vec3(th->panel.border), glm::vec3(th->accent), 0.35f), 0.24f);
        }
        return {0.20f, 0.32f, 0.46f, 0.24f};
    }

    inline glm::vec2 clampPanToBounds(glm::vec2 pan, const float zoom,
                                      const glm::vec2 viewSize, const Component::UICanvas& c) {
        const float z = std::max(zoom, 1e-4f);
        if (c.contentBounds.z > c.contentBounds.x) {
            // Keep viewport center inside [contentBounds.x, contentBounds.z]
            const float minPanX = viewSize.x * 0.5f - c.contentBounds.z * z;
            const float maxPanX = viewSize.x * 0.5f - c.contentBounds.x * z;
            pan.x = std::clamp(pan.x, minPanX, maxPanX);
        }
        if (c.contentBounds.w > c.contentBounds.y) {
            const float minPanY = viewSize.y * 0.5f - c.contentBounds.w * z;
            const float maxPanY = viewSize.y * 0.5f - c.contentBounds.y * z;
            pan.y = std::clamp(pan.y, minPanY, maxPanY);
        }
        return pan;
    }

    inline void syncGridMesh(const Component::UICanvas& c, const Component::UICanvasState& s,
                             const Component::UITheme* th) {
        if (!s.gridM.is_alive()) return;
        const auto* cur = s.gridM.try_get<Component::Mesh2D>();
        if (!cur) return;
        auto updated = *cur;
        updated.color = c.showGrid ? resolveGridColor(c, th) : glm::vec4(0.f);
        updated.params = {s.pan.x, s.pan.y, s.zoom, 24.f * 4.f};
        updated.extra = {
            std::max(c.gridSpacing, 8.f),
            std::max(c.gridMajorEvery, 2.f),
            static_cast<float>(c.gridStyle),
            c.originAxesAlpha
        };
        if (updated.color != cur->color || updated.params != cur->params || updated.extra != cur->extra) {
            s.gridM.set<Component::Mesh2D>(updated);
        }
    }

    inline flecs::entity findCanvasAncestor(flecs::entity e) {
        for (flecs::entity p = e.parent(); p.is_valid(); p = p.parent()) {
            if (p.has<Component::UICanvasState>()) return p;
        }
        return flecs::entity{};
    }

    inline Component::Clip2D hiddenClip() {
        return Component::Clip2D{{-1e6f, -1e6f}, {0.f, 0.f}, Component::Clip2DMode::Override};
    }

    inline void buildParts(flecs::entity e, const Component::UICanvas& c, const Component::Transform2D& transform) {
        if (auto* prev = e.try_get_mut<Component::UICanvasState>()) {
            destroyParts(*prev);
        }

        flecs::world w = e.world();
        const auto* th = UI::Style::tryGetTheme(w);
        const flecs::entity quadMesh = UI::Style::resolveMesh(w, flecs::entity{});
        const flecs::entity softPipe = UI::Style::resolveSoftPipeline(w, flecs::entity{});

        Component::UICanvasState state{};
        state.appliedSize = glm::max(c.size, glm::vec2(16.f));
        state.zoom = std::clamp(c.initialZoom, c.minZoom, c.maxZoom);
        state.targetZoom = state.zoom;
        state.pan = c.centerOriginOnInit ? (state.appliedSize * 0.5f + c.initialPan) : c.initialPan;
        state.pan = clampPanToBounds(state.pan, state.zoom, state.appliedSize, c);
        state.targetPan = state.pan;
        state.appliedThemeVersion = th ? th->version : 0u;
        state.appliedShowGrid = c.showGrid;
        state.appliedGridStyle = c.gridStyle;

        // 1. Background surface (z = 0)
        if (c.showBackground && quadMesh.id() != 0) {
            const Component::UISurface bg = resolveBackgroundSurface(c, th);
            const flecs::entity bgPipe = UI::Style::resolveSurfacePipeline(w, flecs::entity{}, bg.fill.a);
            if (bgPipe.id() != 0) {
                state.backgroundT = w.entity().set(flecs::Parent{e})
                    .set<Component::Transform2D>({.positionZ = 0, .scale = state.appliedSize})
                    .add<Component::Transform2DGpu>();
                state.backgroundM = w.entity().set(flecs::Parent{state.backgroundT})
                    .set(Component::Mesh2D{
                        .mesh = quadMesh,
                        .pipeline = bgPipe,
                        .color = bg.fill,
                        .params = UI::Style::encodeSurfaceParams(bg),
                        .extra = bg.border
                    });
            }
        }

        // 2. Cooperative scroll target (z = 2, passThroughHover so children receive hover/click/drag!)
        state.scrollHit = w.entity().set(flecs::Parent{e})
            .set<Component::Transform2D>({.positionZ = 2})
            .add<Component::Transform2DGpu>()
            .set<Component::ClickBox2D>({
                .size = state.appliedSize,
                .enabled = c.enabled,
                .blockPointer = false,
                .passThroughHover = true,
                .isScrollTarget = true
            });

        // 3. Low-Z empty-canvas pan hit-box (z = 2, below world/nodeLayer so nodes win clicks/drags!)
        state.panHit = w.entity().set(flecs::Parent{e})
            .set<Component::Transform2D>({.positionZ = 2})
            .add<Component::Transform2DGpu>()
            .set<Component::ClickBox2D>({
                .size = state.appliedSize,
                .enabled = c.enabled,
                .blockPointer = true,
                .passThroughHover = false,
                .isScrollTarget = false
            });

        // 4. Clipped viewport root
        glm::vec2 clipPos = transform.position;
        glm::vec2 clipScale = transform.scale;
        if (const auto* w2d = e.try_get<Component::WorldTransform2D>()) {
            clipPos = w2d->position;
            clipScale = w2d->scale;
        }
        state.appliedClip = c.clipViewport
            ? Component::Clip2D{clipPos, state.appliedSize * clipScale, Component::Clip2DMode::Intersect}
            : Component::Clip2D{{0.f, 0.f}, {0.f, 0.f}, Component::Clip2DMode::Unclipped};
        state.viewport = w.entity().set(flecs::Parent{e}).set<Component::Clip2D>(state.appliedClip);

        // 5. Procedural SDF Grid backdrop (z = 1, inside viewport clip!)
        if (quadMesh.id() != 0 && softPipe.id() != 0) {
            state.gridT = w.entity().set(flecs::Parent{state.viewport})
                .set<Component::Transform2D>({.positionZ = 1, .scale = state.appliedSize})
                .add<Component::Transform2DGpu>();
            state.gridM = w.entity().set(flecs::Parent{state.gridT})
                .set(Component::Mesh2D{
                    .mesh = quadMesh,
                    .pipeline = softPipe,
                    .color = c.showGrid ? resolveGridColor(c, th) : glm::vec4(0.f),
                    .params = {state.pan.x, state.pan.y, state.zoom, 24.f * 4.f},
                    .extra = {
                        std::max(c.gridSpacing, 8.f),
                        std::max(c.gridMajorEvery, 2.f),
                        static_cast<float>(c.gridStyle),
                        c.originAxesAlpha
                    }
                });
        }

        // 6. Spatial world root (position = pan, scale = {zoom, zoom}, z = 5 > panHit z = 2)
        state.world = w.entity().set(flecs::Parent{state.viewport})
            .set<Component::Transform2D>({
                .position = state.pan,
                .positionZ = 5,
                .scale = {state.zoom, state.zoom}
            })
            .add<Component::Transform2DGpu>();

        state.backdropLayer = w.entity().set(flecs::Parent{state.world})
            .set<Component::Transform2D>({.positionZ = 0})
            .add<Component::Transform2DGpu>();
        state.edgeLayer = w.entity().set(flecs::Parent{state.world})
            .set<Component::Transform2D>({.positionZ = 5})
            .add<Component::Transform2DGpu>();
        state.nodeLayer = w.entity().set(flecs::Parent{state.world})
            .set<Component::Transform2D>({.positionZ = 15})
            .add<Component::Transform2DGpu>();
        state.overlayLayer = w.entity().set(flecs::Parent{state.world})
            .set<Component::Transform2D>({.positionZ = 30})
            .add<Component::Transform2DGpu>();

        e.set<Component::UICanvasState>(state);
        e.set<Component::UIRect>({state.appliedSize});

        if (c.createContent) {
            c.createContent(e, state.edgeLayer, state.nodeLayer);
        }
    }
} // namespace UICanvasDetail

struct UICanvas {
    explicit UICanvas(flecs::world& world) {
        world.component<Component::UICanvas>();
        world.component<Component::UICanvasState>();
        world.component<Component::UICanvasDirty>();
        world.component<Component::UILodVisibility>();

        // 1. Order-independent Dirty-Tag observer pair
        world.observer<const Component::UICanvas>()
            .with<Component::Transform2D>().filter()
            .event(flecs::OnSet)
            .each([](flecs::entity e, const Component::UICanvas&) {
                e.add<Component::UICanvasDirty>();
            });

        world.observer()
            .with<Component::UICanvas>().filter()
            .with<Component::Transform2D>()
            .event(flecs::OnAdd)
            .each([](flecs::entity e) {
                e.add<Component::UICanvasDirty>();
            });

        // 2. Immediate PreUpdate Build System
        world.system<const Component::UICanvas, const Component::Transform2D>("Build UICanvas")
            .with<Component::UICanvasDirty>()
            .kind(flecs::PreUpdate)
            .immediate()
            .run([](flecs::iter& it) {
                struct Pending {
                    flecs::entity e;
                    Component::UICanvas cfg;
                    Component::Transform2D tr;
                };
                std::vector<Pending> batch;
                while (it.next()) {
                    auto cfgs = it.field<const Component::UICanvas>(0);
                    auto trs  = it.field<const Component::Transform2D>(1);
                    for (auto row : it) {
                        batch.push_back({it.entity(row), cfgs[row], trs[row]});
                    }
                }
                for (auto& item : batch) {
                    if (!item.e.is_alive()) continue;
                    UICanvasDetail::buildParts(item.e, item.cfg, item.tr);
                    item.e.remove<Component::UICanvasDirty>();
                }
            });

        // 3. Single multi-term OnRemove observer
        world.observer<const Component::Transform2D, const Component::UICanvas>()
            .event(flecs::OnRemove)
            .each([](flecs::entity e, const Component::Transform2D&, const Component::UICanvas&) {
                if (auto* st = e.try_get_mut<Component::UICanvasState>()) {
                    UICanvasDetail::destroyParts(*st);
                }
                e.remove<Component::UICanvasState>();
                e.remove<Component::UICanvasDirty>();
            });

        // 4. Per-frame Update: UIFillParent resize, theme sync, pan, wheel zoom-to-cursor, smooth motion & callbacks
        world.system<const Component::WorldTransform2D, Component::UICanvas, Component::UICanvasState, const Component::InputState>(
            "Update UICanvas")
            .kind(flecs::OnUpdate)
            .each([](flecs::iter& it, size_t row,
                     const Component::WorldTransform2D& world2D,
                     Component::UICanvas& c,
                     Component::UICanvasState& s,
                     const Component::InputState& input) {
                flecs::entity e = it.entity(row);
                flecs::world w = e.world();
                const auto* uiCtx = w.try_get<Component::UIInputContext>();
                const auto* th = UI::Style::tryGetTheme(w);
                const float dt = std::max(it.delta_time(), 0.f);

                // (a) Optional UIFillParent live resize
                if (const auto* fill = e.try_get<Component::UIFillParent>()) {
                    if (flecs::entity p = e.parent(); p.is_valid()) {
                        if (const auto* pr = p.try_get<Component::UIRect>()) {
                            const glm::vec2 target = glm::max(pr->size - fill->inset * 2.f, glm::vec2(64.f, 48.f));
                            if (target != c.size) c.size = target;
                        }
                    }
                }

                // (b) Sync size changes with zero teardown
                const glm::vec2 desiredSize = glm::max(c.size, glm::vec2(16.f));
                if (desiredSize != s.appliedSize) {
                    const glm::vec2 oldSize = s.appliedSize;
                    s.appliedSize = desiredSize;
                    // Keep viewport center stable on resize
                    const glm::vec2 halfDelta = (desiredSize - oldSize) * 0.5f;
                    s.pan += halfDelta;
                    s.targetPan += halfDelta;

                    if (s.backgroundT.is_alive()) {
                        if (auto* bt = s.backgroundT.try_get_mut<Component::Transform2D>()) bt->scale = desiredSize;
                    }
                    if (s.gridT.is_alive()) {
                        if (auto* gt = s.gridT.try_get_mut<Component::Transform2D>()) gt->scale = desiredSize;
                    }
                    if (s.scrollHit.is_alive()) {
                        if (auto* cb = s.scrollHit.try_get_mut<Component::ClickBox2D>()) cb->size = desiredSize;
                    }
                    if (s.panHit.is_alive()) {
                        if (auto* cb = s.panHit.try_get_mut<Component::ClickBox2D>()) cb->size = desiredSize;
                    }
                    e.set<Component::UIRect>({desiredSize});
                }

                // (c) Sync viewport Clip2D with WorldTransform2D
                if (s.viewport.is_alive()) {
                    const Component::Clip2D desiredClip = c.clipViewport
                        ? Component::Clip2D{world2D.position, s.appliedSize * world2D.scale, Component::Clip2DMode::Intersect}
                        : Component::Clip2D{{0.f, 0.f}, {0.f, 0.f}, Component::Clip2DMode::Unclipped};
                    if (desiredClip.position != s.appliedClip.position ||
                        desiredClip.size != s.appliedClip.size ||
                        desiredClip.mode != s.appliedClip.mode) {
                        s.appliedClip = desiredClip;
                        s.viewport.set<Component::Clip2D>(desiredClip);
                    }
                }

                // (d) Live theme & grid-config sync
                const uint32_t themeVer = th ? th->version : 0u;
                if (themeVer != s.appliedThemeVersion) {
                    s.appliedThemeVersion = themeVer;
                    if (c.showBackground && c.useThemeBackground && s.backgroundM.is_alive()) {
                        if (const auto* cur = s.backgroundM.try_get<Component::Mesh2D>()) {
                            const Component::UISurface bg = UICanvasDetail::resolveBackgroundSurface(c, th);
                            auto updated = *cur;
                            updated.color = bg.fill;
                            updated.params = UI::Style::encodeSurfaceParams(bg);
                            updated.extra = bg.border;
                            s.backgroundM.set<Component::Mesh2D>(updated);
                        }
                    }
                }

                // (e) Keep hit-boxes enabled flag synced
                if (s.scrollHit.is_alive()) {
                    if (auto* cb = s.scrollHit.try_get_mut<Component::ClickBox2D>()) cb->enabled = c.enabled;
                }
                if (s.panHit.is_alive()) {
                    if (auto* cb = s.panHit.try_get_mut<Component::ClickBox2D>()) cb->enabled = c.enabled;
                }

                // (f) Interactive Pan & Zoom input
                const glm::vec2 mouse = input.getCursorPosition();
                const glm::mat4 invWorld = glm::inverse(world2D.getMatrix());
                const glm::vec2 localMouse = glm::vec2(invWorld * glm::vec4(mouse, 0.f, 1.f));
                const bool insideViewport = (localMouse.x >= 0.f && localMouse.y >= 0.f &&
                                             localMouse.x <= s.appliedSize.x && localMouse.y <= s.appliedSize.y);
                const bool isTopScroll = (uiCtx && uiCtx->topScrollTarget == s.scrollHit);

                // Reset drag flags cleanly if disabled or modal active
                const bool modalBlocking = (uiCtx && uiCtx->activeModal.id() != 0 && uiCtx->activeModal.is_alive());
                if (!c.enabled || !c.allowPan || modalBlocking) {
                    s.draggingLeft = false;
                    s.draggingMiddle = false;
                } else {
                    // Left-drag pan on empty canvas (only when panHit won ClickBox2D capture!)
                    if (c.allowLeftDragPan && s.panHit.is_alive()) {
                        const bool leftDown = input.isMouseButtonDown(MouseButton::mouseLeft);
                        if (!s.draggingLeft && s.panHit.has<Component::ClickBox2DClicked>()) {
                            s.draggingLeft = true;
                            s.dragStartMouse = localMouse;
                            s.dragStartPan = s.targetPan;
                        }
                        if (s.draggingLeft && !leftDown) {
                            s.draggingLeft = false;
                        }
                    } else {
                        s.draggingLeft = false;
                    }

                    // Middle-drag pan anywhere inside the canvas viewport when not occluded
                    if (c.allowMiddleDragPan) {
                        const bool midDown = input.isMouseButtonDown(MouseButton::mouseMiddle);
                        if (!s.draggingMiddle &&
                            input.wasMouseButtonPressedThisFrame(MouseButton::mouseMiddle) &&
                            insideViewport && isTopScroll) {
                            s.draggingMiddle = true;
                            s.dragStartMouse = localMouse;
                            s.dragStartPan = s.targetPan;
                        }
                        if (s.draggingMiddle && !midDown) {
                            s.draggingMiddle = false;
                        }
                    } else {
                        s.draggingMiddle = false;
                    }

                    if (s.draggingLeft || s.draggingMiddle) {
                        const glm::vec2 delta = localMouse - s.dragStartMouse;
                        if (!c.lockPanX) s.targetPan.x = s.dragStartPan.x + delta.x;
                        if (!c.lockPanY) s.targetPan.y = s.dragStartPan.y + delta.y;
                    }
                }

                // Wheel zoom-to-cursor routed strictly via topScrollTarget
                if (c.enabled && c.allowZoom && !modalBlocking && isTopScroll && insideViewport) {
                    const float wheel = input.scroll.deltaScroll.y;
                    if (wheel != 0.f) {
                        const float oldTargetZoom = std::max(s.targetZoom, 1e-4f);
                        const float factor = std::pow(1.f + std::max(c.zoomStep, 0.01f), wheel);
                        const float newTargetZoom = std::clamp(oldTargetZoom * factor, c.minZoom, c.maxZoom);
                        if (std::abs(newTargetZoom - oldTargetZoom) > 1e-5f) {
                            // Keep canvas point under cursor anchored at localMouse
                            const glm::vec2 anchorCanvas = (localMouse - s.targetPan) / oldTargetZoom;
                            s.targetZoom = newTargetZoom;
                            const glm::vec2 newPan = localMouse - anchorCanvas * newTargetZoom;
                            if (!c.lockPanX) s.targetPan.x = newPan.x;
                            if (!c.lockPanY) s.targetPan.y = newPan.y;
                        }
                    }
                }

                // Clamp targetZoom & targetPan to configured bounds
                s.targetZoom = std::clamp(s.targetZoom, c.minZoom, c.maxZoom);
                s.targetPan = UICanvasDetail::clampPanToBounds(s.targetPan, s.targetZoom, s.appliedSize, c);

                // (g) Frame-rate-independent exponential smoothing
                if (c.smoothTime <= 0.0001f || dt <= 0.f) {
                    s.zoom = s.targetZoom;
                    s.pan = s.targetPan;
                } else {
                    const float alpha = 1.f - std::exp(-dt / c.smoothTime);
                    s.zoom = glm::mix(s.zoom, s.targetZoom, alpha);
                    s.pan = glm::mix(s.pan, s.targetPan, alpha);
                    if (std::abs(s.zoom - s.targetZoom) < 1e-4f) s.zoom = s.targetZoom;
                    if (glm::length(s.pan - s.targetPan) < 0.05f) s.pan = s.targetPan;
                }

                // (h) Apply transform to spatial world & update procedural SDF grid
                if (s.world.is_alive()) {
                    if (auto* wt = s.world.try_get_mut<Component::Transform2D>()) {
                        if (wt->position != s.pan || wt->scale.x != s.zoom || wt->scale.y != s.zoom) {
                            wt->position = s.pan;
                            wt->scale = {s.zoom, s.zoom};
                        }
                    }
                }
                UICanvasDetail::syncGridMesh(c, s, th);

                // (i) Notify viewport listeners on change
                if (c.onViewportChanged &&
                    (glm::length(s.pan - s.lastNotifiedPan) > 0.05f ||
                     std::abs(s.zoom - s.lastNotifiedZoom) > 1e-4f)) {
                    s.lastNotifiedPan = s.pan;
                    s.lastNotifiedZoom = s.zoom;
                    c.onViewportChanged(e, s.pan, s.zoom);
                }
            });

        // 5. UILodVisibility system: cleanly hides/shows entities by canvas zoom threshold
        world.system<Component::UILodVisibility>("Update UILodVisibility")
            .kind(flecs::OnUpdate)
            .each([](flecs::entity e, Component::UILodVisibility& lod) {
                if (lod.canvas.id() == 0 || !lod.canvas.is_alive()) {
                    lod.canvas = UICanvasDetail::findCanvasAncestor(e);
                }
                if (lod.canvas.id() == 0) return;

                const auto* st = lod.canvas.try_get<Component::UICanvasState>();
                if (!st) return;

                const bool shouldBeVisible = (st->zoom >= lod.minZoom && st->zoom <= lod.maxZoom);
                if (!lod.initialized || shouldBeVisible != lod.visible) {
                    lod.initialized = true;
                    lod.visible = shouldBeVisible;
                    if (!shouldBeVisible) {
                        e.set<Component::Clip2D>(UICanvasDetail::hiddenClip());
                        e.add<Component::Clip2DSubtreeDirty>();
                    } else {
                        if (e.has<Component::Clip2D>()) {
                            e.remove<Component::Clip2D>();
                        }
                        e.add<Component::Clip2DSubtreeDirty>();
                    }
                }
            });
    }
};

} // namespace Module
} // namespace Lu
