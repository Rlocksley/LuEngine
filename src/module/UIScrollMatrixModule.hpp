#pragma once

#include <algorithm>
#include <cmath>
#include <vector>

#include "UIScrollMatrix.hpp"
#include "UITheme.hpp"
#include "UIAnchor.hpp"
#include "ClickBox2DModule.hpp"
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
        for (auto& [k, e] : s.activeCells) destroyEntity(e);
        s.activeCells.clear();
        for (auto& [k, e] : s.activePlacements) destroyEntity(e);
        s.activePlacements.clear();
        destroyEntity(s.backgroundTransform); s.backgroundMesh = flecs::entity{};
        destroyEntity(s.scrollHit);
        destroyEntity(s.viewport);            s.content = flecs::entity{};
        destroyEntity(s.trackTransform);
        destroyEntity(s.thumb);               s.thumbHit = flecs::entity{}; s.thumbMesh = flecs::entity{};
    }

    inline void spawnCell(flecs::world w, const Component::UIScrollMatrix& matrix,
                          Component::UIScrollMatrixState& state, uint32_t flat) {
        if (state.activeCells.count(flat)) return;
        const uint32_t cols = matrix.columnCount();
        const uint32_t i = flat / cols;
        const uint32_t j = flat % cols;

        const bool hasItemCb = (flat < matrix.items.size() && matrix.items[flat]);
        const bool useFactory = (matrix.mode == Component::UIMatrixMode::Flow && matrix.createItem &&
                                 (matrix.items.empty() || flat >= matrix.items.size() || !matrix.items[flat]));
        const bool useEmpty = (matrix.mode == Component::UIMatrixMode::FixedSlots && !hasItemCb &&
                               (matrix.createEmptySlot || matrix.createItem));

        if (!hasItemCb && !useFactory && !useEmpty) return;

        auto slot = w.entity().set(flecs::Parent{state.content})
            .set<Component::Transform2D>({
                .position = {
                    static_cast<float>(j) * (matrix.itemSize.x + matrix.spacing.x),
                    static_cast<float>(i) * (matrix.itemSize.y + matrix.spacing.y)
                },
                .positionZ = 1u
            })
            .add<Component::Transform2DGpu>();
        state.activeCells[flat] = slot;

        if (hasItemCb) {
            matrix.items[flat](slot, i, j, matrix.itemSize);
        } else if (matrix.mode == Component::UIMatrixMode::FixedSlots) {
            if (matrix.createEmptySlot) matrix.createEmptySlot(slot, i, j, matrix.itemSize);
            else if (matrix.createItem) matrix.createItem(slot, i, j, matrix.itemSize);
        } else if (matrix.createItem) {
            matrix.createItem(slot, i, j, matrix.itemSize);
        }
    }

    inline void spawnPlacement(flecs::world w, const Component::UIScrollMatrix& matrix,
                               Component::UIScrollMatrixState& state, uint32_t pIdx) {
        if (pIdx >= matrix.placements.size() || state.activePlacements.count(pIdx)) return;
        const auto& p = matrix.placements[pIdx];
        if (!p.create) return;

        const glm::vec2 pxSize = matrix.spanPixelSize(p.span);
        auto slot = w.entity().set(flecs::Parent{state.content})
            .set<Component::Transform2D>({
                .position = {
                    static_cast<float>(p.col) * (matrix.itemSize.x + matrix.spacing.x),
                    static_cast<float>(p.row) * (matrix.itemSize.y + matrix.spacing.y)
                },
                .positionZ = 5u // sits cleanly above empty slot backgrounds
            })
            .add<Component::Transform2DGpu>();
        state.activePlacements[pIdx] = slot;
        p.create(slot, p.row, p.col, pxSize);
    }

    inline void syncVirtualRows(flecs::world w, const Component::UIScrollMatrix& matrix,
                                Component::UIScrollMatrixState& state, const float visualScroll) {
        if (!matrix.virtualized) return;
        const uint32_t totalRows = matrix.rowCount();
        if (totalRows == 0u) return;

        const float rowStride = std::max(1.f, matrix.itemSize.y + matrix.spacing.y);
        const float viewStart = std::max(0.f, visualScroll - matrix.padding);
        const float viewEnd = viewStart + matrix.size.y + matrix.padding;

        uint32_t firstRow = static_cast<uint32_t>(std::floor(viewStart / rowStride));
        uint32_t lastRow = static_cast<uint32_t>(std::ceil(viewEnd / rowStride));
        firstRow = (firstRow > matrix.overscanRows) ? (firstRow - matrix.overscanRows) : 0u;
        lastRow = std::min<uint32_t>(totalRows - 1u, lastRow + matrix.overscanRows);

        if (firstRow == state.lastFirstRow && lastRow == state.lastLastRow) return;
        state.lastFirstRow = firstRow;
        state.lastLastRow = lastRow;

        const uint32_t cols = matrix.columnCount();
        const uint32_t count = matrix.elementCount();

        // Evict out-of-range single cells
        std::vector<uint32_t> dropCells;
        for (const auto& [flat, ent] : state.activeCells) {
            const uint32_t r = flat / cols;
            if (r < firstRow || r > lastRow) dropCells.push_back(flat);
        }
        for (uint32_t flat : dropCells) {
            destroyEntity(state.activeCells[flat]);
            state.activeCells.erase(flat);
        }

        // Spawn visible single cells
        const uint32_t startFlat = firstRow * cols;
        const uint32_t endFlat = std::min<uint32_t>(count, (lastRow + 1u) * cols);
        for (uint32_t flat = startFlat; flat < endFlat; ++flat) {
            spawnCell(w, matrix, state, flat);
        }

        // Evict / spawn multi-cell placements overlapping [firstRow, lastRow]
        std::vector<uint32_t> dropPlacements;
        for (const auto& [pIdx, ent] : state.activePlacements) {
            if (pIdx >= matrix.placements.size()) { dropPlacements.push_back(pIdx); continue; }
            const auto& p = matrix.placements[pIdx];
            const uint32_t pEnd = p.row + std::max(1u, p.span.y) - 1u;
            if (pEnd < firstRow || p.row > lastRow) dropPlacements.push_back(pIdx);
        }
        for (uint32_t pIdx : dropPlacements) {
            destroyEntity(state.activePlacements[pIdx]);
            state.activePlacements.erase(pIdx);
        }
        for (uint32_t pIdx = 0; pIdx < matrix.placements.size(); ++pIdx) {
            const auto& p = matrix.placements[pIdx];
            const uint32_t pEnd = p.row + std::max(1u, p.span.y) - 1u;
            if (pEnd >= firstRow && p.row <= lastRow) {
                spawnPlacement(w, matrix, state, pIdx);
            }
        }
    }

    inline void buildParts(flecs::entity e, const Component::UIScrollMatrix& matrix,
                           const Component::Transform2D& transform, Component::UIScrollMatrixState& state) {
        flecs::world w = e.world();
        const bool usedTheme = (matrix.mesh.id() == 0 && matrix.meshPipeline.id() == 0);
        const flecs::entity mesh = UI::Style::resolveMesh(w, matrix.mesh);
        const flecs::entity bgPipe = UI::Style::resolveSurfacePipeline(w, matrix.meshPipeline, matrix.backgroundColor.a);
        const flecs::entity barPipe = usedTheme
            ? UI::Style::resolveSurfacePipeline(w, {}, 0.85f)
            : matrix.meshPipeline;
        const auto* theme = UI::Style::tryGetTheme(w);

        const float maxScroll = matrix.maxScroll();
        const float scroll = std::clamp(matrix.scroll, 0.f, maxScroll);
        const bool showBar = matrix.scrollbar && maxScroll > 0.f;
        const float barWidth = showBar ? matrix.scrollbarWidth : 0.f;

        state.appliedScroll = scroll;

        if (mesh.id() != 0 && bgPipe.id() != 0 && matrix.backgroundColor.a > 0.f) {
            state.backgroundTransform = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.positionZ = 0u, .scale = matrix.size})
                .add<Component::Transform2DGpu>();
            state.backgroundMesh = w.entity().set(flecs::Parent{state.backgroundTransform}).set(Component::Mesh2D{
                .mesh = mesh, .pipeline = bgPipe,
                .color = matrix.backgroundColor, .params = matrix.backgroundParams, .extra = matrix.backgroundBorder
            });
        }

        state.scrollHit = w.entity().set(flecs::Parent{e})
            .set<Component::ClickBox2D>({
                .size = matrix.size,
                .enabled = matrix.enabled,
                .blockPointer = false,
                .passThroughHover = true,
                .scrollable = true
            });

        glm::vec2 clipPosition = transform.position;
        glm::vec2 clipScale = transform.scale;
        if (const auto* world2D = e.try_get<Component::WorldTransform2D>()) {
            clipPosition = world2D->position;
            clipScale = world2D->scale;
        }
        state.appliedClip = Component::Clip2D{clipPosition, matrix.size * clipScale, Component::Clip2DMode::Intersect};
        state.viewport = w.entity().set(flecs::Parent{e}).set<Component::Clip2D>(state.appliedClip);

        state.content = w.entity().set(flecs::Parent{state.viewport})
            .set<Component::Transform2D>({.position = {matrix.padding, matrix.padding - scroll}, .positionZ = 2u})
            .add<Component::Transform2DGpu>();

        if (matrix.virtualized) {
            syncVirtualRows(w, matrix, state, scroll);
        } else {
            const uint32_t itemCount = matrix.elementCount();
            for (uint32_t k = 0; k < itemCount; ++k) {
                spawnCell(w, matrix, state, k);
            }
            for (uint32_t pIdx = 0; pIdx < matrix.placements.size(); ++pIdx) {
                spawnPlacement(w, matrix, state, pIdx);
            }
        }

        if (showBar && mesh.id() != 0 && barPipe.id() != 0) {
            const float x = matrix.size.x - barWidth;
            const glm::vec4 tParams = (usedTheme && theme && matrix.trackParams == glm::vec4(0.f))
                ? UI::Style::encodeSurfaceParams(theme->scrollTrack) : matrix.trackParams;
            const glm::vec4 thParams = (usedTheme && theme && matrix.thumbParams == glm::vec4(0.f))
                ? UI::Style::encodeSurfaceParams(theme->scrollThumb.idle) : matrix.thumbParams;

            state.trackTransform = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.position = {x, 0.f}, .positionZ = 40u, .scale = {barWidth, matrix.size.y}})
                .add<Component::Transform2DGpu>();
            w.entity().set(flecs::Parent{state.trackTransform}).set(Component::Mesh2D{
                .mesh = mesh, .pipeline = barPipe, .color = matrix.trackColor, .params = tParams
            });

            state.thumbHeight = std::clamp(matrix.size.y * matrix.size.y / std::max(matrix.contentHeight(), 1.f),
                                           matrix.minThumbHeight, matrix.size.y);
            const float travel = matrix.size.y - state.thumbHeight;
            state.thumb = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.position = {x, maxScroll > 0.f ? travel * scroll / maxScroll : 0.f}, .positionZ = 41u})
                .add<Component::Transform2DGpu>();
            auto visual = w.entity().set(flecs::Parent{state.thumb})
                .set<Component::Transform2D>({.scale = {barWidth, state.thumbHeight}})
                .add<Component::Transform2DGpu>();
            state.thumbMesh = w.entity().set(flecs::Parent{visual}).set(Component::Mesh2D{
                .mesh = mesh, .pipeline = barPipe, .color = matrix.thumbColor, .params = thParams
            });
            state.appliedThumbColor = matrix.thumbColor;
            state.thumbHit = w.entity().set(flecs::Parent{state.thumb})
                .set<Component::ClickBox2D>({.size = {barWidth, state.thumbHeight}, .enabled = matrix.enabled});
        }

        e.set<Component::UIRect>({matrix.size});
    }
} // namespace UIScrollMatrixDetail

