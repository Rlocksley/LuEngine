#pragma once

#include "flecs.h"
#include "UICanvas.hpp"
#include "UITheme.hpp"
#include "UIAnchor.hpp"
#include "ClickBox2DModule.hpp"
#include "component/Transform2D.hpp"
#include "component/Transform2DGpu.hpp"
#include "component/Mesh2D.hpp"
#include "component/Clip2D.hpp"
#include "component/InputState.hpp"
#include <algorithm>
#include <cmath>

namespace Lu {
namespace Module {

namespace UICanvasDetail {
    inline void destroyEntity(flecs::entity& e) {
        if (e.id() != 0 && e.is_alive()) e.destruct();
        e = flecs::entity{};
    }

    inline void destroyParts(Component::UICanvasState& s) {
        destroyEntity(s.backgroundTransform); s.backgroundMesh = flecs::entity{};
        destroyEntity(s.hit);
        destroyEntity(s.viewport);
        s.world = flecs::entity{};
        s.edgeLayer = flecs::entity{};
        s.nodeLayer = flecs::entity{};
    }

    inline glm::vec2 clampPan(glm::vec2 pan, const Component::UICanvas& c, const float zoom) {
        if (c.contentBounds.z > c.contentBounds.x) {
            const float minPanX = c.size.x - c.contentBounds.z * zoom;
            const float maxPanX = -c.contentBounds.x * zoom;
            if (minPanX <= maxPanX) pan.x = std::clamp(pan.x, minPanX, maxPanX);
            else pan.x = (minPanX + maxPanX) * 0.5f;
        }
        if (c.contentBounds.w > c.contentBounds.y) {
            const float minPanY = c.size.y - c.contentBounds.w * zoom;
            const float maxPanY = -c.contentBounds.y * zoom;
            if (minPanY <= maxPanY) pan.y = std::clamp(pan.y, minPanY, maxPanY);
            else pan.y = (minPanY + maxPanY) * 0.5f;
        }
        return pan;
    }

    inline void updateGridUniforms(const Component::UICanvas& c, const Component::UICanvasState& state) {
        if (!c.showGrid || state.backgroundMesh.id() == 0 || !state.backgroundMesh.is_alive()) return;
        auto m = state.backgroundMesh.get<Component::Mesh2D>();
        m.params = glm::vec4(std::max(8.f, c.gridSpacing * state.appliedZoom),
                             std::max(0.75f, c.gridLineWidth),
                             0.f,
                             static_cast<float>(UI::ShapeKind::Grid) * 4.f);
        m.extra = glm::vec4(-state.appliedPan.x, -state.appliedPan.y, 0.f, 0.f);
        state.backgroundMesh.set<Component::Mesh2D>(m);
    }

    inline void buildParts(flecs::entity e, const Component::UICanvas& c,
                           const Component::Transform2D& transform, Component::UICanvasState& state) {
        flecs::world w = e.world();
        const flecs::entity quad = UI::Style::resolveMesh(w, {});
        const flecs::entity bgPipe = UI::Style::resolveSurfacePipeline(w, {}, c.backgroundColor.a);

        state.appliedZoom = std::clamp(c.zoom, c.minZoom, c.maxZoom);
        state.appliedPan = clampPan(c.pan, c, state.appliedZoom);

        if (quad.id() != 0 && bgPipe.id() != 0) {
            state.backgroundTransform = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.positionZ = 0u, .scale = c.size})
                .add<Component::Transform2DGpu>();
            state.backgroundMesh = w.entity().set(flecs::Parent{state.backgroundTransform})
                .set(Component::Mesh2D{
                    .mesh = quad,
                    .pipeline = bgPipe,
                    .color = c.backgroundColor,
                    .uvRect = c.gridColor,
                    .params = c.showGrid
                        ? glm::vec4(std::max(8.f, c.gridSpacing * state.appliedZoom),
                                    std::max(0.75f, c.gridLineWidth), 0.f,
                                    static_cast<float>(UI::ShapeKind::Grid) * 4.f)
                        : glm::vec4(0.f),
                    .extra = glm::vec4(-state.appliedPan.x, -state.appliedPan.y, 0.f, 0.f)
                });
        }

        // Scroll & empty-space pan hit box (lower Z than nodes so nodes win clicks; scrollable routes wheel)
        state.hit = w.entity().set(flecs::Parent{e})
            .set<Component::Transform2D>({.positionZ = 1u})
            .add<Component::Transform2DGpu>()
            .set<Component::ClickBox2D>({
                .size = c.size,
                .enabled = c.enabled,
                .blockPointer = true,
                .passThroughHover = false,
                .scrollable = true
            });

