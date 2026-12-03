#pragma once

#include "component/Transform2D.hpp"
#include "component/Clip2D.hpp"
#include "UITheme.hpp"
#include <algorithm>
#include <cstdint>
#include <functional>
#include <unordered_map>
#include <utility>
#include <vector>

namespace Lu {
namespace Component {

enum class UIMatrixMode : uint8_t {
    Flow = 0,       // compacts on addItem / removeItem
    FixedSlots      // fixed rows x columns grid; removing an item leaves an empty drop-ready slot
};

// Vertically scrollable generic grid container supporting Flow mode, FixedSlots mode (WoW bags),
// multi-cell item spans (PoE/Diablo Tetris stash), virtualization (576-cell quad stash tabs),
// hierarchical Clip2D(Intersect), top-most wheel routing, and drag edge auto-scrolling.
struct UIScrollMatrix {
    glm::vec2 size{260.f, 320.f};   // viewport in pixels (local to the matrix's Transform2D)
    uint32_t columns{4};            // elements per row
    uint32_t itemCount{0};          // element count in Flow mode (or total cells if fixedRows == 0)
    glm::vec2 itemSize{52.f, 52.f}; // size of one 1x1 cell
    glm::vec2 spacing{6.f, 6.f};    // x: between columns, y: between rows
    float padding{6.f};             // space between the border and the elements
    bool enabled{true};

    float scroll{0.f};
    float wheelSpeed{48.f};
    float scrollSmoothTime{0.18f};

    // Optional visuals (auto-resolved from UITheme when unset).
    flecs::entity mesh;
    flecs::entity meshPipeline;
    glm::vec4 backgroundColor{0.f, 0.f, 0.f, 0.f};
    glm::vec4 backgroundBorder{0.f, 0.f, 0.f, 0.f};
    glm::vec4 backgroundParams{0.f, 0.f, 0.f, 0.f};

    bool scrollbar{true};
    float scrollbarWidth{8.f};
    float minThumbHeight{24.f};
    glm::vec4 trackColor{1.f, 1.f, 1.f, 0.08f};
    glm::vec4 thumbColor{0.55f, 0.65f, 0.8f, 1.f};
    glm::vec4 thumbHoverColor{0.70f, 0.80f, 0.95f, 1.f};
    glm::vec4 thumbActiveColor{0.85f, 0.92f, 1.f, 1.f};
    glm::vec4 trackParams{0.f, 0.f, 0.f, 0.f};
    glm::vec4 thumbParams{0.f, 0.f, 0.f, 0.f};

    using ItemCallback = std::function<void(flecs::entity slot, uint32_t i, uint32_t j, glm::vec2 itemSize)>;

    // ---- Extended AAA UIScrollMatrix features ----
    UIMatrixMode mode{UIMatrixMode::Flow};
    uint32_t fixedRows{0u};         // > 0 in FixedSlots mode defines explicit row count
    ItemCallback createEmptySlot{}; // called for empty cells in FixedSlots mode
    bool virtualized{false};
    uint32_t overscanRows{1u};
    float edgeAutoScrollMargin{24.f};
    float edgeAutoScrollSpeed{280.f};

    // Multi-cell item span placement (e.g. 2x4 greatsword, 2x2 helmet)
    struct Placement {
        uint32_t row{0u};
        uint32_t col{0u};
        glm::uvec2 span{1u, 1u};    // {spanCols, spanRows}
        ItemCallback create{};
    };
    std::vector<Placement> placements{};

    ItemCallback createItem{};
    std::vector<ItemCallback> items{};

    uint32_t columnCount() const { return std::max<uint32_t>(columns, 1u); }

    uint32_t elementCount() const {
        if (mode == UIMatrixMode::FixedSlots && fixedRows > 0u) {
            return fixedRows * columnCount();
        }
        return items.empty() ? itemCount : static_cast<uint32_t>(items.size());
    }

    uint32_t rowCount() const {
        const uint32_t c = columnCount();
        uint32_t rows = (mode == UIMatrixMode::FixedSlots && fixedRows > 0u)
            ? fixedRows : ((elementCount() + c - 1u) / c);
        for (const auto& p : placements) {
            rows = std::max(rows, p.row + std::max(1u, p.span.y));
        }
        return rows;
    }

    uint32_t flatIndex(uint32_t i, uint32_t j) const { return i * columnCount() + std::min(j, columnCount() - 1u); }
    std::pair<uint32_t, uint32_t> cellOf(uint32_t flat) const { return {flat / columnCount(), flat % columnCount()}; }

    glm::vec2 spanPixelSize(glm::uvec2 span) const {
        const uint32_t sx = std::max(1u, span.x);
        const uint32_t sy = std::max(1u, span.y);
        return {
            static_cast<float>(sx) * itemSize.x + static_cast<float>(sx - 1u) * spacing.x,
            static_cast<float>(sy) * itemSize.y + static_cast<float>(sy - 1u) * spacing.y
        };
    }

