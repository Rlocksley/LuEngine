#pragma once

#include "flecs.h"
#include "UITable.hpp"
#include "UIScrollList.hpp"
#include "UIButton.hpp"
#include "UIWindow.hpp"
#include "UITheme.hpp"
#include "ClickBox2D.hpp"
#include "component/Transform2D.hpp"
#include "component/Transform2DGpu.hpp"
#include "component/Mesh2D.hpp"
#include "component/Text2D.hpp"
#include <algorithm>
#include <cmath>
#include <vector>

namespace Lu {
namespace Module {

namespace UITableDetail {

    inline void destroyIfAlive(flecs::entity& e) {
        if (e.id() != 0 && e.is_alive()) e.destruct();
        e = flecs::entity{};
    }

    inline void destroyParts(Component::UITableState& s) {
        for (auto& b : s.headerButtons) destroyIfAlive(b);
        s.headerButtons.clear();
        destroyIfAlive(s.bodyList);
        destroyIfAlive(s.footerLabelLeaf);
        destroyIfAlive(s.footerLabelT);
        destroyIfAlive(s.footerSlot);
        destroyIfAlive(s.footerDividerM);
        destroyIfAlive(s.footerDividerT);
        destroyIfAlive(s.footerM);
        destroyIfAlive(s.footerT);
        destroyIfAlive(s.headerDividerM);
        destroyIfAlive(s.headerDividerT);
        destroyIfAlive(s.headerM);
        destroyIfAlive(s.headerT);
        destroyIfAlive(s.bgM);
        destroyIfAlive(s.bgT);
        s = Component::UITableState{};
    }

    inline void computeColumnLayout(const Component::UITable& t,
                                    const float totalWidth,
                                    std::vector<float>& outWidths,
                                    std::vector<float>& outOffsets) {
        const size_t n = t.columns.size();
        outWidths.assign(n, 0.f);
        outOffsets.assign(n, 0.f);
        if (n == 0u) return;

        float fixedSum = 0.f;
        float flexSum = 0.f;
        for (size_t i = 0; i < n; ++i) {
            if (t.columns[i].flexWeight > 0.f) {
                flexSum += t.columns[i].flexWeight;
            } else {
                outWidths[i] = std::max(t.columns[i].minWidth, t.columns[i].width);
                fixedSum += outWidths[i];
            }
        }

        const float remain = std::max(0.f, totalWidth - fixedSum);
        if (flexSum > 0.f) {
            for (size_t i = 0; i < n; ++i) {
                if (t.columns[i].flexWeight > 0.f) {
                    outWidths[i] = std::max(t.columns[i].minWidth, remain * (t.columns[i].flexWeight / flexSum));
                }
            }
        }

        float x = 0.f;
        for (size_t i = 0; i < n; ++i) {
            outOffsets[i] = x;
            x += outWidths[i];
        }
    }

    inline void syncHeaderIcons(const Component::UITable& t, Component::UITableState& s) {
        const size_t n = std::min(t.columns.size(), s.headerButtons.size());
        for (size_t i = 0; i < n; ++i) {
            if (!s.headerButtons[i].is_alive()) continue;
            if (auto* btn = s.headerButtons[i].try_get_mut<Component::UIButton>()) {
                const bool isSorted = (t.sortColumn == static_cast<int32_t>(i));
                btn->selected = isSorted;
                btn->iconKind = isSorted
                    ? (t.sortAscending ? UI::IconKind::SortAsc : UI::IconKind::SortDesc)
                    : UI::IconKind::None;
            }
        }
    }

