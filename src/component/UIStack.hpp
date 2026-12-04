#pragma once

#include "Global.hpp"
#include "UITheme.hpp"
#include "UIAnchor.hpp"
#include "component/Clip2D.hpp"
#include "flecs.h"
#include <cstdint>
#include <functional>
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

// Generic polymorphic flex layout container (Horizontal / Vertical / WrapHorizontal / WrapVertical).
// Supports:
//   1. Uniform data-driven slots: `itemCount` + `createItem(slot, index)`
//   2. Heterogeneous explicit slots: `items` vector + `addItem(...)` / `removeItem(...)`
//   3. Direct-child composition: parent arbitrary entities under `state.content` (or with UILayoutItem/UIRect)
struct UIStack {
    UIStackDirection direction{UIStackDirection::Vertical};
    glm::vec2 size{0.f, 0.f};                  // 0 on an axis = auto-fit children
    glm::vec4 padding{0.f, 0.f, 0.f, 0.f};     // {top, right, bottom, left}
    glm::vec2 spacing{8.f, 8.f};               // {horizontalGap, verticalGap}
    UIAlign alignItems{UIAlign::Start};
    UIJustify justifyContent{UIJustify::Start};
    bool clipOverflow{false};

    // Optional styled background
    bool useThemePanel{false};
    glm::vec4 backgroundColor{0.f, 0.f, 0.f, 0.f}; // alpha > 0 spawns background surface
    glm::vec4 borderColor{0.f, 0.f, 0.f, 0.f};
    float cornerRadius{8.f};
    float borderWidth{1.2f};
    flecs::entity mesh{};
    flecs::entity meshPipeline{};

    // Slot population
    uint32_t itemCount{0u};
    std::function<void(flecs::entity slot, uint32_t index)> createItem{};
    std::vector<std::function<void(flecs::entity slot, uint32_t index)>> items{};

    uint32_t elementCount() const {
        return std::max(itemCount, static_cast<uint32_t>(items.size()));
    }

    void addItem(std::function<void(flecs::entity slot, uint32_t index)> builder) {
        items.push_back(std::move(builder));
        if (itemCount < items.size()) itemCount = static_cast<uint32_t>(items.size());
    }

    void removeItem(const uint32_t index) {
        if (index < items.size()) {
            items.erase(items.begin() + index);
        }
        if (itemCount > 0u) --itemCount;
    }
};

// Non-destructive owned-part handles for Module::UIStack.
struct UIStackState {
    flecs::entity backgroundTransform{};
    flecs::entity backgroundMesh{};
    flecs::entity clip{};
    flecs::entity content{};
    std::vector<flecs::entity> slots{};
    glm::vec2 computedSize{0.f, 0.f};
    Clip2D appliedClip{};
    bool layoutDirty{true};
};

struct UIStackDirty {};

} // namespace Component
} // namespace Lu
