#pragma once

#include <algorithm>
#include <cmath>
#include <vector>

#include "UIScrollList.hpp"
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

namespace UIScrollListDetail {
    inline void destroyEntity(flecs::entity& e) {
        if (e.id() != 0 && e.is_alive()) e.destruct();
        e = flecs::entity{};
    }

    inline void destroyParts(Component::UIScrollListState& s) {
        for (auto& [idx, slot] : s.activeSlots) destroyEntity(slot);
        s.activeSlots.clear();
        destroyEntity(s.backgroundTransform); s.backgroundMesh = flecs::entity{};
        destroyEntity(s.scrollHit);
        destroyEntity(s.viewport);            s.content = flecs::entity{};
        destroyEntity(s.trackTransform);
        destroyEntity(s.thumb);               s.thumbHit = flecs::entity{}; s.thumbVisual = flecs::entity{}; s.thumbMesh = flecs::entity{};
    }

    inline void spawnSlot(flecs::world w, const Component::UIScrollList& list,
                          Component::UIScrollListState& state, uint32_t i) {
        if (state.activeSlots.count(i)) return;
        const bool vert = (list.orientation == Component::UIScrollOrientation::Vertical);
        const float offset = list.itemOffsetAt(i);
        const float ext = list.itemExtentAt(i);
        const glm::vec2 slotSize = vert
            ? glm::vec2(state.computedItemSize.x, ext)
            : glm::vec2(ext, state.computedItemSize.y);
        const glm::vec2 pos = vert ? glm::vec2(0.f, offset) : glm::vec2(offset, 0.f);

        auto slot = w.entity().set(flecs::Parent{state.content})
            .set<Component::Transform2D>({.position = pos, .positionZ = 1u})
            .add<Component::Transform2DGpu>();
        state.activeSlots[i] = slot;

        if (i < list.items.size() && list.items[i]) list.items[i](slot, i, slotSize);
        else if (list.createItem) list.createItem(slot, i, slotSize);
    }

    inline std::pair<uint32_t, uint32_t> computeVisibleRange(const Component::UIScrollList& list, const float scroll) {
        const uint32_t count = list.elementCount();
        if (count == 0u) return {1u, 0u};
        const float vp = list.viewportExtent();
        const float viewStart = std::max(0.f, scroll - list.padding);
        const float viewEnd = viewStart + vp + list.padding;

        uint32_t first = 0u;
        uint32_t last = count - 1u;

        if (list.itemHeights.empty()) {
            const float stride = std::max(1.f, list.itemHeight + list.spacing);
            first = static_cast<uint32_t>(std::floor(viewStart / stride));
            last = static_cast<uint32_t>(std::ceil(viewEnd / stride));
        } else {
            float y = 0.f;
            bool foundFirst = false;
            for (uint32_t i = 0; i < count; ++i) {
                const float h = list.itemExtentAt(i);
                if (!foundFirst && y + h >= viewStart) {
                    first = i;
                    foundFirst = true;
                }
                if (y > viewEnd) {
                    last = i;
                    break;
                }
                y += h + list.spacing;
            }
            if (!foundFirst) first = count - 1u;
        }

        first = (first > list.overscan) ? (first - list.overscan) : 0u;
        last = std::min<uint32_t>(count - 1u, last + list.overscan);
        return {first, last};
    }

    inline void syncVirtualSlots(flecs::world w, const Component::UIScrollList& list,
                                 Component::UIScrollListState& state, const float visualScroll) {
        if (!list.virtualized || (!list.createItem && list.items.empty())) return;
        const auto [first, last] = computeVisibleRange(list, visualScroll);
        if (first == state.lastFirstVisible && last == state.lastLastVisible) return;
        state.lastFirstVisible = first;
        state.lastLastVisible = last;

        std::vector<uint32_t> toRemove;
        for (const auto& [idx, slot] : state.activeSlots) {
            if (idx < first || idx > last) toRemove.push_back(idx);
        }
        for (uint32_t idx : toRemove) {
            destroyEntity(state.activeSlots[idx]);
            state.activeSlots.erase(idx);
        }

        if (first <= last) {
            for (uint32_t i = first; i <= last; ++i) {
                spawnSlot(w, list, state, i);
            }
        }
    }

