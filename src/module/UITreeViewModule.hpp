#pragma once

#include "flecs.h"
#include "UITreeView.hpp"
#include "UIScrollList.hpp"
#include "UIButton.hpp"
#include "UIWindow.hpp"
#include "UITheme.hpp"
#include "ClickBox2D.hpp"
#include "component/Transform2D.hpp"
#include "component/Transform2DGpu.hpp"
#include "component/Mesh2D.hpp"
#include "component/Text2D.hpp"
#include "component/InputState.hpp"
#include <GLFW/glfw3.h>
#include <algorithm>
#include <unordered_map>
#include <vector>

namespace Lu {
namespace Module {

namespace UITreeViewDetail {

    inline void destroyIfAlive(flecs::entity& e) {
        if (e.id() != 0 && e.is_alive()) e.destruct();
        e = flecs::entity{};
    }

    inline void destroyParts(Component::UITreeViewState& s) {
        destroyIfAlive(s.listEntity);
        destroyIfAlive(s.bgM);
        destroyIfAlive(s.bgT);
        s = Component::UITreeViewState{};
    }

    inline void flattenTree(const Component::UITreeView& tree, Component::UITreeViewState& s) {
        s.flatRows.clear();
        if (tree.nodes.empty()) return;

        std::unordered_map<uint32_t, std::vector<uint32_t>> childrenMap;
        childrenMap.reserve(tree.nodes.size());
        for (uint32_t i = 0u; i < static_cast<uint32_t>(tree.nodes.size()); ++i) {
            childrenMap[tree.nodes[i].parentId].push_back(i);
        }

        auto dfs = [&](auto&& self, const uint32_t parentId, const uint32_t depth) -> void {
            auto it = childrenMap.find(parentId);
            if (it == childrenMap.end()) return;
            for (const uint32_t idx : it->second) {
                const auto& node = tree.nodes[idx];
                const auto childIt = childrenMap.find(node.id);
                const bool hasKids = (childIt != childrenMap.end() && !childIt->second.empty());
                s.flatRows.push_back(Component::UITreeFlatRow{
                    .nodeIndex = idx,
                    .nodeId = node.id,
                    .depth = depth,
                    .hasChildren = hasKids,
                    .expanded = node.expanded
                });
                if (hasKids && node.expanded) {
                    self(self, node.id, depth + 1u);
                }
            }
        };

        dfs(dfs, 0u, 0u);
    }

