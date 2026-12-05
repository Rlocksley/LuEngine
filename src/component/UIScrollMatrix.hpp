#pragma once

#include "component/Transform2D.hpp"
#include "component/Clip2D.hpp"
#include <algorithm>
#include <cstdint>
#include <functional>
#include <utility>
#include <vector>

namespace Lu {
    namespace Component {

        // Matrix layout mode:
        //   Flow       - compact row-major list (inserting/removing shifts subsequent items)
        //   FixedSlots - fixed rows x columns grid where empty cells remain drop-ready sockets
        enum class UIMatrixMode : uint8_t {
            Flow = 0,
            FixedSlots = 1
        };

        // Optional occupancy record for multi-cell spanned items (e.g. 2x2 armor, 1x3 greatsword).
        struct UIMatrixSpanItem {
            uint32_t row{0u};
            uint32_t col{0u};
            glm::uvec2 span{1u, 1u};
            uint64_t id{0u};
        };

        // A vertically scrollable matrix with `columns` elements per row (World of Warcraft / PoE style inventory).
        // Non-destructive owned-part hierarchy, UITheme defaults, Flow vs FixedSlots, multi-cell spans,
        // edge auto-scroll during drag, and UIInputContext::topScrollTarget wheel routing.
        struct UIScrollMatrix {
            glm::vec2 size{260.f, 320.f};   // viewport in pixels (local to the matrix's Transform2D)
            UIMatrixMode mode{UIMatrixMode::Flow};
            uint32_t columns{4};            // m: elements per row
            uint32_t rows{0};               // used when mode == FixedSlots (0 = derived from elementCount)
            uint32_t itemCount{0};          // number of elements when createItem is used (n * m for a full matrix)
            glm::vec2 itemSize{52.f, 52.f}; // size of one element
            glm::vec2 spacing{6.f, 6.f};    // x: between columns, y: between rows
            float padding{6.f};             // space between the border and the elements
            bool enabled{true};

            float scroll{0.f};              // pixels; read / write it any time (it is clamped every frame)
            float wheelSpeed{48.f};         // pixels per mouse wheel notch
            float scrollSmoothTime{0.18f};  // seconds to settle after wheel/code scrolling; 0 disables smoothing
            bool edgeAutoScrollOnDrag{true};
            float edgeScrollMargin{28.f};
            float edgeScrollSpeed{220.f};

            // Optional visuals. Leave mesh / meshPipeline unset to auto-resolve from UITheme.
            flecs::entity mesh;
            flecs::entity meshPipeline;
            glm::vec4 backgroundColor{0.f, 0.f, 0.f, 0.f};    // alpha 0 = no background
            glm::vec4 backgroundParams{0.f, 0.f, 0.f, 0.f};

            bool scrollbar{true};           // shown only if the content is higher than the viewport
            float scrollbarWidth{8.f};
            float minThumbHeight{24.f};
            glm::vec4 trackColor{1.f, 1.f, 1.f, 0.08f};
            glm::vec4 thumbColor{0.55f, 0.65f, 0.8f, 1.f};
            glm::vec4 thumbHoverColor{0.70f, 0.80f, 0.95f, 1.f};
            glm::vec4 thumbActiveColor{0.85f, 0.92f, 1.f, 1.f};
            glm::vec4 trackParams{0.f, 0.f, 0.f, 0.f};
            glm::vec4 thumbParams{0.f, 0.f, 0.f, 0.f};

            using ItemCallback = std::function<void(flecs::entity slot, uint32_t i, uint32_t j, glm::vec2 itemSize)>;

            // Called for every element while the matrix is (re)built. Use this for a uniform/index-driven matrix.
            ItemCallback createItem{};
            // Optional explicit elements in row-major order. When non-empty, these callbacks are used instead of
            // createItem and determine the element count (or slot overrides in FixedSlots mode).
            std::vector<ItemCallback> items{};

            // Multi-cell span occupancy helpers (for FixedSlots grids with 2x2 / 1x3 items).
            std::vector<UIMatrixSpanItem> spanOccupancy{};

