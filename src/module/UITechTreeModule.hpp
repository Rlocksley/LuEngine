#pragma once

#include "flecs.h"
#include "UITechTree.hpp"
#include "UICanvas.hpp"
#include "UIGraphEdge.hpp"
#include "UITooltip.hpp"
#include "UIWindow.hpp"
#include "UITheme.hpp"
#include "ClickBox2D.hpp"
#include "component/Transform2D.hpp"
#include "component/Transform2DGpu.hpp"
#include "component/Mesh2D.hpp"
#include "component/Text2D.hpp"
#include "component/Clip2D.hpp"
#include <algorithm>
#include <cmath>
#include <sstream>
#include <vector>

namespace Lu {
namespace Module {

namespace UITechTreeDetail {

    inline void destroyIfAlive(flecs::entity& e) {
        if (e.id() != 0 && e.is_alive()) e.destruct();
        e = flecs::entity{};
    }

    inline void destroyParts(Component::UITechTreeState& s) {
        destroyIfAlive(s.headerClip);
        destroyIfAlive(s.headerBarBgM);
        destroyIfAlive(s.headerBarBgT);
        destroyIfAlive(s.canvasEntity);
        s = Component::UITechTreeState{};
    }

    inline glm::vec2 computeNodePos(const Component::UITechTree& t, const uint32_t col, const uint32_t row) {
        const float colStride = t.cardSize.x + t.columnSpacing;
        const float rowStride = t.cardSize.y + t.rowSpacing;
        return {
            t.treePadding.x + static_cast<float>(col) * colStride,
            t.treePadding.y + static_cast<float>(row) * rowStride
        };
    }

    inline std::string formatTurnsMeta(const Component::UITechTree& t,
                                       const Component::UITechNodeDef& def,
                                       const Component::UITechNodeStatus status) {
        if (status == Component::UITechNodeStatus::Completed) {
            return "COMPLETED";
        }
        const float rem = std::max(0.f, def.cost - def.progress);
        const float rate = std::max(1.f, t.yieldPerTurn);
        const int turns = std::max(1, static_cast<int>(std::ceil(rem / rate)));
        std::string s = std::to_string(turns) + (turns == 1 ? " Turn" : " Turns");
        if (def.boosted) s += "  [" + t.boostLabel + "]";
        else if (status == Component::UITechNodeStatus::Researching) s += "  [ACTIVE]";
        return s;
    }

    inline void syncStickyHeaders(const Component::UITechTree& t,
                                  Component::UITechTreeState& s,
                                  const glm::vec2 worldPos,
                                  const glm::vec2 worldScale,
                                  const glm::vec2 pan,
                                  const float zoom) {
        const Component::Clip2D clip{
            .position = worldPos,
            .size = glm::vec2(t.size.x, t.eraHeaderHeight) * worldScale,
            .mode = Component::Clip2DMode::Intersect
        };
        if (s.headerClip.is_alive() && (clip.position != s.appliedHeaderClip.position || clip.size != s.appliedHeaderClip.size)) {
            s.appliedHeaderClip = clip;
            if (auto* c = s.headerClip.try_get_mut<Component::Clip2D>()) {
                c->position = clip.position;
                c->size = clip.size;
            } else {
                s.headerClip.set<Component::Clip2D>(clip);
            }
        }

        for (auto& eh : s.eraHeaders) {
            const float sx = pan.x + eh.canvasStartX * zoom;
            const float sw = std::max(40.f, eh.canvasWidth * zoom);
            if (eh.bgT.is_alive()) {
                if (auto* tr = eh.bgT.try_get_mut<Component::Transform2D>()) {
                    tr->position = {sx, 0.f};
                    tr->scale = {sw - 2.f, t.eraHeaderHeight};
                }
            }
            if (eh.accentT.is_alive()) {
                if (auto* tr = eh.accentT.try_get_mut<Component::Transform2D>()) {
                    tr->position = {sx, t.eraHeaderHeight - 2.5f};
                    tr->scale = {sw - 2.f, 2.5f};
                }
            }
            if (eh.labelT.is_alive()) {
                if (auto* tr = eh.labelT.try_get_mut<Component::Transform2D>()) {
                    // Keep title comfortably inside visible portion of the band
                    const float clampedX = std::clamp(sx + 14.f, std::max(14.f, sx + 14.f), std::max(14.f, sx + sw - 120.f));
                    tr->position = {clampedX, (t.eraHeaderHeight - 13.f) * 0.5f};
                }
            }
        }
    }

