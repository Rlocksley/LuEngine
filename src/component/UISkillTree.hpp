#pragma once

#include "Global.hpp"
#include "UITheme.hpp"
#include "UICanvas.hpp"
#include "UIGraphEdge.hpp"
#include "UIGraphTopology.hpp"
#include "flecs.h"
#include <algorithm>
#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace Lu {
namespace Component {

enum class UISkillNodeTier : uint8_t {
    Minor    = 0, // compact stat node
    Notable  = 1, // medium ornate node with icon & glowing rim
    Keystone = 2, // large dramatic centerpiece node with double SDF ring + breathing aura
    Start    = 3, // origin crest / root anchor
    Mastery  = 4, // cluster-center bonus node unlocked when any Notable in its cluster is allocated
    Socket   = 5, // jewel / rune UIDropZone socket
    Custom   = 6  // game-defined custom visual via createNodeVisual
};

enum class UISkillNodeVisualState : uint8_t {
    Locked        = 0,
    Available     = 1,
    Allocated     = 2,
    Planned       = 3,
    PathPreview   = 4,
    RefundPreview = 5,
    SearchMatch   = 6,
    SearchDimmed  = 7,
    Disabled      = 8
};

struct UISkillNodeDef {
    uint32_t id{0u};
    uint32_t clusterId{UINT32_MAX};         // optional cluster membership (used by Mastery unlock)
    UISkillNodeTier tier{UISkillNodeTier::Minor};
    glm::vec2 position{0.f, 0.f};           // canvas-space center coordinates
    float diameter{0.f};                    // 0 = auto-resolved from tier
    uint8_t shapeKind{255u};                // 255 = auto-resolved from tier

    uint8_t iconKind{UI::IconKind::None};   // analytical SDF vector icon (1..15)
    flecs::entity iconTexture{};
    glm::vec4 iconUvRect{0.f, 0.f, 1.f, 1.f};

    std::string title{};
    std::string subtitle{};
    std::string description{};
    std::vector<std::string> tags{};

    uint32_t maxRank{1u};
    uint32_t pointCost{1u};
    glm::vec4 accentColor{0.f, 0.f, 0.f, 0.f}; // alpha 0 = cluster/theme accent

    bool isRoot{false};
    bool startsAllocated{false};
    uint32_t socketAcceptMask{0xFFFFFFFFu}; // for UISkillNodeTier::Socket

    // Optional hook for Custom tier or extra per-node decorations
    std::function<void(flecs::entity nodeRoot, const UISkillNodeDef& def, float diameter)> createNodeVisual{};
};

struct UISkillEdgeDef {
    uint32_t fromId{0u};
    uint32_t toId{0u};
    UIEdgeCurve curve{UIEdgeCurve::Straight};
    float curveBend{0.f};
    bool directed{false};
};

struct UISkillClusterDef {
    uint32_t id{0u};
    std::string title{};
    glm::vec2 center{0.f, 0.f};
    float radius{120.f};
    glm::vec4 accentColor{0.f, 0.f, 0.f, 0.f}; // alpha 0 = theme accent
    bool showOuterRing{true};
    bool showInnerHalo{true};
    float titleMinZoom{0.22f};
    float titleMaxZoom{1.05f};
};

struct UISkillTreeRules {
    UI::UIGraphTraversalMode traversalMode{UI::UIGraphTraversalMode::UndirectedConnected};
    uint32_t maxPoints{80u};                // 0 = unlimited
    bool allowMultiNodePathAllocation{true};
    bool allowRightClickRefund{true};
    bool cascadeRefund{false};              // false = orphan-protected single refund; true = refund dependent subgraph
    bool protectRootRefund{true};
    bool showArrows{false};
};

struct UISkillTreeSnapshot {
    std::unordered_map<uint32_t, uint32_t> ranks{}; // nodeId -> allocated rank
};

// General, data-driven AAA Skill Tree component built on UICanvas + UIGraphEdge + UIGraphTopology.
struct UISkillTree {
    glm::vec2 size{1280.f, 720.f};
    float initialZoom{0.70f};
    float minZoom{0.20f};
    float maxZoom{2.20f};
    float zoomStep{0.16f};
    float smoothTime{0.07f};
    bool showGrid{true};
    UICanvasGridStyle gridStyle{UICanvasGridStyle::Constellation};
    float gridSpacing{56.f};
    glm::vec4 contentBounds{0.f, 0.f, 0.f, 0.f}; // {0,0,0,0} = auto-computed from node bounds

