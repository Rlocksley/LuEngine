#pragma once

#include "flecs.h"
#include "UITable.hpp"
#include "UIPanel.hpp"
#include "UIButton.hpp"
#include "UIScrollList.hpp"
#include "UITheme.hpp"
#include "UIAnchor.hpp"
#include "ClickBox2DModule.hpp"
#include "component/Transform2D.hpp"
#include "component/Transform2DGpu.hpp"
#include "component/Mesh2D.hpp"
#include <algorithm>
#include <vector>

namespace Lu {
namespace Module {

namespace UITableDetail {
    inline void destroyEntity(flecs::entity& e) {
        if (e.id() != 0 && e.is_alive()) e.destruct();
        e = flecs::entity{};
    }

    inline void destroyParts(Component::UITableState& s) {
        for (auto& b : s.headerButtons) destroyEntity(b);
        s.headerButtons.clear();
        destroyEntity(s.backgroundPanel);
        destroyEntity(s.headerRow);
        destroyEntity(s.bodyList);
        s.resolvedColWidths.clear();
    }

    inline std::vector<float> resolveColumnWidths(const Component::UITable& table, const float availW) {
        std::vector<float> widths(table.columns.size(), 0.f);
        float fixedSum = 0.f;
        float flexSum = 0.f;
        for (size_t i = 0; i < table.columns.size(); ++i) {
            widths[i] = std::max(24.f, table.columns[i].width);
            fixedSum += widths[i];
            flexSum += std::max(0.f, table.columns[i].flexWeight);
        }
        const float extra = std::max(0.f, availW - fixedSum);
        if (extra > 0.f && flexSum > 0.f) {
            for (size_t i = 0; i < table.columns.size(); ++i) {
                if (table.columns[i].flexWeight > 0.f) {
                    widths[i] += extra * (table.columns[i].flexWeight / flexSum);
                }
            }
        }
        return widths;
    }

    inline void buildParts(flecs::entity e, const Component::UITable& table, Component::UITableState& state) {
        flecs::world w = e.world();
        const auto* th = UI::Style::tryGetTheme(w);
        const flecs::entity quad = UI::Style::resolveMesh(w, {});
        const flecs::entity rowPipe = UI::Style::resolveSurfacePipeline(w, {}, 0.9f);

        const float pad = 4.f;
        const float innerW = std::max(0.f, table.size.x - 2.f * pad);
        const float bodyH = std::max(0.f, table.size.y - table.headerHeight - 2.f * pad);
        const float barReserve = 12.f;
        state.resolvedColWidths = resolveColumnWidths(table, std::max(0.f, innerW - barReserve));
        state.appliedSortColumn = table.sortColumn;
        state.appliedSortAsc = table.sortAscending;

        if (table.useThemePanel) {
            state.backgroundPanel = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.positionZ = 0u})
                .add<Component::Transform2DGpu>()
                .set(Component::UIPanel{.size = table.size, .useThemePanel = true, .blockPointer = true});
        }

        // Header row of sortable column buttons
        state.headerRow = w.entity().set(flecs::Parent{e})
            .set<Component::Transform2D>({.position = {pad, pad}, .positionZ = 4u})
            .add<Component::Transform2DGpu>();

        const Component::UIStateStyle hdrStyle = th ? th->buttonSecondary : UI::Themes::ArcaneObsidian().buttonSecondary;
        float colX = 0.f;
        state.headerButtons.reserve(table.columns.size());
        for (size_t c = 0; c < table.columns.size(); ++c) {
            const auto& col = table.columns[c];
            const float cw = state.resolvedColWidths[c];
            auto btnEnt = w.entity().set(flecs::Parent{state.headerRow})
                .set<Component::Transform2D>({.position = {colX, 0.f}, .positionZ = 1u})
                .add<Component::Transform2DGpu>();
            state.headerButtons.push_back(btnEnt);

            Component::UIStateStyle st = hdrStyle;
            st.idle.cornerRadius = 3.f;
            st.hover.cornerRadius = 3.f;
            st.pressed.cornerRadius = 3.f;
            st.selected.cornerRadius = 3.f;

            const bool isSorted = (static_cast<int32_t>(c) == table.sortColumn);
            Component::UIButton btn{};
            btn.size = {std::max(1.f, cw - 2.f), table.headerHeight};
            btn.text = col.title;
            btn.align = col.align;
            btn.fontSize = 14.f;
            btn.enabled = col.sortable;
            btn.selected = isSorted;
            btn.useStyle = true;
            btn.customStyle = true;
            btn.style = st;
            if (isSorted) {
                btn.iconKind = table.sortAscending ? UI::ShapeKind::SortAsc : UI::ShapeKind::SortDesc;
                btn.iconSize = {14.f, 14.f};
                btn.iconColor = th ? th->accent : glm::vec4(0.22f, 0.74f, 0.96f, 1.f);
            }
            const int32_t colIdx = static_cast<int32_t>(c);
            btn.onClicked = [e, colIdx](flecs::entity) {
                if (!e.is_alive()) return;
                if (auto* tbl = e.try_get_mut<Component::UITable>()) {
                    if (tbl->sortColumn == colIdx) {
                        tbl->sortAscending = !tbl->sortAscending;
                    } else {
                        tbl->sortColumn = colIdx;
                        tbl->sortAscending = true;
                    }
                    if (tbl->onSortRequested) tbl->onSortRequested(e, tbl->sortColumn, tbl->sortAscending);
                }
            };
            btnEnt.set<Component::UIButton>(btn);
            colX += cw;
        }