    inline void refreshVisuals(flecs::world w,
                               const Component::UITechTree& t,
                               Component::UITechTreeState& s) {
        const auto* th = UI::Style::tryGetTheme(w);
        const glm::vec4 accent = (t.accentColor.a > 0.001f) ? t.accentColor : (th ? th->accent : UI::srgb(0.84f, 0.68f, 0.30f, 1.f));
        const glm::vec4 successCol = th ? th->success : UI::srgb(0.30f, 0.78f, 0.44f, 1.f);
        const glm::vec4 warnCol = th ? th->warning : UI::srgb(0.95f, 0.70f, 0.22f, 1.f);
        const glm::vec4 panelFill = th ? th->panelElevated.fill : UI::srgb(0.11f, 0.16f, 0.25f, 1.f);
        const glm::vec4 panelBorder = th ? th->panel.border : UI::srgb(0.36f, 0.44f, 0.54f, 1.f);
        const glm::vec4 textPri = th ? th->textPrimary : UI::srgb(0.95f, 0.93f, 0.86f, 1.f);
        const glm::vec4 textMut = th ? th->textMuted : UI::srgb(0.65f, 0.62f, 0.54f, 1.f);

        // Compute queue index map
        std::unordered_map<uint32_t, int32_t> queuePos;
        for (size_t i = 0; i < s.researchQueue.size(); ++i) {
            queuePos[s.researchQueue[i]] = static_cast<int32_t>(i) + 1;
        }

        const auto available = s.topology.computeAvailable(s.completed, UI::UIGraphTraversalMode::AllPrerequisites);

        for (auto& nr : s.nodeRuntimes) {
            const auto& def = t.nodes[nr.defIndex];
            auto qIt = queuePos.find(nr.id);
            nr.queueOrder = (qIt != queuePos.end()) ? qIt->second : -1;

            if (s.completed.count(nr.id) > 0u) {
                nr.status = Component::UITechNodeStatus::Completed;
            } else if (nr.queueOrder == 1) {
                nr.status = Component::UITechNodeStatus::Researching;
            } else if (nr.queueOrder > 1) {
                nr.status = Component::UITechNodeStatus::Queued;
            } else if (available.count(nr.id) > 0u) {
                nr.status = Component::UITechNodeStatus::Available;
            } else {
                nr.status = Component::UITechNodeStatus::Locked;
            }

            const bool preview = (s.previewNodes.count(nr.id) > 0u);
            nr.inPreview = preview;

            // Derive card surface colors by status
            glm::vec4 fill = panelFill;
            glm::vec4 border = panelBorder;
            glm::vec4 stripe = panelBorder;
            glm::vec4 glowCol{0.f};
            float pulse = 0.f;

            switch (nr.status) {
                case Component::UITechNodeStatus::Completed:
                    fill   = glm::mix(panelFill, successCol, 0.16f);
                    border = successCol;
                    stripe = successCol;
                    glowCol = glm::vec4(glm::vec3(successCol), nr.hovered ? 0.40f : 0.16f);
                    break;
                case Component::UITechNodeStatus::Researching:
                    fill   = glm::mix(panelFill, accent, 0.22f);
                    border = accent;
                    stripe = accent;
                    glowCol = glm::vec4(glm::vec3(accent), 0.52f);
                    pulse = 0.9f;
                    break;
                case Component::UITechNodeStatus::Queued:
                    fill   = glm::mix(panelFill, warnCol, 0.14f);
                    border = warnCol;
                    stripe = warnCol;
                    glowCol = glm::vec4(glm::vec3(warnCol), nr.hovered ? 0.42f : 0.22f);
                    break;
                case Component::UITechNodeStatus::Available:
                    fill   = panelFill;
                    border = nr.hovered ? accent : glm::mix(panelBorder, accent, 0.50f);
                    stripe = accent;
                    glowCol = glm::vec4(glm::vec3(accent), nr.hovered ? 0.36f : 0.10f);
                    break;
                case Component::UITechNodeStatus::Locked:
                    fill   = glm::vec4(glm::vec3(panelFill) * 0.72f, 0.94f);
                    border = glm::vec4(glm::vec3(panelBorder) * 0.55f, 0.75f);
                    stripe = glm::vec4(glm::vec3(panelBorder) * 0.45f, 0.65f);
                    glowCol = glm::vec4(0.f);
                    break;
            }

            if (preview && nr.status != Component::UITechNodeStatus::Completed) {
                border = warnCol;
                glowCol = glm::vec4(glm::vec3(warnCol), 0.48f);
                pulse = 1.1f;
            }

            if (nr.bodyM.is_alive()) {
                if (const auto* m = nr.bodyM.try_get<Component::Mesh2D>()) {
                    auto nextM = *m;
                    Component::UISurface surf = th ? th->panelElevated : Component::UISurface{};
                    surf.fill = fill;
                    surf.border = border;
                    surf.cornerRadius = 8.f;
                    surf.borderWidth = (nr.status == Component::UITechNodeStatus::Researching || preview || nr.hovered) ? 2.2f : 1.5f;
                    nextM.color = fill;
                    nextM.params = UI::Style::encodeSurfaceParams(surf);
                    nextM.extra = border;
                    nr.bodyM.set<Component::Mesh2D>(nextM);
                }
            }
            if (nr.accentM.is_alive()) {
                if (const auto* m = nr.accentM.try_get<Component::Mesh2D>()) {
                    auto nextM = *m;
                    nextM.color = stripe;
                    nr.accentM.set<Component::Mesh2D>(nextM);
                }
            }
            if (nr.iconM.is_alive()) {
                if (const auto* m = nr.iconM.try_get<Component::Mesh2D>()) {
                    auto nextM = *m;
                    nextM.color = (nr.status == Component::UITechNodeStatus::Locked && !preview) ? textMut : stripe;
                    nr.iconM.set<Component::Mesh2D>(nextM);
                }
            }
            if (nr.glowT.is_alive() && nr.glowM.is_alive()) {
                const bool showGlow = (glowCol.a > 0.01f);
                if (auto* tr = nr.glowT.try_get_mut<Component::Transform2D>()) {
                    tr->scale = showGlow ? (t.cardSize + glm::vec2(24.f)) : glm::vec2(0.f);
                }
                if (showGlow) {
                    if (const auto* m = nr.glowM.try_get<Component::Mesh2D>()) {
                        auto nextM = *m;
                        nextM.color = glowCol;
                        nextM.extra.x = pulse;
                        nr.glowM.set<Component::Mesh2D>(nextM);
                    }
                }
            }

            if (nr.titleLeaf.is_alive()) {
                if (const auto* txt = nr.titleLeaf.try_get<Component::Text2D>()) {
                    auto nextT = *txt;
                    nextT.color = (nr.status == Component::UITechNodeStatus::Locked && !preview) ? textMut : textPri;
                    nr.titleLeaf.set<Component::Text2D>(nextT);
                }
            }
            if (nr.metaLeaf.is_alive()) {
                if (const auto* txt = nr.metaLeaf.try_get<Component::Text2D>()) {
                    auto nextT = *txt;
                    nextT.text = formatTurnsMeta(t, def, nr.status);
                    nextT.color = (nr.status == Component::UITechNodeStatus::Completed) ? successCol
                        : (def.boosted ? warnCol : textMut);
                    nr.metaLeaf.set<Component::Text2D>(nextT);
                }
            }

            // Progress bar fill
            const float progFrac = (nr.status == Component::UITechNodeStatus::Completed)
                ? 1.f
                : std::clamp(def.progress / std::max(1.f, def.cost), 0.f, 1.f);
            const float barMaxW = std::max(20.f, t.cardSize.x - 24.f);
            if (nr.barFillT.is_alive()) {
                if (auto* tr = nr.barFillT.try_get_mut<Component::Transform2D>()) {
                    tr->scale = {barMaxW * progFrac, 6.f};
                }
            }
            if (nr.barFillM.is_alive()) {
                if (const auto* m = nr.barFillM.try_get<Component::Mesh2D>()) {
                    auto nextM = *m;
                    nextM.color = (nr.status == Component::UITechNodeStatus::Completed) ? successCol
                        : (nr.status == Component::UITechNodeStatus::Researching ? accent : warnCol);
                    nr.barFillM.set<Component::Mesh2D>(nextM);
                }
            }

            // Numbered queue badge
            const bool showBadge = (nr.queueOrder > 0);
            if (nr.queueBadgeT.is_alive()) {
                if (auto* tr = nr.queueBadgeT.try_get_mut<Component::Transform2D>()) {
                    tr->scale = showBadge ? glm::vec2(22.f, 22.f) : glm::vec2(0.f);
                }
            }
            if (nr.queueBadgeM.is_alive() && showBadge) {
                if (const auto* m = nr.queueBadgeM.try_get<Component::Mesh2D>()) {
                    auto nextM = *m;
                    nextM.color = (nr.queueOrder == 1) ? accent : warnCol;
                    nr.queueBadgeM.set<Component::Mesh2D>(nextM);
                }
            }
            if (nr.queueTextLeaf.is_alive()) {
                if (const auto* txt = nr.queueTextLeaf.try_get<Component::Text2D>()) {
                    auto nextT = *txt;
                    nextT.text = showBadge ? std::to_string(nr.queueOrder) : "";
                    nr.queueTextLeaf.set<Component::Text2D>(nextT);
                }
            }
        }

        // Update UIGraphEdge visual states
        for (auto& er : s.edgeRuntimes) {
            if (!er.edgeEntity.is_alive()) continue;
            auto* edge = er.edgeEntity.try_get_mut<Component::UIGraphEdge>();
            if (!edge) continue;

            const bool fromDone = (s.completed.count(er.fromId) > 0u);
            const bool toDone   = (s.completed.count(er.toId) > 0u);
            const bool toPreview = (s.previewNodes.count(er.toId) > 0u) && (fromDone || s.previewNodes.count(er.fromId) > 0u);
            const bool toQueued = (queuePos.count(er.toId) > 0u) && (fromDone || queuePos.count(er.fromId) > 0u);

            if (toPreview) {
                edge->visualState = Component::UIEdgeVisualState::PathPreview;
            } else if (fromDone && toDone) {
                edge->visualState = Component::UIEdgeVisualState::Allocated;
            } else if (toQueued) {
                edge->visualState = Component::UIEdgeVisualState::Highlighted;
            } else if (fromDone) {
                edge->visualState = Component::UIEdgeVisualState::Available;
            } else {
                edge->visualState = Component::UIEdgeVisualState::Locked;
            }
        }
    }

