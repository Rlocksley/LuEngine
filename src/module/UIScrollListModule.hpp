#pragma once

#include <algorithm>
#include <cmath>
#include <vector>

#include "UIScrollList.hpp"
#include "UIWindow.hpp"
#include "UITheme.hpp"
#include "UIAnchor.hpp"
#include "UIDragDrop.hpp"
#include "ClickBox2D.hpp"
#include "component/Clip2D.hpp"
#include "component/Transform2D.hpp"
#include "component/Transform2DGpu.hpp"
#include "component/Mesh2D.hpp"
#include "component/InputState.hpp"

namespace Lu {
namespace Module {

namespace UIScrollListDetail {

    inline void destroyIfAlive(flecs::entity& e) {
        if (e.id() != 0 && e.is_alive()) {
            e.destruct();
        }
        e = flecs::entity{};
    }

    inline void destroyParts(Component::UIScrollListState& state) {
        for (auto& [idx, slot] : state.virtualSlots) {
            if (slot.id() != 0 && slot.is_alive()) slot.destruct();
        }
        state.virtualSlots.clear();
        for (auto& slot : state.slots) {
            destroyIfAlive(slot);
        }
        state.slots.clear();
        state.prefixOffsets.clear();
        state.cachedPrefixCount = 0u;

        destroyIfAlive(state.thumbHit);
        destroyIfAlive(state.thumbMesh);
        destroyIfAlive(state.thumbVisual);
        destroyIfAlive(state.thumb);
        destroyIfAlive(state.trackMesh);
        destroyIfAlive(state.track);
        destroyIfAlive(state.content);
        destroyIfAlive(state.viewport);
        destroyIfAlive(state.scrollHit);
        destroyIfAlive(state.backgroundMesh);
        destroyIfAlive(state.background);
    }

    inline glm::vec2 computeSlotSize(const Component::UIScrollList& list,
                                     const uint32_t index,
                                     const bool showBar) {
        const float barSpace = showBar ? (list.scrollbarWidth + 4.f) : 0.f;
        if (list.direction == Component::UIScrollDirection::Horizontal) {
            return {
                list.itemPrimarySize(index),
                std::max(0.f, list.size.y - 2.f * list.padding - barSpace)
            };
        }
        return {
            std::max(0.f, list.size.x - 2.f * list.padding - barSpace),
            list.itemPrimarySize(index)
        };
    }

    inline void ensurePrefixOffsets(const Component::UIScrollList& list,
                                    Component::UIScrollListState& state) {
        const uint32_t count = list.elementCount();
        if (list.itemSizes.empty()) {
            state.prefixOffsets.clear();
            state.cachedPrefixCount = 0u;
            return;
        }
        if (state.cachedPrefixCount == count && state.prefixOffsets.size() == count) {
            return;
        }
        state.prefixOffsets.resize(count);
        float acc = 0.f;
        for (uint32_t i = 0u; i < count; ++i) {
            state.prefixOffsets[i] = acc;
            acc += list.itemPrimarySize(i) + list.spacing;
        }
        state.cachedPrefixCount = count;
    }

    inline float itemOffset(const Component::UIScrollList& list,
                            const Component::UIScrollListState& state,
                            const uint32_t index) {
        if (list.itemSizes.empty()) {
            return static_cast<float>(index) * (list.defaultPrimaryItemSize() + list.spacing);
        }
        if (index < state.prefixOffsets.size()) {
            return state.prefixOffsets[index];
        }
        return static_cast<float>(index) * (list.defaultPrimaryItemSize() + list.spacing);
    }