        glm::vec2 clipPos = transform.position;
        glm::vec2 clipScale = transform.scale;
        if (const auto* w2d = e.try_get<Component::WorldTransform2D>()) {
            clipPos = w2d->position;
            clipScale = w2d->scale;
        }
        state.appliedClip = Component::Clip2D{clipPos, c.size * clipScale, Component::Clip2DMode::Intersect};
        state.viewport = w.entity().set(flecs::Parent{e}).set<Component::Clip2D>(state.appliedClip);

        state.world = w.entity().set(flecs::Parent{state.viewport})
            .set<Component::Transform2D>({
                .position = state.appliedPan,
                .positionZ = 2u,
                .scale = {state.appliedZoom, state.appliedZoom}
            })
            .add<Component::Transform2DGpu>();

        state.edgeLayer = w.entity().set(flecs::Parent{state.world})
            .set<Component::Transform2D>({.positionZ = 1u})
            .add<Component::Transform2DGpu>();

        state.nodeLayer = w.entity().set(flecs::Parent{state.world})
            .set<Component::Transform2D>({.positionZ = 10u})
            .add<Component::Transform2DGpu>();

        if (c.createGraph) {
            c.createGraph(state.edgeLayer, state.nodeLayer);
        }

        e.set<Component::UIRect>({c.size});
    }

    inline const Component::UICanvasState* findAncestorCanvasState(flecs::entity e) {
        for (flecs::entity p = e.parent(); p.is_valid(); p = p.parent()) {
            if (const auto* st = p.try_get<Component::UICanvasState>()) return st;
        }
        return nullptr;
    }
} // namespace UICanvasDetail

