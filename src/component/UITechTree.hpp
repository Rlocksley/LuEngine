#pragma once

#include "Global.hpp"
#include "UITheme.hpp"
#include "UIGraphTopology.hpp"
#include "component/Clip2D.hpp"
#include "flecs.h"
#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace Lu {
namespace Component {

enum class UITechNodeStatus : uint8_t {
    Locked      = 0,
    Available   = 1,
    Researching = 2,
    Queued      = 3,
    Completed   = 4
};

struct UITechEraDef {
    std::string name{};
    uint32_t startColumn{0u};
    uint32_t columnCount{2u};
    glm::vec4 accentColor{0.f, 0.f, 0.f, 0.f}; // alpha 0 = theme accent
};

struct UITechNodeDef {
    uint32_t id{0u};
    std::string name{};
    std::string subtitle{};              // e.g. unlocks summary ("Library, Campus")
    std::string boostText{};             // e.g. "Eureka: Build a Quarry (+40%)"
    std::string description{};
    uint8_t iconKind{UI::IconKind::Star};

    uint32_t column{0u};
    uint32_t row{0u};
    float cost{100.f};
    float progress{0.f};
    bool boosted{false};
    bool completed{false};
    std::vector<uint32_t> prerequisites{};
};

// Era-banded columnar Tech / Civic Tree built on UICanvas + UIGraphEdge(OrthogonalH, arrowHead) + UIGraphTopology.
// Features sticky top Era headers synchronized with horizontal pan/zoom, rich card nodes with progress & Eureka
// boost indicators, hover prerequisite chain preview, and click-to-queue / right-click safe dequeue.
struct UITechTree {
    glm::vec2 size{1120.f, 540.f};
    float eraHeaderHeight{38.f};
    glm::vec2 cardSize{228.f, 88.f};
    float columnSpacing{90.f};
    float rowSpacing{30.f};
    glm::vec2 treePadding{48.f, 44.f};

    float yieldPerTurn{24.f};            // Science or Culture per turn (used for turn-countdown display)
    std::string yieldName{"Science"};    // e.g. "Science" or "Culture"
    std::string boostLabel{"EUREKA"};    // e.g. "EUREKA" or "INSPIRATION"
    glm::vec4 accentColor{0.f, 0.f, 0.f, 0.f}; // alpha 0 = UITheme::accent

    std::vector<UITechEraDef> eras{};
    std::vector<UITechNodeDef> nodes{};
    std::vector<uint32_t> initialCompleted{};
    std::vector<uint32_t> initialQueue{};

    std::function<void(flecs::entity tree, uint32_t techId)> onQueueChanged{};
    std::function<void(flecs::entity tree, uint32_t techId)> onTechCompleted{};
    std::function<void(flecs::entity tree, uint32_t techId)> onNodeHovered{};
};

struct UITechNodeRuntime {
    uint32_t id{0u};
    size_t defIndex{0u};
    flecs::entity root{};
    flecs::entity glowT{};
    flecs::entity glowM{};
    flecs::entity bodyT{};
    flecs::entity bodyM{};
    flecs::entity accentT{};
    flecs::entity accentM{};
    flecs::entity iconT{};
    flecs::entity iconM{};
    flecs::entity titleT{};
    flecs::entity titleLeaf{};
    flecs::entity subT{};
    flecs::entity subLeaf{};
    flecs::entity metaT{};
    flecs::entity metaLeaf{};
    flecs::entity barBgT{};
    flecs::entity barBgM{};
    flecs::entity barFillT{};
    flecs::entity barFillM{};
    flecs::entity queueBadgeT{};
    flecs::entity queueBadgeM{};
    flecs::entity queueTextT{};
    flecs::entity queueTextLeaf{};
    flecs::entity hit{};

    UITechNodeStatus status{UITechNodeStatus::Locked};
    int32_t queueOrder{-1};              // 1-based when in queue, -1 otherwise
    bool hovered{false};
    bool inPreview{false};
};

struct UITechEdgeRuntime {
    uint32_t fromId{0u};
    uint32_t toId{0u};
    flecs::entity edgeEntity{};
};

struct UITechEraHeaderRuntime {
    size_t eraIndex{0u};
    flecs::entity bgT{};
    flecs::entity bgM{};
    flecs::entity accentT{};
    flecs::entity accentM{};
    flecs::entity labelT{};
    flecs::entity labelLeaf{};
    float canvasStartX{0.f};
    float canvasWidth{0.f};
};

struct UITechTreeState {
    flecs::entity canvasEntity{};
    flecs::entity headerBarBgT{};
    flecs::entity headerBarBgM{};
    flecs::entity headerClip{};
    flecs::entity headerStrip{};

    std::vector<flecs::entity> eraBands{};
    std::vector<UITechEraHeaderRuntime> eraHeaders{};
    std::vector<UITechNodeRuntime> nodeRuntimes{};
    std::unordered_map<uint32_t, size_t> idToRuntime{};
    std::vector<UITechEdgeRuntime> edgeRuntimes{};

    UI::UIGraphTopology topology{};
    std::unordered_set<uint32_t> completed{};
    std::vector<uint32_t> researchQueue{}; // front = currently researching
    std::unordered_set<uint32_t> previewNodes{};
    uint32_t hoveredNodeId{0u};

    glm::vec2 appliedSize{0.f, 0.f};
    Clip2D appliedHeaderClip{};
    glm::vec2 lastCanvasPan{1e9f, 1e9f};
    float lastCanvasZoom{-1.f};
    uint32_t appliedThemeVersion{0u};
    bool visualsDirty{true};
};

struct UITechTreeDirty {};

} // namespace Component

namespace UI {
namespace TechTree {

    inline bool advanceResearch(flecs::entity treeEntity, const float amount) {
        if (!treeEntity.is_alive()) return false;
        auto* tree = treeEntity.try_get_mut<Component::UITechTree>();
        auto* state = treeEntity.try_get_mut<Component::UITechTreeState>();
        if (!tree || !state || state->researchQueue.empty()) return false;

        const uint32_t activeId = state->researchQueue.front();
        const auto it = state->idToRuntime.find(activeId);
        if (it == state->idToRuntime.end()) return false;
        auto& def = tree->nodes[state->nodeRuntimes[it->second].defIndex];
        def.progress = std::min(def.cost, def.progress + std::max(0.f, amount));
        state->visualsDirty = true;

        if (def.progress >= def.cost - 1e-3f) {
            def.completed = true;
            state->completed.insert(activeId);
            state->researchQueue.erase(state->researchQueue.begin());
            if (tree->onTechCompleted) tree->onTechCompleted(treeEntity, activeId);
            if (tree->onQueueChanged) tree->onQueueChanged(treeEntity, state->researchQueue.empty() ? 0u : state->researchQueue.front());
            return true;
        }
        return false;
    }

    inline bool triggerBoost(flecs::entity treeEntity, const uint32_t techId, const float boostFraction = 0.40f) {
        if (!treeEntity.is_alive()) return false;
        auto* tree = treeEntity.try_get_mut<Component::UITechTree>();
        auto* state = treeEntity.try_get_mut<Component::UITechTreeState>();
        if (!tree || !state) return false;
        const auto it = state->idToRuntime.find(techId);
        if (it == state->idToRuntime.end()) return false;
        auto& def = tree->nodes[state->nodeRuntimes[it->second].defIndex];
        if (def.boosted || def.completed) return false;
        def.boosted = true;
        def.progress = std::min(def.cost, def.progress + def.cost * boostFraction);
        state->visualsDirty = true;
        return true;
    }

} // namespace TechTree
} // namespace UI

} // namespace Lu