    inline void computeVisibleRange(const Component::UIScrollList& list,
                                    Component::UIScrollListState& state,
                                    const float visualScroll,
                                    uint32_t& outFirst,
                                    uint32_t& outLastExclusive) {
        const uint32_t count = list.elementCount();
        if (count == 0u) {
            outFirst = 0u;
            outLastExclusive = 0u;
            return;
        }

        const float vp = std::max(1.f, list.primaryViewportSize());
        const float visStart = std::max(0.f, visualScroll - list.padding);
        const float visEnd = std::max(visStart, visualScroll + vp);

        uint32_t first = 0u;
        uint32_t last = count;
        if (list.itemSizes.empty()) {
            const float stride = std::max(1.f, list.defaultPrimaryItemSize() + list.spacing);
            first = static_cast<uint32_t>(std::max(0.f, std::floor(visStart / stride)));
            last = static_cast<uint32_t>(std::ceil(visEnd / stride)) + 1u;
        } else {
            ensurePrefixOffsets(list, state);
            auto itFirst = std::upper_bound(state.prefixOffsets.begin(), state.prefixOffsets.end(), visStart);
            first = (itFirst == state.prefixOffsets.begin())
                ? 0u
                : static_cast<uint32_t>(std::distance(state.prefixOffsets.begin(), itFirst) - 1);
            auto itLast = std::upper_bound(state.prefixOffsets.begin(), state.prefixOffsets.end(), visEnd);
            last = static_cast<uint32_t>(std::distance(state.prefixOffsets.begin(), itLast));
        }

        const uint32_t overscan = list.overscan;
        outFirst = (first > overscan) ? (first - overscan) : 0u;
        outLastExclusive = std::min(count, last + overscan);
    }

    inline void syncVirtualSlots(flecs::world w,
                                 const Component::UIScrollList& list,
                                 Component::UIScrollListState& state,
                                 const float visualScroll,
                                 const bool showBar,
                                 const bool forceRecreate) {
        if (!state.content.is_alive()) return;
        if (list.items.empty() && !list.createItem) return;

        if (forceRecreate) {
            for (auto& [idx, slot] : state.virtualSlots) {
                if (slot.id() != 0 && slot.is_alive()) slot.destruct();
            }
            state.virtualSlots.clear();
        }

        uint32_t first = 0u, lastEx = 0u;
        computeVisibleRange(list, state, visualScroll, first, lastEx);

        // Destroy slots outside visible + overscan window
        for (auto it = state.virtualSlots.begin(); it != state.virtualSlots.end(); ) {
            if (it->first < first || it->first >= lastEx) {
                if (it->second.id() != 0 && it->second.is_alive()) {
                    it->second.destruct();
                }
                it = state.virtualSlots.erase(it);
            } else {
                ++it;
            }
        }

        const bool horiz = (list.direction == Component::UIScrollDirection::Horizontal);
        for (uint32_t i = first; i < lastEx; ++i) {
            const float off = itemOffset(list, state, i);
            const glm::vec2 slotSize = computeSlotSize(list, i, showBar);
            const glm::vec2 pos = horiz ? glm::vec2(off, 0.f) : glm::vec2(0.f, off);

            auto existing = state.virtualSlots.find(i);
            if (existing != state.virtualSlots.end() && existing->second.is_alive()) {
                flecs::entity slot = existing->second;
                if (const auto* st = slot.try_get<Component::Transform2D>()) {
                    if (std::fabs(st->position.x - pos.x) > 0.05f || std::fabs(st->position.y - pos.y) > 0.05f) {
                        auto nextT = *st;
                        nextT.position = pos;
                        slot.set<Component::Transform2D>(nextT);
                    }
                }
                if (const auto* sr = slot.try_get<Component::UIRect>()) {
                    if (std::fabs(sr->size.x - slotSize.x) > 0.5f || std::fabs(sr->size.y - slotSize.y) > 0.5f) {
                        slot.set<Component::UIRect>({slotSize});
                    }
                }
                continue;
            }

            flecs::entity slot = w.entity().set(flecs::Parent{state.content})
                .set<Component::Transform2D>({.position = pos, .positionZ = 1u})
                .add<Component::Transform2DGpu>()
                .set<Component::UIRect>({slotSize});
            state.virtualSlots[i] = slot;

            if (i < list.items.size() && list.items[i]) list.items[i](slot, i, slotSize);
            else if (list.createItem) list.createItem(slot, i, slotSize);
        }
    }