struct UICanvas {
    explicit UICanvas(flecs::world& world) {
        world.component<Component::UICanvas>();
        world.component<Component::UICanvasState>();
        world.component<Component::UILodVisibility>();
        world.import<ClickBox2D>();

        world.observer<const Component::UICanvas>()
            .with<Component::Transform2D>().filter()
            .event(flecs::OnSet)
            .each([](flecs::entity e, const Component::UICanvas& c) {
                Component::UICanvasState state;
                if (auto* prev = e.try_get_mut<Component::UICanvasState>()) {
                    UICanvasDetail::destroyParts(*prev);
                }
                UICanvasDetail::buildParts(e, c, e.get<Component::Transform2D>(), state);
                e.set<Component::UICanvasState>(state);
            });

        world.observer<const Component::Transform2D>()
            .with<Component::UICanvas>().filter()
            .without<Component::UICanvasState>()
            .event(flecs::OnAdd)
            .each([](flecs::entity e, const Component::Transform2D& t) {
                if (const auto* c = e.try_get<Component::UICanvas>()) {
                    Component::UICanvasState state;
                    UICanvasDetail::buildParts(e, *c, t, state);
                    e.set<Component::UICanvasState>(state);
                }
            });

        world.observer<const Component::UICanvas>()
            .event(flecs::OnRemove)
            .each([](flecs::entity e, const Component::UICanvas&) {
                if (auto* st = e.try_get_mut<Component::UICanvasState>()) {
                    UICanvasDetail::destroyParts(*st);
                }
                e.remove<Component::UICanvasState>();
            });

        world.system<const Component::WorldTransform2D, Component::UICanvas,
                     Component::UICanvasState, const Component::InputState>("UICanvas update")
            .each([](flecs::iter& it, size_t row, const Component::WorldTransform2D& world2D,
                     Component::UICanvas& c, Component::UICanvasState& state,
                     const Component::InputState& input) {
                const flecs::entity e = it.entity(row);
                flecs::world w = e.world();
                const glm::vec2 mouse = input.getCursorPosition();
                const glm::vec2 localMouse = glm::vec2(glm::inverse(world2D.getMatrix()) * glm::vec4(mouse, 0.f, 1.f));
                const bool mouseInside = (localMouse.x >= 0.f && localMouse.y >= 0.f &&
                                          localMouse.x <= c.size.x && localMouse.y <= c.size.y);

                c.zoom = std::clamp(c.zoom, c.minZoom, c.maxZoom);

                if (c.enabled) {
                    const auto* ictx = w.try_get<Component::UIInputContext>();

                    // Zoom-to-cursor via top-most scroll target
                    const float wheel = input.scroll.deltaScroll.y;
                    if (wheel != 0.f && mouseInside) {
                        const bool canZoom = !ictx || state.hit.id() == 0 || (ictx->topScrollTarget == state.hit);
                        if (canZoom) {
                            const float prevZoom = c.zoom;
                            const float factor = std::pow(1.f + std::max(0.02f, c.zoomStep), wheel);
                            const float nextZoom = std::clamp(prevZoom * factor, c.minZoom, c.maxZoom);
                            if (std::fabs(nextZoom - prevZoom) > 1e-4f) {
                                // Keep canvas point under cursor pinned during zoom
                                const glm::vec2 canvasUnderCursor = (localMouse - c.pan) / std::max(prevZoom, 1e-4f);
                                c.zoom = nextZoom;
                                c.pan = localMouse - canvasUnderCursor * nextZoom;
                            }
                        }
                    }

                    // Drag-to-pan
                    const bool leftClickEmpty = state.hit.id() != 0 && state.hit.is_alive() &&
                                                state.hit.has<Component::ClickBox2DClicked>();
                    const bool midPress = mouseInside && input.wasMouseButtonPressedThisFrame(MouseButton::mouseMiddle);
                    const bool rightPress = mouseInside && input.wasMouseButtonPressedThisFrame(MouseButton::mouseRight);

                    bool startPan = false;
                    bool holdPan = false;
                    switch (c.panButton) {
                        case Component::UICanvasPanButton::LeftOnEmpty:
                            startPan = leftClickEmpty;
                            holdPan = input.isMouseButtonDown(MouseButton::mouseLeft);
                            break;
                        case Component::UICanvasPanButton::Middle:
                            startPan = midPress;
                            holdPan = input.isMouseButtonDown(MouseButton::mouseMiddle);
                            break;
                        case Component::UICanvasPanButton::Right:
                            startPan = rightPress;
                            holdPan = input.isMouseButtonDown(MouseButton::mouseRight);
                            break;
                        case Component::UICanvasPanButton::LeftOrMiddle:
                            startPan = leftClickEmpty || midPress;
                            holdPan = input.isMouseButtonDown(MouseButton::mouseLeft) ||
                                      input.isMouseButtonDown(MouseButton::mouseMiddle);
                            break;
                    }

                    if (startPan) {
                        state.panning = true;
                        state.panStartMouse = localMouse;
                        state.panStartOffset = c.pan;
                    }
                    if (!holdPan) {
                        state.panning = false;
                    }
                    if (state.panning) {
                        c.pan = state.panStartOffset + (localMouse - state.panStartMouse);
                    }
                } else {
                    state.panning = false;
                }

                c.pan = UICanvasDetail::clampPan(c.pan, c, c.zoom);

                // Smooth exponential interpolation (direct while actively panning for crisp 1:1 feel)
                const float dt = std::clamp(it.delta_time(), 0.f, 0.1f);
                const float a = (!state.panning && c.smoothTime > 0.f)
                    ? (1.f - std::exp(-dt / c.smoothTime)) : 1.f;
                const glm::vec2 nextPan = state.appliedPan + (c.pan - state.appliedPan) * a;
                const float nextZoom = state.appliedZoom + (c.zoom - state.appliedZoom) * (c.smoothTime > 0.f ? (1.f - std::exp(-dt / c.smoothTime)) : 1.f);

                const bool viewChanged = (glm::length(nextPan - state.appliedPan) > 0.02f ||
                                          std::fabs(nextZoom - state.appliedZoom) > 1e-4f);
                if (viewChanged) {
                    state.appliedPan = (glm::length(c.pan - nextPan) < 0.05f) ? c.pan : nextPan;
                    state.appliedZoom = (std::fabs(c.zoom - nextZoom) < 1e-4f) ? c.zoom : nextZoom;

                    if (state.world.id() != 0 && state.world.is_alive()) {
                        auto t = state.world.get<Component::Transform2D>();
                        t.position = state.appliedPan;
                        t.scale = {state.appliedZoom, state.appliedZoom};
                        state.world.set<Component::Transform2D>(t);
                    }
                    UICanvasDetail::updateGridUniforms(c, state);
                    if (c.onViewChanged) c.onViewChanged(e, state.appliedPan, state.appliedZoom);
                }

                // Sync viewport Clip2D in world pixels
                const Component::Clip2D clip{world2D.position, c.size * world2D.scale, Component::Clip2DMode::Intersect};
                if (state.viewport.id() != 0 && state.viewport.is_alive() &&
                    (clip.position != state.appliedClip.position || clip.size != state.appliedClip.size)) {
                    state.appliedClip = clip;
                    state.viewport.set<Component::Clip2D>(clip);
                }
            });

        // O(1) zoom-driven LOD visibility toggle for dense skill/tech trees
        world.system<Component::UILodVisibility>("UILodVisibility update")
            .each([](flecs::entity e, Component::UILodVisibility& lod) {
                const auto* canvasState = UICanvasDetail::findAncestorCanvasState(e);
                if (!canvasState) return;
                const bool shouldHide = (canvasState->appliedZoom < lod.minZoom ||
                                         canvasState->appliedZoom > lod.maxZoom);
                if (shouldHide != lod.currentlyHidden) {
                    lod.currentlyHidden = shouldHide;
                    if (shouldHide) {
                        e.set<Component::Clip2D>({{-1e6f, -1e6f}, {0.f, 0.f}, Component::Clip2DMode::Override});
                    } else if (e.has<Component::Clip2D>()) {
                        e.remove<Component::Clip2D>();
                    }
                }
            });
    }
};

} // namespace Module
} // namespace Lu
