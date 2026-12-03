#pragma once

#include "Global.hpp"
#include "flecs.h"
#include "UITheme.hpp"
#include "component/Text2D.hpp"
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace Lu {
namespace Component {

struct UITableColumn {
    std::string title;
    float width{120.f};         // fixed px (or minimum width when flexWeight > 0)
    float flexWeight{0.f};      // > 0 absorbs leftover table width proportionally
    bool sortable{true};
    Lu::TextAlign align{Lu::TextAlign::Left};
    std::function<void(flecs::entity slot, uint32_t rowIndex, glm::vec2 cellSize)> createCell{};
};

// Virtualized sortable multi-column data grid composing a UIPanel backdrop,
// clickable sortable header row with SDF sort chevrons, and a virtualized UIScrollList body.
struct UITable {
    glm::vec2 size{640.f, 360.f};
    float headerHeight{36.f};
    float rowHeight{36.f};
    uint32_t rowCount{0u};
    bool selectable{true};
    int32_t selectedRow{-1};

    std::vector<UITableColumn> columns{};
    int32_t sortColumn{-1};
    bool sortAscending{true};

    bool useThemePanel{true};
    glm::vec4 evenRowColor{0.07f, 0.10f, 0.15f, 0.85f};
    glm::vec4 oddRowColor{0.05f, 0.08f, 0.12f, 0.85f};
    glm::vec4 hoverRowColor{0.14f, 0.22f, 0.34f, 0.95f};
    glm::vec4 selectedRowColor{0.16f, 0.36f, 0.54f, 1.0f};

    std::function<void(flecs::entity table, int32_t colIndex, bool ascending)> onSortRequested{};
    std::function<void(flecs::entity table, int32_t rowIndex)> onRowSelected{};
    std::function<void(flecs::entity table, int32_t rowIndex)> onRowDoubleClicked{};
};

struct UITableRowTag {
    flecs::entity tableEntity;
    uint32_t rowIndex{0u};
    flecs::entity bgMesh;
    flecs::entity hit;
    glm::vec4 appliedColor{0.f};
};

struct UITableState {
    flecs::entity backgroundPanel;
    flecs::entity headerRow;
    std::vector<flecs::entity> headerButtons;
    flecs::entity bodyList;
    std::vector<float> resolvedColWidths;
    int32_t appliedSortColumn{-1};
    bool appliedSortAsc{true};
};

} // namespace Component
} // namespace Lu
