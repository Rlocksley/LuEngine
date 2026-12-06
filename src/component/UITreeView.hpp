#pragma once

#include "Global.hpp"
#include "UITheme.hpp"
#include "flecs.h"
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace Lu {
namespace Component {

struct UITreeNodeDef {
    uint32_t id{0u};
    uint32_t parentId{0u};               // 0 = root-level node
    std::string label{};
    std::string badge{};                 // optional right-aligned count/tag
    uint8_t iconKind{UI::IconKind::None};
    glm::vec4 accentColor{0.f, 0.f, 0.f, 0.f}; // alpha 0 = theme primary/accent
    bool expanded{false};
    bool selectable{true};
    std::function<void(flecs::entity slot, const UITreeNodeDef& node, uint32_t depth, glm::vec2 rowSize)> createRow{};
};

struct UITreeFlatRow {
    uint32_t nodeIndex{0u};
    uint32_t nodeId{0u};
    uint32_t depth{0u};
    bool hasChildren{false};
    bool expanded{false};
};

// Hierarchical expandable/collapsible tree view backed by a flattened virtualized UIScrollList.
// Strictly O(visible) GPU cost even for thousands of entries, with SDF chevrons, guide lines,
// keyboard navigation (Up/Down/Left/Right/Enter), and UIFillParent live resize.
struct UITreeView {
    glm::vec2 size{280.f, 400.f};
    float rowHeight{30.f};
    float indentWidth{18.f};
    bool showGuideLines{true};
    bool enabled{true};

    std::vector<UITreeNodeDef> nodes{};
    uint32_t selectedId{0u};             // 0 = none
    uint32_t dataVersion{0u};            // bump after modifying `nodes` to re-flatten & refresh

    std::function<void(flecs::entity tree, uint32_t nodeId)> onSelect{};
    std::function<void(flecs::entity tree, uint32_t nodeId)> onActivate{};
    std::function<void(flecs::entity tree, uint32_t nodeId, bool expanded)> onToggleExpand{};
};

struct UITreeViewState {
    flecs::entity bgT{};
    flecs::entity bgM{};
    flecs::entity listEntity{};          // virtualized UIScrollList

    std::vector<UITreeFlatRow> flatRows{};
    glm::vec2 appliedSize{0.f, 0.f};
    uint32_t appliedSelectedId{0u};
    uint32_t appliedDataVersion{0u};
    uint32_t appliedThemeVersion{0u};
    bool needsFlatten{true};
};

struct UITreeViewDirty {};

} // namespace Component
} // namespace Lu