    inline void buildParts(flecs::entity e, const Component::UIScrollList& list,
                           const Component::Transform2D& transform, Component::UIScrollListState& state) {
        flecs::world w = e.world();
        const bool vert = (list.orientation == Component::UIScrollOrientation::Vertical);
        const bool usedTheme = (list.mesh.id() == 0 && list.meshPipeline.id() == 0);

        const flecs::entity mesh = UI::Style::resolveMesh(w, list.mesh);
        const flecs::entity bgPipe = UI::Style::resolveSurfacePipeline(w, list.meshPipeline, list.backgroundColor.a);
        const flecs::entity barPipe = usedTheme
            ? UI::Style::resolveSurfacePipeline(w, {}, 0.85f)
            : list.meshPipeline;
        const auto* theme = UI::Style::tryGetTheme(w);

        state.liveContentExtent = list.contentExtent();
        const float maxScroll = std::max(0.f, state.liveContentExtent - list.viewportExtent());
        float scroll = list.autoScrollToBottom ? maxScroll : std::clamp(list.scroll, 0.f, maxScroll);
        state.appliedScroll = scroll;
        state.pinnedToBottom = (maxScroll <= 0.5f) || (scroll >= maxScroll - 2.f);

        const bool showBar = list.scrollbar && maxScroll > 0.f;
        state.hasBar = showBar;
        const float barWidth = showBar ? list.scrollbarWidth : 0.f;

        if (vert) {
            state.computedItemSize = {
                std::max(0.f, list.size.x - 2.f * list.padding - (showBar ? barWidth + 4.f : 0.f)),
                list.itemHeight
            };
        } else {
            state.computedItemSize = {
                list.itemHeight,
                std::max(0.f, list.size.y - 2.f * list.padding - (showBar ? barWidth + 4.f : 0.f))
            };
        }

        // Optional background
        if (mesh.id() != 0 && bgPipe.id() != 0 && list.backgroundColor.a > 0.f) {
            state.backgroundTransform = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.positionZ = 0u, .scale = list.size})
                .add<Component::Transform2DGpu>();
            state.backgroundMesh = w.entity().set(flecs::Parent{state.backgroundTransform}).set(Component::Mesh2D{
                .mesh = mesh, .pipeline = bgPipe,
                .color = list.backgroundColor, .params = list.backgroundParams, .extra = list.backgroundBorder
            });
        }

        // Top-most scroll wheel target (passive hover, non-blocking)
        state.scrollHit = w.entity().set(flecs::Parent{e})
            .set<Component::ClickBox2D>({
                .size = list.size,
                .enabled = list.enabled,
                .blockPointer = false,
                .passThroughHover = true,
                .scrollable = true
            });

        // Hierarchical Clip2D(Intersect)
        glm::vec2 clipPosition = transform.position;
        glm::vec2 clipScale = transform.scale;
        if (const auto* world2D = e.try_get<Component::WorldTransform2D>()) {
            clipPosition = world2D->position;
            clipScale = world2D->scale;
        }
        state.appliedClip = Component::Clip2D{clipPosition, list.size * clipScale, Component::Clip2DMode::Intersect};
        state.viewport = w.entity().set(flecs::Parent{e}).set<Component::Clip2D>(state.appliedClip);

        const glm::vec2 contentPos = vert
            ? glm::vec2(list.padding, list.padding - scroll)
            : glm::vec2(list.padding - scroll, list.padding);
        state.content = w.entity().set(flecs::Parent{state.viewport})
            .set<Component::Transform2D>({.position = contentPos, .positionZ = 2u})
            .add<Component::Transform2DGpu>();

        if (!list.items.empty() || list.createItem) {
            if (list.virtualized) {
                syncVirtualSlots(w, list, state, scroll);
            } else {
                const uint32_t itemCount = list.elementCount();
                for (uint32_t i = 0; i < itemCount; ++i) {
                    spawnSlot(w, list, state, i);
                }
            }
        }

        if (showBar && mesh.id() != 0 && barPipe.id() != 0) {
            const float vpExt = list.viewportExtent();
            state.thumbExtent = std::clamp(vpExt * vpExt / std::max(state.liveContentExtent, 1.f),
                                           list.minThumbHeight, vpExt);
            const float travel = std::max(0.f, vpExt - state.thumbExtent);
            const float thumbOff = maxScroll > 0.f ? travel * scroll / maxScroll : 0.f;

            const glm::vec4 tParams = (usedTheme && theme && list.trackParams == glm::vec4(0.f))
                ? UI::Style::encodeSurfaceParams(theme->scrollTrack) : list.trackParams;
            const glm::vec4 thParams = (usedTheme && theme && list.thumbParams == glm::vec4(0.f))
                ? UI::Style::encodeSurfaceParams(theme->scrollThumb.idle) : list.thumbParams;

            if (vert) {
                const float x = list.size.x - barWidth;
                state.trackTransform = w.entity().set(flecs::Parent{e})
                    .set<Component::Transform2D>({.position = {x, 0.f}, .positionZ = 40u, .scale = {barWidth, list.size.y}})
                    .add<Component::Transform2DGpu>();
                w.entity().set(flecs::Parent{state.trackTransform}).set(Component::Mesh2D{
                    .mesh = mesh, .pipeline = barPipe, .color = list.trackColor, .params = tParams
                });

                state.thumb = w.entity().set(flecs::Parent{e})
                    .set<Component::Transform2D>({.position = {x, thumbOff}, .positionZ = 41u})
                    .add<Component::Transform2DGpu>();
                state.thumbVisual = w.entity().set(flecs::Parent{state.thumb})
                    .set<Component::Transform2D>({.scale = {barWidth, state.thumbExtent}})
                    .add<Component::Transform2DGpu>();
                state.thumbMesh = w.entity().set(flecs::Parent{state.thumbVisual}).set(Component::Mesh2D{
                    .mesh = mesh, .pipeline = barPipe, .color = list.thumbColor, .params = thParams
                });
                state.thumbHit = w.entity().set(flecs::Parent{state.thumb})
                    .set<Component::ClickBox2D>({.size = {barWidth, state.thumbExtent}, .enabled = list.enabled});
            } else {
                const float y = list.size.y - barWidth;
                state.trackTransform = w.entity().set(flecs::Parent{e})
                    .set<Component::Transform2D>({.position = {0.f, y}, .positionZ = 40u, .scale = {list.size.x, barWidth}})
                    .add<Component::Transform2DGpu>();
                w.entity().set(flecs::Parent{state.trackTransform}).set(Component::Mesh2D{
                    .mesh = mesh, .pipeline = barPipe, .color = list.trackColor, .params = tParams
                });

                state.thumb = w.entity().set(flecs::Parent{e})
                    .set<Component::Transform2D>({.position = {thumbOff, y}, .positionZ = 41u})
                    .add<Component::Transform2DGpu>();
                state.thumbVisual = w.entity().set(flecs::Parent{state.thumb})
                    .set<Component::Transform2D>({.scale = {state.thumbExtent, barWidth}})
                    .add<Component::Transform2DGpu>();
                state.thumbMesh = w.entity().set(flecs::Parent{state.thumbVisual}).set(Component::Mesh2D{
                    .mesh = mesh, .pipeline = barPipe, .color = list.thumbColor, .params = thParams
                });
                state.thumbHit = w.entity().set(flecs::Parent{state.thumb})
                    .set<Component::ClickBox2D>({.size = {state.thumbExtent, barWidth}, .enabled = list.enabled});
            }
            state.appliedThumbColor = list.thumbColor;
        }

        e.set<Component::UIRect>({list.size});
    }
} // namespace UIScrollListDetail

