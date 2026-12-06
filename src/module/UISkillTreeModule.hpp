#pragma once

#include "flecs.h"
#include "UISkillTree.hpp"
#include "UICanvas.hpp"
#include "UIGraphEdge.hpp"
#include "UIGraphTopology.hpp"
#include "UITheme.hpp"
#include "UIWindow.hpp"
#include "UILabel.hpp"
#include "UIDragDrop.hpp"
#include "UITooltip.hpp"
#include "ClickBox2D.hpp"
#include "component/Transform2D.hpp"
#include "component/Transform2DGpu.hpp"
#include "component/Mesh2D.hpp"
#include "component/Text2D.hpp"
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace Lu {
namespace Module {

namespace UISkillTreeDetail {
    inline void destroyEntity(flecs::entity& e) {
        if (e.id() != 0 && e.is_alive()) e.destruct();
        e = flecs::entity{};
    }

    inline void destroyParts(Component::UISkillTreeState& s) {
        destroyEntity(s.canvas);
        s.clusters.clear();
        s.nodes.clear();
        s.nodeIndexById.clear();
        s.edges.clear();
    }

    inline float resolveNodeDiameter(const Component::UISkillNodeDef& d) {
        if (d.diameter > 0.f) return d.diameter;
        switch (d.tier) {
            case Component::UISkillNodeTier::Minor:    return 30.f;
            case Component::UISkillNodeTier::Notable:  return 48.f;
            case Component::UISkillNodeTier::Keystone: return 68.f;
            case Component::UISkillNodeTier::Start:    return 74.f;
            case Component::UISkillNodeTier::Mastery:  return 44.f;
            case Component::UISkillNodeTier::Socket:   return 58.f;
            case Component::UISkillNodeTier::Custom:   return 48.f;
        }
        return 34.f;
    }

    inline uint8_t resolveNodeShape(const Component::UISkillNodeDef& d) {
        if (d.shapeKind != 255u) return d.shapeKind;
        switch (d.tier) {
            case Component::UISkillNodeTier::Minor:    return UI::ShapeKind::RoundRect;
            case Component::UISkillNodeTier::Notable:  return UI::ShapeKind::Hexagon;
            case Component::UISkillNodeTier::Keystone: return UI::ShapeKind::Chamfer;
            case Component::UISkillNodeTier::Start:    return UI::ShapeKind::Hexagon;
            case Component::UISkillNodeTier::Mastery:  return UI::ShapeKind::RoundRect;
            case Component::UISkillNodeTier::Socket:   return UI::ShapeKind::Diamond;
            case Component::UISkillNodeTier::Custom:   return UI::ShapeKind::RoundRect;
        }
        return UI::ShapeKind::RoundRect;
    }

    inline Component::ClickShape clickShapeForKind(const uint8_t shapeKind) {
        if (shapeKind == UI::ShapeKind::Hexagon) return Component::ClickShape::Hexagon;
        if (shapeKind == UI::ShapeKind::RoundRect) return Component::ClickShape::Circle;
        return Component::ClickShape::Rect;
    }

    inline glm::vec4 resolveNodeAccent(const Component::UISkillTree& cfg,
                                       const Component::UISkillNodeDef& def,
                                       const Component::UITheme* th) {
        if (def.accentColor.a > 0.001f) return def.accentColor;
        if (def.clusterId != UINT32_MAX) {
            for (const auto& cl : cfg.clusters) {
                if (cl.id == def.clusterId && cl.accentColor.a > 0.001f) return cl.accentColor;
            }
        }
        return th ? th->accent : UI::srgb(0.24f, 0.76f, 0.98f, 1.f);
    }

    inline bool isMasteryUnlocked(const Component::UISkillTree& cfg,
                                  const Component::UISkillNodeDef& masteryDef,
                                  const std::unordered_set<uint32_t>& activeSet) {
        if (masteryDef.tier != Component::UISkillNodeTier::Mastery) return true;
        if (masteryDef.clusterId == UINT32_MAX) return true;
        for (const auto& n : cfg.nodes) {
            if (n.clusterId == masteryDef.clusterId &&
                n.tier == Component::UISkillNodeTier::Notable &&
                activeSet.count(n.id) > 0) {
                return true;
            }
        }
        return false;
    }

    inline void recomputeTotals(const Component::UISkillTree& cfg, Component::UISkillTreeState& s) {
        s.allocatedSet.clear();
        uint32_t liveCost = 0u;
        for (const auto& [id, rank] : s.ranks) {
            if (rank == 0u) continue;
            s.allocatedSet.insert(id);
            const auto it = s.nodeIndexById.find(id);
            if (it != s.nodeIndexById.end()) {
                const auto& def = cfg.nodes[s.nodes[it->second].defIndex];
                if (!def.startsAllocated) {
                    liveCost += rank * def.pointCost;
                }
            }
        }
        s.spentPoints = liveCost;

        s.plannedSet.clear();
        uint32_t extraPlanCost = 0u;
        if (s.planMode) {
            for (const auto& [id, rank] : s.plannedRanks) {
                if (rank == 0u) continue;
                s.plannedSet.insert(id);
                const uint32_t liveR = s.getRank(id);
                if (rank > liveR) {
                    const auto it = s.nodeIndexById.find(id);
                    if (it != s.nodeIndexById.end()) {
                        const auto& def = cfg.nodes[s.nodes[it->second].defIndex];
                        extraPlanCost += (rank - liveR) * def.pointCost;
                    }
                }
            }
        }
        s.plannedExtraCost = extraPlanCost;
    }

    inline const std::unordered_set<uint32_t>& activeSet(const Component::UISkillTreeState& s) {
        return s.planMode ? s.plannedSet : s.allocatedSet;
    }

    inline std::unordered_map<uint32_t, uint32_t>& activeRanks(Component::UISkillTreeState& s) {
        return s.planMode ? s.plannedRanks : s.ranks;
    }

    inline uint32_t activeSpent(const Component::UISkillTreeState& s) {
        return s.planMode ? (s.spentPoints + s.plannedExtraCost) : s.spentPoints;
    }

    // Computes nodes needed to reach `nodeId` (empty if already allocated or unreachable).
    inline std::vector<uint32_t> computeAllocationPath(const Component::UISkillTree& cfg,
                                                       const Component::UISkillTreeState& s,
                                                       const uint32_t nodeId) {
        const auto it = s.nodeIndexById.find(nodeId);
        if (it == s.nodeIndexById.end()) return {};
        const auto& def = cfg.nodes[s.nodes[it->second].defIndex];
        const auto& curSet = activeSet(s);

        if (curSet.count(nodeId) > 0) return {};

        if (def.tier == Component::UISkillNodeTier::Mastery) {
            if (isMasteryUnlocked(cfg, def, curSet)) return {nodeId};
            return {};
        }

        const auto path = s.topology.findShortestPath(nodeId, curSet, cfg.rules.traversalMode);
        if (!cfg.rules.allowMultiNodePathAllocation && path.size() > 1u) return {};
        return path;
    }

    inline uint32_t pathPointCost(const Component::UISkillTree& cfg,
                                  const Component::UISkillTreeState& s,
                                  const std::vector<uint32_t>& path) {
        uint32_t cost = 0u;
        for (const uint32_t id : path) {
            const auto it = s.nodeIndexById.find(id);
            if (it != s.nodeIndexById.end()) {
                cost += cfg.nodes[s.nodes[it->second].defIndex].pointCost;
            }
        }
        return cost;
    }

    inline std::unordered_set<uint32_t> computeRefundSet(const Component::UISkillTree& cfg,
                                                         const Component::UISkillTreeState& s,
                                                         const uint32_t nodeId) {
        const auto& curSet = activeSet(s);
        if (curSet.count(nodeId) == 0) return {};
        const auto it = s.nodeIndexById.find(nodeId);
        if (it == s.nodeIndexById.end()) return {};
        const auto& def = cfg.nodes[s.nodes[it->second].defIndex];
        if (cfg.rules.protectRootRefund && (def.isRoot || def.startsAllocated)) return {};

        if (def.tier == Component::UISkillNodeTier::Mastery) {
            return {nodeId};
        }

        auto deps = s.topology.collectDependentSubgraph(nodeId, curSet, cfg.rules.traversalMode);

        // Also check if removing `deps` would orphan any Mastery node in affected clusters.
        std::unordered_set<uint32_t> remaining;
        for (const uint32_t a : curSet) {
            if (deps.count(a) == 0) remaining.insert(a);
        }
        for (const auto& n : cfg.nodes) {
            if (n.tier == Component::UISkillNodeTier::Mastery &&
                remaining.count(n.id) > 0 &&
                !isMasteryUnlocked(cfg, n, remaining)) {
                deps.insert(n.id);
            }
        }
        return deps;
    }

    inline void refreshVisuals(flecs::world w, const Component::UISkillTree& cfg, Component::UISkillTreeState& s) {
        const auto* th = UI::Style::tryGetTheme(w);
        const glm::vec4 themeAccent  = th ? th->accent  : UI::srgb(0.24f, 0.76f, 0.98f, 1.f);
        const glm::vec4 themeSuccess = th ? th->success : UI::srgb(0.22f, 0.82f, 0.48f, 1.f);
        const glm::vec4 themeWarning = th ? th->warning : UI::srgb(0.96f, 0.74f, 0.20f, 1.f);
        const glm::vec4 themeDanger  = th ? th->danger  : UI::srgb(0.92f, 0.28f, 0.32f, 1.f);
        const glm::vec4 panelFill    = th ? th->panel.fill   : UI::srgb(0.09f, 0.12f, 0.18f, 1.f);
        const glm::vec4 panelBorder  = th ? th->panel.border : UI::srgb(0.26f, 0.36f, 0.48f, 1.f);
        const glm::vec4 textPrim     = th ? th->textPrimary  : UI::srgb(0.93f, 0.96f, 0.99f, 1.f);

        const auto& curSet = activeSet(s);
        const auto availSet = s.topology.computeAvailable(curSet, cfg.rules.traversalMode);
        const bool hasSearch = !s.searchQuery.empty() || !s.tagFilter.empty();

        // Check active drag-drop state so Socket UIDropZones show unmistakable drop-target & accept/reject feedback!
        const auto* dragCtx = w.try_get<Component::UIDragDropContext>();
        const bool dragActive = (dragCtx && dragCtx->dragging && dragCtx->activeDraggable.is_alive());
        uint32_t dragGroup = 0u;
        if (dragActive) {
            if (const auto* d = dragCtx->activeDraggable.try_get<Component::UIDraggable>()) {
                dragGroup = d->group;
            }
        }

        // 1. Update cluster rings & halos for theme changes
        for (auto& cl : s.clusters) {
            const auto& cdef = cfg.clusters[cl.defIndex];
            const glm::vec4 acc = (cdef.accentColor.a > 0.001f) ? cdef.accentColor : themeAccent;
            if (cl.haloM.is_alive()) {
                if (const auto* cur = cl.haloM.try_get<Component::Mesh2D>()) {
                    auto upd = *cur;
                    upd.color = glm::vec4(glm::vec3(acc), 0.075f);
                    if (upd.color != cur->color) cl.haloM.set<Component::Mesh2D>(upd);
                }
            }
            if (cl.ringM.is_alive()) {
                if (const auto* cur = cl.ringM.try_get<Component::Mesh2D>()) {
                    auto upd = *cur;
                    upd.extra = glm::vec4(glm::vec3(acc), 0.34f);
                    if (upd.extra != cur->extra) cl.ringM.set<Component::Mesh2D>(upd);
                }
            }
        }

        // 2. Update every skill node visual (zero rebuild!)
        for (auto& nr : s.nodes) {
            const auto& def = cfg.nodes[nr.defIndex];
            const uint32_t liveRank = s.getRank(nr.id);
            const uint32_t effRank  = s.getEffectiveRank(nr.id);
            const bool isLiveAlloc  = liveRank > 0u;
            const bool isPlannedOnly = s.planMode && (effRank > liveRank);
            const bool isAvail = (def.tier == Component::UISkillNodeTier::Mastery)
                ? (!isLiveAlloc && !isPlannedOnly && isMasteryUnlocked(cfg, def, curSet))
                : (availSet.count(nr.id) > 0);
            const bool inPath   = s.hoverPathSet.count(nr.id) > 0;
            const bool inRefund = s.refundPreviewSet.count(nr.id) > 0;
            const bool isMatch  = hasSearch && s.searchMatchSet.count(nr.id) > 0;
            const bool isHovered = (nr.id == s.hoveredNodeId);

            Component::UISkillNodeVisualState vs = Component::UISkillNodeVisualState::Locked;
            if (inRefund)          vs = Component::UISkillNodeVisualState::RefundPreview;
            else if (inPath)       vs = Component::UISkillNodeVisualState::PathPreview;
            else if (isMatch)      vs = Component::UISkillNodeVisualState::SearchMatch;
            else if (isPlannedOnly) vs = Component::UISkillNodeVisualState::Planned;
            else if (isLiveAlloc)  vs = Component::UISkillNodeVisualState::Allocated;
            else if (hasSearch)    vs = Component::UISkillNodeVisualState::SearchDimmed;
            else if (isAvail)      vs = Component::UISkillNodeVisualState::Available;

            nr.lastState = vs;

            const glm::vec4 nodeAccent = resolveNodeAccent(cfg, def, th);
            const float radius = (nr.shapeKind == UI::ShapeKind::RoundRect) ? (nr.diameter * 0.5f) : (nr.diameter * 0.22f);

            Component::UISurface surf{};
            surf.shapeKind = nr.shapeKind;
            surf.cornerRadius = radius;
            surf.gradient = 0.12f;
            surf.bevelStrength = 0.28f;
            surf.borderWidth = (def.tier == Component::UISkillNodeTier::Keystone || def.tier == Component::UISkillNodeTier::Start) ? 2.8f
                             : (def.tier == Component::UISkillNodeTier::Notable || def.tier == Component::UISkillNodeTier::Socket) ? 2.2f : 1.7f;

            glm::vec4 glowCol{0.f};
            float glowMargin = 14.f;
            float glowSoft = 10.f;
            float pulseSpeed = 0.f;
            glm::vec4 iconCol = textPrim;

            switch (vs) {
                case Component::UISkillNodeVisualState::Allocated:
                    surf.fill   = glm::vec4(glm::mix(glm::vec3(panelFill), glm::vec3(nodeAccent), 0.36f), 1.f);
                    surf.border = nodeAccent;
                    glowCol     = glm::vec4(glm::vec3(nodeAccent), (def.tier == Component::UISkillNodeTier::Keystone || def.tier == Component::UISkillNodeTier::Start) ? 0.68f : 0.44f);
                    pulseSpeed  = (def.tier == Component::UISkillNodeTier::Keystone || def.tier == Component::UISkillNodeTier::Start) ? 0.35f : 0.f;
                    break;
                case Component::UISkillNodeVisualState::Planned:
                    surf.fill   = glm::vec4(glm::mix(glm::vec3(panelFill), glm::vec3(themeSuccess), 0.26f), 1.f);
                    surf.border = glm::mix(nodeAccent, themeSuccess, 0.65f);
                    glowCol     = glm::vec4(glm::vec3(themeSuccess), 0.52f);
                    pulseSpeed  = 0.55f;
                    break;
                case Component::UISkillNodeVisualState::PathPreview:
                    surf.fill   = glm::vec4(glm::mix(glm::vec3(panelFill), glm::vec3(themeSuccess), 0.30f), 1.f);
                    surf.border = themeSuccess;
                    glowCol     = glm::vec4(glm::vec3(themeSuccess), 0.65f);
                    pulseSpeed  = 0.70f;
                    break;
                case Component::UISkillNodeVisualState::RefundPreview:
                    surf.fill   = glm::vec4(glm::mix(glm::vec3(panelFill), glm::vec3(themeDanger), 0.35f), 1.f);
                    surf.border = themeDanger;
                    glowCol     = glm::vec4(glm::vec3(themeDanger), 0.68f);
                    pulseSpeed  = 0.85f;
                    break;
                case Component::UISkillNodeVisualState::SearchMatch:
                    surf.fill   = glm::vec4(glm::mix(glm::vec3(panelFill), glm::vec3(themeWarning), 0.42f), 1.f);
                    surf.border = themeWarning;
                    glowCol     = glm::vec4(glm::vec3(themeWarning), 0.85f);
                    glowMargin  = 26.f;
                    glowSoft    = 18.f;
                    pulseSpeed  = 0.95f;
                    break;
                case Component::UISkillNodeVisualState::Available:
                    surf.fill   = glm::vec4(glm::vec3(panelFill) * 1.25f, 1.f);
                    surf.border = glm::mix(panelBorder, nodeAccent, 0.52f);
                    glowCol     = glm::vec4(glm::vec3(nodeAccent), 0.20f);
                    iconCol     = glm::vec4(glm::vec3(textPrim) * 0.86f, 0.92f);
                    break;
                case Component::UISkillNodeVisualState::SearchDimmed:
                    surf.fill   = glm::vec4(glm::vec3(panelFill) * 0.52f, 1.f);
                    surf.border = glm::vec4(glm::vec3(panelBorder) * 0.40f, 0.70f);
                    iconCol     = glm::vec4(glm::vec3(textPrim) * 0.32f, 0.50f);
                    break;
                default: // Locked / Disabled
                    surf.fill   = glm::vec4(glm::vec3(panelFill) * 0.74f, 1.f);
                    surf.border = glm::vec4(glm::vec3(panelBorder) * 0.70f, 0.90f);
                    surf.gradient = -0.04f;
                    iconCol     = glm::vec4(glm::vec3(textPrim) * 0.50f, 0.70f);
                    break;
            }

            if (def.tier == Component::UISkillNodeTier::Socket && nr.socketOccupied) {
                const glm::vec4 gem = (nr.socketGemColor.a > 0.001f) ? nr.socketGemColor : themeWarning;
                surf.fill = glm::vec4(glm::mix(glm::vec3(surf.fill), glm::vec3(gem), 0.58f), 1.f);
                surf.border = gem;
                glowCol = glm::vec4(glm::vec3(gem), 0.72f);
                pulseSpeed = 0.45f;
            }

            // Active drag-drop visual feedback on Socket UIDropZones:
            // - While dragging any compatible Rune/Jewel, all accepting sockets pulse with a bright target beacon.
            // - While hovering directly over a socket, it snaps to vivid green (accepted) or red (rejected).
            if (def.tier == Component::UISkillNodeTier::Socket && dragActive && nr.root.is_alive()) {
                if (const auto* dz = nr.root.try_get<Component::UIDropZone>()) {
                    const bool compatible = (dz->acceptMask & dragGroup) != 0u;
                    if (dz->hovered) {
                        const glm::vec4 fbCol = dz->accepted ? themeSuccess : themeDanger;
                        surf.fill = glm::vec4(glm::mix(glm::vec3(panelFill), glm::vec3(fbCol), 0.55f), 1.f);
                        surf.border = fbCol;
                        surf.borderWidth = 3.2f;
                        glowCol = glm::vec4(glm::vec3(fbCol), 0.95f);
                        glowMargin = 28.f;
                        glowSoft = 16.f;
                        pulseSpeed = 1.1f;
                    } else if (compatible) {
                        surf.fill = glm::vec4(glm::mix(glm::vec3(surf.fill), glm::vec3(themeWarning), 0.30f), 1.f);
                        surf.border = themeWarning;
                        surf.borderWidth = 2.8f;
                        glowCol = glm::vec4(glm::vec3(themeWarning), 0.78f);
                        glowMargin = 24.f;
                        glowSoft = 15.f;
                        pulseSpeed = 0.90f;
                    }
                }
            }

            if (isHovered) {
                surf.fill = glm::vec4(glm::min(glm::vec3(surf.fill) * 1.28f + glm::vec3(0.05f), glm::vec3(1.f)), 1.f);
                surf.border = glm::mix(surf.border, glm::vec4(1.f), 0.35f);
                glowCol.a = std::max(glowCol.a, 0.62f);
            }

            if (nr.bodyM.is_alive()) {
                if (const auto* cur = nr.bodyM.try_get<Component::Mesh2D>()) {
                    auto upd = *cur;
                    upd.color  = surf.fill;
                    upd.params = UI::Style::encodeSurfaceParams(surf);
                    upd.extra  = surf.border;
                    if (upd.color != cur->color || upd.params != cur->params || upd.extra != cur->extra) {
                        nr.bodyM.set<Component::Mesh2D>(upd);
                    }
                }
            }

            if (nr.glowT.is_alive() && nr.glowM.is_alive()) {
                const bool showGlow = (glowCol.a > 0.005f);
                const glm::vec2 targetPos = showGlow ? glm::vec2(-glowMargin) : glm::vec2(0.f);
                const glm::vec2 targetScale = showGlow ? glm::vec2(nr.diameter + 2.f * glowMargin) : glm::vec2(0.f);
                if (auto* gt = nr.glowT.try_get_mut<Component::Transform2D>()) {
                    if (gt->position != targetPos || gt->scale != targetScale) {
                        gt->position = targetPos;
                        gt->scale = targetScale;
                    }
                }
                if (showGlow) {
                    if (const auto* cur = nr.glowM.try_get<Component::Mesh2D>()) {
                        auto upd = *cur;
                        upd.color  = glowCol;
                        upd.params = {radius, glowMargin, glowSoft, static_cast<float>(nr.shapeKind) * 4.f};
                        upd.extra  = {pulseSpeed, 0.f, 0.55f, 0.f};
                        if (upd.color != cur->color || upd.params != cur->params || upd.extra != cur->extra) {
                            nr.glowM.set<Component::Mesh2D>(upd);
                        }
                    }
                }
            }

            if (nr.ringM.is_alive()) {
                if (const auto* cur = nr.ringM.try_get<Component::Mesh2D>()) {
                    auto upd = *cur;
                    upd.extra = (vs == Component::UISkillNodeVisualState::Allocated || vs == Component::UISkillNodeVisualState::SearchMatch || isHovered)
                        ? surf.border
                        : glm::vec4(glm::vec3(surf.border), 0.42f);
                    if (upd.extra != cur->extra) nr.ringM.set<Component::Mesh2D>(upd);
                }
            }

            if (nr.iconM.is_alive()) {
                if (const auto* cur = nr.iconM.try_get<Component::Mesh2D>()) {
                    auto upd = *cur;
                    upd.color = iconCol;
                    if (upd.color != cur->color) nr.iconM.set<Component::Mesh2D>(upd);
                }
            }

            if (nr.rankText.is_alive() && def.maxRank > 1u) {
                const std::string rankStr = std::to_string(effRank) + "/" + std::to_string(def.maxRank);
                if (auto* lbl = nr.rankText.try_get_mut<Component::UILabel>()) {
                    if (lbl->text != rankStr) lbl->text = rankStr;
                }
            }
        }

        // 3. Update every UIGraphEdge visual state (zero rebuild!)
        const bool showArrows = cfg.rules.showArrows ||
                                (cfg.rules.traversalMode == UI::UIGraphTraversalMode::AllPrerequisites);
        for (auto& er : s.edges) {
            if (!er.entity.is_alive()) continue;
            auto* ge = er.entity.try_get_mut<Component::UIGraphEdge>();
            if (!ge) continue;

            const bool fa = curSet.count(er.fromId) > 0;
            const bool ta = curSet.count(er.toId) > 0;
            const bool fl = s.allocatedSet.count(er.fromId) > 0;
            const bool tl = s.allocatedSet.count(er.toId) > 0;
            const bool fp = s.hoverPathSet.count(er.fromId) > 0;
            const bool tp = s.hoverPathSet.count(er.toId) > 0;
            const bool fr = s.refundPreviewSet.count(er.fromId) > 0;
            const bool tr = s.refundPreviewSet.count(er.toId) > 0;
            const bool fm = hasSearch && s.searchMatchSet.count(er.fromId) > 0;
            const bool tm = hasSearch && s.searchMatchSet.count(er.toId) > 0;

            ge->arrowHead = showArrows || cfg.edges[er.defIndex].directed;

            if ((fr && (tr || ta)) || (tr && (fr || fa))) {
                ge->visualState = Component::UIEdgeVisualState::Highlighted;
                ge->customColor = glm::vec4(glm::vec3(themeDanger), 0.96f);
            } else if ((fp && tp) || (fa && tp) || (ta && fp)) {
                ge->visualState = Component::UIEdgeVisualState::PathPreview;
                ge->customColor = {0.f, 0.f, 0.f, 0.f};
            } else if (hasSearch && (fm || tm)) {
                ge->visualState = Component::UIEdgeVisualState::Highlighted;
                ge->customColor = {0.f, 0.f, 0.f, 0.f};
            } else if (hasSearch) {
                ge->visualState = Component::UIEdgeVisualState::Dimmed;
                ge->customColor = {0.f, 0.f, 0.f, 0.f};
            } else if (fl && tl) {
                ge->visualState = Component::UIEdgeVisualState::Allocated;
                ge->customColor = {0.f, 0.f, 0.f, 0.f};
            } else if (fa && ta) {
                ge->visualState = Component::UIEdgeVisualState::PathPreview; // Planned edge
                ge->customColor = {0.f, 0.f, 0.f, 0.f};
            } else if (fa || ta) {
                ge->visualState = Component::UIEdgeVisualState::Available;
                ge->customColor = {0.f, 0.f, 0.f, 0.f};
            } else {
                ge->visualState = Component::UIEdgeVisualState::Locked;
                ge->customColor = {0.f, 0.f, 0.f, 0.f};
            }
        }
    }

    inline void populateCanvasContent(flecs::entity treeEnt,
                                      flecs::entity canvasEnt,
                                      flecs::entity edgeLayer,
                                      flecs::entity nodeLayer) {
        if (!treeEnt.is_alive()) return;
        const auto* cfg = treeEnt.try_get<Component::UISkillTree>();
        auto* st = treeEnt.try_get_mut<Component::UISkillTreeState>();
        if (!cfg || !st) return;

        flecs::world w = treeEnt.world();
        const auto* th = UI::Style::tryGetTheme(w);
        const flecs::entity quadMesh  = UI::Style::resolveMesh(w, flecs::entity{});
        const flecs::entity crispPipe = UI::Style::resolveSurfacePipeline(w, flecs::entity{}, 1.f);
        const flecs::entity glassPipe = UI::Style::resolveSurfacePipeline(w, flecs::entity{}, 0.5f);
        const flecs::entity softPipe  = UI::Style::resolveSoftPipeline(w, flecs::entity{});

        flecs::entity backdropLayer = edgeLayer;
        if (const auto* cs = canvasEnt.try_get<Component::UICanvasState>()) {
            if (cs->backdropLayer.is_alive()) backdropLayer = cs->backdropLayer;
        }

        // 1. Spawn cluster celestial rings, halos & macro-zoom titles
        st->clusters.clear();
        st->clusters.reserve(cfg->clusters.size());
        for (size_t ci = 0; ci < cfg->clusters.size(); ++ci) {
            const auto& cl = cfg->clusters[ci];
            Component::UISkillClusterRuntime cr{};
            cr.defIndex = ci;
            const glm::vec4 acc = (cl.accentColor.a > 0.001f)
                ? cl.accentColor
                : (th ? th->accent : UI::srgb(0.24f, 0.76f, 0.98f, 1.f));

            if (cl.showInnerHalo && quadMesh.id() != 0 && softPipe.id() != 0) {
                const float d = cl.radius * 2.25f;
                cr.haloT = w.entity().set(flecs::Parent{backdropLayer})
                    .set<Component::Transform2D>({.position = cl.center - glm::vec2(d * 0.5f), .positionZ = 0u, .scale = {d, d}})
                    .add<Component::Transform2DGpu>();
                cr.haloM = w.entity().set(flecs::Parent{cr.haloT})
                    .set(Component::Mesh2D{
                        .mesh = quadMesh,
                        .pipeline = softPipe,
                        .color = glm::vec4(glm::vec3(acc), 0.075f),
                        .params = {cl.radius, cl.radius * 0.14f, cl.radius * 0.35f, 0.f},
                        .extra = {0.f, 0.f, 0.55f, 0.f}
                    });
            }

            if (cl.showOuterRing && quadMesh.id() != 0 && glassPipe.id() != 0) {
                const float d = cl.radius * 2.f;
                Component::UISurface ringSurf{};
                ringSurf.fill = {0.f, 0.f, 0.f, 0.f};
                ringSurf.border = glm::vec4(glm::vec3(acc), 0.34f);
                ringSurf.cornerRadius = cl.radius;
                ringSurf.borderWidth = 1.6f;
                ringSurf.gradient = 0.f;
                ringSurf.bevelStrength = 0.f;
                cr.ringT = w.entity().set(flecs::Parent{backdropLayer})
                    .set<Component::Transform2D>({.position = cl.center - glm::vec2(cl.radius), .positionZ = 1u, .scale = {d, d}})
                    .add<Component::Transform2DGpu>();
                cr.ringM = w.entity().set(flecs::Parent{cr.ringT})
                    .set(Component::Mesh2D{
                        .mesh = quadMesh,
                        .pipeline = glassPipe,
                        .color = ringSurf.fill,
                        .params = UI::Style::encodeSurfaceParams(ringSurf),
                        .extra = ringSurf.border
                    });
            }

            if (!cl.title.empty()) {
                cr.titleLod = w.entity().set(flecs::Parent{backdropLayer})
                    .set<Component::Transform2D>({.position = cl.center + glm::vec2(-110.f, cl.radius + 8.f), .positionZ = 2u})
                    .add<Component::Transform2DGpu>()
                    .set<Component::UILodVisibility>({
                        .minZoom = cl.titleMinZoom,
                        .maxZoom = cl.titleMaxZoom,
                        .canvas = canvasEnt
                    });
                cr.titleLabel = w.entity().set(flecs::Parent{cr.titleLod})
                    .set<Component::Transform2D>({.positionZ = 1u})
                    .add<Component::Transform2DGpu>()
                    .set<Component::UILabel>({
                        .text = cl.title,
                        .fontSize = 16.f,
                        .color = glm::vec4(glm::mix(glm::vec3(acc), glm::vec3(1.f), 0.45f), 0.85f),
                        .align = TextAlign::Center,
                        .maxWidth = 220.f,
                        .dropShadow = true
                    });
            }
            st->clusters.push_back(cr);
        }

        // 2. Spawn lean skill nodes
        st->nodes.clear();
        st->nodeIndexById.clear();
        st->nodes.reserve(cfg->nodes.size());

        for (size_t ni = 0; ni < cfg->nodes.size(); ++ni) {
            const auto& def = cfg->nodes[ni];
            Component::UISkillNodeRuntime nr{};
            nr.id = def.id;
            nr.defIndex = ni;
            nr.diameter = resolveNodeDiameter(def);
            nr.shapeKind = resolveNodeShape(def);
            nr.center = def.position;

            const uint32_t tierZ =
                (def.tier == Component::UISkillNodeTier::Keystone || def.tier == Component::UISkillNodeTier::Start) ? 6u :
                (def.tier == Component::UISkillNodeTier::Notable || def.tier == Component::UISkillNodeTier::Socket) ? 4u : 2u;

            nr.root = w.entity().set(flecs::Parent{nodeLayer})
                .set<Component::Transform2D>({
                    .position = def.position - glm::vec2(nr.diameter * 0.5f),
                    .positionZ = tierZ
                })
                .add<Component::Transform2DGpu>()
                .set<Component::UIRect>({{nr.diameter, nr.diameter}});

            // Tooltip
            if (!def.title.empty() || !def.description.empty()) {
                std::string sub = def.subtitle;
                if (sub.empty()) {
                    switch (def.tier) {
                        case Component::UISkillNodeTier::Minor:    sub = "Minor Node"; break;
                        case Component::UISkillNodeTier::Notable:  sub = "Notable"; break;
                        case Component::UISkillNodeTier::Keystone: sub = "Keystone"; break;
                        case Component::UISkillNodeTier::Start:    sub = "Origin Crest"; break;
                        case Component::UISkillNodeTier::Mastery:  sub = "Cluster Mastery"; break;
                        case Component::UISkillNodeTier::Socket:   sub = "Rune / Jewel Socket"; break;
                        case Component::UISkillNodeTier::Custom:   sub = "Special Node"; break;
                    }
                }
                nr.root.set<Component::UITooltip>({
                    .title = def.title.empty() ? ("Node #" + std::to_string(def.id)) : def.title,
                    .subtitle = sub,
                    .body = def.description,
                    .accentColor = resolveNodeAccent(*cfg, def, th),
                    .delay = 0.14f
                });
            }

            // Hit-box child (0 GPU transforms!)
            nr.hit = w.entity().set(flecs::Parent{nr.root})
                .set<Component::ClickBox2D>({
                    .size = {nr.diameter, nr.diameter},
                    .enabled = true,
                    .shape = clickShapeForKind(nr.shapeKind),
                    .blockPointer = true,
                    .passThroughHover = false
                });

            // Soft glow layer (scaled to 0 when idle)
            if (quadMesh.id() != 0 && softPipe.id() != 0) {
                nr.glowT = w.entity().set(flecs::Parent{nr.root})
                    .set<Component::Transform2D>({.positionZ = 0u, .scale = {0.f, 0.f}})
                    .add<Component::Transform2DGpu>();
                nr.glowM = w.entity().set(flecs::Parent{nr.glowT})
                    .set(Component::Mesh2D{
                        .mesh = quadMesh,
                        .pipeline = softPipe,
                        .color = {0.f, 0.f, 0.f, 0.f}
                    });
            }

            // Double outer SDF ring for Keystone & Start crests
            if ((def.tier == Component::UISkillNodeTier::Keystone || def.tier == Component::UISkillNodeTier::Start) &&
                quadMesh.id() != 0 && glassPipe.id() != 0) {
                const float ringPad = 7.f;
                const float ringDia = nr.diameter + ringPad * 2.f;
                Component::UISurface ringSurf{};
                ringSurf.shapeKind = nr.shapeKind;
                ringSurf.cornerRadius = (nr.shapeKind == UI::ShapeKind::RoundRect) ? (ringDia * 0.5f) : (ringDia * 0.22f);
                ringSurf.fill = {0.f, 0.f, 0.f, 0.f};
                ringSurf.border = resolveNodeAccent(*cfg, def, th);
                ringSurf.borderWidth = 1.6f;
                ringSurf.gradient = 0.f;
                ringSurf.bevelStrength = 0.f;

                nr.ringT = w.entity().set(flecs::Parent{nr.root})
                    .set<Component::Transform2D>({.position = {-ringPad, -ringPad}, .positionZ = 0u, .scale = {ringDia, ringDia}})
                    .add<Component::Transform2DGpu>();
                nr.ringM = w.entity().set(flecs::Parent{nr.ringT})
                    .set(Component::Mesh2D{
                        .mesh = quadMesh,
                        .pipeline = glassPipe,
                        .color = ringSurf.fill,
                        .params = UI::Style::encodeSurfaceParams(ringSurf),
                        .extra = ringSurf.border
                    });
            }

            // Main node body (Pass 1 crisp SDF)
            if (quadMesh.id() != 0 && crispPipe.id() != 0) {
                nr.bodyT = w.entity().set(flecs::Parent{nr.root})
                    .set<Component::Transform2D>({.positionZ = 1u, .scale = {nr.diameter, nr.diameter}})
                    .add<Component::Transform2DGpu>();
                nr.bodyM = w.entity().set(flecs::Parent{nr.bodyT})
                    .set(Component::Mesh2D{
                        .mesh = quadMesh,
                        .pipeline = crispPipe,
                        .color = th ? th->panel.fill : UI::srgb(0.10f, 0.14f, 0.20f, 1.f)
                    });
            }

            // Optional SDF icon or texture icon inside node
            if ((def.iconKind != UI::IconKind::None || def.iconTexture.id() != 0) &&
                quadMesh.id() != 0 && glassPipe.id() != 0) {
                const float iconSz = nr.diameter * 0.52f;
                const float off = (nr.diameter - iconSz) * 0.5f;
                nr.iconT = w.entity().set(flecs::Parent{nr.root})
                    .set<Component::Transform2D>({.position = {off, off}, .positionZ = 2u, .scale = {iconSz, iconSz}})
                    .add<Component::Transform2DGpu>();
                nr.iconM = w.entity().set(flecs::Parent{nr.iconT})
                    .set(Component::Mesh2D{
                        .mesh = quadMesh,
                        .pipeline = glassPipe,
                        .texture = def.iconTexture,
                        .color = th ? th->textPrimary : glm::vec4(1.f),
                        .uvRect = def.iconUvRect,
                        .params = {0.f, 0.f, 0.f, static_cast<float>(def.iconKind) * 4.f}
                    });
            }

            // Multi-rank badge (LOD visible when zoom >= 0.50)
            if (def.maxRank > 1u) {
                nr.rankLod = w.entity().set(flecs::Parent{nr.root})
                    .set<Component::Transform2D>({.position = {-12.f, nr.diameter + 2.f}, .positionZ = 4u})
                    .add<Component::Transform2DGpu>()
                    .set<Component::UILodVisibility>({.minZoom = 0.50f, .maxZoom = 10.f, .canvas = canvasEnt});
                nr.rankText = w.entity().set(flecs::Parent{nr.rankLod})
                    .set<Component::Transform2D>({.positionZ = 1u})
                    .add<Component::Transform2DGpu>()
                    .set<Component::UILabel>({
                        .text = "0/" + std::to_string(def.maxRank),
                        .fontSize = 11.f,
                        .align = TextAlign::Center,
                        .maxWidth = nr.diameter + 24.f,
                        .dropShadow = true
                    });
            }

            // Socket tier: attach UIDropZone directly on nodeRoot!
            if (def.tier == Component::UISkillNodeTier::Socket) {
                const uint32_t sockId = def.id;
                nr.root.set<Component::UIDropZone>({
                    .size = {nr.diameter, nr.diameter},
                    .acceptMask = def.socketAcceptMask,
                    .onDrop = [treeEnt, sockId](flecs::entity, flecs::entity draggable) {
                        if (!treeEnt.is_alive()) return;
                        if (const auto* tc = treeEnt.try_get<Component::UISkillTree>(); tc && tc->onSocketDropped) {
                            tc->onSocketDropped(treeEnt, sockId, draggable);
                        }
                    }
                });
            }

            if (def.createNodeVisual) {
                def.createNodeVisual(nr.root, def, nr.diameter);
            }

            st->nodeIndexById.emplace(nr.id, st->nodes.size());
            st->nodes.push_back(nr);
        }

        // 3. Spawn UIGraphEdge connectors
        st->edges.clear();
        st->edges.reserve(cfg->edges.size());
        for (size_t ei = 0; ei < cfg->edges.size(); ++ei) {
            const auto& ed = cfg->edges[ei];
            const auto itA = st->nodeIndexById.find(ed.fromId);
            const auto itB = st->nodeIndexById.find(ed.toId);
            if (itA == st->nodeIndexById.end() || itB == st->nodeIndexById.end()) continue;

            auto edgeEnt = w.entity().set(flecs::Parent{edgeLayer})
                .set<Component::Transform2D>({.positionZ = 1u})
                .add<Component::Transform2DGpu>()
                .set<Component::UIGraphEdge>({
                    .from = st->nodes[itA->second].root,
                    .to   = st->nodes[itB->second].root,
                    .curve = ed.curve,
                    .curveBend = ed.curveBend,
                    .thickness = 2.8f,
                    .visualState = Component::UIEdgeVisualState::Locked,
                    .arrowHead = cfg->rules.showArrows || ed.directed
                });
            st->edges.push_back(Component::UISkillEdgeRuntime{
                .defIndex = ei, .fromId = ed.fromId, .toId = ed.toId, .entity = edgeEnt
            });
        }

        st->visualDirty = true;
    }

    inline void buildParts(flecs::entity e, const Component::UISkillTree& cfg) {
        if (auto* prev = e.try_get_mut<Component::UISkillTreeState>()) {
            destroyParts(*prev);
        }

        flecs::world w = e.world();
        const auto* th = UI::Style::tryGetTheme(w);

        Component::UISkillTreeState state{};
        state.appliedSize = glm::max(cfg.size, glm::vec2(128.f));
        state.appliedThemeVersion = th ? th->version : 0u;

        // Build topology & initial root allocations
        glm::vec2 mn{1e9f}, mx{-1e9f};
        for (const auto& n : cfg.nodes) {
            state.topology.addNode(n.id, n.title, n.subtitle + " " + n.description, n.tags);
            if (n.isRoot) state.topology.addRoot(n.id);
            if (n.startsAllocated || n.isRoot) {
                state.ranks[n.id] = 1u;
            }
            const float pad = resolveNodeDiameter(n) + 120.f;
            mn = glm::min(mn, n.position - glm::vec2(pad));
            mx = glm::max(mx, n.position + glm::vec2(pad));
        }
        for (const auto& ed : cfg.edges) {
            state.topology.addEdge(ed.fromId, ed.toId, ed.directed);
        }

        const glm::vec4 bounds = (cfg.contentBounds.z > cfg.contentBounds.x || cfg.contentBounds.w > cfg.contentBounds.y)
            ? cfg.contentBounds
            : (cfg.nodes.empty() ? glm::vec4{-800.f, -600.f, 800.f, 600.f} : glm::vec4{mn.x, mn.y, mx.x, mx.y});

        // Spawn internal UICanvas (its PreUpdate Build system runs right after Build UISkillTree!)
        state.canvas = w.entity().set(flecs::Parent{e})
            .set<Component::Transform2D>({.position = {0.f, 0.f}, .positionZ = 0u})
            .add<Component::Transform2DGpu>()
            .set<Component::UICanvas>({
                .size = state.appliedSize,
                .centerOriginOnInit = true,
                .initialZoom = cfg.initialZoom,
                .minZoom = cfg.minZoom,
                .maxZoom = cfg.maxZoom,
                .zoomStep = cfg.zoomStep,
                .smoothTime = cfg.smoothTime,
                .showGrid = cfg.showGrid,
                .gridStyle = cfg.gridStyle,
                .gridSpacing = cfg.gridSpacing,
                .contentBounds = bounds,
                .createContent = [e](flecs::entity canvasEnt, flecs::entity edgeLayer, flecs::entity nodeLayer) {
                    populateCanvasContent(e, canvasEnt, edgeLayer, nodeLayer);
                },
                .onViewportChanged = [e](flecs::entity, glm::vec2 pan, float zoom) {
                    if (!e.is_alive()) return;
                    if (const auto* c = e.try_get<Component::UISkillTree>(); c && c->onViewportChanged) {
                        c->onViewportChanged(e, pan, zoom);
                    }
                }
            });

        e.set<Component::UISkillTreeState>(state);
        e.set<Component::UIRect>({state.appliedSize});
    }
} // namespace UISkillTreeDetail

struct UISkillTree {
    explicit UISkillTree(flecs::world& world) {
        world.component<Component::UISkillTree>();
        world.component<Component::UISkillTreeState>();
        world.component<Component::UISkillTreeDirty>();

        // 1. Order-independent Dirty-Tag observer pair
        world.observer<const Component::UISkillTree>()
            .with<Component::Transform2D>().filter()
            .event(flecs::OnSet)
            .each([](flecs::entity e, const Component::UISkillTree&) {
                e.add<Component::UISkillTreeDirty>();
            });

        world.observer()
            .with<Component::UISkillTree>().filter()
            .with<Component::Transform2D>()
            .event(flecs::OnAdd)
            .each([](flecs::entity e) {
                e.add<Component::UISkillTreeDirty>();
            });

        // 2. Immediate PreUpdate Build System
        world.system<const Component::UISkillTree, const Component::Transform2D>("Build UISkillTree")
            .with<Component::UISkillTreeDirty>()
            .kind(flecs::PreUpdate)
            .immediate()
            .run([](flecs::iter& it) {
                struct Pending {
                    flecs::entity e;
                    Component::UISkillTree cfg;
                };
                std::vector<Pending> batch;
                while (it.next()) {
                    auto cfgs = it.field<const Component::UISkillTree>(0);
                    for (auto row : it) {
                        batch.push_back({it.entity(row), cfgs[row]});
                    }
                }
                for (auto& item : batch) {
                    if (!item.e.is_alive()) continue;
                    UISkillTreeDetail::buildParts(item.e, item.cfg);
                    item.e.remove<Component::UISkillTreeDirty>();
                }
            });

        // 3. Single multi-term OnRemove observer
        world.observer<const Component::Transform2D, const Component::UISkillTree>()
            .event(flecs::OnRemove)
            .each([](flecs::entity e, const Component::Transform2D&, const Component::UISkillTree&) {
                if (auto* st = e.try_get_mut<Component::UISkillTreeState>()) {
                    UISkillTreeDetail::destroyParts(*st);
                }
                e.remove<Component::UISkillTreeState>();
                e.remove<Component::UISkillTreeDirty>();
            });

        // 4. Per-frame Update: UIFillParent resize, node interaction, hover-path/refund previews, zero-rebuild visual sync
        world.system<Component::UISkillTree, Component::UISkillTreeState>("Update UISkillTree")
            .kind(flecs::OnUpdate)
            .each([](flecs::entity e, Component::UISkillTree& cfg, Component::UISkillTreeState& s) {
                flecs::world w = e.world();
                const auto* th = UI::Style::tryGetTheme(w);

                // (a) Optional UIFillParent live resize
                if (const auto* fill = e.try_get<Component::UIFillParent>()) {
                    if (flecs::entity p = e.parent(); p.is_valid()) {
                        if (const auto* pr = p.try_get<Component::UIRect>()) {
                            const glm::vec2 target = glm::max(pr->size - fill->inset * 2.f, glm::vec2(128.f, 96.f));
                            if (target != cfg.size) cfg.size = target;
                        }
                    }
                }
                const glm::vec2 desiredSize = glm::max(cfg.size, glm::vec2(128.f, 96.f));
                if (desiredSize != s.appliedSize) {
                    s.appliedSize = desiredSize;
                    if (s.canvas.is_alive()) {
                        if (auto* c = s.canvas.try_get_mut<Component::UICanvas>()) c->size = desiredSize;
                    }
                    e.set<Component::UIRect>({desiredSize});
                }

                // (b) Ensure totals are synced before handling input
                UISkillTreeDetail::recomputeTotals(cfg, s);

                // (c) Poll lean ClickBox2D events across all nodes in one tight pass
                for (const auto& nr : s.nodes) {
                    if (!nr.hit.is_alive()) continue;

                    if (nr.hit.has<Component::ClickBox2DHoveredEnter>()) {
                        s.hoveredNodeId = nr.id;
                        s.hoverPathSet.clear();
                        s.refundPreviewSet.clear();
                        const auto& curSet = UISkillTreeDetail::activeSet(s);
                        if (s.refundMode && curSet.count(nr.id) > 0) {
                            s.refundPreviewSet = UISkillTreeDetail::computeRefundSet(cfg, s, nr.id);
                        } else if (curSet.count(nr.id) == 0) {
                            const auto path = UISkillTreeDetail::computeAllocationPath(cfg, s, nr.id);
                            for (const uint32_t pid : path) s.hoverPathSet.insert(pid);
                        }
                        s.visualDirty = true;
                        if (cfg.onNodeHovered) cfg.onNodeHovered(e, nr.id);
                    }

                    if (nr.hit.has<Component::ClickBox2DHoveredExit>()) {
                        if (s.hoveredNodeId == nr.id) {
                            s.hoveredNodeId = UINT32_MAX;
                            s.hoverPathSet.clear();
                            s.refundPreviewSet.clear();
                            s.visualDirty = true;
                            if (cfg.onNodeHovered) cfg.onNodeHovered(e, UINT32_MAX);
                        }
                    }

                    const bool leftClick  = nr.hit.has<Component::ClickBox2DClicked>();
                    const bool rightClick = cfg.rules.allowRightClickRefund && nr.hit.has<Component::ClickBox2DRightClicked>();

                    if (leftClick && !s.refundMode) {
                        const auto& def = cfg.nodes[nr.defIndex];
                        auto& rMap = UISkillTreeDetail::activeRanks(s);
                        const uint32_t curRank = rMap.count(nr.id) ? rMap[nr.id] : 0u;
                        const uint32_t curSpent = UISkillTreeDetail::activeSpent(s);

                        if (curRank > 0u && curRank < def.maxRank) {
                            if (cfg.rules.maxPoints == 0u || curSpent + def.pointCost <= cfg.rules.maxPoints) {
                                if (!s.planMode) s.pushUndoSnapshot();
                                rMap[nr.id] = curRank + 1u;
                                UISkillTreeDetail::recomputeTotals(cfg, s);
                                s.visualDirty = true;
                                if (!s.planMode) {
                                    if (cfg.onNodeAllocated) cfg.onNodeAllocated(e, nr.id, curRank + 1u);
                                    if (cfg.onAllocationChanged) cfg.onAllocationChanged(e, s.spentPoints, cfg.rules.maxPoints);
                                } else if (cfg.onPlanChanged) {
                                    cfg.onPlanChanged(e, s.plannedExtraCost);
                                }
                            }
                        } else if (curRank == 0u) {
                            const auto path = UISkillTreeDetail::computeAllocationPath(cfg, s, nr.id);
                            const uint32_t cost = UISkillTreeDetail::pathPointCost(cfg, s, path);
                            if (!path.empty() && (cfg.rules.maxPoints == 0u || curSpent + cost <= cfg.rules.maxPoints)) {
                                if (!s.planMode) s.pushUndoSnapshot();
                                for (const uint32_t pid : path) rMap[pid] = 1u;
                                s.hoverPathSet.clear();
                                UISkillTreeDetail::recomputeTotals(cfg, s);
                                s.visualDirty = true;
                                if (!s.planMode) {
                                    for (const uint32_t pid : path) {
                                        if (cfg.onNodeAllocated) cfg.onNodeAllocated(e, pid, 1u);
                                    }
                                    if (cfg.onAllocationChanged) cfg.onAllocationChanged(e, s.spentPoints, cfg.rules.maxPoints);
                                } else if (cfg.onPlanChanged) {
                                    cfg.onPlanChanged(e, s.plannedExtraCost);
                                }
                            }
                        }
                    } else if (rightClick || (leftClick && s.refundMode)) {
                        auto& rMap = UISkillTreeDetail::activeRanks(s);
                        const uint32_t curRank = rMap.count(nr.id) ? rMap[nr.id] : 0u;
                        if (curRank > 1u) {
                            if (!s.planMode) s.pushUndoSnapshot();
                            rMap[nr.id] = curRank - 1u;
                            UISkillTreeDetail::recomputeTotals(cfg, s);
                            s.visualDirty = true;
                            if (!s.planMode) {
                                if (cfg.onNodeRefunded) cfg.onNodeRefunded(e, nr.id, curRank - 1u);
                                if (cfg.onAllocationChanged) cfg.onAllocationChanged(e, s.spentPoints, cfg.rules.maxPoints);
                            } else if (cfg.onPlanChanged) {
                                cfg.onPlanChanged(e, s.plannedExtraCost);
                            }
                        } else if (curRank == 1u) {
                            const auto deps = UISkillTreeDetail::computeRefundSet(cfg, s, nr.id);
                            const bool allowed = !deps.empty() && (cfg.rules.cascadeRefund || deps.size() == 1u);
                            if (allowed) {
                                if (!s.planMode) s.pushUndoSnapshot();
                                for (const uint32_t did : deps) rMap.erase(did);
                                s.refundPreviewSet.clear();
                                UISkillTreeDetail::recomputeTotals(cfg, s);
                                s.visualDirty = true;
                                if (!s.planMode) {
                                    for (const uint32_t did : deps) {
                                        if (cfg.onNodeRefunded) cfg.onNodeRefunded(e, did, 0u);
                                    }
                                    if (cfg.onAllocationChanged) cfg.onAllocationChanged(e, s.spentPoints, cfg.rules.maxPoints);
                                } else if (cfg.onPlanChanged) {
                                    cfg.onPlanChanged(e, s.plannedExtraCost);
                                }
                            }
                        }
                    }
                }

                // (d) Track active drag-drop transitions so Socket drop zones light up & respond live
                if (const auto* dragCtx = w.try_get<Component::UIDragDropContext>()) {
                    const bool nowDragging = dragCtx->dragging;
                    const flecs::entity nowHoveredZone = dragCtx->hoveredZone;
                    if (nowDragging != s.lastDragActive || nowHoveredZone != s.lastDragHoveredZone) {
                        s.lastDragActive = nowDragging;
                        s.lastDragHoveredZone = nowHoveredZone;
                        s.visualDirty = true;
                    }
                }

                // (e) Zero-rebuild visual refresh only when dirty or theme switched
                const uint32_t themeVer = th ? th->version : 0u;
                if (s.visualDirty || themeVer != s.appliedThemeVersion) {
                    s.visualDirty = false;
                    s.appliedThemeVersion = themeVer;
                    UISkillTreeDetail::refreshVisuals(w, cfg, s);
                }
            });
    }
};

} // namespace Module

namespace UI {
namespace SkillTree {

    inline void setPlanMode(flecs::entity tree, const bool enabled) {
        if (!tree.is_alive()) return;
        const auto* cfg = tree.try_get<Component::UISkillTree>();
        auto* s = tree.try_get_mut<Component::UISkillTreeState>();
        if (!cfg || !s || s->planMode == enabled) return;
        s->planMode = enabled;
        if (enabled) {
            s->plannedRanks = s->ranks;
        } else {
            s->plannedRanks.clear();
        }
        s->hoverPathSet.clear();
        s->refundPreviewSet.clear();
        Module::UISkillTreeDetail::recomputeTotals(*cfg, *s);
        s->visualDirty = true;
        if (cfg->onPlanChanged) cfg->onPlanChanged(tree, s->plannedExtraCost);
    }

    inline bool commitPlan(flecs::entity tree) {
        if (!tree.is_alive()) return false;
        const auto* cfg = tree.try_get<Component::UISkillTree>();
        auto* s = tree.try_get_mut<Component::UISkillTreeState>();
        if (!cfg || !s || !s->planMode) return false;
        if (cfg->rules.maxPoints > 0u && (s->spentPoints + s->plannedExtraCost) > cfg->rules.maxPoints) return false;

        s->pushUndoSnapshot();
        s->ranks = s->plannedRanks;
        s->planMode = false;
        s->plannedRanks.clear();
        Module::UISkillTreeDetail::recomputeTotals(*cfg, *s);
        s->visualDirty = true;
        if (cfg->onPlanChanged) cfg->onPlanChanged(tree, 0u);
        if (cfg->onAllocationChanged) cfg->onAllocationChanged(tree, s->spentPoints, cfg->rules.maxPoints);
        return true;
    }

    inline void clearPlan(flecs::entity tree) {
        if (!tree.is_alive()) return;
        const auto* cfg = tree.try_get<Component::UISkillTree>();
        auto* s = tree.try_get_mut<Component::UISkillTreeState>();
        if (!cfg || !s || !s->planMode) return;
        s->plannedRanks = s->ranks;
        Module::UISkillTreeDetail::recomputeTotals(*cfg, *s);
        s->visualDirty = true;
        if (cfg->onPlanChanged) cfg->onPlanChanged(tree, 0u);
    }

    inline bool undo(flecs::entity tree) {
        if (!tree.is_alive()) return false;
        const auto* cfg = tree.try_get<Component::UISkillTree>();
        auto* s = tree.try_get_mut<Component::UISkillTreeState>();
        if (!cfg || !s || s->undoStack.empty()) return false;
        s->redoStack.push_back(s->exportAllocation());
        s->ranks = s->undoStack.back().ranks;
        s->undoStack.pop_back();
        if (s->planMode) s->plannedRanks = s->ranks;
        Module::UISkillTreeDetail::recomputeTotals(*cfg, *s);
        s->visualDirty = true;
        if (cfg->onAllocationChanged) cfg->onAllocationChanged(tree, s->spentPoints, cfg->rules.maxPoints);
        return true;
    }

    inline bool redo(flecs::entity tree) {
        if (!tree.is_alive()) return false;
        const auto* cfg = tree.try_get<Component::UISkillTree>();
        auto* s = tree.try_get_mut<Component::UISkillTreeState>();
        if (!cfg || !s || s->redoStack.empty()) return false;
        s->undoStack.push_back(s->exportAllocation());
        s->ranks = s->redoStack.back().ranks;
        s->redoStack.pop_back();
        if (s->planMode) s->plannedRanks = s->ranks;
        Module::UISkillTreeDetail::recomputeTotals(*cfg, *s);
        s->visualDirty = true;
        if (cfg->onAllocationChanged) cfg->onAllocationChanged(tree, s->spentPoints, cfg->rules.maxPoints);
        return true;
    }

    inline void resetAll(flecs::entity tree) {
        if (!tree.is_alive()) return;
        const auto* cfg = tree.try_get<Component::UISkillTree>();
        auto* s = tree.try_get_mut<Component::UISkillTreeState>();
        if (!cfg || !s) return;
        s->pushUndoSnapshot();
        s->ranks.clear();
        for (const auto& n : cfg->nodes) {
            if (n.isRoot || n.startsAllocated) s->ranks[n.id] = 1u;
        }
        if (s->planMode) s->plannedRanks = s->ranks;
        s->hoverPathSet.clear();
        s->refundPreviewSet.clear();
        Module::UISkillTreeDetail::recomputeTotals(*cfg, *s);
        s->visualDirty = true;
        if (cfg->onAllocationChanged) cfg->onAllocationChanged(tree, s->spentPoints, cfg->rules.maxPoints);
    }

    inline void importAllocation(flecs::entity tree, const Component::UISkillTreeSnapshot& snap) {
        if (!tree.is_alive()) return;
        const auto* cfg = tree.try_get<Component::UISkillTree>();
        auto* s = tree.try_get_mut<Component::UISkillTreeState>();
        if (!cfg || !s) return;
        s->pushUndoSnapshot();
        s->ranks = snap.ranks;
        if (s->planMode) s->plannedRanks = s->ranks;
        Module::UISkillTreeDetail::recomputeTotals(*cfg, *s);
        s->visualDirty = true;
        if (cfg->onAllocationChanged) cfg->onAllocationChanged(tree, s->spentPoints, cfg->rules.maxPoints);
    }

} // namespace SkillTree
} // namespace UI

} // namespace Lu