            uint32_t columnCount() const { return std::max<uint32_t>(columns, 1u); }
            uint32_t elementCount() const {
                if (mode == UIMatrixMode::FixedSlots && rows > 0u) {
                    return rows * columnCount();
                }
                return items.empty() ? itemCount : static_cast<uint32_t>(items.size());
            }
            uint32_t rowCount() const {
                if (mode == UIMatrixMode::FixedSlots && rows > 0u) return rows;
                const uint32_t c = columnCount();
                return (elementCount() + c - 1u) / c;
            }
            uint32_t flatIndex(uint32_t i, uint32_t j) const { return i * columnCount() + std::min(j, columnCount() - 1u); }
            std::pair<uint32_t, uint32_t> cellOf(uint32_t flat) const { return {flat / columnCount(), flat % columnCount()}; }

            glm::vec2 cellOrigin(uint32_t i, uint32_t j) const {
                return {
                    static_cast<float>(j) * (itemSize.x + spacing.x),
                    static_cast<float>(i) * (itemSize.y + spacing.y)
                };
            }

            glm::vec2 spanPixelSize(glm::uvec2 span) const {
                const uint32_t sw = std::max<uint32_t>(span.x, 1u);
                const uint32_t sh = std::max<uint32_t>(span.y, 1u);
                return {
                    static_cast<float>(sw) * itemSize.x + static_cast<float>(sw - 1u) * spacing.x,
                    static_cast<float>(sh) * itemSize.y + static_cast<float>(sh - 1u) * spacing.y
                };
            }

            bool canPlace(uint32_t r, uint32_t c, glm::uvec2 span, uint64_t ignoreId = 0u) const {
                const uint32_t sw = std::max<uint32_t>(span.x, 1u);
                const uint32_t sh = std::max<uint32_t>(span.y, 1u);
                if (c + sw > columnCount() || r + sh > rowCount()) return false;
                for (const auto& occ : spanOccupancy) {
                    if (ignoreId != 0u && occ.id == ignoreId) continue;
                    const uint32_t ow = std::max<uint32_t>(occ.span.x, 1u);
                    const uint32_t oh = std::max<uint32_t>(occ.span.y, 1u);
                    const bool overlapX = (c < occ.col + ow) && (c + sw > occ.col);
                    const bool overlapY = (r < occ.row + oh) && (r + sh > occ.row);
                    if (overlapX && overlapY) return false;
                }
                return true;
            }

            UIScrollMatrix& addItem(uint32_t i, uint32_t j, ItemCallback describe) {
                if (items.empty() && itemCount != 0) items.resize(itemCount);
                const auto insertAt = items.begin() + std::min<size_t>(flatIndex(i, j), items.size());
                items.insert(insertAt, std::move(describe));
                itemCount = static_cast<uint32_t>(items.size());
                return *this;
            }

            UIScrollMatrix& removeItem(uint32_t i, uint32_t j) {
                const uint32_t count = elementCount();
                if (j >= columnCount()) return *this;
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
                const uint32_t r = rowCount();
                const float n = static_cast<float>(r);
                return 2.f * padding + (r ? n * itemSize.y + (n - 1.f) * spacing.y : 0.f);
            }
            float maxScroll() const { return std::max(0.f, contentHeight() - size.y); }
        };

        // Non-destructive owned-part handles tracked by Module::UIScrollMatrix.
        struct UIScrollMatrixState {
            flecs::entity background;
            flecs::entity viewport;     // has the Clip2D
            flecs::entity content;      // moved by -scroll
            flecs::entity scrollHit;    // ClickBox2D(isScrollTarget = true)
            flecs::entity track;
            flecs::entity thumb;        // unscaled transform entity, parent of the thumb ClickBox2D
            flecs::entity thumbVisual;
            flecs::entity thumbHit;     // ClickBox2D entity
            flecs::entity thumbMesh;    // leaf with the thumb Mesh2D
            std::vector<flecs::entity> slots{};

            float thumbHeight{0.f};
            float appliedScroll{0.f};
            glm::vec2 appliedSize{0.f, 0.f};
            glm::vec4 appliedThumbColor{0.f};
            Clip2D appliedClip{};
            bool dragging{false};
        };

        struct UIScrollMatrixDirty {};
    }
}
