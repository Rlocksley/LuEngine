#pragma once

#include "component/Transform2D.hpp"
#include "component/Clip2D.hpp"
#include <algorithm>
#include <cstdint>
#include <functional>
#include <unordered_map>
#include <utility>
#include <vector>

namespace Lu {
namespace Component {

enum class UIScrollDirection : uint8_t {
    Vertical   = 0,
    Horizontal = 1
};

// A scrollable list supporting Vertical or Horizontal orientation, uniform or variable item sizes,
// optional virtualization (O(visible) GPU budget for 50,000+ rows), UIFillParent live resize,
// and non-destructive owned-part lifecycle.
struct UIScrollList {
    glm::vec2 size{240.f, 320.f};   // viewport in pixels (local to the list's Transform2D)
    uint32_t itemCount{0};
    float itemHeight{48.f};         // primary-axis item size in Vertical mode (or default in Horizontal if itemWidth <= 0)
    float spacing{6.f};
    float padding{6.f};             // space between the list border and the elements
    bool autoMeasureRows{true};     // expands row heights dynamically to fit wrapped UILabels / tall children (non-virtualized Vertical)
    bool enabled{true};

    float scroll{0.f};              // pixels; read / write it any time (it is clamped every frame)
    float wheelSpeed{48.f};         // pixels per mouse wheel notch
    float scrollSmoothTime{0.18f};  // seconds to settle after wheel/code scrolling; 0 disables smoothing

    // Optional visuals. All parts use `mesh` (a unit square) and `meshPipeline` (leave unset for UITheme defaults).
    flecs::entity mesh;
    flecs::entity meshPipeline;
    glm::vec4 backgroundColor{0.f, 0.f, 0.f, 0.f};    // alpha 0 = no background
    glm::vec4 backgroundParams{0.f, 0.f, 0.f, 0.f};

    bool scrollbar{true};           // shown only if the content is larger than the viewport
    float scrollbarWidth{8.f};
    float minThumbHeight{24.f};
    glm::vec4 trackColor{1.f, 1.f, 1.f, 0.08f};
    glm::vec4 thumbColor{0.55f, 0.65f, 0.8f, 1.f};
    glm::vec4 thumbHoverColor{0.70f, 0.80f, 0.95f, 1.f};
    glm::vec4 thumbActiveColor{0.85f, 0.92f, 1.f, 1.f};
    glm::vec4 trackParams{0.f, 0.f, 0.f, 0.f};
    glm::vec4 thumbParams{0.f, 0.f, 0.f, 0.f};

    // Called for every element while the list is built (or as virtualized items enter the viewport).
    std::function<void(flecs::entity slot, uint32_t index, glm::vec2 itemSize)> createItem{};
    // Optional explicit heterogeneous elements.
    std::vector<std::function<void(flecs::entity slot, uint32_t index, glm::vec2 itemSize)>> items{};

    // Called when `scroll` changed (wheel, thumb dragging or code).
    std::function<void(flecs::entity list, float scroll)> onScroll{};

    // Phase 7.2 extensions (appended after legacy fields to preserve C++20 designated-initializer order)
    UIScrollDirection direction{UIScrollDirection::Vertical};
    float itemWidth{0.f};                  // primary-axis item size in Horizontal mode (<= 0 falls back to itemHeight)
    std::vector<float> itemSizes{};        // optional per-item primary-axis sizes; empty = O(1) uniform fast path
    bool virtualized{false};               // spawns/recycles only [firstVisible - overscan, lastVisible + overscan]
    uint32_t overscan{2u};                 // extra buffer items before/after visible range when virtualized
    bool autoScrollToBottom{false};        // keeps pinned to end when itemCount grows while near end
    uint32_t dataVersion{0u};              // bump to refresh visible virtualized slots without rebuilding chrome

    UIScrollList& addItem(uint32_t index,
                          std::function<void(flecs::entity slot, uint32_t index, glm::vec2 itemSize)> describe) {
        if (items.empty() && itemCount != 0) items.resize(itemCount);
        const auto insertAt = items.begin() + std::min<size_t>(index, items.size());
        items.insert(insertAt, std::move(describe));
        itemCount = static_cast<uint32_t>(items.size());
        return *this;
    }