        // Virtualized body UIScrollList
        std::vector<float> colWidthsCopy = state.resolvedColWidths;
        Component::UIScrollList bodyList{};
        bodyList.size = {innerW, bodyH};
        bodyList.itemCount = table.rowCount;
        bodyList.itemHeight = table.rowHeight;
        bodyList.spacing = 0.f;
        bodyList.padding = 0.f;
        bodyList.virtualized = true;
        bodyList.overscan = 3u;
        bodyList.createItem = [e, colWidthsCopy, quad, rowPipe](flecs::entity rowSlot, uint32_t rowIdx, glm::vec2 rowSize) {
            if (!e.is_alive()) return;
            const auto* tbl = e.try_get<Component::UITable>();
            if (!tbl) return;
            flecs::world rw = rowSlot.world();

            const bool isSel = (static_cast<int32_t>(rowIdx) == tbl->selectedRow);
            const glm::vec4 initCol = isSel ? tbl->selectedRowColor
                : ((rowIdx % 2u == 0u) ? tbl->evenRowColor : tbl->oddRowColor);

            flecs::entity bgMesh;
            if (quad.id() != 0 && rowPipe.id() != 0) {
                auto bgT = rw.entity().set(flecs::Parent{rowSlot})
                    .set<Component::Transform2D>({.positionZ = 0u, .scale = rowSize})
                    .add<Component::Transform2DGpu>();
                bgMesh = rw.entity().set(flecs::Parent{bgT})
                    .set(Component::Mesh2D{.mesh = quad, .pipeline = rowPipe, .color = initCol});
            }

            flecs::entity rowHit;
            if (tbl->selectable) {
                rowHit = rw.entity().set(flecs::Parent{rowSlot})
                    .set<Component::ClickBox2D>({.size = rowSize, .enabled = true, .blockPointer = false, .passThroughHover = true});
            }

            rowSlot.set<Component::UITableRowTag>({e, rowIdx, bgMesh, rowHit, initCol});

            float cx = 0.f;
            for (size_t c = 0; c < tbl->columns.size() && c < colWidthsCopy.size(); ++c) {
                const float cw = colWidthsCopy[c];
                auto cellSlot = rw.entity().set(flecs::Parent{rowSlot})
                    .set<Component::Transform2D>({.position = {cx, 0.f}, .positionZ = 2u})
                    .add<Component::Transform2DGpu>()
                    .set<Component::UIRect>({{cw, rowSize.y}});
                if (tbl->columns[c].createCell) {
                    tbl->columns[c].createCell(cellSlot, rowIdx, {cw, rowSize.y});
                }
                cx += cw;
            }
        };

        state.bodyList = w.entity().set(flecs::Parent{e})
            .set<Component::Transform2D>({.position = {pad, pad + table.headerHeight + 2.f}, .positionZ = 2u})
            .add<Component::Transform2DGpu>()
            .set<Component::UIScrollList>(bodyList);

        e.set<Component::UIRect>({table.size});
    }
} // namespace UITableDetail