    inline void populateTableRow(flecs::entity tableEntity,
                                 flecs::entity slot,
                                 const uint32_t rowIndex,
                                 const glm::vec2 rowSize) {
        if (!tableEntity.is_alive()) return;
        const auto* t = tableEntity.try_get<Component::UITable>();
        const auto* st = tableEntity.try_get<Component::UITableState>();
        if (!t || !st) return;

        flecs::world w = slot.world();
        const auto* th = UI::Style::tryGetTheme(w);
        const flecs::entity quad = UI::Style::resolveMesh(w, {});
        const flecs::entity glassPipe = UI::Style::resolveSurfacePipeline(w, {}, 0.5f);
        const flecs::entity font = UI::Style::resolveFont(w, {});
        const flecs::entity fontPipe = UI::Style::resolveFontPipeline(w, {});

        const bool isSelected = (t->selectedRow == static_cast<int32_t>(rowIndex));
        const glm::vec4 accent = th ? th->accent : UI::srgb(0.84f, 0.68f, 0.30f, 1.f);
        const glm::vec4 evenBg = th ? glm::vec4(glm::vec3(th->panel.fill) * 0.92f, 0.55f) : UI::srgb(0.08f, 0.11f, 0.16f, 0.55f);
        const glm::vec4 oddBg  = th ? glm::vec4(glm::vec3(th->panelElevated.fill) * 1.04f, 0.65f) : UI::srgb(0.11f, 0.15f, 0.22f, 0.65f);
        const glm::vec4 selBg  = glm::vec4(glm::vec3(accent), 0.28f);
        const glm::vec4 rowCol = isSelected ? selBg : ((t->showAlternatingRows && (rowIndex % 2u == 1u)) ? oddBg : evenBg);

        if (quad.id() != 0 && glassPipe.id() != 0) {
            auto bgT = w.entity().set(flecs::Parent{slot})
                .set<Component::Transform2D>({.positionZ = 0u, .scale = rowSize})
                .add<Component::Transform2DGpu>();
            w.entity().set(flecs::Parent{bgT})
                .set(Component::Mesh2D{
                    .mesh = quad, .pipeline = glassPipe, .color = rowCol,
                    .params = {3.f, isSelected ? 1.f : 0.f, 0.f, 0.f},
                    .extra = isSelected ? accent : glm::vec4(0.f)
                });
        }

        if (t->selectable && t->enabled) {
            w.entity().set(flecs::Parent{slot})
                .set<Component::Transform2D>({.positionZ = 1u})
                .set<Component::ClickBox2D>({
                    .size = rowSize, .enabled = true,
                    .blockPointer = true, .passThroughHover = false
                })
                .set<Component::UIRect>({rowSize})
                .set<Component::UIButton>({
                    .useStyle = true,
                    .variant = Component::UIButtonVariant::Ghost,
                    .size = rowSize,
                    .onClicked = [tableEntity, rowIndex](flecs::entity) {
                        if (!tableEntity.is_alive()) return;
                        if (auto* tbl = tableEntity.try_get_mut<Component::UITable>()) {
                            tbl->selectedRow = static_cast<int32_t>(rowIndex);
                            if (tbl->onRowSelected) tbl->onRowSelected(tableEntity, rowIndex);
                        }
                    },
                    .onDoubleClicked = [tableEntity, rowIndex](flecs::entity) {
                        if (!tableEntity.is_alive()) return;
                        if (auto* tbl = tableEntity.try_get_mut<Component::UITable>()) {
                            tbl->selectedRow = static_cast<int32_t>(rowIndex);
                            if (tbl->onRowDoubleClicked) tbl->onRowDoubleClicked(tableEntity, rowIndex);
                        }
                    }
                });
        }

        const size_t colCount = std::min(t->columns.size(), st->computedColWidths.size());
        const glm::vec4 defaultTextCol = th ? th->textPrimary : UI::srgb(0.94f, 0.92f, 0.86f, 1.f);

        for (size_t c = 0; c < colCount; ++c) {
            const float cw = st->computedColWidths[c];
            const float cx = st->computedColOffsets[c];
            const auto& col = t->columns[c];

            if (col.createCell) {
                auto cellSlot = w.entity().set(flecs::Parent{slot})
                    .set<Component::Transform2D>({.position = {cx, 0.f}, .positionZ = 3u})
                    .add<Component::Transform2DGpu>()
                    .set<Component::UIRect>({{cw, rowSize.y}});
                col.createCell(cellSlot, rowIndex, {cw, rowSize.y});
            } else if (col.getCellText && font.id() != 0 && fontPipe.id() != 0) {
                const std::string txt = col.getCellText(rowIndex);
                glm::vec4 colColor = defaultTextCol;
                if (col.getCellColor) {
                    const glm::vec4 custom = col.getCellColor(rowIndex);
                    if (custom.a > 0.001f) colColor = custom;
                }
                const float padX = t->cellPaddingX;
                const float textW = std::max(16.f, cw - padX * 2.f);
                float tx = cx + padX;
                if (col.align == Lu::TextAlign::Center) tx = cx + cw * 0.5f;
                else if (col.align == Lu::TextAlign::Right) tx = cx + cw - padX;

                auto textT = w.entity().set(flecs::Parent{slot})
                    .set<Component::Transform2D>({.position = {tx, (rowSize.y - 13.f) * 0.5f}, .positionZ = 3u})
                    .add<Component::Transform2DGpu>();
                w.entity().set(flecs::Parent{textT}).set(Component::Text2D{
                    .text = txt, .font = font, .pipeline = fontPipe,
                    .color = colColor, .size = 13.f, .align = col.align,
                    .maxWidth = (col.align == Lu::TextAlign::Left) ? textW : 0.f
                });
            }
        }
    }