    UISkillTreeRules rules{};
    std::vector<UISkillClusterDef> clusters{};
    std::vector<UISkillNodeDef> nodes{};
    std::vector<UISkillEdgeDef> edges{};

    // Callbacks (decoupled from game-specific stat math)
    std::function<void(flecs::entity tree, uint32_t spentPoints, uint32_t maxPoints)> onAllocationChanged{};
    std::function<void(flecs::entity tree, uint32_t nodeId, uint32_t newRank)> onNodeAllocated{};
    std::function<void(flecs::entity tree, uint32_t nodeId, uint32_t newRank)> onNodeRefunded{};
    std::function<void(flecs::entity tree, uint32_t plannedCost)> onPlanChanged{};
    std::function<void(flecs::entity tree, uint32_t socketNodeId, flecs::entity draggable)> onSocketDropped{};
    std::function<void(flecs::entity tree, uint32_t nodeId)> onNodeHovered{};
    std::function<void(flecs::entity tree, glm::vec2 pan, float zoom)> onViewportChanged{};
};

struct UISkillNodeRuntime {
    uint32_t id{0u};
    size_t defIndex{0u};
    float diameter{34.f};
    uint8_t shapeKind{UI::ShapeKind::RoundRect};
    glm::vec2 center{0.f, 0.f};

    flecs::entity root{};
    flecs::entity hit{};
    flecs::entity glowT{};
    flecs::entity glowM{};
    flecs::entity ringT{};
    flecs::entity ringM{};
    flecs::entity bodyT{};
    flecs::entity bodyM{};
    flecs::entity iconT{};
    flecs::entity iconM{};
    flecs::entity rankLod{};
    flecs::entity rankText{};

    bool socketOccupied{false};
    glm::vec4 socketGemColor{0.f, 0.f, 0.f, 0.f};
    UISkillNodeVisualState lastState{UISkillNodeVisualState::Locked};
};

struct UISkillEdgeRuntime {
    size_t defIndex{0u};
    uint32_t fromId{0u};
    uint32_t toId{0u};
    flecs::entity entity{};
};

struct UISkillClusterRuntime {
    size_t defIndex{0u};
    flecs::entity haloT{};
    flecs::entity haloM{};
    flecs::entity ringT{};
    flecs::entity ringM{};
    flecs::entity titleLod{};
    flecs::entity titleLabel{};
};

struct UISkillTreeState {
    flecs::entity canvas{};
    UI::UIGraphTopology topology{};

    std::vector<UISkillClusterRuntime> clusters{};
    std::vector<UISkillNodeRuntime> nodes{};
    std::unordered_map<uint32_t, size_t> nodeIndexById{};
    std::vector<UISkillEdgeRuntime> edges{};

    // Live allocation & speculative plan state
    std::unordered_map<uint32_t, uint32_t> ranks{};         // nodeId -> live rank (> 0)
    std::unordered_set<uint32_t> allocatedSet{};            // mirror of keys with rank > 0
    std::unordered_map<uint32_t, uint32_t> plannedRanks{};  // speculative plan mode ranks
    std::unordered_set<uint32_t> plannedSet{};

    uint32_t spentPoints{0u};
    uint32_t plannedExtraCost{0u};
    bool planMode{false};
    bool refundMode{false};

    // Undo / Redo history
    std::vector<UISkillTreeSnapshot> undoStack{};
    std::vector<UISkillTreeSnapshot> redoStack{};

    // Hover & search state
    uint32_t hoveredNodeId{UINT32_MAX};
    std::unordered_set<uint32_t> hoverPathSet{};
    std::unordered_set<uint32_t> refundPreviewSet{};
    std::string searchQuery{};
    std::vector<std::string> tagFilter{};
    std::vector<uint32_t> searchMatches{};
    std::unordered_set<uint32_t> searchMatchSet{};
    size_t searchMatchCursor{0u};

