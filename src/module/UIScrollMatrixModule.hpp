#pragma once

#include <algorithm>
#include <cmath>
#include <vector>

#include "UIScrollMatrix.hpp"
#include "UIWindow.hpp"
#include "UITheme.hpp"
#include "UIDragDrop.hpp"
#include "ClickBox2D.hpp"
#include "component/Clip2D.hpp"
#include "component/Transform2D.hpp"
#include "component/Transform2DGpu.hpp"
#include "component/Mesh2D.hpp"
#include "component/InputState.hpp"

namespace Lu {
namespace Module {

namespace UIScrollMatrixDetail {
    inline void destroyEntity(flecs::entity& e) {
        if (e.id() != 0 && e.is_alive()) e.destruct();
        e = flecs::entity{};
    }

    inline void destroyParts(Component::UIScrollMatrixState& s) {
        for (auto& sl : s.slots) destroyEntity(sl);
        s.slots.clear();
        destroyEntity(s.background);
        destroyEntity(s.viewport);    s.content = flecs::entity{};
        destroyEntity(s.scrollHit);
        destroyEntity(s.track);
        destroyEntity(s.thumb);       s.thumbVisual = flecs::entity{}; s.thumbHit = flecs::entity{}; s.thumbMesh = flecs::entity{};
    }

    inline void syncScrollbarGeometry(const Component::UIScrollMatrix& matrix,
                                      Component::UIScrollMatrixState& state) {
        const float maxScroll = matrix.maxScroll();
        const bool showBar = matrix.scrollbar && maxScroll > 0.5f;
        const float barWidth = showBar ? matrix.scrollbarWidth : 0.f;
        const float x = matrix.size.x - matrix.scrollbarWidth;

        if (state.track.is_alive()) {
            if (auto* t = state.track.try_get_mut<Component::Transform2D>()) {
                t->position = {x, 0.f};
                t->scale = showBar ? glm::vec2(barWidth, matrix.size.y) : glm::vec2(0.f);
            }
        }
        state.thumbHeight = (showBar && matrix.contentHeight() > 1.f)
            ? std::clamp(matrix.size.y * matrix.size.y / matrix.contentHeight(), matrix.minThumbHeight, matrix.size.y)
            : 0.f;
        const float travel = std::max(0.f, matrix.size.y - state.thumbHeight);
        if (state.thumb.is_alive()) {
            if (auto* t = state.thumb.try_get_mut<Component::Transform2D>()) {
                t->position = {x, (showBar && maxScroll > 0.f) ? (travel * state.appliedScroll / maxScroll) : 0.f};
            }
        }
        if (state.thumbVisual.is_alive()) {
            if (auto* t = state.thumbVisual.try_get_mut<Component::Transform2D>()) {
                t->scale = showBar ? glm::vec2(barWidth, state.thumbHeight) : glm::vec2(0.f);
            }
        }
        if (state.thumbHit.is_alive()) {
            if (auto* cb = state.thumbHit.try_get_mut<Component::ClickBox2D>()) {
                cb->size = showBar ? glm::vec2(barWidth, state.thumbHeight) : glm::vec2(0.f);
                cb->enabled = matrix.enabled && showBar;
            }
        }
    }