struct UITable {
    explicit UITable(flecs::world& world) {
        world.component<Component::UITable>();
        world.component<Component::UITableState>();
        world.component<Component::UITableRowTag>();
        world.import<ClickBox2D>();

        world.observer<const Component::UITable>()
            .with<Component::Transform2D>().filter()
            .event(flecs::OnSet)
            .each([](flecs::entity e, const Component::UITable& table) {
                Component::UITableState state;
                if (auto* prev = e.try_get_mut<Component::UITableState>()) {
                    UITableDetail::destroyParts(*prev);
                }
                UITableDetail::buildParts(e, table, state);
                e.set<Component::UITableState>(state);
            });

        world.observer<const Component::Transform2D>()
            .with<Component::UITable>().filter()
            .without<Component::UITableState>()
            .event(flecs::OnAdd)
            .each([](flecs::entity e, const Component::Transform2D&) {
                if (const auto* table = e.try_get<Component::UITable>()) {
                    Component::UITableState state;
                    UITableDetail::buildParts(e, *table, state);
                    e.set<Component::UITableState>(state);
                }
            });

        world.observer<const Component::UITable>()
            .event(flecs::OnRemove)
            .each([](flecs::entity e, const Component::UITable&) {
                if (auto* state = e.try_get_mut<Component::UITableState>()) {
                    UITableDetail::destroyParts(*state);
                }
                e.remove<Component::UITableState>();
            });

        // Update header sort indicators without full table rebuild
        world.system<const Component::UITable, Component::UITableState>("UITable header sync")
            .each([](flecs::entity e, const Component::UITable& table, Component::UITableState& state) {
                if (table.sortColumn != state.appliedSortColumn || table.sortAscending != state.appliedSortAsc) {
                    state.appliedSortColumn = table.sortColumn;
                    state.appliedSortAsc = table.sortAscending;
                    const auto* th = UI::Style::tryGetTheme(e.world());
                    for (size_t c = 0; c < state.headerButtons.size(); ++c) {
                        flecs::entity b = state.headerButtons[c];
                        if (b.id() == 0 || !b.is_alive()) continue;
                        if (const auto* prev = b.try_get<Component::UIButton>()) {
                            auto updated = *prev;
                            const bool isSorted = (static_cast<int32_t>(c) == table.sortColumn);
                            updated.selected = isSorted;
                            updated.iconKind = isSorted
                                ? (table.sortAscending ? UI::ShapeKind::SortAsc : UI::ShapeKind::SortDesc)
                                : 0u;
                            updated.iconColor = th ? th->accent : glm::vec4(0.22f, 0.74f, 0.96f, 1.f);
                            b.set<Component::UIButton>(updated);
                        }
                    }
                }
            });

        // Row selection, double-click & alternating hover/selected tint
        world.system<Component::UITableRowTag>("UITable row interaction")
            .each([](flecs::entity, Component::UITableRowTag& tag) {
                if (tag.tableEntity.id() == 0 || !tag.tableEntity.is_alive()) return;
                auto* tbl = tag.tableEntity.try_get_mut<Component::UITable>();
                if (!tbl) return;

                bool hovered = false;
                if (tag.hit.id() != 0 && tag.hit.is_alive()) {
                    const auto* hb = tag.hit.try_get<Component::ClickBox2D>();
                    hovered = hb && hb->hovered;

                    // Also detect click when cursor is inside row (passThroughHover ClickBox2D doesn't steal topHit from cells,
                    // so check left press + hovered for row selection!)
                    const auto* input = tag.tableEntity.world().try_get<Component::InputState>();
                    const bool clicked = tag.hit.has<Component::ClickBox2DClicked>() ||
                        (hovered && input && input->wasMouseButtonPressedThisFrame(MouseButton::mouseLeft));
                    if (clicked && tbl->selectable) {
                        const int32_t idx = static_cast<int32_t>(tag.rowIndex);
                        if (tbl->selectedRow != idx) {
                            tbl->selectedRow = idx;
                            if (tbl->onRowSelected) tbl->onRowSelected(tag.tableEntity, idx);
                        }
                    }
                    if (tag.hit.has<Component::ClickBox2DDoubleClicked>() && tbl->onRowDoubleClicked) {
                        tbl->onRowDoubleClicked(tag.tableEntity, static_cast<int32_t>(tag.rowIndex));
                    }
                }

                if (tag.bgMesh.id() != 0 && tag.bgMesh.is_alive()) {
                    const bool isSel = (static_cast<int32_t>(tag.rowIndex) == tbl->selectedRow);
                    const glm::vec4 targetCol = isSel ? tbl->selectedRowColor
                        : hovered ? tbl->hoverRowColor
                        : ((tag.rowIndex % 2u == 0u) ? tbl->evenRowColor : tbl->oddRowColor);
                    if (targetCol != tag.appliedColor) {
                        tag.appliedColor = targetCol;
                        auto m = tag.bgMesh.get<Component::Mesh2D>();
                        m.color = targetCol;
                        tag.bgMesh.set<Component::Mesh2D>(m);
                    }
                }
            });
    }
};

} // namespace Module
} // namespace Lu