    inline void buildParts(flecs::entity e,
                           const Component::UIScrollList& list,
                           const Component::Transform2D& transform) {
        if (auto* prev = e.try_get_mut<Component::UIScrollListState>()) {
            destroyParts(*prev);
        }

        flecs::world w = e.world();
        const bool horiz = (list.direction == Component::UIScrollDirection::Horizontal);
        const float extent = list.contentExtent();
        const float vp = list.primaryViewportSize();
        const float maxScroll = std::max(0.f, extent - vp);
        const float scroll = std::clamp(list.scroll, 0.f, maxScroll);
        const bool showBar = list.scrollbar && maxScroll > 0.f;
        const float barWidth = showBar ? list.scrollbarWidth : 0.f;

        Component::UIScrollListState state{};
        state.appliedScroll = scroll;
        state.appliedSize = list.size;
        state.appliedDataVersion = list.dataVersion;
        state.appliedElementCount = list.elementCount();
        state.measuredContentExtent = extent;

        const auto* th = UI::Style::tryGetTheme(w);
        state.appliedThemeVersion = th ? th->version : 0u;
        const flecs::entity mesh = UI::Style::resolveMesh(w, list.mesh);
        const flecs::entity pipe = (list.meshPipeline.id() != 0)
            ? list.meshPipeline
            : UI::Style::resolveSurfacePipeline(w, {}, list.backgroundColor.a > 0.f ? list.backgroundColor.a : 0.5f);

        // Optional background
        if (mesh.id() != 0 && pipe.id() != 0 && list.backgroundColor.a > 0.f) {
            state.background = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.positionZ = 0u, .scale = list.size})
                .add<Component::Transform2DGpu>();
            state.backgroundMesh = w.entity().set(flecs::Parent{state.background}).set(Component::Mesh2D{
                .mesh = mesh, .pipeline = pipe,
                .color = list.backgroundColor, .params = list.backgroundParams
            });
        }

        // Scroll target ClickBox2D for topScrollTarget wheel routing
        state.scrollHit = w.entity().set(flecs::Parent{e})
            .set<Component::ClickBox2D>({
                .size = list.size, .enabled = list.enabled,
                .blockPointer = false, .passThroughHover = true, .isScrollTarget = true
            });

        // Clip rectangle in world pixels
        glm::vec2 clipPosition = transform.position;
        glm::vec2 clipScale = transform.scale;
        if (const auto* world2D = e.try_get<Component::WorldTransform2D>()) {
            clipPosition = world2D->position;
            clipScale = world2D->scale;
        }
        state.appliedClip = Component::Clip2D{clipPosition, list.size * clipScale};
        state.viewport = w.entity().set(flecs::Parent{e}).set<Component::Clip2D>(state.appliedClip);

        const glm::vec2 contentPos = horiz
            ? glm::vec2(list.padding - scroll, list.padding)
            : glm::vec2(list.padding, list.padding - scroll);
        state.content = w.entity().set(flecs::Parent{state.viewport})
            .set<Component::Transform2D>({.position = contentPos, .positionZ = 2u})
            .add<Component::Transform2DGpu>();

        ensurePrefixOffsets(list, state);

        if (list.virtualized) {
            syncVirtualSlots(w, list, state, scroll, showBar, false);
        } else if (!list.items.empty() || list.createItem) {
            const uint32_t itemCount = list.elementCount();
            state.slots.reserve(itemCount);
            float cursor = 0.f;
            for (uint32_t i = 0u; i < itemCount; ++i) {
                const glm::vec2 slotSize = computeSlotSize(list, i, showBar);
                const glm::vec2 pos = horiz ? glm::vec2(cursor, 0.f) : glm::vec2(0.f, cursor);
                auto slot = w.entity().set(flecs::Parent{state.content})
                    .set<Component::Transform2D>({.position = pos, .positionZ = 1u})
                    .add<Component::Transform2DGpu>()
                    .set<Component::UIRect>({slotSize});
                state.slots.push_back(slot);
                if (i < list.items.size() && list.items[i]) list.items[i](slot, i, slotSize);
                else if (list.createItem) list.createItem(slot, i, slotSize);
                cursor += list.itemPrimarySize(i) + list.spacing;
            }
        }