    inline void buildParts(flecs::entity e, const Component::UITechTree& t) {
        if (auto* prev = e.try_get_mut<Component::UITechTreeState>()) {
            destroyParts(*prev);
        }

        flecs::world w = e.world();
        const auto* th = UI::Style::tryGetTheme(w);
        const flecs::entity quad = UI::Style::resolveMesh(w, {});
        const flecs::entity glassPipe = UI::Style::resolveSurfacePipeline(w, {}, 0.5f);
        const flecs::entity crispPipe = UI::Style::resolveSurfacePipeline(w, {}, 1.f);
        const flecs::entity softPipe = UI::Style::resolveSoftPipeline(w, {});
        const flecs::entity font = UI::Style::resolveFont(w, {});
        const flecs::entity fontPipe = UI::Style::resolveFontPipeline(w, {});

        Component::UITechTreeState s{};
        s.appliedSize = t.size;
        s.appliedThemeVersion = th ? th->version : 0u;

        // Build topology
        uint32_t maxCol = 0u, maxRow = 0u;
        for (const auto& def : t.nodes) {
            s.topology.addNode(def.id, def.name, def.subtitle + " " + def.description);
            if (def.completed) s.completed.insert(def.id);
            maxCol = std::max(maxCol, def.column);
            maxRow = std::max(maxRow, def.row);
        }
        for (const uint32_t cid : t.initialCompleted) s.completed.insert(cid);
        for (const auto& def : t.nodes) {
            for (const uint32_t pre : def.prerequisites) {
                s.topology.addEdge(pre, def.id, true);
            }
        }
        for (const uint32_t qid : t.initialQueue) {
            if (s.completed.count(qid) == 0u && s.topology.hasNode(qid)) {
                s.researchQueue.push_back(qid);
            }
        }

        const float colStride = t.cardSize.x + t.columnSpacing;
        const float rowStride = t.cardSize.y + t.rowSpacing;
        const float totalW = t.treePadding.x * 2.f + static_cast<float>(maxCol + 1u) * colStride;
        const float totalH = t.treePadding.y * 2.f + static_cast<float>(maxRow + 1u) * rowStride;
        const glm::vec2 canvasSz{t.size.x, std::max(80.f, t.size.y - t.eraHeaderHeight)};

        // Sticky top Era header bar background + clipped strip
        if (quad.id() != 0 && glassPipe.id() != 0) {
            s.headerBarBgT = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.positionZ = 35u, .scale = {t.size.x, t.eraHeaderHeight}})
                .add<Component::Transform2DGpu>();
            s.headerBarBgM = w.entity().set(flecs::Parent{s.headerBarBgT})
                .set(Component::Mesh2D{
                    .mesh = quad, .pipeline = glassPipe,
                    .color = th ? glm::vec4(glm::vec3(th->panel.fill), 0.96f) : UI::srgb(0.08f, 0.11f, 0.18f, 0.96f)
                });
        }