    glm::vec2 appliedSize{0.f, 0.f};
    uint32_t appliedThemeVersion{0u};
    bool lastDragActive{false};
    flecs::entity lastDragHoveredZone{};
    bool visualDirty{true};

    // --- Ergonomic Runtime Helpers ---
    uint32_t getRank(const uint32_t nodeId) const {
        const auto it = ranks.find(nodeId);
        return (it != ranks.end()) ? it->second : 0u;
    }

    uint32_t getEffectiveRank(const uint32_t nodeId) const {
        if (planMode) {
            const auto it = plannedRanks.find(nodeId);
            if (it != plannedRanks.end()) return it->second;
        }
        return getRank(nodeId);
    }

    UISkillTreeSnapshot exportAllocation() const {
        return UISkillTreeSnapshot{.ranks = ranks};
    }

    void pushUndoSnapshot() {
        undoStack.push_back(exportAllocation());
        if (undoStack.size() > 64u) undoStack.erase(undoStack.begin());
        redoStack.clear();
    }

    void setSearchQuery(const std::string& query) {
        if (searchQuery == query) return;
        searchQuery = query;
        searchMatches = topology.matchNodes(searchQuery, tagFilter);
        searchMatchSet.clear();
        searchMatchSet.insert(searchMatches.begin(), searchMatches.end());
        searchMatchCursor = 0u;
        visualDirty = true;
    }

    void setTagFilter(std::vector<std::string> tags) {
        tagFilter = std::move(tags);
        searchMatches = topology.matchNodes(searchQuery, tagFilter);
        searchMatchSet.clear();
        searchMatchSet.insert(searchMatches.begin(), searchMatches.end());
        searchMatchCursor = 0u;
        visualDirty = true;
    }

    // Smoothly focuses the internal UICanvas on the next (or previous) search match.
    uint32_t focusNextMatch(const float targetZoom = 1.05f) {
        if (searchMatches.empty() || !canvas.is_alive()) return UINT32_MAX;
        const uint32_t id = searchMatches[searchMatchCursor % searchMatches.size()];
        searchMatchCursor = (searchMatchCursor + 1u) % searchMatches.size();
        focusNode(id, targetZoom);
        return id;
    }

    uint32_t focusPrevMatch(const float targetZoom = 1.05f) {
        if (searchMatches.empty() || !canvas.is_alive()) return UINT32_MAX;
        searchMatchCursor = (searchMatchCursor + searchMatches.size() - 1u) % searchMatches.size();
        const uint32_t id = searchMatches[searchMatchCursor];
        focusNode(id, targetZoom);
        return id;
    }

    void focusNode(const uint32_t nodeId, const float targetZoom = 1.05f) {
        if (!canvas.is_alive()) return;
        const auto it = nodeIndexById.find(nodeId);
        if (it == nodeIndexById.end()) return;
        if (auto* cs = canvas.try_get_mut<UICanvasState>()) {
            cs->focusOn(nodes[it->second].center, targetZoom);
        }
    }

    void fitTree(const float padding = 64.f) {
        if (!canvas.is_alive() || nodes.empty()) return;
        glm::vec2 mn{1e9f}, mx{-1e9f};
        for (const auto& n : nodes) {
            const float r = n.diameter * 0.5f + 24.f;
            mn = glm::min(mn, n.center - glm::vec2(r));
            mx = glm::max(mx, n.center + glm::vec2(r));
        }
        if (auto* cs = canvas.try_get_mut<UICanvasState>()) {
            if (const auto* c = canvas.try_get<UICanvas>()) {
                cs->fitBounds(mn, mx, c->minZoom, c->maxZoom, padding);
            }
        }
    }

    void setSocketVisual(const uint32_t nodeId, const bool occupied, const glm::vec4 gemColor = {0.f, 0.f, 0.f, 0.f}) {
        const auto it = nodeIndexById.find(nodeId);
        if (it == nodeIndexById.end()) return;
        nodes[it->second].socketOccupied = occupied;
        nodes[it->second].socketGemColor = gemColor;
        visualDirty = true;
    }
};

struct UISkillTreeDirty {};

} // namespace Component
} // namespace Lu
