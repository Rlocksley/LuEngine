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

enum class UIScrollOrientation : uint8_t {
    Vertical = 0,
    Horizontal
};

// Vertically or horizontally scrollable generic slot container with optional virtualization,
// variable item sizing, auto-scroll-to-bottom, hierarchical Clip2D(Intersect), and top-most wheel routing.
//
//      list (Transform2D, Transform2DGpu, UIScrollList, UIScrollListState, UIRect)
//       |- background   (optional Mesh2D)
//       |- scrollHit    (ClickBox2D: scrollable=true, passThroughHover=true, blockPointer=false)
//       |- viewport     (Clip2D(Intersect))
//       |   `- content  (Transform2D, moves with -scroll)
//       |       |- slot i (Transform2D + Transform2DGpu) <- createItem / items[i]
//       `- track / thumb (optional scrollbar with draggable ClickBox2D)
struct UIScrollList {
    glm::vec2 size{240.f, 320.f};   // viewport in pixels (local to the list's Transform2D)
    uint32_t itemCount{0};
    float itemHeight{48.f};         // uniform item extent along scroll axis (height if Vertical, width if Horizontal)
    float spacing{6.f};
    float padding{6.f};             // space between the list border and the elements
    bool enabled{true};

    float scroll{0.f};              // pixels; read / write it any time (clamped every frame)
    float wheelSpeed{48.f};         // pixels per mouse wheel notch
    float scrollSmoothTime{0.18f};  // seconds to settle after wheel/code scrolling; 0 disables smoothing

    // Optional visuals (auto-resolved from UITheme when unset).
    flecs::entity mesh;
    flecs::entity meshPipeline;
    glm::vec4 backgroundColor{0.f, 0.f, 0.f, 0.f};    // alpha 0 = no background
    glm::vec4 backgroundBorder{0.f, 0.f, 0.f, 0.f};
    glm::vec4 backgroundParams{0.f, 0.f, 0.f, 0.f};

    bool scrollbar{true};           // shown only if the content exceeds the viewport
    float scrollbarWidth{8.f};
    float minThumbHeight{24.f};
    glm::vec4 trackColor{1.f, 1.f, 1.f, 0.08f};
    glm::vec4 thumbColor{0.55f, 0.65f, 0.8f, 1.f};
    glm::vec4 thumbHoverColor{0.70f, 0.80f, 0.95f, 1.f};
    glm::vec4 thumbActiveColor{0.85f, 0.92f, 1.f, 1.f};
    glm::vec4 trackParams{0.f, 0.f, 0.f, 0.f};
    glm::vec4 thumbParams{0.f, 0.f, 0.f, 0.f};

    // ---- Extended AAA UIScrollList features ----
    UIScrollOrientation orientation{UIScrollOrientation::Vertical};
    bool virtualized{false};        // only instantiate slots in visible range +/- overscan
    uint32_t overscan{2u};
    bool variableHeight{false};     // read live child UILayoutItem/UIRect sizes (non-virtualized) or itemHeights[]
    std::vector<float> itemHeights{}; // optional per-index extent along scroll axis
    bool autoScrollToBottom{false}; // keep pinned to bottom (chat / combat log)
    float edgeAutoScrollMargin{24.f};
    float edgeAutoScrollSpeed{280.f};

    std::function<void(flecs::entity slot, uint32_t index, glm::vec2 itemSize)> createItem{};
    std::vector<std::function<void(flecs::entity slot, uint32_t index, glm::vec2 itemSize)>> items{};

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

    float itemExtentAt(uint32_t index) const {
        if (index < itemHeights.size() && itemHeights[index] > 0.f) return itemHeights[index];
        return itemHeight;
    }

    float itemOffsetAt(uint32_t index) const {
        if (itemHeights.empty()) {
            return static_cast<float>(index) * (itemHeight + spacing);
        }
        float pos = 0.f;
        const uint32_t n = std::min(index, elementCount());
        for (uint32_t i = 0; i < n; ++i) {
            pos += itemExtentAt(i) + spacing;
        }
        return pos;
    }

    float viewportExtent() const {
        return orientation == UIScrollOrientation::Vertical ? size.y : size.x;
    }

    float contentExtent() const {
        const uint32_t count = elementCount();
        if (count == 0u) return 2.f * padding;
        if (itemHeights.empty()) {
            const float n = static_cast<float>(count);
            return 2.f * padding + n * itemHeight + (n - 1.f) * spacing;
        }
        float sum = 2.f * padding;
        for (uint32_t i = 0; i < count; ++i) {
            sum += itemExtentAt(i);
            if (i + 1u < count) sum += spacing;
        }
        return sum;
    }

    float contentHeight() const { return contentExtent(); }
    float maxScroll() const { return std::max(0.f, contentExtent() - viewportExtent()); }

    void scrollToIndex(uint32_t index, bool center = false) {
        const uint32_t count = elementCount();
        if (count == 0u) { scroll = 0.f; return; }
        index = std::min(index, count - 1u);
        const float off = itemOffsetAt(index);
        const float ext = itemExtentAt(index);
        const float vp = viewportExtent();
        if (center) {
            scroll = std::clamp(off + ext * 0.5f - vp * 0.5f + padding, 0.f, maxScroll());
        } else {
            if (off < scroll) scroll = off;
            else if (off + ext + padding > scroll + vp) scroll = off + ext + 2.f * padding - vp;
            scroll = std::clamp(scroll, 0.f, maxScroll());
        }
    }

    std::function<void(flecs::entity list, float scroll)> onScroll{};
};

// Owned child handles & runtime virtualization/reflow state (non-destructive cleanup).
struct UIScrollListState {
    flecs::entity backgroundTransform;
    flecs::entity backgroundMesh;
    flecs::entity scrollHit;    // ClickBox2D for top-most wheel routing
    flecs::entity viewport;     // Clip2D(Intersect)
    flecs::entity content;      // Transform2D shifted by -scroll
    flecs::entity trackTransform;
    flecs::entity thumb;        // unscaled Transform2D parent of thumbHit/thumbVisual
    flecs::entity thumbHit;     // ClickBox2D
    flecs::entity thumbVisual;  // scaled Transform2D for dynamic thumb resize
    flecs::entity thumbMesh;    // Mesh2D leaf

    std::unordered_map<uint32_t, flecs::entity> activeSlots;
    glm::vec2 computedItemSize{0.f, 0.f};
    float liveContentExtent{0.f};
    float thumbExtent{0.f};
    float appliedScroll{0.f};
    glm::vec4 appliedThumbColor{0.f};
    Clip2D appliedClip{};
    bool dragging{false};
    bool pinnedToBottom{true};
    bool hasBar{false};
    uint32_t lastFirstVisible{UINT32_MAX};
    uint32_t lastLastVisible{0u};
};

} // namespace Component
} // namespace Lu