    inline void syncLayout(const Component::UITable& t, Component::UITableState& s) {
        const float scrollbarReserve = 12.f;
        const float colTotalW = std::max(80.f, t.size.x - scrollbarReserve);
        computeColumnLayout(t, colTotalW, s.computedColWidths, s.computedColOffsets);

        if (s.bgT.is_alive()) {
            if (auto* tr = s.bgT.try_get_mut<Component::Transform2D>()) tr->scale = t.size;
        }
        if (s.headerT.is_alive()) {
            if (auto* tr = s.headerT.try_get_mut<Component::Transform2D>()) tr->scale = {t.size.x, t.headerHeight};
        }
        if (s.headerDividerT.is_alive()) {
            if (auto* tr = s.headerDividerT.try_get_mut<Component::Transform2D>()) {
                tr->position = {0.f, t.headerHeight};
                tr->scale = {t.size.x, 1.f};
            }
        }

        const size_t n = std::min(s.headerButtons.size(), s.computedColWidths.size());
        for (size_t i = 0; i < n; ++i) {
            flecs::entity hb = s.headerButtons[i];
            if (!hb.is_alive()) continue;
            const float cw = s.computedColWidths[i];
            const float cx = s.computedColOffsets[i];
            if (auto* tr = hb.try_get_mut<Component::Transform2D>()) {
                tr->position = {cx, 1.f};
            }
            if (auto* btn = hb.try_get_mut<Component::UIButton>()) {
                if (std::fabs(btn->size.x - cw) > 0.5f) {
                    btn->size = {cw, std::max(20.f, t.headerHeight - 2.f)};
                    hb.add<Component::UIButtonDirty>();
                }
            }
        }

        const float bodyY = t.headerHeight + 2.f;
        const float footH = (t.footerHeight > 0.f) ? t.footerHeight : 0.f;
        const float bodyH = std::max(40.f, t.size.y - bodyY - footH);
        if (s.bodyList.is_alive()) {
            if (auto* tr = s.bodyList.try_get_mut<Component::Transform2D>()) tr->position = {0.f, bodyY};
            if (auto* sl = s.bodyList.try_get_mut<Component::UIScrollList>()) {
                sl->size = {t.size.x, bodyH};
                sl->dataVersion++;
            }
        }

        if (footH > 0.f) {
            const float fy = bodyY + bodyH;
            if (s.footerT.is_alive()) {
                if (auto* tr = s.footerT.try_get_mut<Component::Transform2D>()) {
                    tr->position = {0.f, fy};
                    tr->scale = {t.size.x, footH};
                }
            }
            if (s.footerDividerT.is_alive()) {
                if (auto* tr = s.footerDividerT.try_get_mut<Component::Transform2D>()) {
                    tr->position = {0.f, fy};
                    tr->scale = {t.size.x, 1.f};
                }
            }
            if (s.footerSlot.is_alive()) {
                if (auto* tr = s.footerSlot.try_get_mut<Component::Transform2D>()) tr->position = {8.f, fy};
                s.footerSlot.set<Component::UIRect>({{std::max(20.f, t.size.x - 16.f), footH}});
            }
        }
    }

