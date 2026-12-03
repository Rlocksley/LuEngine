#pragma once

#include "Global.hpp"
#include "flecs.h"
#include "UITheme.hpp"
#include "UIAnchor.hpp"
#include "component/Transform2D.hpp"
#include "component/Clip2D.hpp"
#include <algorithm>
#include <cstdint>
#include <functional>
#include <utility>
#include <vector>

namespace Lu {
namespace Component {

enum class UIStackDirection : uint8_t {
    Horizontal = 0,
    Vertical,
    WrapHorizontal,
    WrapVertical
};

enum class UIAlign : uint8_t {
    Start = 0,
    Center,
    End,
    Stretch
};

enum class UIJustify : uint8_t {
    Start = 0,
    Center,
    End,
    SpaceBetween,
    SpaceEvenly
};

// Polymorphic Horizontal / Vertical / Wrap flex layout container.
//
//      stack (Transform2D, Transform2DGpu, UIStack, UIStackState, UIRect)
//       |- background (Transform2D -> Mesh2D; spawned when backgroundColor.a > 0 or useSurface)
//       |- clip       (Clip2D(Intersect); spawned when clipOverflow == true)
//       `- content    (Transform2D)
//           |- slot 0 (Transform2D, Transform2DGpu) <- createItem / items[0] / direct UILayoutItem child
//           |- slot 1 ...
struct UIStack {
    UIStackDirection direction{UIStackDirection::Vertical};
    glm::vec2 size{0.f, 0.f};          // 0 on an axis = auto-fit children
    glm::vec4 padding{0.f, 0.f, 0.f, 0.f}; // {top, right, bottom, left}
    glm::vec2 spacing{8.f, 8.f};       // {horizontal gap, vertical gap}
    UIAlign alignItems{UIAlign::Start};
    UIJustify justifyContent{UIJustify::Start};
    bool clipOverflow{false};

    // Optional background surface
    flecs::entity mesh;
    flecs::entity meshPipeline;
    glm::vec4 backgroundColor{0.f, 0.f, 0.f, 0.f};
    glm::vec4 backgroundBorder{0.f, 0.f, 0.f, 0.f};
    glm::vec4 backgroundParams{0.f, 0.f, 0.f, 0.f};
    UISurface surface{};
    bool useSurface{false};

    using ItemCallback = std::function<void(flecs::entity slot, uint32_t index)>;

    uint32_t itemCount{0u};
    ItemCallback createItem{};
    std::vector<ItemCallback> items{};

    UIStack& addItem(ItemCallback describe) {
        if (items.empty() && itemCount != 0u) items.resize(itemCount);
        items.push_back(std::move(describe));
        itemCount = static_cast<uint32_t>(items.size());
        return *this;
    }

    UIStack& addItem(uint32_t index, ItemCallback describe) {
        if (items.empty() && itemCount != 0u) items.resize(itemCount);
        const auto it = items.begin() + std::min<size_t>(index, items.size());
        items.insert(it, std::move(describe));
        itemCount = static_cast<uint32_t>(items.size());
        return *this;
    }

    UIStack& removeItem(uint32_t index) {
        const uint32_t count = elementCount();
        if (index >= count) return *this;
        if (items.empty()) items.resize(count);
        items.erase(items.begin() + index);
        itemCount = static_cast<uint32_t>(items.size());
        return *this;
    }

    uint32_t elementCount() const {
        return items.empty() ? itemCount : static_cast<uint32_t>(items.size());
    }
};

struct UIStackState {
    flecs::entity backgroundTransform;
    flecs::entity backgroundMesh;
    flecs::entity clip;
    flecs::entity content;
    std::vector<flecs::entity> slots;
    glm::vec2 computedSize{0.f, 0.f};
    Clip2D appliedClip{};
};

} // namespace Component
} // namespace Lu