    bool canPlace(uint32_t row, uint32_t col, glm::uvec2 span, int32_t ignorePlacementIdx = -1) const {
        const uint32_t sx = std::max(1u, span.x);
        const uint32_t sy = std::max(1u, span.y);
        const uint32_t cols = columnCount();
        const uint32_t rows = rowCount();
        if (col + sx > cols) return false;
        if (mode == UIMatrixMode::FixedSlots && fixedRows > 0u && row + sy > fixedRows) return false;
        (void)rows;

        for (size_t idx = 0; idx < placements.size(); ++idx) {
            if (static_cast<int32_t>(idx) == ignorePlacementIdx) continue;
            const auto& p = placements[idx];
            const uint32_t psx = std::max(1u, p.span.x);
            const uint32_t psy = std::max(1u, p.span.y);
            const bool overlapX = (col < p.col + psx) && (p.col < col + sx);
            const bool overlapY = (row < p.row + psy) && (p.row < row + sy);
            if (overlapX && overlapY) return false;
        }
        // Check single-cell items occupancy in FixedSlots mode
        if (mode == UIMatrixMode::FixedSlots && !items.empty()) {
            for (uint32_t r = row; r < row + sy; ++r) {
                for (uint32_t c = col; c < col + sx; ++c) {
                    const uint32_t flat = r * cols + c;
                    if (flat < items.size() && items[flat]) return false;
                }
            }
        }
        return true;
    }

    bool placeItem(uint32_t row, uint32_t col, glm::uvec2 span, ItemCallback create) {
        if (!canPlace(row, col, span)) return false;
        placements.push_back(Placement{row, col, glm::max(span, glm::uvec2(1u)), std::move(create)});
        return true;
    }

    bool clearCell(uint32_t row, uint32_t col) {
        bool removed = false;
        if (col < columnCount()) {
            const uint32_t flat = flatIndex(row, col);
            if (flat < items.size() && items[flat]) {
                items[flat] = nullptr;
                removed = true;
            }
        }
        for (auto it = placements.begin(); it != placements.end();) {
            const uint32_t psx = std::max(1u, it->span.x);
            const uint32_t psy = std::max(1u, it->span.y);
            if (row >= it->row && row < it->row + psy && col >= it->col && col < it->col + psx) {
                it = placements.erase(it);
                removed = true;
            } else {
                ++it;
            }
        }
        return removed;
    }

    UIScrollMatrix& addItem(uint32_t i, uint32_t j, ItemCallback describe) {
        const uint32_t flat = flatIndex(i, j);
        if (mode == UIMatrixMode::FixedSlots) {
            const uint32_t minSize = std::max(elementCount(), flat + 1u);
            if (items.size() < minSize) items.resize(minSize);
            items[flat] = std::move(describe);
            itemCount = std::max(itemCount, static_cast<uint32_t>(items.size()));
            return *this;
        }
        if (items.empty() && itemCount != 0) items.resize(itemCount);
        const auto insertAt = items.begin() + std::min<size_t>(flat, items.size());
        items.insert(insertAt, std::move(describe));
        itemCount = static_cast<uint32_t>(items.size());
        return *this;
    }

    UIScrollMatrix& removeItem(uint32_t i, uint32_t j) {
        if (j >= columnCount()) return *this;
        if (mode == UIMatrixMode::FixedSlots) {
            clearCell(i, j);
            return *this;
        }
        const uint32_t count = elementCount();
        const uint32_t flat = flatIndex(i, j);
        if (flat >= count) return *this;
        if (items.empty()) items.resize(count);
        items.erase(items.begin() + flat);
        itemCount = static_cast<uint32_t>(items.size());
        return *this;
    }

    std::function<void(flecs::entity matrix, float scroll)> onScroll{};

    float contentWidth() const {
        const float m = static_cast<float>(columnCount());
        return 2.f * padding + m * itemSize.x + (m - 1.f) * spacing.x;
    }
    float contentHeight() const {
        const uint32_t rows = rowCount();
        const float n = static_cast<float>(rows);
        return 2.f * padding + (rows ? n * itemSize.y + (n - 1.f) * spacing.y : 0.f);
    }
    float maxScroll() const { return std::max(0.f, contentHeight() - size.y); }
};

struct UIScrollMatrixState {
    flecs::entity backgroundTransform;
    flecs::entity backgroundMesh;
    flecs::entity scrollHit;
    flecs::entity viewport;
    flecs::entity content;
    flecs::entity trackTransform;
    flecs::entity thumb;
    flecs::entity thumbHit;
    flecs::entity thumbMesh;

    std::unordered_map<uint32_t, flecs::entity> activeCells;
    std::unordered_map<uint32_t, flecs::entity> activePlacements;
    float thumbHeight{0.f};
    float appliedScroll{0.f};
    glm::vec4 appliedThumbColor{0.f};
    Clip2D appliedClip{};
    bool dragging{false};
    uint32_t lastFirstRow{UINT32_MAX};
    uint32_t lastLastRow{0u};
};

} // namespace Component
} // namespace Lu