    inline void buildParts(flecs::entity e, const Component::UIScrollMatrix& matrix,
                           const Component::Transform2D& transform, Component::UIScrollMatrixState& state) {
        flecs::world w = e.world();
        const auto* th = UI::Style::tryGetTheme(w);
        const flecs::entity mesh = UI::Style::resolveMesh(w, matrix.mesh);
        const flecs::entity pipe = (matrix.meshPipeline.id() != 0)
            ? matrix.meshPipeline
            : UI::Style::resolveSurfacePipeline(w, {}, 0.5f);

        const float maxScroll = matrix.maxScroll();
        const float scroll = std::clamp(matrix.scroll, 0.f, maxScroll);
        const bool showBar = matrix.scrollbar && maxScroll > 0.5f;
        const float barWidth = showBar ? matrix.scrollbarWidth : 0.f;
        const uint32_t columns = matrix.columnCount();
        const glm::vec2 itemSize = matrix.itemSize;

        state.appliedScroll = scroll;
        state.appliedSize = matrix.size;

        // Optional background
        if (mesh.id() != 0 && pipe.id() != 0 && matrix.backgroundColor.a > 0.f) {
            state.background = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.positionZ = 0, .scale = matrix.size})
                .add<Component::Transform2DGpu>();
            w.entity().set(flecs::Parent{state.background}).set(Component::Mesh2D{
                .mesh = mesh, .pipeline = pipe,
                .color = matrix.backgroundColor, .params = matrix.backgroundParams});
        }

        // Scroll target ClickBox2D (passThroughHover so children still receive hover/click/drag!)
        state.scrollHit = w.entity().set(flecs::Parent{e})
            .set<Component::ClickBox2D>({
                .size = matrix.size, .enabled = matrix.enabled,
                .blockPointer = false, .passThroughHover = true, .isScrollTarget = true
            });

        // Clip rectangle in world pixels
        glm::vec2 clipPosition = transform.position;
        glm::vec2 clipScale = transform.scale;
        if (const auto* world2D = e.try_get<Component::WorldTransform2D>()) {
            clipPosition = world2D->position;
            clipScale = world2D->scale;
        }
        state.appliedClip = Component::Clip2D{clipPosition, matrix.size * clipScale, Component::Clip2DMode::Intersect};
        state.viewport = w.entity().set(flecs::Parent{e}).set<Component::Clip2D>(state.appliedClip);

        state.content = w.entity().set(flecs::Parent{state.viewport})
            .set<Component::Transform2D>({.position = {matrix.padding, matrix.padding - scroll}, .positionZ = 2})
            .add<Component::Transform2DGpu>();

        if (!matrix.items.empty() || matrix.createItem) {
            const uint32_t itemCount = matrix.elementCount();
            state.slots.reserve(itemCount);
            for (uint32_t k = 0; k < itemCount; ++k) {
                const uint32_t i = k / columns;
                const uint32_t j = k % columns;
                auto slot = w.entity().set(flecs::Parent{state.content})
                    .set<Component::Transform2D>({
                        .position = matrix.cellOrigin(i, j),
                        .positionZ = 1})
                    .add<Component::Transform2DGpu>();
                state.slots.push_back(slot);
                if (k < matrix.items.size() && matrix.items[k]) matrix.items[k](slot, i, j, itemSize);
                else if (matrix.createItem) matrix.createItem(slot, i, j, itemSize);
            }
        }

        if (mesh.id() != 0 && pipe.id() != 0) {
            const bool useThemeBar = (matrix.meshPipeline.id() == 0 && th != nullptr);
            const glm::vec4 trackCol = useThemeBar ? th->scrollTrack.fill : matrix.trackColor;
            const glm::vec4 thumbCol = useThemeBar ? th->scrollThumb.idle.fill : matrix.thumbColor;
            const glm::vec4 trackP   = useThemeBar ? glm::vec4{matrix.scrollbarWidth * 0.5f, 0.f, 0.f, 0.f} : matrix.trackParams;
            const glm::vec4 thumbP   = useThemeBar ? glm::vec4{matrix.scrollbarWidth * 0.5f, 0.f, 0.f, 0.f} : matrix.thumbParams;

            const float x = matrix.size.x - matrix.scrollbarWidth;
            state.track = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.position = {x, 0.f}, .positionZ = 40, .scale = showBar ? glm::vec2(barWidth, matrix.size.y) : glm::vec2(0.f)})
                .add<Component::Transform2DGpu>();
            w.entity().set(flecs::Parent{state.track}).set(Component::Mesh2D{
                .mesh = mesh, .pipeline = pipe,
                .color = trackCol, .params = trackP});

