#pragma once

#include "Global.hpp"
#include "UITheme.hpp"
#include "component/Text2D.hpp"
#include "flecs.h"
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace Lu {
namespace Component {

struct UITableColumnDef {
    std::string title{};
    float width{120.f};                  // fixed width if flexWeight == 0, or base width
    float minWidth{56.f};
    float flexWeight{0.f};               // > 0 absorbs remaining table width proportionally
    bool sortable{true};
    Lu::TextAlign align{Lu::TextAlign::Left};

    // Either provide generic createCell OR lightweight getCellText (or both; createCell takes priority).
    std::function<void(flecs::entity cellSlot, uint32_t rowIndex, glm::vec2 cellSize)> createCell{};
    std::function<std::string(uint32_t rowIndex)> getCellText{};
    std::function<glm::vec4(uint32_t rowIndex)> getCellColor{}; // optional text color per row (alpha 0 = theme primary)
};

// Sortable, virtualized AAA data table (supports 10,000-50,000+ rows at O(visible) GPU cost).
// Composes a sticky sortable header bar + virtualized UIScrollList + optional summary footer.
struct UITable {
    glm::vec2 size{680.f, 380.f};
    float headerHeight{32.f};
    float rowHeight{30.f};
    float footerHeight{0.f};             // > 0 enables summary footer strip
    float cellPaddingX{10.f};
    bool showAlternatingRows{true};
    bool selectable{true};
    bool enabled{true};

    std::vector<UITableColumnDef> columns{};
    uint32_t rowCount{0u};
    int32_t sortColumn{-1};              // -1 = unsorted
    bool sortAscending{true};
    int32_t selectedRow{-1};             // -1 = none
    uint32_t dataVersion{0u};            // bump after sorting/filtering/updating data to refresh visible rows

    std::string footerText{};
    std::function<void(flecs::entity footerSlot, glm::vec2 footerSize)> createFooter{};

    std::function<void(flecs::entity table, uint32_t colIndex, bool ascending)> onSortRequested{};
    std::function<void(flecs::entity table, uint32_t rowIndex)> onRowSelected{};
    std::function<void(flecs::entity table, uint32_t rowIndex)> onRowDoubleClicked{};
};

struct UITableState {
    flecs::entity bgT{};
    flecs::entity bgM{};
    flecs::entity headerT{};
    flecs::entity headerM{};
    flecs::entity headerDividerT{};
    flecs::entity headerDividerM{};
    std::vector<flecs::entity> headerButtons{};

    flecs::entity bodyList{};            // virtualized UIScrollList

    flecs::entity footerT{};
    flecs::entity footerM{};
    flecs::entity footerDividerT{};
    flecs::entity footerDividerM{};
    flecs::entity footerSlot{};
    flecs::entity footerLabelT{};
    flecs::entity footerLabelLeaf{};

    std::vector<float> computedColWidths{};
    std::vector<float> computedColOffsets{};

    glm::vec2 appliedSize{0.f, 0.f};
    uint32_t appliedRowCount{0u};
    int32_t appliedSortColumn{-2};
    bool appliedSortAsc{true};
    int32_t appliedSelectedRow{-2};
    uint32_t appliedDataVersion{0u};
    uint32_t appliedThemeVersion{0u};
    std::string appliedFooterText{};
};

struct UITableDirty {};

} // namespace Component
} // namespace Lu