    inline void buildParts(flecs::entity e, const Component::UITable& t) {
        if (auto* prev = e.try_get_mut<Component::UITableState>()) {
            destroyParts(*prev);
        }

        flecs::world w = e.world();
        const auto* th = UI::Style::tryGetTheme(w);
        const flecs::entity quad = UI::Style::resolveMesh(w, {});
        const flecs::entity glassPipe = UI::Style::resolveSurfacePipeline(w, {}, 0.5f);
        const flecs::entity font = UI::Style::resolveFont(w, {});
        const flecs::entity fontPipe = UI::Style::resolveFontPipeline(w, {});

        Component::UITableState s{};
        s.appliedSize = t.size;
        s.appliedRowCount = t.rowCount;
        s.appliedSortColumn = t.sortColumn;
        s.appliedSortAsc = t.sortAscending;
        s.appliedSelectedRow = t.selectedRow;
        s.appliedDataVersion = t.dataVersion;
        s.appliedThemeVersion = th ? th->version : 0u;
        s.appliedFooterText = t.footerText;

        const float scrollbarReserve = 12.f;
        computeColumnLayout(t, std::max(80.f, t.size.x - scrollbarReserve), s.computedColWidths, s.computedColOffsets);

        // Recessed background well
        if (quad.id() != 0 && glassPipe.id() != 0) {
            Component::UISurface well = th ? th->slot.idle : Component::UISurface{};
            well.cornerRadius = 6.f;
            well.gradient = -0.06f;
            well.fill.a = 0.85f;
            s.bgT = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.positionZ = 0u, .scale = t.size})
                .add<Component::Transform2DGpu>();
            s.bgM = w.entity().set(flecs::Parent{s.bgT})
                .set(Component::Mesh2D{
                    .mesh = quad, .pipeline = glassPipe, .color = well.fill,
                    .params = UI::Style::encodeSurfaceParams(well), .extra = well.border
                });

            // Sticky header strip
            const glm::vec4 accent = th ? th->accent : UI::srgb(0.84f, 0.68f, 0.30f, 1.f);
            s.headerT = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.positionZ = 2u, .scale = {t.size.x, t.headerHeight}})
                .add<Component::Transform2DGpu>();
            s.headerM = w.entity().set(flecs::Parent{s.headerT})
                .set(Component::Mesh2D{
                    .mesh = quad, .pipeline = glassPipe,
                    .color = th ? glm::vec4(glm::vec3(th->panelElevated.fill), 0.92f) : UI::srgb(0.11f, 0.16f, 0.25f, 0.92f),
                    .params = {4.f, 0.f, 0.f, static_cast<float>(UI::ShapeKind::TopRoundRect) * 4.f}
                });