        s.headerClip = w.entity().set(flecs::Parent{e})
            .set<Component::Clip2D>({.position = {0.f, 0.f}, .size = {t.size.x, t.eraHeaderHeight}, .mode = Component::Clip2DMode::Intersect});
        s.headerStrip = w.entity().set(flecs::Parent{s.headerClip})
            .set<Component::Transform2D>({.positionZ = 38u})
            .add<Component::Transform2DGpu>();

        for (size_t ei = 0; ei < t.eras.size(); ++ei) {
            const auto& era = t.eras[ei];
            const float startX = (era.startColumn == 0u)
                ? 0.f
                : (t.treePadding.x + static_cast<float>(era.startColumn) * colStride - t.columnSpacing * 0.5f);
            const float width = static_cast<float>(era.columnCount) * colStride +
                                ((era.startColumn == 0u) ? (t.treePadding.x - t.columnSpacing * 0.5f) : 0.f);
            const glm::vec4 eraAcc = (era.accentColor.a > 0.001f) ? era.accentColor : (th ? th->accent : UI::srgb(0.84f, 0.68f, 0.30f, 1.f));

            Component::UITechEraHeaderRuntime eh{};
            eh.eraIndex = ei;
            eh.canvasStartX = startX;
            eh.canvasWidth = width;

            if (quad.id() != 0 && glassPipe.id() != 0) {
                eh.bgT = w.entity().set(flecs::Parent{s.headerStrip})
                    .set<Component::Transform2D>({.position = {startX, 0.f}, .positionZ = 1u, .scale = {width - 2.f, t.eraHeaderHeight}})
                    .add<Component::Transform2DGpu>();
                eh.bgM = w.entity().set(flecs::Parent{eh.bgT})
                    .set(Component::Mesh2D{
                        .mesh = quad, .pipeline = glassPipe,
                        .color = glm::vec4(glm::vec3(eraAcc) * 0.22f, (ei % 2u == 0u) ? 0.45f : 0.28f)
                    });

                eh.accentT = w.entity().set(flecs::Parent{s.headerStrip})
                    .set<Component::Transform2D>({.position = {startX, t.eraHeaderHeight - 2.5f}, .positionZ = 2u, .scale = {width - 2.f, 2.5f}})
                    .add<Component::Transform2DGpu>();
                eh.accentM = w.entity().set(flecs::Parent{eh.accentT})
                    .set(Component::Mesh2D{.mesh = quad, .pipeline = glassPipe, .color = eraAcc});
            }
            if (font.id() != 0 && fontPipe.id() != 0) {
                eh.labelT = w.entity().set(flecs::Parent{s.headerStrip})
                    .set<Component::Transform2D>({.position = {startX + 14.f, (t.eraHeaderHeight - 13.f) * 0.5f}, .positionZ = 3u})
                    .add<Component::Transform2DGpu>();
                eh.labelLeaf = w.entity().set(flecs::Parent{eh.labelT})
                    .set(Component::Text2D{
                        .text = era.name, .font = font, .pipeline = fontPipe,
                        .color = eraAcc, .size = 13.f, .align = Lu::TextAlign::Left
                    });
            }
            s.eraHeaders.push_back(eh);
        }

