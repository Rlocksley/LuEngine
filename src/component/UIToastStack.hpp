#pragma once

#include "Global.hpp"
#include "flecs.h"
#include "UITheme.hpp"
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace Lu {
namespace Component {

enum class UIToastStyle : uint8_t {
    Banner = 0,     // Auto-expiring banner toast with SDF timer bar
    CircleBadge     // Civ6 right-side circular alert badge (hover expands pill, left-click jumps, right-click dismisses)
};

struct UIToastItem {
    uint64_t id{0u};                // auto-assigned if 0
    std::string title;
    std::string body;
    flecs::entity iconTexture;
    uint8_t iconKind{0u};
    glm::vec4 accentColor{0.f, 0.f, 0.f, 0.f}; // alpha 0 = theme accent
    float duration{4.0f};           // <= 0 persists until clicked or right-click dismissed
    float elapsed{0.f};
    std::function<void()> onClick{};
    std::function<void()> onDismiss{};
};

// Anchored notification stack supporting Banner toasts and Civ6 CircleBadge alerts.
struct UIToastStack {
    UIToastStyle style{UIToastStyle::Banner};
    glm::vec2 itemSize{320.f, 68.f}; // Banner dimensions
    float badgeRadius{26.f};         // CircleBadge radius
    float badgeExpandedWidth{240.f}; // CircleBadge hover pill width
    float spacing{10.f};
    bool growUpward{false};          // true for bottom-right stack growing up
    uint32_t maxVisible{6u};
    float smoothTime{0.12f};
    uint32_t layer{UI::Layer::Toast};

    std::vector<UIToastItem> items{};
    uint64_t nextId{1u};

    uint64_t push(UIToastItem item) {
        if (item.id == 0u) item.id = nextId++;
        else nextId = std::max(nextId, item.id + 1u);
        items.push_back(std::move(item));
        return items.back().id;
    }

    void dismiss(uint64_t id) {
        items.erase(std::remove_if(items.begin(), items.end(),
                                   [id](const UIToastItem& it) { return it.id == id; }),
                    items.end());
    }
};

struct UIToastVisual {
    uint64_t id{0u};
    flecs::entity root;
    flecs::entity hit;
    flecs::entity timerBarTransform;
    flecs::entity pillTransform;
    flecs::entity pillTextTransform;
    float currentY{0.f};
    float slideX{40.f};
    float expandT{0.f};
    bool initialized{false};
};

struct UIToastStackState {
    std::vector<UIToastVisual> visuals;
};

} // namespace Component
} // namespace Lu