    UIScrollList& removeItem(uint32_t index) {
        const uint32_t count = elementCount();
        if (index >= count) return *this;
        if (items.empty()) items.resize(count);
        items.erase(items.begin() + index);
        itemCount = static_cast<uint32_t>(items.size());
        return *this;
    }

    uint32_t elementCount() const { return items.empty() ? itemCount : static_cast<uint32_t>(items.size()); }

    float defaultPrimaryItemSize() const {
        if (direction == UIScrollDirection::Horizontal) {
            return (itemWidth > 0.f) ? itemWidth : itemHeight;
        }
        return itemHeight;
    }

    float itemPrimarySize(const uint32_t index) const {
        if (index < itemSizes.size() && itemSizes[index] > 0.f) {
            return itemSizes[index];
        }
        return defaultPrimaryItemSize();
    }

    float primaryViewportSize() const {
        return (direction == UIScrollDirection::Horizontal) ? size.x : size.y;
    }

    float contentExtent() const {
        const uint32_t count = elementCount();
        if (count == 0u) return 2.f * padding;
        if (itemSizes.empty()) {
            const float n = static_cast<float>(count);
            return 2.f * padding + n * defaultPrimaryItemSize() + (n - 1.f) * spacing;
        }
        float total = 2.f * padding;
        for (uint32_t i = 0u; i < count; ++i) {
            total += itemPrimarySize(i);
            if (i + 1u < count) total += spacing;
        }
        return total;
    }

    // Legacy alias kept for compatibility.
    float contentHeight() const { return contentExtent(); }

    float maxScroll() const { return std::max(0.f, contentExtent() - primaryViewportSize()); }

    // Scroll target so `index` is brought neatly into the viewport.
    void scrollToIndex(const uint32_t index) {
        const uint32_t count = elementCount();
        if (count == 0u) {
            scroll = 0.f;
            return;
        }
        const uint32_t clampedIdx = std::min(index, count - 1u);
        float offset = 0.f;
        if (itemSizes.empty()) {
            offset = static_cast<float>(clampedIdx) * (defaultPrimaryItemSize() + spacing);
        } else {
            for (uint32_t i = 0u; i < clampedIdx; ++i) {
                offset += itemPrimarySize(i) + spacing;
            }
        }
        const float itemSz = itemPrimarySize(clampedIdx);
        const float vp = primaryViewportSize();
        const float viewStart = scroll;
        const float viewEnd = scroll + std::max(0.f, vp - 2.f * padding);
        if (offset < viewStart) {
            scroll = offset;
        } else if (offset + itemSz > viewEnd) {
            scroll = offset + itemSz - std::max(0.f, vp - 2.f * padding);
        }
        scroll = std::clamp(scroll, 0.f, maxScroll());
    }
};

struct UIScrollListState {
    flecs::entity background{};
    flecs::entity backgroundMesh{};
    flecs::entity viewport{};     // has the Clip2D
    flecs::entity content{};      // moved by -scroll
    flecs::entity scrollHit{};    // ClickBox2D(isScrollTarget = true)
    flecs::entity track{};
    flecs::entity trackMesh{};
    flecs::entity thumb{};        // unscaled transform entity, parent of the thumb ClickBox2D
    flecs::entity thumbVisual{};
    flecs::entity thumbHit{};     // ClickBox2D entity
    flecs::entity thumbMesh{};    // leaf with the thumb Mesh2D

    // Non-virtualized slots
    std::vector<flecs::entity> slots{};

    // Virtualized active slot window (strictly O(visible + 2*overscan) entities)
    std::unordered_map<uint32_t, flecs::entity> virtualSlots{};
    std::vector<float> prefixOffsets{}; // cached start offsets for variable itemSizes
    uint32_t cachedPrefixCount{0u};
    uint32_t appliedDataVersion{0u};
    uint32_t appliedElementCount{0u};
    bool forceVirtualRefresh{false};

    float measuredContentExtent{0.f};
    float thumbExtent{0.f};
    float appliedScroll{0.f};
    glm::vec2 appliedSize{0.f, 0.f};
    glm::vec4 appliedThumbColor{0.f};
    Clip2D appliedClip{};
    uint32_t appliedThemeVersion{0u};
    bool dragging{false};
};

struct UIScrollListDirty {};

} // namespace Component
} // namespace Lu