        // Internal UICanvas
        s.canvasEntity = w.entity().set(flecs::Parent{e})
            .set<Component::Transform2D>({.position = {0.f, t.eraHeaderHeight}, .positionZ = 2u})
            .add<Component::Transform2DGpu>()
            .set(Component::UICanvas{
                .size = canvasSz,
                .centerOriginOnInit = false,
                .initialPan = {16.f, 8.f},
                .initialZoom = 1.f,
                .minZoom = 0.55f,
                .maxZoom = 1.45f,
                .zoomStep = 0.12f,
                .smoothTime = 0.07f,
                .showBackground = true,
                .useThemeBackground = true,
                .showGrid = true,
                .gridStyle = Component::UICanvasGridStyle::Cartesian,
                .gridSpacing = 64.f,
                .gridMajorEvery = 4.f,
                .originAxesAlpha = 0.f,
                .contentBounds = {-80.f, -40.f, totalW + 120.f, totalH + 120.f},
                .createContent = [e](flecs::entity canvas, flecs::entity edgeLayer, flecs::entity nodeLayer) {
                    if (!e.is_alive()) return;
                    const auto* tree = e.try_get<Component::UITechTree>();
                    auto* st = e.try_get_mut<Component::UITechTreeState>();
                    const auto* cs = canvas.try_get<Component::UICanvasState>();
                    if (!tree || !st) return;

                    flecs::world cw = canvas.world();
                    const auto* cth = UI::Style::tryGetTheme(cw);
                    const flecs::entity cQuad = UI::Style::resolveMesh(cw, {});
                    const flecs::entity cGlass = UI::Style::resolveSurfacePipeline(cw, {}, 0.5f);
                    const flecs::entity cCrisp = UI::Style::resolveSurfacePipeline(cw, {}, 1.f);
                    const flecs::entity cSoft = UI::Style::resolveSoftPipeline(cw, {});
                    const flecs::entity cFont = UI::Style::resolveFont(cw, {});
                    const flecs::entity cFontPipe = UI::Style::resolveFontPipeline(cw, {});

                    // Era background bands on backdropLayer
                    flecs::entity bandParent = (cs && cs->backdropLayer.is_alive()) ? cs->backdropLayer : edgeLayer;
                    const float bandH = std::max(tree->size.y * 2.f, 900.f);
                    for (size_t ei = 0; ei < st->eraHeaders.size(); ++ei) {
                        const auto& eh = st->eraHeaders[ei];
                        const auto& era = tree->eras[ei];
                        const glm::vec4 eraAcc = (era.accentColor.a > 0.001f) ? era.accentColor : (cth ? cth->accent : UI::srgb(0.84f, 0.68f, 0.30f, 1.f));
                        if (cQuad.id() != 0 && cGlass.id() != 0) {
                            auto bT = cw.entity().set(flecs::Parent{bandParent})
                                .set<Component::Transform2D>({.position = {eh.canvasStartX, -60.f}, .positionZ = 0u, .scale = {eh.canvasWidth - 2.f, bandH}})
                                .add<Component::Transform2DGpu>();
                            cw.entity().set(flecs::Parent{bT})
                                .set(Component::Mesh2D{
                                    .mesh = cQuad, .pipeline = cGlass,
                                    .color = glm::vec4(glm::vec3(eraAcc) * 0.18f, (ei % 2u == 0u) ? 0.14f : 0.06f)
                                });
                            st->eraBands.push_back(bT);
                        }
                    }

                    // Spawn Tech Cards
                    st->nodeRuntimes.clear();
                    st->idToRuntime.clear();
                    st->nodeRuntimes.reserve(tree->nodes.size());

                    const glm::vec4 textPri = cth ? cth->textPrimary : UI::srgb(0.95f, 0.93f, 0.86f, 1.f);
                    const glm::vec4 textMut = cth ? cth->textMuted : UI::srgb(0.65f, 0.62f, 0.54f, 1.f);
                    const glm::vec4 accent = (tree->accentColor.a > 0.001f) ? tree->accentColor : (cth ? cth->accent : UI::srgb(0.84f, 0.68f, 0.30f, 1.f));

                    for (size_t i = 0; i < tree->nodes.size(); ++i) {
                        const auto& def = tree->nodes[i];
                        const glm::vec2 pos = computeNodePos(*tree, def.column, def.row);

                        Component::UITechNodeRuntime nr{};
                        nr.id = def.id;
                        nr.defIndex = i;

                        nr.root = cw.entity().set(flecs::Parent{nodeLayer})
                            .set<Component::Transform2D>({.position = pos, .positionZ = 2u})
                            .add<Component::Transform2DGpu>()
                            .set<Component::UIRect>({tree->cardSize});

                        // Tooltip with lockAfterSeconds for rich inspection
                        std::string tipBody = def.description;
                        if (!def.boostText.empty()) {
                            tipBody += "\n\n" + def.boostText;
                        }
                        tipBody += "\n\nLeft-click: Queue / Research   Right-click: Dequeue";
                        nr.root.set<Component::UITooltip>({
                            .title = def.name,
                            .subtitle = def.subtitle,
                            .body = tipBody,
                            .accentColor = accent,
                            .maxWidth = 300.f,
                            .delay = 0.18f,
                            .lockAfterSeconds = 0.85f
                        });

                        if (cQuad.id() != 0 && cSoft.id() != 0) {
                            Component::UISurface sh{};
                            sh.cornerRadius = 8.f;
                            sh.glowMargin = 12.f;
                            sh.glowSoftness = 12.f;
                            nr.glowT = cw.entity().set(flecs::Parent{nr.root})
                                .set<Component::Transform2D>({.position = {-12.f, -12.f}, .positionZ = 0u, .scale = {0.f, 0.f}})
                                .add<Component::Transform2DGpu>();
                            nr.glowM = cw.entity().set(flecs::Parent{nr.glowT})
                                .set(Component::Mesh2D{
                                    .mesh = cQuad, .pipeline = cSoft, .color = glm::vec4(0.f),
                                    .params = UI::Style::encodeSoftParams(sh), .extra = UI::Style::encodeSoftExtra(sh, 0.f)
                                });
                        }

                        if (cQuad.id() != 0 && cCrisp.id() != 0) {
                            Component::UISurface surf = cth ? cth->panelElevated : Component::UISurface{};
                            surf.cornerRadius = 8.f;
                            nr.bodyT = cw.entity().set(flecs::Parent{nr.root})
                                .set<Component::Transform2D>({.positionZ = 1u, .scale = tree->cardSize})
                                .add<Component::Transform2DGpu>();
                            nr.bodyM = cw.entity().set(flecs::Parent{nr.bodyT})
                                .set(Component::Mesh2D{
                                    .mesh = cQuad, .pipeline = cCrisp, .color = surf.fill,
                                    .params = UI::Style::encodeSurfaceParams(surf), .extra = surf.border
                                });

                            // Left status accent stripe
                            nr.accentT = cw.entity().set(flecs::Parent{nr.root})
                                .set<Component::Transform2D>({.position = {3.f, 6.f}, .positionZ = 2u, .scale = {4.f, tree->cardSize.y - 12.f}})
                                .add<Component::Transform2DGpu>();
                            nr.accentM = cw.entity().set(flecs::Parent{nr.accentT})
                                .set(Component::Mesh2D{.mesh = cQuad, .pipeline = cCrisp, .color = accent, .params = {2.f, 0.f, 0.f, 0.f}});
                        }

                        if (cQuad.id() != 0 && cGlass.id() != 0) {
                            // Icon
                            nr.iconT = cw.entity().set(flecs::Parent{nr.root})
                                .set<Component::Transform2D>({.position = {14.f, 12.f}, .positionZ = 3u, .scale = {20.f, 20.f}})
                                .add<Component::Transform2DGpu>();
                            nr.iconM = cw.entity().set(flecs::Parent{nr.iconT})
                                .set(Component::Mesh2D{
                                    .mesh = cQuad, .pipeline = cGlass, .color = accent,
                                    .params = UI::Style::encodeIconParams(def.iconKind, 2.2f)
                                });

                            // Progress bar track + fill
                            const float barW = std::max(20.f, tree->cardSize.x - 24.f);
                            nr.barBgT = cw.entity().set(flecs::Parent{nr.root})
                                .set<Component::Transform2D>({.position = {12.f, tree->cardSize.y - 14.f}, .positionZ = 3u, .scale = {barW, 6.f}})
                                .add<Component::Transform2DGpu>();
                            nr.barBgM = cw.entity().set(flecs::Parent{nr.barBgT})
                                .set(Component::Mesh2D{.mesh = cQuad, .pipeline = cGlass, .color = UI::srgb(0.04f, 0.06f, 0.10f, 0.85f), .params = {3.f, 0.f, 0.f, 0.f}});

                            nr.barFillT = cw.entity().set(flecs::Parent{nr.root})
                                .set<Component::Transform2D>({.position = {12.f, tree->cardSize.y - 14.f}, .positionZ = 4u, .scale = {0.f, 6.f}})
                                .add<Component::Transform2DGpu>();
                            nr.barFillM = cw.entity().set(flecs::Parent{nr.barFillT})
                                .set(Component::Mesh2D{.mesh = cQuad, .pipeline = cGlass, .color = accent, .params = {3.f, 0.f, 0.f, 0.f}});

                            // Queue badge circle
                            nr.queueBadgeT = cw.entity().set(flecs::Parent{nr.root})
                                .set<Component::Transform2D>({.position = {tree->cardSize.x - 28.f, 6.f}, .positionZ = 5u, .scale = {0.f, 0.f}})
                                .add<Component::Transform2DGpu>();
                            nr.queueBadgeM = cw.entity().set(flecs::Parent{nr.queueBadgeT})
                                .set(Component::Mesh2D{.mesh = cQuad, .pipeline = cGlass, .color = accent, .params = {11.f, 0.f, 0.f, 0.f}});
                        }

                        if (cFont.id() != 0 && cFontPipe.id() != 0) {
                            nr.titleT = cw.entity().set(flecs::Parent{nr.root})
                                .set<Component::Transform2D>({.position = {40.f, 10.f}, .positionZ = 4u})
                                .add<Component::Transform2DGpu>();
                            nr.titleLeaf = cw.entity().set(flecs::Parent{nr.titleT})
                                .set(Component::Text2D{
                                    .text = def.name, .font = cFont, .pipeline = cFontPipe,
                                    .color = textPri, .size = 14.f, .align = Lu::TextAlign::Left,
                                    .maxWidth = tree->cardSize.x - 72.f
                                });

                            nr.subT = cw.entity().set(flecs::Parent{nr.root})
                                .set<Component::Transform2D>({.position = {40.f, 30.f}, .positionZ = 4u})
                                .add<Component::Transform2DGpu>();
                            nr.subLeaf = cw.entity().set(flecs::Parent{nr.subT})
                                .set(Component::Text2D{
                                    .text = def.subtitle, .font = cFont, .pipeline = cFontPipe,
                                    .color = textMut, .size = 11.f, .align = Lu::TextAlign::Left,
                                    .maxWidth = tree->cardSize.x - 52.f
                                });

                            nr.metaT = cw.entity().set(flecs::Parent{nr.root})
                                .set<Component::Transform2D>({.position = {14.f, tree->cardSize.y - 32.f}, .positionZ = 4u})
                                .add<Component::Transform2DGpu>();
                            nr.metaLeaf = cw.entity().set(flecs::Parent{nr.metaT})
                                .set(Component::Text2D{
                                    .text = "", .font = cFont, .pipeline = cFontPipe,
                                    .color = textMut, .size = 11.f, .align = Lu::TextAlign::Left
                                });

                            nr.queueTextT = cw.entity().set(flecs::Parent{nr.root})
                                .set<Component::Transform2D>({.position = {tree->cardSize.x - 17.f, 10.f}, .positionZ = 6u})
                                .add<Component::Transform2DGpu>();
                            nr.queueTextLeaf = cw.entity().set(flecs::Parent{nr.queueTextT})
                                .set(Component::Text2D{
                                    .text = "", .font = cFont, .pipeline = cFontPipe,
                                    .color = UI::srgb(0.05f, 0.06f, 0.08f, 1.f), .size = 12.f, .align = Lu::TextAlign::Center
                                });
                        }

                        // Zero-transform ClickBox2D hit child
                        nr.hit = cw.entity().set(flecs::Parent{nr.root})
                            .set<Component::ClickBox2D>({.size = tree->cardSize, .enabled = true, .blockPointer = true});

                        st->idToRuntime[def.id] = st->nodeRuntimes.size();
                        st->nodeRuntimes.push_back(nr);
                    }

                    // Spawn UIGraphEdge(OrthogonalH, arrowHead = true) connectors
                    st->edgeRuntimes.clear();
                    for (const auto& def : tree->nodes) {
                        const auto toIt = st->idToRuntime.find(def.id);
                        if (toIt == st->idToRuntime.end()) continue;
                        const flecs::entity toEnt = st->nodeRuntimes[toIt->second].root;
                        for (const uint32_t preId : def.prerequisites) {
                            const auto fromIt = st->idToRuntime.find(preId);
                            if (fromIt == st->idToRuntime.end()) continue;
                            const flecs::entity fromEnt = st->nodeRuntimes[fromIt->second].root;

                            auto edgeEnt = cw.entity().set(flecs::Parent{edgeLayer})
                                .set<Component::Transform2D>({.positionZ = 1u})
                                .add<Component::Transform2DGpu>()
                                .set(Component::UIGraphEdge{
                                    .from = fromEnt,
                                    .to = toEnt,
                                    .fromOffset = {tree->cardSize.x, tree->cardSize.y * 0.5f},
                                    .toOffset = {0.f, tree->cardSize.y * 0.5f},
                                    .autoCenterEndpoints = false,
                                    .curve = Component::UIEdgeCurve::OrthogonalH,
                                    .thickness = 3.f,
                                    .visualState = Component::UIEdgeVisualState::Locked,
                                    .arrowHead = true,
                                    .autoTrimArrowToBounds = false,
                                    .arrowRimGap = 2.f
                                });
                            st->edgeRuntimes.push_back({preId, def.id, edgeEnt});
                        }
                    }

                    st->visualsDirty = true;
                }
            });