            state.thumbHeight = (showBar && matrix.contentHeight() > 1.f)
                ? std::clamp(matrix.size.y * matrix.size.y / matrix.contentHeight(), matrix.minThumbHeight, matrix.size.y)
                : 0.f;
            const float travel = std::max(0.f, matrix.size.y - state.thumbHeight);
            state.thumb = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.position = {x, (showBar && maxScroll > 0.f) ? (travel * scroll / maxScroll) : 0.f}, .positionZ = 41})
                .add<Component::Transform2DGpu>();
            state.thumbVisual = w.entity().set(flecs::Parent{state.thumb})
                .set<Component::Transform2D>({.scale = showBar ? glm::vec2(barWidth, state.thumbHeight) : glm::vec2(0.f)})
                .add<Component::Transform2DGpu>();
            state.thumbMesh = w.entity().set(flecs::Parent{state.thumbVisual}).set(Component::Mesh2D{
                .mesh = mesh, .pipeline = pipe,
                .color = thumbCol, .params = thumbP});
            state.appliedThumbColor = thumbCol;
            state.thumbHit = w.entity().set(flecs::Parent{state.thumb})
                .set<Component::ClickBox2D>({.size = showBar ? glm::vec2(barWidth, state.thumbHeight) : glm::vec2(0.f), .enabled = matrix.enabled && showBar});
        }

        e.set<Component::UIRect>({matrix.size});
    }
} // namespace UIScrollMatrixDetail