        if (list.scrollbar && mesh.id() != 0 && pipe.id() != 0) {
            const flecs::entity barPipe = (list.meshPipeline.id() != 0)
                ? list.meshPipeline
                : UI::Style::resolveSurfacePipeline(w, {}, 0.5f);
            const bool useThemeBar = (list.meshPipeline.id() == 0 && th != nullptr);
            const glm::vec4 trackCol = useThemeBar ? th->scrollTrack.fill : list.trackColor;
            const glm::vec4 thumbCol = useThemeBar ? th->scrollThumb.idle.fill : list.thumbColor;
            const glm::vec4 trackP   = useThemeBar ? glm::vec4{list.scrollbarWidth * 0.5f, 0.f, 0.f, 0.f} : list.trackParams;
            const glm::vec4 thumbP   = useThemeBar ? glm::vec4{list.scrollbarWidth * 0.5f, 0.f, 0.f, 0.f} : list.thumbParams;

            state.thumbExtent = (showBar && extent > 1.f)
                ? std::clamp(vp * vp / extent, list.minThumbHeight, vp)
                : 0.f;
            const float travel = std::max(0.f, vp - state.thumbExtent);
            const float thumbOffset = (showBar && maxScroll > 0.f) ? (travel * scroll / maxScroll) : 0.f;

            const glm::vec2 trackPos   = horiz ? glm::vec2(0.f, list.size.y - list.scrollbarWidth) : glm::vec2(list.size.x - list.scrollbarWidth, 0.f);
            const glm::vec2 trackScale = showBar ? (horiz ? glm::vec2(list.size.x, barWidth) : glm::vec2(barWidth, list.size.y)) : glm::vec2(0.f);
            const glm::vec2 thumbPos   = horiz ? glm::vec2(thumbOffset, list.size.y - list.scrollbarWidth) : glm::vec2(list.size.x - list.scrollbarWidth, thumbOffset);
            const glm::vec2 thumbScale = showBar ? (horiz ? glm::vec2(state.thumbExtent, barWidth) : glm::vec2(barWidth, state.thumbExtent)) : glm::vec2(0.f);

            state.track = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.position = trackPos, .positionZ = 40u, .scale = trackScale})
                .add<Component::Transform2DGpu>();
            state.trackMesh = w.entity().set(flecs::Parent{state.track}).set(Component::Mesh2D{
                .mesh = mesh, .pipeline = barPipe,
                .color = trackCol, .params = trackP
            });

            state.thumb = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.position = thumbPos, .positionZ = 41u})
                .add<Component::Transform2DGpu>();
            state.thumbVisual = w.entity().set(flecs::Parent{state.thumb})
                .set<Component::Transform2D>({.scale = thumbScale})
                .add<Component::Transform2DGpu>();
            state.thumbMesh = w.entity().set(flecs::Parent{state.thumbVisual}).set(Component::Mesh2D{
                .mesh = mesh, .pipeline = barPipe,
                .color = thumbCol, .params = thumbP
            });
            state.appliedThumbColor = thumbCol;
            state.thumbHit = w.entity().set(flecs::Parent{state.thumb})
                .set<Component::ClickBox2D>({.size = thumbScale, .enabled = list.enabled && showBar});
        }

        e.set<Component::UIScrollListState>(std::move(state));
        e.set<Component::UIRect>({list.size});
    }

} // namespace UIScrollListDetail