            s.headerDividerT = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.position = {0.f, t.headerHeight}, .positionZ = 3u, .scale = {t.size.x, 1.f}})
                .add<Component::Transform2DGpu>();
            s.headerDividerM = w.entity().set(flecs::Parent{s.headerDividerT})
                .set(Component::Mesh2D{.mesh = quad, .pipeline = glassPipe, .color = glm::vec4(glm::vec3(accent), 0.55f)});
        }

        // Column header buttons
        s.headerButtons.reserve(t.columns.size());
        for (size_t c = 0; c < t.columns.size(); ++c) {
            const auto& col = t.columns[c];
            const float cw = s.computedColWidths[c];
            const float cx = s.computedColOffsets[c];
            const bool isSorted = (t.sortColumn == static_cast<int32_t>(c));
            const uint8_t sortIcon = isSorted
                ? (t.sortAscending ? UI::IconKind::SortAsc : UI::IconKind::SortDesc)
                : UI::IconKind::None;

            auto hBtn = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.position = {cx, 1.f}, .positionZ = 4u})
                .add<Component::Transform2DGpu>()
                .set(Component::UIButton{
                    .text = col.title,
                    .fontSize = 13.f,
                    .align = col.align,
                    .useStyle = true,
                    .variant = Component::UIButtonVariant::Ghost,
                    .iconKind = sortIcon,
                    .iconSize = {12.f, 12.f},
                    .selected = isSorted,
                    .enabled = t.enabled && col.sortable,
                    .size = {cw, std::max(20.f, t.headerHeight - 2.f)},
                    .onClicked = [e, c](flecs::entity) {
                        if (!e.is_alive()) return;
                        if (auto* tbl = e.try_get_mut<Component::UITable>()) {
                            if (tbl->sortColumn == static_cast<int32_t>(c)) {
                                tbl->sortAscending = !tbl->sortAscending;
                            } else {
                                tbl->sortColumn = static_cast<int32_t>(c);
                                tbl->sortAscending = true;
                            }
                            if (tbl->onSortRequested) {
                                tbl->onSortRequested(e, static_cast<uint32_t>(c), tbl->sortAscending);
                            }
                        }
                    }
                });
            s.headerButtons.push_back(hBtn);
        }

        // Virtualized body UIScrollList
        const float bodyY = t.headerHeight + 2.f;
        const float footH = (t.footerHeight > 0.f) ? t.footerHeight : 0.f;
        const float bodyH = std::max(40.f, t.size.y - bodyY - footH);

        s.bodyList = w.entity().set(flecs::Parent{e})
            .set<Component::Transform2D>({.position = {0.f, bodyY}, .positionZ = 2u})
            .add<Component::Transform2DGpu>()
            .set(Component::UIScrollList{
                .size = {t.size.x, bodyH},
                .itemCount = t.rowCount,
                .itemHeight = t.rowHeight,
                .spacing = 2.f,
                .padding = 2.f,
                .autoMeasureRows = false,
                .enabled = t.enabled,
                .wheelSpeed = t.rowHeight * 2.5f,
                .scrollSmoothTime = 0.08f,
                .scrollbar = true,
                .scrollbarWidth = 8.f,
                .createItem = [e](flecs::entity slot, uint32_t rowIdx, glm::vec2 rowSz) {
                    populateTableRow(e, slot, rowIdx, rowSz);
                },
                .virtualized = true,
                .overscan = 3u,
                .dataVersion = t.dataVersion
            });

        // Optional summary footer
        if (footH > 0.f) {
            const float fy = bodyY + bodyH;
            if (quad.id() != 0 && glassPipe.id() != 0) {
                s.footerT = w.entity().set(flecs::Parent{e})
                    .set<Component::Transform2D>({.position = {0.f, fy}, .positionZ = 3u, .scale = {t.size.x, footH}})
                    .add<Component::Transform2DGpu>();
                s.footerM = w.entity().set(flecs::Parent{s.footerT})
                    .set(Component::Mesh2D{
                        .mesh = quad, .pipeline = glassPipe,
                        .color = th ? glm::vec4(glm::vec3(th->panelElevated.fill), 0.90f) : UI::srgb(0.10f, 0.14f, 0.22f, 0.90f)
                    });
                s.footerDividerT = w.entity().set(flecs::Parent{e})
                    .set<Component::Transform2D>({.position = {0.f, fy}, .positionZ = 4u, .scale = {t.size.x, 1.f}})
                    .add<Component::Transform2DGpu>();
                s.footerDividerM = w.entity().set(flecs::Parent{s.footerDividerT})
                    .set(Component::Mesh2D{
                        .mesh = quad, .pipeline = glassPipe,
                        .color = th ? glm::vec4(glm::vec3(th->panel.border), 0.65f) : UI::srgb(0.30f, 0.38f, 0.48f, 0.65f)
                    });
            }
            s.footerSlot = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.position = {8.f, fy}, .positionZ = 5u})
                .add<Component::Transform2DGpu>()
                .set<Component::UIRect>({{std::max(20.f, t.size.x - 16.f), footH}});

            if (t.createFooter) {
                t.createFooter(s.footerSlot, {std::max(20.f, t.size.x - 16.f), footH});
            } else if (font.id() != 0 && fontPipe.id() != 0) {
                s.footerLabelT = w.entity().set(flecs::Parent{s.footerSlot})
                    .set<Component::Transform2D>({.position = {4.f, (footH - 12.f) * 0.5f}, .positionZ = 1u})
                    .add<Component::Transform2DGpu>();
                s.footerLabelLeaf = w.entity().set(flecs::Parent{s.footerLabelT})
                    .set(Component::Text2D{
                        .text = t.footerText, .font = font, .pipeline = fontPipe,
                        .color = th ? th->textMuted : UI::srgb(0.68f, 0.64f, 0.56f, 1.f),
                        .size = 12.f, .align = Lu::TextAlign::Left
                    });
            }
        }

        e.set<Component::UITableState>(std::move(s));
        e.set<Component::UIRect>({t.size});
    }

} // namespace UITableDetail