// UIScrollMatrix owns its render, clip and hit-test children (non-destructive owned-part cleanup).
struct UIScrollMatrix {
    explicit UIScrollMatrix(flecs::world& world) {
        world.component<Component::UIScrollMatrix>();
        world.component<Component::UIScrollMatrixState>();
        world.component<Component::UIScrollMatrixDirty>();
        world.import<ClickBox2D>();

        world.observer<const Component::UIScrollMatrix>().with<Component::Transform2D>().filter().event(flecs::OnSet)
            .each([](flecs::entity e, const Component::UIScrollMatrix&) { e.add<Component::UIScrollMatrixDirty>(); });
        world.observer().with<Component::UIScrollMatrix>().filter().with<Component::Transform2D>().event(flecs::OnAdd)
            .each([](flecs::entity e) { e.add<Component::UIScrollMatrixDirty>(); });

        world.system<const Component::UIScrollMatrix, const Component::Transform2D>("Build UIScrollMatrix")
            .with<Component::UIScrollMatrixDirty>()
            .kind(flecs::PreUpdate)
            .immediate()
            .run([](flecs::iter& it) {
                struct Pending { flecs::entity e; Component::UIScrollMatrix matrix; Component::Transform2D tr; };
                std::vector<Pending> batch;
                while (it.next()) {
                    auto mats = it.field<const Component::UIScrollMatrix>(0);
                    auto trs  = it.field<const Component::Transform2D>(1);
                    for (size_t i = 0; i < it.count(); ++i) batch.push_back({it.entity(i), mats[i], trs[i]});
                }
                for (auto& item : batch) {
                    if (!item.e.is_alive()) continue;
                    Component::UIScrollMatrixState state;
                    if (auto* prev = item.e.try_get_mut<Component::UIScrollMatrixState>()) {
                        UIScrollMatrixDetail::destroyParts(*prev);
                    }
                    UIScrollMatrixDetail::buildParts(item.e, item.matrix, item.tr, state);
                    item.e.set<Component::UIScrollMatrixState>(state);
                    item.e.remove<Component::UIScrollMatrixDirty>();
                }
            });

        world.observer<const Component::Transform2D, const Component::UIScrollMatrix>().event(flecs::OnRemove)
            .each([](flecs::entity e, const Component::Transform2D&, const Component::UIScrollMatrix&) {
                if (auto* st = e.try_get_mut<Component::UIScrollMatrixState>()) UIScrollMatrixDetail::destroyParts(*st);
                e.remove<Component::UIScrollMatrixState>();
                e.remove<Component::UIScrollMatrixDirty>();
            });

        // Wheel input (topScrollTarget-aware), drag edge auto-scroll, live resize, thumb dragging, clip sync.
        world.system<const Component::WorldTransform2D, Component::UIScrollMatrix,
                     Component::UIScrollMatrixState, const Component::InputState>("UIScrollMatrix update")
            .each([](flecs::iter& it, size_t row, const Component::WorldTransform2D& world2D, Component::UIScrollMatrix& matrix,
                     Component::UIScrollMatrixState& state, const Component::InputState& input) {
                const flecs::entity e = it.entity(row);
                flecs::world w = e.world();
                const auto* uiCtx = w.try_get<Component::UIInputContext>();
                const auto* dragCtx = w.try_get<Component::UIDragDropContext>();
                const auto* th = UI::Style::tryGetTheme(w);

                // Optional UIFillParent auto-sizing
                if (const auto* fill = e.try_get<Component::UIFillParent>()) {
                    if (flecs::entity p = e.parent(); p.is_valid()) {
                        if (const auto* pr = p.try_get<Component::UIRect>()) {
                            const glm::vec2 target = glm::max(pr->size - fill->inset * 2.f, glm::vec2(60.f, 40.f));
                            if (target != matrix.size) matrix.size = target;
                        }
                    }
                }

                if (matrix.size != state.appliedSize) {
                    state.appliedSize = matrix.size;
                    if (state.background.is_alive()) {
                        if (auto* bt = state.background.try_get_mut<Component::Transform2D>()) bt->scale = matrix.size;
                    }
                    if (state.scrollHit.is_alive()) {
                        if (auto* cb = state.scrollHit.try_get_mut<Component::ClickBox2D>()) cb->size = matrix.size;
                    }
                    UIScrollMatrixDetail::syncScrollbarGeometry(matrix, state);
                    e.set<Component::UIRect>({matrix.size});
                }

                const float maxScroll = matrix.maxScroll();
                float scroll = matrix.scroll;

                if (matrix.enabled) {
                    const float wheel = input.scroll.deltaScroll.y;
                    if (wheel != 0.f) {
                        const bool isTopTarget = (uiCtx && uiCtx->topScrollTarget.id() != 0)
                            ? (uiCtx->topScrollTarget == state.scrollHit)
                            : true;
                        if (isTopTarget) {
                            const glm::vec2 local = glm::vec2(glm::inverse(world2D.getMatrix()) *
                                glm::vec4(input.getCursorPosition(), 0.f, 1.f));
                            if (local.x >= 0.f && local.y >= 0.f && local.x <= matrix.size.x && local.y <= matrix.size.y)
                                scroll -= wheel * matrix.wheelSpeed;
                        }
                    }

                    // Edge auto-scroll during active drag when cursor hovers near top/bottom margin
                    if (matrix.edgeAutoScrollOnDrag && maxScroll > 0.f && dragCtx && dragCtx->dragging) {
                        const glm::vec2 local = glm::vec2(glm::inverse(world2D.getMatrix()) *
                            glm::vec4(input.getCursorPosition(), 0.f, 1.f));
                        if (local.x >= 0.f && local.x <= matrix.size.x && local.y >= 0.f && local.y <= matrix.size.y) {
                            const float dt = std::clamp(it.delta_time(), 0.f, 0.1f);
                            if (local.y < matrix.edgeScrollMargin) {
                                const float t = 1.f - (local.y / std::max(1.f, matrix.edgeScrollMargin));
                                scroll -= t * matrix.edgeScrollSpeed * dt;
                            } else if (local.y > matrix.size.y - matrix.edgeScrollMargin) {
                                const float t = (local.y - (matrix.size.y - matrix.edgeScrollMargin)) / std::max(1.f, matrix.edgeScrollMargin);
                                scroll += t * matrix.edgeScrollSpeed * dt;
                            }
                        }
                    }

                    // Thumb dragging
                    const auto* hit = state.thumbHit.is_alive() ? state.thumbHit.try_get<Component::ClickBox2D>() : nullptr;
                    const float travel = matrix.size.y - state.thumbHeight;
                    state.dragging = hit && hit->pressed;
                    if (state.dragging && travel > 0.f) {
                        const float dy = input.getCursorDeltaPosition().y / std::max(world2D.scale.y, 1e-4f);
                        scroll += dy * maxScroll / travel;
                    }
                }
                scroll = std::clamp(scroll, 0.f, maxScroll);
                matrix.scroll = scroll;

                float visualScroll = scroll;
                if (!state.dragging && matrix.scrollSmoothTime > 0.f) {
                    const float dt = std::clamp(it.delta_time(), 0.f, 0.1f);
                    const float alpha = 1.f - std::exp(-dt / matrix.scrollSmoothTime);
                    visualScroll = state.appliedScroll + (scroll - state.appliedScroll) * alpha;
                }
                visualScroll = std::clamp(visualScroll, 0.f, maxScroll);

                if (std::fabs(visualScroll - state.appliedScroll) > 0.05f || (visualScroll == 0.f && state.appliedScroll != 0.f)) {
                    state.appliedScroll = (std::fabs(scroll - visualScroll) < 0.25f) ? scroll : visualScroll;
                    if (state.content.is_alive()) {
                        if (auto* t = state.content.try_get_mut<Component::Transform2D>()) {
                            t->position.y = matrix.padding - state.appliedScroll;
                        }
                    }
                    if (state.thumb.is_alive()) {
                        if (auto* t = state.thumb.try_get_mut<Component::Transform2D>()) {
                            t->position.y = maxScroll > 0.f ? (matrix.size.y - state.thumbHeight) * state.appliedScroll / maxScroll : 0.f;
                        }
                    }
                    if (matrix.onScroll) matrix.onScroll(e, state.appliedScroll);
                }

                // Thumb color: idle / hovered / dragged
                if (state.thumbMesh.is_alive()) {
                    const auto* hit = state.thumbHit.is_alive() ? state.thumbHit.try_get<Component::ClickBox2D>() : nullptr;
                    const bool useThemeBar = (matrix.meshPipeline.id() == 0 && th != nullptr);
                    const glm::vec4 idleCol   = useThemeBar ? th->scrollThumb.idle.fill : matrix.thumbColor;
                    const glm::vec4 hoverCol  = useThemeBar ? th->scrollThumb.hover.fill : matrix.thumbHoverColor;
                    const glm::vec4 activeCol = useThemeBar ? th->scrollThumb.pressed.fill : matrix.thumbActiveColor;
                    const glm::vec4 color = (hit && hit->pressed) ? activeCol : (hit && hit->hovered) ? hoverCol : idleCol;
                    if (color != state.appliedThumbColor) {
                        state.appliedThumbColor = color;
                        if (const auto* cur = state.thumbMesh.try_get<Component::Mesh2D>()) {
                            auto mesh = *cur;
                            mesh.color = color;
                            state.thumbMesh.set<Component::Mesh2D>(mesh);
                        }
                    }
                }

                // Clip2D lives in world pixels
                const Component::Clip2D clip{world2D.position, matrix.size * world2D.scale, Component::Clip2DMode::Intersect};
                if (state.viewport.is_alive() && (clip.position != state.appliedClip.position ||
                                                  clip.size != state.appliedClip.size)) {
                    state.appliedClip = clip;
                    state.viewport.set<Component::Clip2D>(clip);
                }
            });
    }
};

} // namespace Module
} // namespace Lu