struct UIScrollList {
    explicit UIScrollList(flecs::world& world) {
        world.component<Component::UIScrollList>();
        world.component<Component::UIScrollListState>();
        world.import<ClickBox2D>();

        world.observer<const Component::UIScrollList>()
            .with<Component::Transform2D>().filter()
            .event(flecs::OnSet)
            .each([](flecs::entity e, const Component::UIScrollList& list) {
                Component::UIScrollListState state;
                if (auto* prev = e.try_get_mut<Component::UIScrollListState>()) {
                    UIScrollListDetail::destroyParts(*prev);
                }
                UIScrollListDetail::buildParts(e, list, e.get<Component::Transform2D>(), state);
                e.set<Component::UIScrollListState>(state);
            });

        world.observer<const Component::Transform2D>()
            .with<Component::UIScrollList>().filter()
            .without<Component::UIScrollListState>()
            .event(flecs::OnAdd)
            .each([](flecs::entity e, const Component::Transform2D& t) {
                if (const auto* list = e.try_get<Component::UIScrollList>()) {
                    Component::UIScrollListState state;
                    UIScrollListDetail::buildParts(e, *list, t, state);
                    e.set<Component::UIScrollListState>(state);
                }
            });

        world.observer<const Component::UIScrollList>()
            .event(flecs::OnRemove)
            .each([](flecs::entity e, const Component::UIScrollList&) {
                if (auto* state = e.try_get_mut<Component::UIScrollListState>()) {
                    UIScrollListDetail::destroyParts(*state);
                }
                e.remove<Component::UIScrollListState>();
            });

        world.system<const Component::WorldTransform2D, Component::UIScrollList,
                     Component::UIScrollListState, const Component::InputState>("UIScrollList update")
            .each([](flecs::iter& it, size_t row, const Component::WorldTransform2D& world2D,
                     Component::UIScrollList& list, Component::UIScrollListState& state,
                     const Component::InputState& input) {
                const flecs::entity e = it.entity(row);
                flecs::world w = e.world();
                const bool vert = (list.orientation == Component::UIScrollOrientation::Vertical);

                // Dynamic variable-height reflow for non-virtualized lists (e.g. UICollapsible children)
                if (list.variableHeight && !list.virtualized) {
                    const uint32_t count = list.elementCount();
                    float offset = 0.f;
                    for (uint32_t i = 0; i < count; ++i) {
                        auto sit = state.activeSlots.find(i);
                        if (sit == state.activeSlots.end() || !sit->second.is_alive()) continue;
                        flecs::entity slot = sit->second;
                        float ext = list.itemExtentAt(i);
                        if (const auto* li = slot.try_get<Component::UILayoutItem>()) {
                            const float v = vert ? li->size.y : li->size.x;
                            if (v > 0.f) ext = v;
                        } else if (const auto* rect = slot.try_get<Component::UIRect>()) {
                            const float v = vert ? rect->size.y : rect->size.x;
                            if (v > 0.f) ext = v;
                        }
                        if (const auto* t = slot.try_get<Component::Transform2D>()) {
                            const float cur = vert ? t->position.y : t->position.x;
                            if (std::fabs(cur - offset) > 0.05f) {
                                auto nt = *t;
                                if (vert) nt.position.y = offset;
                                else nt.position.x = offset;
                                slot.set<Component::Transform2D>(nt);
                            }
                        }
                        offset += ext + (i + 1u < count ? list.spacing : 0.f);
                    }
                    state.liveContentExtent = 2.f * list.padding + offset;
                } else {
                    state.liveContentExtent = list.contentExtent();
                }

                const float vpExt = list.viewportExtent();
                const float maxScroll = std::max(0.f, state.liveContentExtent - vpExt);
                float scroll = list.scroll;

                if (list.autoScrollToBottom && state.pinnedToBottom) {
                    scroll = maxScroll;
                }

                // Update thumb extent dynamically if live content height changed (variableHeight)
                if (state.hasBar && state.thumbVisual.id() != 0 && state.thumbVisual.is_alive()) {
                    const float newThumbExt = std::clamp(vpExt * vpExt / std::max(state.liveContentExtent, 1.f),
                                                         list.minThumbHeight, vpExt);
                    if (std::fabs(newThumbExt - state.thumbExtent) > 0.25f) {
                        state.thumbExtent = newThumbExt;
                        auto tv = state.thumbVisual.get<Component::Transform2D>();
                        if (vert) tv.scale.y = newThumbExt;
                        else tv.scale.x = newThumbExt;
                        state.thumbVisual.set<Component::Transform2D>(tv);
                        if (auto* hb = state.thumbHit.try_get_mut<Component::ClickBox2D>()) {
                            if (vert) hb->size.y = newThumbExt;
                            else hb->size.x = newThumbExt;
                        }
                    }
                }

                if (list.enabled) {
                    // Top-most scroll wheel routing via UIInputContext::topScrollTarget
                    const float wheel = vert ? input.scroll.deltaScroll.y
                        : (input.scroll.deltaScroll.x != 0.f ? input.scroll.deltaScroll.x : input.scroll.deltaScroll.y);
                    if (wheel != 0.f) {
                        const auto* ictx = w.try_get<Component::UIInputContext>();
                        bool canScroll = false;
                        if (ictx && state.scrollHit.id() != 0) {
                            canScroll = (ictx->topScrollTarget == state.scrollHit);
                        } else {
                            const glm::vec2 local = glm::vec2(glm::inverse(world2D.getMatrix()) *
                                glm::vec4(input.getCursorPosition(), 0.f, 1.f));
                            canScroll = (local.x >= 0.f && local.y >= 0.f && local.x <= list.size.x && local.y <= list.size.y);
                        }
                        if (canScroll) {
                            scroll -= wheel * list.wheelSpeed;
                        }
                    }

                    // Thumb dragging
                    const auto* hit = state.thumbHit.id() ? state.thumbHit.try_get<Component::ClickBox2D>() : nullptr;
                    const float travel = vpExt - state.thumbExtent;
                    state.dragging = hit && hit->pressed;
                    if (state.dragging && travel > 0.f) {
                        const glm::vec2 delta = input.getCursorDeltaPosition();
                        const float dAxis = vert
                            ? (delta.y / std::max(world2D.scale.y, 1e-4f))
                            : (delta.x / std::max(world2D.scale.x, 1e-4f));
                        scroll += dAxis * maxScroll / travel;
                    }
                }
                scroll = std::clamp(scroll, 0.f, maxScroll);
                list.scroll = scroll;
                state.pinnedToBottom = (maxScroll <= 0.5f) || (scroll >= maxScroll - 2.f);

                float visualScroll = scroll;
                if (!state.dragging && list.scrollSmoothTime > 0.f) {
                    const float dt = std::clamp(it.delta_time(), 0.f, 0.1f);
                    const float alpha = 1.f - std::exp(-dt / list.scrollSmoothTime);
                    visualScroll = state.appliedScroll + (scroll - state.appliedScroll) * alpha;
                    if (std::fabs(visualScroll - scroll) < 0.05f) visualScroll = scroll;
                }
                visualScroll = std::clamp(visualScroll, 0.f, maxScroll);

                if (visualScroll != state.appliedScroll) {
                    state.appliedScroll = visualScroll;
                    if (state.content.id() != 0 && state.content.is_alive()) {
                        auto t = state.content.get<Component::Transform2D>();
                        if (vert) t.position.y = list.padding - visualScroll;
                        else t.position.x = list.padding - visualScroll;
                        state.content.set<Component::Transform2D>(t);
                    }
                    if (state.thumb.id() != 0 && state.thumb.is_alive()) {
                        auto t = state.thumb.get<Component::Transform2D>();
                        const float off = maxScroll > 0.f ? (vpExt - state.thumbExtent) * visualScroll / maxScroll : 0.f;
                        if (vert) t.position.y = off;
                        else t.position.x = off;
                        state.thumb.set<Component::Transform2D>(t);
                    }
                    if (list.onScroll) list.onScroll(e, visualScroll);
                }

                if (list.virtualized) {
                    UIScrollListDetail::syncVirtualSlots(w, list, state, state.appliedScroll);
                }

                // Thumb hover / active color
                if (state.thumbMesh.id() != 0 && state.thumbMesh.is_alive()) {
                    const auto* hit = state.thumbHit.try_get<Component::ClickBox2D>();
                    const glm::vec4 color = (hit && hit->pressed) ? list.thumbActiveColor
                        : (hit && hit->hovered) ? list.thumbHoverColor : list.thumbColor;
                    if (color != state.appliedThumbColor) {
                        state.appliedThumbColor = color;
                        auto mesh = state.thumbMesh.get<Component::Mesh2D>();
                        mesh.color = color;
                        state.thumbMesh.set<Component::Mesh2D>(mesh);
                    }
                }

                // Sync Clip2D in world pixels
                const Component::Clip2D clip{world2D.position, list.size * world2D.scale, Component::Clip2DMode::Intersect};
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