struct UIScrollMatrix {
    explicit UIScrollMatrix(flecs::world& world) {
        world.component<Component::UIScrollMatrix>();
        world.component<Component::UIScrollMatrixState>();
        world.import<ClickBox2D>();

        world.observer<const Component::UIScrollMatrix>()
            .with<Component::Transform2D>().filter()
            .event(flecs::OnSet)
            .each([](flecs::entity e, const Component::UIScrollMatrix& matrix) {
                Component::UIScrollMatrixState state;
                if (auto* prev = e.try_get_mut<Component::UIScrollMatrixState>()) {
                    UIScrollMatrixDetail::destroyParts(*prev);
                }
                UIScrollMatrixDetail::buildParts(e, matrix, e.get<Component::Transform2D>(), state);
                e.set<Component::UIScrollMatrixState>(state);
            });

        world.observer<const Component::Transform2D>()
            .with<Component::UIScrollMatrix>().filter()
            .without<Component::UIScrollMatrixState>()
            .event(flecs::OnAdd)
            .each([](flecs::entity e, const Component::Transform2D& t) {
                if (const auto* matrix = e.try_get<Component::UIScrollMatrix>()) {
                    Component::UIScrollMatrixState state;
                    UIScrollMatrixDetail::buildParts(e, *matrix, t, state);
                    e.set<Component::UIScrollMatrixState>(state);
                }
            });

        world.observer<const Component::UIScrollMatrix>()
            .event(flecs::OnRemove)
            .each([](flecs::entity e, const Component::UIScrollMatrix&) {
                if (auto* state = e.try_get_mut<Component::UIScrollMatrixState>()) {
                    UIScrollMatrixDetail::destroyParts(*state);
                }
                e.remove<Component::UIScrollMatrixState>();
            });

        world.system<const Component::WorldTransform2D, Component::UIScrollMatrix,
                     Component::UIScrollMatrixState, const Component::InputState>("UIScrollMatrix update")
            .each([](flecs::iter& it, size_t row, const Component::WorldTransform2D& world2D,
                     Component::UIScrollMatrix& matrix, Component::UIScrollMatrixState& state,
                     const Component::InputState& input) {
                const flecs::entity e = it.entity(row);
                flecs::world w = e.world();
                const float maxScroll = matrix.maxScroll();
                float scroll = matrix.scroll;

                if (matrix.enabled) {
                    const float wheel = input.scroll.deltaScroll.y;
                    if (wheel != 0.f) {
                        const auto* ictx = w.try_get<Component::UIInputContext>();
                        bool canScroll = false;
                        if (ictx && state.scrollHit.id() != 0) {
                            canScroll = (ictx->topScrollTarget == state.scrollHit);
                        } else {
                            const glm::vec2 local = glm::vec2(glm::inverse(world2D.getMatrix()) *
                                glm::vec4(input.getCursorPosition(), 0.f, 1.f));
                            canScroll = (local.x >= 0.f && local.y >= 0.f && local.x <= matrix.size.x && local.y <= matrix.size.y);
                        }
                        if (canScroll) {
                            scroll -= wheel * matrix.wheelSpeed;
                        }
                    }

                    const auto* hit = state.thumbHit.id() ? state.thumbHit.try_get<Component::ClickBox2D>() : nullptr;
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
                    if (std::fabs(visualScroll - scroll) < 0.05f) visualScroll = scroll;
                }
                visualScroll = std::clamp(visualScroll, 0.f, maxScroll);

                if (visualScroll != state.appliedScroll) {
                    state.appliedScroll = visualScroll;
                    if (state.content.id() != 0 && state.content.is_alive()) {
                        auto t = state.content.get<Component::Transform2D>();
                        t.position.y = matrix.padding - visualScroll;
                        state.content.set<Component::Transform2D>(t);
                    }
                    if (state.thumb.id() != 0 && state.thumb.is_alive()) {
                        auto t = state.thumb.get<Component::Transform2D>();
                        t.position.y = maxScroll > 0.f ? (matrix.size.y - state.thumbHeight) * visualScroll / maxScroll : 0.f;
                        state.thumb.set<Component::Transform2D>(t);
                    }
                    if (matrix.onScroll) matrix.onScroll(e, visualScroll);
                }

                if (matrix.virtualized) {
                    UIScrollMatrixDetail::syncVirtualRows(w, matrix, state, state.appliedScroll);
                }

                if (state.thumbMesh.id() != 0 && state.thumbMesh.is_alive()) {
                    const auto* hit = state.thumbHit.try_get<Component::ClickBox2D>();
                    const glm::vec4 color = (hit && hit->pressed) ? matrix.thumbActiveColor
                        : (hit && hit->hovered) ? matrix.thumbHoverColor : matrix.thumbColor;
                    if (color != state.appliedThumbColor) {
                        state.appliedThumbColor = color;
                        auto mesh = state.thumbMesh.get<Component::Mesh2D>();
                        mesh.color = color;
                        state.thumbMesh.set<Component::Mesh2D>(mesh);
                    }
                }

                const Component::Clip2D clip{world2D.position, matrix.size * world2D.scale, Component::Clip2DMode::Intersect};
                if (state.viewport.id() != 0 && state.viewport.is_alive() &&
                    (clip.position != state.appliedClip.position || clip.size != state.appliedClip.size)) {
                    state.appliedClip = clip;
                    state.viewport.set<Component::Clip2D>(clip);
                }
            });
    }
};

} // namespace Module
} // namespace Lu