    inline void populateTreeRow(flecs::entity treeEntity,
                                flecs::entity slot,
                                const uint32_t flatIdx,
                                const glm::vec2 rowSize) {
        if (!treeEntity.is_alive()) return;
        const auto* tree = treeEntity.try_get<Component::UITreeView>();
        const auto* st = treeEntity.try_get<Component::UITreeViewState>();
        if (!tree || !st || flatIdx >= st->flatRows.size()) return;

        const auto& flat = st->flatRows[flatIdx];
        if (flat.nodeIndex >= tree->nodes.size()) return;
        const auto& node = tree->nodes[flat.nodeIndex];

        flecs::world w = slot.world();
        const auto* th = UI::Style::tryGetTheme(w);
        const flecs::entity quad = UI::Style::resolveMesh(w, {});
        const flecs::entity glassPipe = UI::Style::resolveSurfacePipeline(w, {}, 0.5f);
        const flecs::entity font = UI::Style::resolveFont(w, {});
        const flecs::entity fontPipe = UI::Style::resolveFontPipeline(w, {});

        const bool isSelected = (tree->selectedId != 0u && tree->selectedId == node.id);
        const glm::vec4 accent = (node.accentColor.a > 0.001f)
            ? node.accentColor
            : (th ? th->accent : UI::srgb(0.84f, 0.68f, 0.30f, 1.f));
        const glm::vec4 selBg = glm::vec4(glm::vec3(accent), 0.25f);
        const glm::vec4 idleBg = (flatIdx % 2u == 1u)
            ? (th ? glm::vec4(glm::vec3(th->panelElevated.fill), 0.35f) : UI::srgb(0.11f, 0.15f, 0.22f, 0.35f))
            : glm::vec4(0.f);

        if (quad.id() != 0 && glassPipe.id() != 0) {
            if (isSelected || idleBg.a > 0.001f) {
                auto bgT = w.entity().set(flecs::Parent{slot})
                    .set<Component::Transform2D>({.positionZ = 0u, .scale = rowSize})
                    .add<Component::Transform2DGpu>();
                w.entity().set(flecs::Parent{bgT})
                    .set(Component::Mesh2D{
                        .mesh = quad, .pipeline = glassPipe,
                        .color = isSelected ? selBg : idleBg,
                        .params = {4.f, isSelected ? 1.f : 0.f, 0.f, 0.f},
                        .extra = isSelected ? accent : glm::vec4(0.f)
                    });
            }

            // Vertical hierarchy guide lines
            if (tree->showGuideLines && flat.depth > 0u) {
                const glm::vec4 guideCol = th ? glm::vec4(glm::vec3(th->panel.border), 0.38f) : UI::srgb(0.4f, 0.45f, 0.5f, 0.38f);
                for (uint32_t d = 0u; d < flat.depth; ++d) {
                    const float gx = 10.f + static_cast<float>(d) * tree->indentWidth;
                    auto gT = w.entity().set(flecs::Parent{slot})
                        .set<Component::Transform2D>({.position = {gx, 0.f}, .positionZ = 1u, .scale = {1.f, rowSize.y}})
                        .add<Component::Transform2DGpu>();
                    w.entity().set(flecs::Parent{gT})
                        .set(Component::Mesh2D{.mesh = quad, .pipeline = glassPipe, .color = guideCol});
                }
            }
        }

        const float indentX = 6.f + static_cast<float>(flat.depth) * tree->indentWidth;
        const uint32_t nodeIdx = flat.nodeIndex;
        const uint32_t nodeId = node.id;

        // Expand/collapse chevron button for branch nodes
        if (flat.hasChildren) {
            w.entity().set(flecs::Parent{slot})
                .set<Component::Transform2D>({.position = {indentX, (rowSize.y - 22.f) * 0.5f}, .positionZ = 5u})
                .add<Component::Transform2DGpu>()
                .set(Component::UIButton{
                    .useStyle = true,
                    .variant = Component::UIButtonVariant::Ghost,
                    .iconKind = flat.expanded ? UI::IconKind::ChevronDown : UI::IconKind::ChevronRight,
                    .iconSize = {12.f, 12.f},
                    .iconColor = accent,
                    .enabled = tree->enabled,
                    .size = {22.f, 22.f},
                    .onClicked = [treeEntity, nodeIdx, nodeId](flecs::entity) {
                        if (!treeEntity.is_alive()) return;
                        if (auto* tv = treeEntity.try_get_mut<Component::UITreeView>()) {
                            if (nodeIdx < tv->nodes.size() && tv->nodes[nodeIdx].id == nodeId) {
                                tv->nodes[nodeIdx].expanded = !tv->nodes[nodeIdx].expanded;
                                const bool nowExp = tv->nodes[nodeIdx].expanded;
                                tv->dataVersion++;
                                if (tv->onToggleExpand) tv->onToggleExpand(treeEntity, nodeId, nowExp);
                            }
                        }
                    }
                });
        }

        // Row selection/activation button spanning the remainder of the row
        const float bodyX = indentX + 24.f;
        const float bodyW = std::max(24.f, rowSize.x - bodyX);
        if (node.selectable && tree->enabled) {
            w.entity().set(flecs::Parent{slot})
                .set<Component::Transform2D>({.position = {bodyX, 0.f}, .positionZ = 2u})
                .add<Component::Transform2DGpu>()
                .set(Component::UIButton{
                    .useStyle = true,
                    .variant = Component::UIButtonVariant::Ghost,
                    .size = {bodyW, rowSize.y},
                    .onClicked = [treeEntity, nodeIdx, nodeId, hasKids = flat.hasChildren](flecs::entity) {
                        if (!treeEntity.is_alive()) return;
                        if (auto* tv = treeEntity.try_get_mut<Component::UITreeView>()) {
                            tv->selectedId = nodeId;
                            if (hasKids && nodeIdx < tv->nodes.size() && tv->nodes[nodeIdx].id == nodeId) {
                                tv->nodes[nodeIdx].expanded = !tv->nodes[nodeIdx].expanded;
                                tv->dataVersion++;
                                if (tv->onToggleExpand) tv->onToggleExpand(treeEntity, nodeId, tv->nodes[nodeIdx].expanded);
                            }
                            if (tv->onSelect) tv->onSelect(treeEntity, nodeId);
                        }
                    },
                    .onDoubleClicked = [treeEntity, nodeId](flecs::entity) {
                        if (!treeEntity.is_alive()) return;
                        if (auto* tv = treeEntity.try_get_mut<Component::UITreeView>()) {
                            tv->selectedId = nodeId;
                            if (tv->onActivate) tv->onActivate(treeEntity, nodeId);
                        }
                    }
                });
        }

        if (node.createRow) {
            auto customSlot = w.entity().set(flecs::Parent{slot})
                .set<Component::Transform2D>({.position = {bodyX, 0.f}, .positionZ = 4u})
                .add<Component::Transform2DGpu>()
                .set<Component::UIRect>({{bodyW, rowSize.y}});
            node.createRow(customSlot, node, flat.depth, {bodyW, rowSize.y});
            return;
        }

        float textX = bodyX + 2.f;
        if (node.iconKind != UI::IconKind::None && quad.id() != 0 && glassPipe.id() != 0) {
            auto icT = w.entity().set(flecs::Parent{slot})
                .set<Component::Transform2D>({.position = {textX, (rowSize.y - 14.f) * 0.5f}, .positionZ = 4u, .scale = {14.f, 14.f}})
                .add<Component::Transform2DGpu>();
            w.entity().set(flecs::Parent{icT})
                .set(Component::Mesh2D{
                    .mesh = quad, .pipeline = glassPipe, .color = accent,
                    .params = UI::Style::encodeIconParams(node.iconKind, 2.0f)
                });
            textX += 20.f;
        }

        if (font.id() != 0 && fontPipe.id() != 0) {
            const glm::vec4 txtCol = isSelected
                ? (th ? th->textPrimary : UI::srgb(0.98f, 0.96f, 0.90f, 1.f))
                : (flat.hasChildren ? accent : (th ? th->textPrimary : UI::srgb(0.90f, 0.92f, 0.95f, 1.f)));
            auto lblT = w.entity().set(flecs::Parent{slot})
                .set<Component::Transform2D>({.position = {textX, (rowSize.y - 13.f) * 0.5f}, .positionZ = 4u})
                .add<Component::Transform2DGpu>();
            w.entity().set(flecs::Parent{lblT}).set(Component::Text2D{
                .text = node.label, .font = font, .pipeline = fontPipe,
                .color = txtCol, .size = 13.f, .align = Lu::TextAlign::Left
            });

            if (!node.badge.empty()) {
                auto bdgT = w.entity().set(flecs::Parent{slot})
                    .set<Component::Transform2D>({.position = {rowSize.x - 10.f, (rowSize.y - 11.f) * 0.5f}, .positionZ = 4u})
                    .add<Component::Transform2DGpu>();
                w.entity().set(flecs::Parent{bdgT}).set(Component::Text2D{
                    .text = node.badge, .font = font, .pipeline = fontPipe,
                    .color = th ? th->textMuted : UI::srgb(0.65f, 0.68f, 0.72f, 1.f),
                    .size = 11.f, .align = Lu::TextAlign::Right
                });
            }
        }
    }