        s.visualsDirty = true;
        e.set<Component::UITechTreeState>(std::move(s));
        e.set<Component::UIRect>({t.size});
    }

} // namespace UITechTreeDetail

struct UITechTree {
    explicit UITechTree(flecs::world& world) {
        world.component<Component::UITechTree>();
        world.component<Component::UITechTreeState>();
        world.component<Component::UITechTreeDirty>();
        world.import<ClickBox2D>();

        world.observer<const Component::UITechTree>()
            .with<Component::Transform2D>().filter()
            .event(flecs::OnSet)
            .each([](flecs::entity e, const Component::UITechTree&) {
                if (!e.has<Component::UITechTreeState>()) {
                    e.add<Component::UITechTreeDirty>();
                }
            });

        world.observer()
            .with<Component::UITechTree>().filter()
            .with<Component::Transform2D>()
            .event(flecs::OnAdd)
            .each([](flecs::entity e) {
                e.add<Component::UITechTreeDirty>();
            });

        world.system<const Component::UITechTree, const Component::Transform2D>("Build UITechTree")
            .with<Component::UITechTreeDirty>()
            .kind(flecs::PreUpdate)
            .immediate()
            .run([](flecs::iter& it) {
                struct Pending {
                    flecs::entity e;
                    Component::UITechTree tree;
                };
                std::vector<Pending> batch;
                while (it.next()) {
                    auto trees = it.field<const Component::UITechTree>(0);
                    for (auto i : it) {
                        batch.push_back({it.entity(i), trees[i]});
                    }
                }
                for (auto& item : batch) {
                    if (!item.e.is_alive() || !item.e.has<Component::UITechTree>() || !item.e.has<Component::Transform2D>()) {
                        continue;
                    }
                    UITechTreeDetail::buildParts(item.e, item.tree);
                    item.e.remove<Component::UITechTreeDirty>();
                }
            });

        world.observer<const Component::Transform2D, const Component::UITechTree>()
            .event(flecs::OnRemove)
            .each([](flecs::entity e, const Component::Transform2D&, const Component::UITechTree&) {
                if (auto* state = e.try_get_mut<Component::UITechTreeState>()) {
                    UITechTreeDetail::destroyParts(*state);
                }
                e.remove<Component::UITechTreeState>();
                e.remove<Component::UITechTreeDirty>();
            });

        // Runtime interaction, sticky Era header sync, hover prerequisite chain preview, and click-to-queue
        world.system<const Component::WorldTransform2D, Component::UITechTree,
                     Component::UITechTreeState>("UITechTree update")
            .each([](flecs::iter& it, size_t row, const Component::WorldTransform2D& wt,
                     Component::UITechTree& t, Component::UITechTreeState& s) {
                flecs::entity e = it.entity(row);
                flecs::world w = e.world();
                const auto* th = UI::Style::tryGetTheme(w);

                // UIFillParent live resize
                if (const auto* fill = e.try_get<Component::UIFillParent>()) {
                    if (flecs::entity p = e.parent(); p.is_valid()) {
                        if (const auto* pr = p.try_get<Component::UIRect>()) {
                            const glm::vec2 target = glm::max(pr->size - fill->inset * 2.f, glm::vec2(260.f, 180.f));
                            if (target != t.size) t.size = target;
                        }
                    }
                }

                if (t.size != s.appliedSize) {
                    s.appliedSize = t.size;
                    e.set<Component::UIRect>({t.size});
                    if (s.headerBarBgT.is_alive()) {
                        if (auto* tr = s.headerBarBgT.try_get_mut<Component::Transform2D>()) {
                            tr->scale = {t.size.x, t.eraHeaderHeight};
                        }
                    }
                    if (s.canvasEntity.is_alive()) {
                        if (auto* c = s.canvasEntity.try_get_mut<Component::UICanvas>()) {
                            c->size = {t.size.x, std::max(80.f, t.size.y - t.eraHeaderHeight)};
                        }
                    }
                    s.lastCanvasPan = {1e9f, 1e9f};
                }

                // Sync sticky Era headers with internal UICanvas pan/zoom
                if (s.canvasEntity.is_alive()) {
                    if (const auto* cs = s.canvasEntity.try_get<Component::UICanvasState>()) {
                        if (cs->pan != s.lastCanvasPan || cs->zoom != s.lastCanvasZoom ||
                            wt.position != s.appliedHeaderClip.position) {
                            s.lastCanvasPan = cs->pan;
                            s.lastCanvasZoom = cs->zoom;
                            UITechTreeDetail::syncStickyHeaders(t, s, wt.position, wt.scale, cs->pan, cs->zoom);
                        }
                    }
                }

                // Poll node hover, left-click queue, and right-click safe dequeue
                uint32_t newHovered = 0u;
                for (auto& nr : s.nodeRuntimes) {
                    if (!nr.hit.is_alive()) continue;
                    const auto* cb = nr.hit.try_get<Component::ClickBox2D>();
                    const bool hov = (cb && cb->hovered);
                    if (hov != nr.hovered) {
                        nr.hovered = hov;
                        s.visualsDirty = true;
                    }
                    if (hov) newHovered = nr.id;

                    // Left-click: queue full topological prerequisite chain ending at nr.id
                    if (nr.hit.has<Component::ClickBox2DClicked>()) {
                        if (s.completed.count(nr.id) == 0u) {
                            const auto chain = s.topology.collectPrerequisiteChain(nr.id, s.completed);
                            if (!chain.empty()) {
                                s.researchQueue = chain;
                                s.visualsDirty = true;
                                if (t.onQueueChanged) t.onQueueChanged(e, nr.id);
                            }
                        }
                    }

                    // Right-click: safely dequeue nr.id and any queued dependents
                    if (nr.hit.has<Component::ClickBox2DRightClicked>()) {
                        auto qIt = std::find(s.researchQueue.begin(), s.researchQueue.end(), nr.id);
                        if (qIt != s.researchQueue.end()) {
                            std::unordered_set<uint32_t> queuedSet(s.researchQueue.begin(), s.researchQueue.end());
                            const auto deps = s.topology.collectDependentSubgraph(nr.id, queuedSet, UI::UIGraphTraversalMode::AllPrerequisites);
                            s.researchQueue.erase(
                                std::remove_if(s.researchQueue.begin(), s.researchQueue.end(),
                                               [&](const uint32_t id) { return deps.count(id) > 0u; }),
                                s.researchQueue.end());
                            s.visualsDirty = true;
                            if (t.onQueueChanged) t.onQueueChanged(e, s.researchQueue.empty() ? 0u : s.researchQueue.front());
                        }
                    }
                }

                if (newHovered != s.hoveredNodeId) {
                    s.hoveredNodeId = newHovered;
                    s.previewNodes.clear();
                    if (newHovered != 0u && s.completed.count(newHovered) == 0u) {
                        const auto chain = s.topology.collectPrerequisiteChain(newHovered, s.completed);
                        s.previewNodes.insert(chain.begin(), chain.end());
                    }
                    s.visualsDirty = true;
                    if (t.onNodeHovered) t.onNodeHovered(e, newHovered);
                }

                if (th && th->version != s.appliedThemeVersion) {
                    s.appliedThemeVersion = th->version;
                    s.visualsDirty = true;
                }

                if (s.visualsDirty && !s.nodeRuntimes.empty()) {
                    s.visualsDirty = false;
                    UITechTreeDetail::refreshVisuals(w, t, s);
                }
            });
    }
};

} // namespace Module
} // namespace Lu