struct UITable {
    explicit UITable(flecs::world& world) {
        world.component<Component::UITable>();
        world.component<Component::UITableState>();
        world.component<Component::UITableDirty>();
        world.import<ClickBox2D>();

        world.observer<const Component::UITable>()
            .with<Component::Transform2D>().filter()
            .event(flecs::OnSet)
            .each([](flecs::entity e, const Component::UITable&) {
                if (!e.has<Component::UITableState>()) {
                    e.add<Component::UITableDirty>();
                }
            });

        world.observer()
            .with<Component::UITable>().filter()
            .with<Component::Transform2D>()
            .event(flecs::OnAdd)
            .each([](flecs::entity e) {
                e.add<Component::UITableDirty>();
            });

        world.system<const Component::UITable, const Component::Transform2D>("Build UITable")
            .with<Component::UITableDirty>()
            .kind(flecs::PreUpdate)
            .immediate()
            .run([](flecs::iter& it) {
                struct Pending {
                    flecs::entity e;
                    Component::UITable tbl;
                };
                std::vector<Pending> batch;
                while (it.next()) {
                    auto tbls = it.field<const Component::UITable>(0);
                    for (auto i : it) {
                        batch.push_back({it.entity(i), tbls[i]});
                    }
                }
                for (auto& item : batch) {
                    if (!item.e.is_alive() || !item.e.has<Component::UITable>() || !item.e.has<Component::Transform2D>()) {
                        continue;
                    }
                    UITableDetail::buildParts(item.e, item.tbl);
                    item.e.remove<Component::UITableDirty>();
                }
            });

        world.observer<const Component::Transform2D, const Component::UITable>()
            .event(flecs::OnRemove)
            .each([](flecs::entity e, const Component::Transform2D&, const Component::UITable&) {
                if (auto* state = e.try_get_mut<Component::UITableState>()) {
                    UITableDetail::destroyParts(*state);
                }
                e.remove<Component::UITableState>();
                e.remove<Component::UITableDirty>();
            });

        world.system<Component::UITable, Component::UITableState>("UITable update")
            .each([](flecs::iter& it, size_t row, Component::UITable& t, Component::UITableState& s) {
                flecs::entity e = it.entity(row);
                flecs::world w = e.world();
                const auto* th = UI::Style::tryGetTheme(w);

                // UIFillParent live resize
                if (const auto* fill = e.try_get<Component::UIFillParent>()) {
                    if (flecs::entity p = e.parent(); p.is_valid()) {
                        if (const auto* pr = p.try_get<Component::UIRect>()) {
                            const glm::vec2 target = glm::max(pr->size - fill->inset * 2.f, glm::vec2(180.f, 100.f));
                            if (target != t.size) t.size = target;
                        }
                    }
                }

                if (t.size != s.appliedSize) {
                    s.appliedSize = t.size;
                    UITableDetail::syncLayout(t, s);
                    e.set<Component::UIRect>({t.size});
                }

                // Sync sort header chevrons
                if (t.sortColumn != s.appliedSortColumn || t.sortAscending != s.appliedSortAsc) {
                    s.appliedSortColumn = t.sortColumn;
                    s.appliedSortAsc = t.sortAscending;
                    UITableDetail::syncHeaderIcons(t, s);
                }

                // Sync row count / dataVersion / selection / theme to virtualized UIScrollList
                const bool themeChanged = (th && th->version != s.appliedThemeVersion);
                if (themeChanged) {
                    s.appliedThemeVersion = th->version;
                    if (s.headerDividerM.is_alive()) {
                        if (const auto* m = s.headerDividerM.try_get<Component::Mesh2D>()) {
                            auto nextM = *m;
                            nextM.color = glm::vec4(glm::vec3(th->accent), 0.55f);
                            s.headerDividerM.set<Component::Mesh2D>(nextM);
                        }
                    }
                }

                if (t.rowCount != s.appliedRowCount ||
                    t.dataVersion != s.appliedDataVersion ||
                    t.selectedRow != s.appliedSelectedRow ||
                    themeChanged) {
                    s.appliedRowCount = t.rowCount;
                    s.appliedDataVersion = t.dataVersion;
                    s.appliedSelectedRow = t.selectedRow;
                    if (s.bodyList.is_alive()) {
                        if (auto* sl = s.bodyList.try_get_mut<Component::UIScrollList>()) {
                            sl->itemCount = t.rowCount;
                            sl->dataVersion++;
                        }
                    }
                }

                if (t.footerText != s.appliedFooterText && s.footerLabelLeaf.is_alive()) {
                    s.appliedFooterText = t.footerText;
                    if (const auto* txt = s.footerLabelLeaf.try_get<Component::Text2D>()) {
                        auto nextTxt = *txt;
                        nextTxt.text = t.footerText;
                        s.footerLabelLeaf.set<Component::Text2D>(nextTxt);
                    }
                }
            });
    }
};

} // namespace Module
} // namespace Lu