    inline void buildParts(flecs::entity e, const Component::UITreeView& tree) {
        if (auto* prev = e.try_get_mut<Component::UITreeViewState>()) {
            destroyParts(*prev);
        }

        flecs::world w = e.world();
        const auto* th = UI::Style::tryGetTheme(w);
        const flecs::entity quad = UI::Style::resolveMesh(w, {});
        const flecs::entity glassPipe = UI::Style::resolveSurfacePipeline(w, {}, 0.5f);

        Component::UITreeViewState s{};
        s.appliedSize = tree.size;
        s.appliedSelectedId = tree.selectedId;
        s.appliedDataVersion = tree.dataVersion;
        s.appliedThemeVersion = th ? th->version : 0u;
        s.needsFlatten = false;
        flattenTree(tree, s);

        if (quad.id() != 0 && glassPipe.id() != 0) {
            Component::UISurface well = th ? th->slot.idle : Component::UISurface{};
            well.cornerRadius = 6.f;
            well.gradient = -0.06f;
            well.fill.a = 0.85f;
            s.bgT = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.positionZ = 0u, .scale = tree.size})
                .add<Component::Transform2DGpu>();
            s.bgM = w.entity().set(flecs::Parent{s.bgT})
                .set(Component::Mesh2D{
                    .mesh = quad, .pipeline = glassPipe, .color = well.fill,
                    .params = UI::Style::encodeSurfaceParams(well), .extra = well.border
                });
        }