// UIScrollList owns its render, clip, and hit-test children non-destructively via UIScrollListState.
struct UIScrollList {
    explicit UIScrollList(flecs::world& world) {
        world.component<Component::UIScrollList>();
        world.component<Component::UIScrollListState>();
        world.component<Component::UIScrollListDirty>();
        world.import<ClickBox2D>();

        // Order-independent dirty-tag observer pair
        world.observer<const Component::UIScrollList>()
            .with<Component::Transform2D>().filter()
            .event(flecs::OnSet)
            .each([](flecs::entity e, const Component::UIScrollList&) {
                e.add<Component::UIScrollListDirty>();
            });

        world.observer()
            .with<Component::UIScrollList>().filter()
            .with<Component::Transform2D>()
            .event(flecs::OnAdd)
            .each([](flecs::entity e) {
                e.add<Component::UIScrollListDirty>();
            });

        // PreUpdate immediate build system (zero 1-frame flicker, zero deferred ghosts)
        world.system<const Component::UIScrollList, const Component::Transform2D>("Build UIScrollList")
            .with<Component::UIScrollListDirty>()
            .kind(flecs::PreUpdate)
            .immediate()
            .run([](flecs::iter& it) {
                struct Pending {
                    flecs::entity e;
                    Component::UIScrollList list;
                    Component::Transform2D transform;
                };
                std::vector<Pending> batch;
                while (it.next()) {
                    auto lists = it.field<const Component::UIScrollList>(0);
                    auto transforms = it.field<const Component::Transform2D>(1);
                    for (auto i : it) {
                        batch.push_back({it.entity(i), lists[i], transforms[i]});
                    }
                }
                for (auto& item : batch) {
                    if (!item.e.is_alive() || !item.e.has<Component::UIScrollList>() || !item.e.has<Component::Transform2D>()) {
                        continue;
                    }
                    UIScrollListDetail::buildParts(item.e, item.list, item.transform);
                    item.e.remove<Component::UIScrollListDirty>();
                }
            });

        // Single multi-term OnRemove observer
        world.observer<const Component::Transform2D, const Component::UIScrollList>()
            .event(flecs::OnRemove)
            .each([](flecs::entity e, const Component::Transform2D&, const Component::UIScrollList&) {
                if (auto* state = e.try_get_mut<Component::UIScrollListState>()) {
                    UIScrollListDetail::destroyParts(*state);
                }
                e.remove<Component::UIScrollListState>();
                e.remove<Component::UIScrollListDirty>();
            });

        // Runtime scroll, virtualization, auto-measure, resize, and scrollbar update
        world.system<const Component::WorldTransform2D, Component::UIScrollList,
                     Component::UIScrollListState, const Component::InputState>("UIScrollList update")
            .each([](flecs::iter& it, size_t row, const Component::WorldTransform2D& world2D,
                     Component::UIScrollList& list, Component::UIScrollListState& state,
                     const Component::InputState& input) {
                const flecs::entity e = it.entity(row);
                flecs::world w = e.world();
                const auto* uiCtx = w.try_get<Component::UIInputContext>();
                const auto* th = UI::Style::tryGetTheme(w);
                const bool horiz = (list.direction == Component::UIScrollDirection::Horizontal);

                // Live UIFillParent resize propagation
                if (const auto* fill = e.try_get<Component::UIFillParent>()) {
                    if (flecs::entity p = e.parent(); p.is_valid()) {
                        if (const auto* pr = p.try_get<Component::UIRect>()) {
                            const glm::vec2 target = glm::max(pr->size - fill->inset * 2.f, glm::vec2(60.f, 40.f));
                            if (target != list.size) {
                                list.size = target;
                            }
                        }
                    }
                }

                const bool sizeChanged = (list.size != state.appliedSize);
                if (sizeChanged) {
                    state.appliedSize = list.size;
                    e.set<Component::UIRect>({list.size});
                    if (state.scrollHit.is_alive()) {
                        if (auto* cb = state.scrollHit.try_get_mut<Component::ClickBox2D>()) cb->size = list.size;
                    }
                    if (state.background.is_alive()) {
                        if (auto* bt = state.background.try_get_mut<Component::Transform2D>()) bt->scale = list.size;
                    }
                }

                const uint32_t elemCount = list.elementCount();
                const bool countChanged = (elemCount != state.appliedElementCount);
                const bool dataChanged = (list.dataVersion != state.appliedDataVersion);

                // Auto-scroll to bottom when new items arrive while pinned near the end
                const float prevMaxScroll = std::max(0.f, state.measuredContentExtent - list.primaryViewportSize());
                const bool wasAtEnd = (prevMaxScroll <= 1.f) || (list.scroll >= prevMaxScroll - 16.f);

                float effectiveExtent = list.contentExtent();

                // Non-virtualized Vertical auto-measurement (wrapped UILabels, UICollapsible, UILayoutItem)
                if (!list.virtualized && !horiz && list.autoMeasureRows && !state.slots.empty()) {
                    const bool barLikely = list.scrollbar && ((state.measuredContentExtent > list.size.y) || (effectiveExtent > list.size.y));
                    const float availW = std::max(24.f, list.size.x - 2.f * list.padding - (barLikely ? list.scrollbarWidth + 4.f : 0.f));
                    float cursorY = 0.f;
                    uint32_t aliveCount = 0u;
                    for (uint32_t i = 0u; i < state.slots.size(); ++i) {
                        flecs::entity slot = state.slots[i];
                        if (!slot.is_alive()) continue;

                        float rowH = list.itemPrimarySize(i);
                        if (const auto* li = slot.try_get<Component::UILayoutItem>()) {
                            if (li->size.y > 0.f) rowH = std::max(rowH, li->size.y);
                        }
                        auto measureSubtreeBottom = [&](auto&& self, flecs::entity node, float baseY) -> void {
                            node.children([&](flecs::entity child) {
                                // Skip active dragged children so dragging out doesn't inflate row height
                                if (const auto* drag = child.try_get<Component::UIDraggable>()) {
                                    if (drag->dragging) return;
                                }
                                // Never recurse past a clipping boundary (e.g. collapsed UICollapsible bodyClip or nested UIScrollList viewport)
                                if (const auto* clip = child.try_get<Component::Clip2D>()) {
                                    if (clip->mode != Component::Clip2DMode::Unclipped) return;
                                }
                                float childY = baseY;
                                if (const auto* ct = child.try_get<Component::Transform2D>()) {
                                    childY += std::max(0.f, ct->position.y);
                                }
                                if (const auto* cr = child.try_get<Component::UIRect>()) {
                                    rowH = std::max(rowH, childY + cr->size.y);
                                }
                                self(self, child, childY);
                            });
                        };
                        measureSubtreeBottom(measureSubtreeBottom, slot, 0.f);

                        // Yield to active UIDraggable on the slot itself
                        bool slotDragging = false;
                        if (const auto* drag = slot.try_get<Component::UIDraggable>()) {
                            slotDragging = drag->dragging;
                        }
                        if (!slotDragging) {
                            if (auto* stT = slot.try_get_mut<Component::Transform2D>()) {
                                if (std::fabs(stT->position.y - cursorY) > 0.05f) {
                                    stT->position.y = cursorY;
                                }
                            }
                        }
                        if (auto* sr = slot.try_get_mut<Component::UIRect>()) {
                            if (std::fabs(sr->size.x - availW) > 0.5f || std::fabs(sr->size.y - rowH) > 0.5f) {
                                sr->size = {availW, rowH};
                            }
                        } else {
                            slot.set<Component::UIRect>({{availW, rowH}});
                        }
                        cursorY += rowH + list.spacing;
                        ++aliveCount;
                    }
                    state.measuredContentExtent = 2.f * list.padding + (aliveCount > 0u ? std::max(0.f, cursorY - list.spacing) : 0.f);
                    effectiveExtent = state.measuredContentExtent;
                } else {
                    state.measuredContentExtent = effectiveExtent;
                }

                const float vp = list.primaryViewportSize();
                const float maxScroll = std::max(0.f, effectiveExtent - vp);
                const bool showBar = list.scrollbar && maxScroll > 0.f;

                if (list.autoScrollToBottom && countChanged && elemCount > state.appliedElementCount && wasAtEnd) {
                    list.scroll = maxScroll;
                }

                float scroll = list.scroll;

                if (list.enabled) {
                    // Mouse wheel routing strictly via topScrollTarget
                    const float wheel = horiz
                        ? (input.scroll.deltaScroll.x != 0.f ? input.scroll.deltaScroll.x : input.scroll.deltaScroll.y)
                        : input.scroll.deltaScroll.y;
                    if (wheel != 0.f) {
                        const bool isTopTarget = (uiCtx && uiCtx->topScrollTarget.id() != 0)
                            ? (uiCtx->topScrollTarget == state.scrollHit)
                            : true;
                        if (isTopTarget) {
                            const glm::vec2 local = glm::vec2(glm::inverse(world2D.getMatrix()) *
                                glm::vec4(input.getCursorPosition(), 0.f, 1.f));
                            if (local.x >= 0.f && local.y >= 0.f && local.x <= list.size.x && local.y <= list.size.y) {
                                scroll -= wheel * list.wheelSpeed;
                            }
                        }
                    }

                    // Thumb dragging
                    const auto* hit = (state.thumbHit.id() != 0 && state.thumbHit.is_alive())
                        ? state.thumbHit.try_get<Component::ClickBox2D>() : nullptr;
                    const float travel = vp - state.thumbExtent;
                    state.dragging = hit && hit->pressed;
                    if (state.dragging && travel > 0.f) {
                        const glm::vec2 delta = input.getCursorDeltaPosition();
                        const float d = horiz
                            ? (delta.x / std::max(world2D.scale.x, 1e-4f))
                            : (delta.y / std::max(world2D.scale.y, 1e-4f));
                        scroll += d * maxScroll / travel;
                    }
                }
                scroll = std::clamp(scroll, 0.f, maxScroll);
                list.scroll = scroll;

                float visualScroll = scroll;
                if (!state.dragging && list.scrollSmoothTime > 0.f) {
                    const float dt = std::clamp(it.delta_time(), 0.f, 0.1f);
                    const float alpha = 1.f - std::exp(-dt / list.scrollSmoothTime);
                    visualScroll = state.appliedScroll + (scroll - state.appliedScroll) * alpha;
                    if (std::fabs(visualScroll - scroll) < 0.15f) visualScroll = scroll;
                }
                visualScroll = std::clamp(visualScroll, 0.f, maxScroll);

                const bool scrollMoved = (std::fabs(visualScroll - state.appliedScroll) > 0.01f);
                if (scrollMoved) {
                    state.appliedScroll = visualScroll;
                    if (state.content.is_alive()) {
                        if (auto* ct = state.content.try_get_mut<Component::Transform2D>()) {
                            if (horiz) ct->position.x = list.padding - visualScroll;
                            else       ct->position.y = list.padding - visualScroll;
                        }
                    }
                    if (list.onScroll) list.onScroll(e, visualScroll);
                }

                // Virtualized slot recycling & refresh
                if (list.virtualized) {
                    const bool forceRecreate = dataChanged || countChanged || state.forceVirtualRefresh;
                    if (countChanged) {
                        state.cachedPrefixCount = 0u;
                    }
                    if (scrollMoved || sizeChanged || forceRecreate) {
                        UIScrollListDetail::syncVirtualSlots(w, list, state, visualScroll, showBar, forceRecreate);
                        state.appliedDataVersion = list.dataVersion;
                        state.appliedElementCount = elemCount;
                        state.forceVirtualRefresh = false;
                    }
                } else {
                    state.appliedDataVersion = list.dataVersion;
                    state.appliedElementCount = elemCount;
                }

                // Sync scrollbar track & thumb geometry
                if (state.track.is_alive() && state.thumb.is_alive()) {
                    const float barW = showBar ? list.scrollbarWidth : 0.f;
                    state.thumbExtent = (showBar && effectiveExtent > 1.f)
                        ? std::clamp(vp * vp / effectiveExtent, list.minThumbHeight, vp)
                        : 0.f;
                    const float travel = std::max(0.f, vp - state.thumbExtent);
                    const float thumbOff = (showBar && maxScroll > 0.f)
                        ? (travel * std::clamp(state.appliedScroll, 0.f, maxScroll) / maxScroll) : 0.f;

                    const glm::vec2 trackPos   = horiz ? glm::vec2(0.f, list.size.y - list.scrollbarWidth) : glm::vec2(list.size.x - list.scrollbarWidth, 0.f);
                    const glm::vec2 trackScale = showBar ? (horiz ? glm::vec2(list.size.x, barW) : glm::vec2(barW, list.size.y)) : glm::vec2(0.f);
                    const glm::vec2 thumbPos   = horiz ? glm::vec2(thumbOff, list.size.y - list.scrollbarWidth) : glm::vec2(list.size.x - list.scrollbarWidth, thumbOff);
                    const glm::vec2 thumbScale = showBar ? (horiz ? glm::vec2(state.thumbExtent, barW) : glm::vec2(barW, state.thumbExtent)) : glm::vec2(0.f);

                    if (auto* tt = state.track.try_get_mut<Component::Transform2D>()) {
                        if (tt->position != trackPos || tt->scale != trackScale) {
                            tt->position = trackPos;
                            tt->scale = trackScale;
                        }
                    }
                    if (auto* tht = state.thumb.try_get_mut<Component::Transform2D>()) {
                        if (tht->position != thumbPos) {
                            tht->position = thumbPos;
                        }
                    }
                    if (state.thumbVisual.is_alive()) {
                        if (auto* tv = state.thumbVisual.try_get_mut<Component::Transform2D>()) {
                            if (tv->scale != thumbScale) tv->scale = thumbScale;
                        }
                    }
                    if (state.thumbHit.is_alive()) {
                        if (auto* cb = state.thumbHit.try_get_mut<Component::ClickBox2D>()) {
                            cb->size = thumbScale;
                            cb->enabled = list.enabled && showBar;
                        }
                    }
                }

                // Theme-aware thumb & track colors
                const bool useThemeBar = (list.meshPipeline.id() == 0 && th != nullptr);
                if (useThemeBar && th->version != state.appliedThemeVersion) {
                    state.appliedThemeVersion = th->version;
                    if (state.trackMesh.is_alive()) {
                        if (const auto* tm = state.trackMesh.try_get<Component::Mesh2D>()) {
                            auto nextM = *tm;
                            nextM.color = th->scrollTrack.fill;
                            state.trackMesh.set<Component::Mesh2D>(nextM);
                        }
                    }
                }

                if (state.thumbMesh.id() != 0 && state.thumbMesh.is_alive()) {
                    const auto* hit = (state.thumbHit.id() != 0 && state.thumbHit.is_alive())
                        ? state.thumbHit.try_get<Component::ClickBox2D>() : nullptr;
                    const glm::vec4 idleCol   = useThemeBar ? th->scrollThumb.idle.fill : list.thumbColor;
                    const glm::vec4 hoverCol  = useThemeBar ? th->scrollThumb.hover.fill : list.thumbHoverColor;
                    const glm::vec4 activeCol = useThemeBar ? th->scrollThumb.pressed.fill : list.thumbActiveColor;
                    const glm::vec4 color = (hit && hit->pressed) ? activeCol
                        : (hit && hit->hovered) ? hoverCol : idleCol;
                    if (color != state.appliedThumbColor) {
                        state.appliedThumbColor = color;
                        if (auto* mm = state.thumbMesh.try_get_mut<Component::Mesh2D>()) {
                            mm->color = color;
                            state.thumbMesh.add<Component::Mesh2DGpuDirty>();
                        }
                    }
                }

                // Sync viewport Clip2D in world pixels (in-place mutation avoids per-frame Clip2DSubtreeDirty churn)
                const Component::Clip2D clip{world2D.position, list.size * world2D.scale};
                if (state.viewport.is_alive() && (clip.position != state.appliedClip.position ||
                                                  clip.size != state.appliedClip.size)) {
                    state.appliedClip = clip;
                    if (auto* c = state.viewport.try_get_mut<Component::Clip2D>()) {
                        c->position = clip.position;
                        c->size = clip.size;
                    } else {
                        state.viewport.set<Component::Clip2D>(clip);
                    }
                }
            });
    }
};

} // namespace Module
} // namespace Lu