        s.listEntity = w.entity().set(flecs::Parent{e})
            .set<Component::Transform2D>({.positionZ = 2u})
            .add<Component::Transform2DGpu>()
            .set(Component::UIScrollList{
                .size = tree.size,
                .itemCount = static_cast<uint32_t>(s.flatRows.size()),
                .itemHeight = tree.rowHeight,
                .spacing = 2.f,
                .padding = 4.f,
                .autoMeasureRows = false,
                .enabled = tree.enabled,
                .wheelSpeed = tree.rowHeight * 2.5f,
                .scrollSmoothTime = 0.08f,
                .scrollbar = true,
                .scrollbarWidth = 8.f,
                .createItem = [e](flecs::entity slot, uint32_t idx, glm::vec2 sz) {
                    populateTreeRow(e, slot, idx, sz);
                },
                .virtualized = true,
                .overscan = 3u,
                .dataVersion = tree.dataVersion
            });

        e.set<Component::UITreeViewState>(std::move(s));
        e.set<Component::UIRect>({tree.size});
    }

} // namespace UITreeViewDetail

struct UITreeView {
    explicit UITreeView(flecs::world& world) {
        world.component<Component::UITreeView>();
        world.component<Component::UITreeViewState>();
        world.component<Component::UITreeViewDirty>();
        world.import<ClickBox2D>();

        world.observer<const Component::UITreeView>()
            .with<Component::Transform2D>().filter()
            .event(flecs::OnSet)
            .each([](flecs::entity e, const Component::UITreeView&) {
                if (!e.has<Component::UITreeViewState>()) {
                    e.add<Component::UITreeViewDirty>();
                }
            });

        world.observer()
            .with<Component::UITreeView>().filter()
            .with<Component::Transform2D>()
            .event(flecs::OnAdd)
            .each([](flecs::entity e) {
                e.add<Component::UITreeViewDirty>();
            });

        world.system<const Component::UITreeView, const Component::Transform2D>("Build UITreeView")
            .with<Component::UITreeViewDirty>()
            .kind(flecs::PreUpdate)
            .immediate()
            .run([](flecs::iter& it) {
                struct Pending {
                    flecs::entity e;
                    Component::UITreeView tree;
                };
                std::vector<Pending> batch;
                while (it.next()) {
                    auto trees = it.field<const Component::UITreeView>(0);
                    for (auto i : it) {
                        batch.push_back({it.entity(i), trees[i]});
                    }
                }
                for (auto& item : batch) {
                    if (!item.e.is_alive() || !item.e.has<Component::UITreeView>() || !item.e.has<Component::Transform2D>()) {
                        continue;
                    }
                    UITreeViewDetail::buildParts(item.e, item.tree);
                    item.e.remove<Component::UITreeViewDirty>();
                }
            });

        world.observer<const Component::Transform2D, const Component::UITreeView>()
            .event(flecs::OnRemove)
            .each([](flecs::entity e, const Component::Transform2D&, const Component::UITreeView&) {
                if (auto* state = e.try_get_mut<Component::UITreeViewState>()) {
                    UITreeViewDetail::destroyParts(*state);
                }
                e.remove<Component::UITreeViewState>();
                e.remove<Component::UITreeViewDirty>();
            });

        world.system<const Component::WorldTransform2D, Component::UITreeView,
                     Component::UITreeViewState, const Component::InputState>("UITreeView update")
            .each([](flecs::iter& it, size_t row, const Component::WorldTransform2D& wt,
                     Component::UITreeView& tree, Component::UITreeViewState& s,
                     const Component::InputState& input) {
                flecs::entity e = it.entity(row);
                flecs::world w = e.world();
                const auto* th = UI::Style::tryGetTheme(w);
                const auto* uiCtx = w.try_get<Component::UIInputContext>();

                // UIFillParent live resize
                if (const auto* fill = e.try_get<Component::UIFillParent>()) {
                    if (flecs::entity p = e.parent(); p.is_valid()) {
                        if (const auto* pr = p.try_get<Component::UIRect>()) {
                            const glm::vec2 target = glm::max(pr->size - fill->inset * 2.f, glm::vec2(120.f, 80.f));
                            if (target != tree.size) tree.size = target;
                        }
                    }
                }

                if (tree.size != s.appliedSize) {
                    s.appliedSize = tree.size;
                    e.set<Component::UIRect>({tree.size});
                    if (s.bgT.is_alive()) {
                        if (auto* tr = s.bgT.try_get_mut<Component::Transform2D>()) tr->scale = tree.size;
                    }
                    if (s.listEntity.is_alive()) {
                        if (auto* sl = s.listEntity.try_get_mut<Component::UIScrollList>()) {
                            sl->size = tree.size;
                            sl->dataVersion++;
                        }
                    }
                }

                // Keyboard navigation (Up/Down/Left/Right/Enter) when cursor is over tree and keyboard not captured
                if (tree.enabled && !s.flatRows.empty() && !(uiCtx && uiCtx->keyboardCapturedByUI)) {
                    const glm::vec2 local = glm::vec2(glm::inverse(wt.getMatrix()) *
                        glm::vec4(input.getCursorPosition(), 0.f, 1.f));
                    const bool cursorInside = (local.x >= 0.f && local.y >= 0.f && local.x <= tree.size.x && local.y <= tree.size.y);
                    if (cursorInside) {
                        int selFlat = -1;
                        for (int i = 0; i < static_cast<int>(s.flatRows.size()); ++i) {
                            if (s.flatRows[static_cast<size_t>(i)].nodeId == tree.selectedId) {
                                selFlat = i;
                                break;
                            }
                        }
                        if (input.wasKeyPressedThisFrame(Lu::KeyCode::keyDown)) {
                            const int next = std::min(static_cast<int>(s.flatRows.size()) - 1, selFlat + 1);
                            tree.selectedId = s.flatRows[static_cast<size_t>(next)].nodeId;
                            if (s.listEntity.is_alive()) {
                                if (auto* sl = s.listEntity.try_get_mut<Component::UIScrollList>()) {
                                    sl->scrollToIndex(static_cast<uint32_t>(next));
                                }
                            }
                            if (tree.onSelect) tree.onSelect(e, tree.selectedId);
                        } else if (input.wasKeyPressedThisFrame(Lu::KeyCode::keyUp)) {
                            const int prev = std::max(0, selFlat - 1);
                            tree.selectedId = s.flatRows[static_cast<size_t>(prev)].nodeId;
                            if (s.listEntity.is_alive()) {
                                if (auto* sl = s.listEntity.try_get_mut<Component::UIScrollList>()) {
                                    sl->scrollToIndex(static_cast<uint32_t>(prev));
                                }
                            }
                            if (tree.onSelect) tree.onSelect(e, tree.selectedId);
                        } else if (selFlat >= 0 && input.wasKeyPressedThisFrame(Lu::KeyCode::keyRight)) {
                            const auto& fr = s.flatRows[static_cast<size_t>(selFlat)];
                            if (fr.hasChildren && !fr.expanded) {
                                tree.nodes[fr.nodeIndex].expanded = true;
                                tree.dataVersion++;
                                if (tree.onToggleExpand) tree.onToggleExpand(e, fr.nodeId, true);
                            }
                        } else if (selFlat >= 0 && input.wasKeyPressedThisFrame(Lu::KeyCode::keyLeft)) {
                            const auto& fr = s.flatRows[static_cast<size_t>(selFlat)];
                            if (fr.hasChildren && fr.expanded) {
                                tree.nodes[fr.nodeIndex].expanded = false;
                                tree.dataVersion++;
                                if (tree.onToggleExpand) tree.onToggleExpand(e, fr.nodeId, false);
                            } else if (tree.nodes[fr.nodeIndex].parentId != 0u) {
                                tree.selectedId = tree.nodes[fr.nodeIndex].parentId;
                                if (tree.onSelect) tree.onSelect(e, tree.selectedId);
                            }
                        } else if (selFlat >= 0 && input.wasKeyPressedThisFrame(Lu::KeyCode::keyEnter)) {
                            if (tree.onActivate) tree.onActivate(e, tree.selectedId);
                        }
                    }
                }

                const bool themeChanged = (th && th->version != s.appliedThemeVersion);
                if (themeChanged) s.appliedThemeVersion = th->version;

                if (tree.dataVersion != s.appliedDataVersion || s.needsFlatten) {
                    s.appliedDataVersion = tree.dataVersion;
                    s.needsFlatten = false;
                    UITreeViewDetail::flattenTree(tree, s);
                    if (s.listEntity.is_alive()) {
                        if (auto* sl = s.listEntity.try_get_mut<Component::UIScrollList>()) {
                            sl->itemCount = static_cast<uint32_t>(s.flatRows.size());
                            sl->dataVersion++;
                        }
                    }
                } else if (tree.selectedId != s.appliedSelectedId || themeChanged) {
                    s.appliedSelectedId = tree.selectedId;
                    if (s.listEntity.is_alive()) {
                        if (auto* sl = s.listEntity.try_get_mut<Component::UIScrollList>()) {
                            sl->dataVersion++;
                        }
                    }
                }
                s.appliedSelectedId = tree.selectedId;
            });
    }
};

} // namespace Module
} // namespace Lu
