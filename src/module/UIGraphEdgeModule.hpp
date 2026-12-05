#pragma once

#include "flecs.h"
#include "UIGraphEdge.hpp"
#include "UITheme.hpp"
#include "component/Transform2D.hpp"
#include "component/Transform2DGpu.hpp"
#include "component/Mesh2D.hpp"
#include <algorithm>
#include <cmath>
#include <vector>

namespace Lu {
namespace Module {

namespace UIGraphEdgeDetail {
    inline void destroyEntity(flecs::entity& e) {
        if (e.id() != 0 && e.is_alive()) e.destruct();
        e = flecs::entity{};
    }

    inline void destroyParts(Component::UIGraphEdgeState& s) {
        destroyEntity(s.quadT);
        s.quadM = flecs::entity{};
    }

    struct ResolvedEdgeVisual {
        glm::vec4 color{0.4f, 0.5f, 0.6f, 0.6f};
        float pulseSpeed{0.f};
        float glowWidth{0.f};
        float glowAlpha{0.f};
        bool dashed{false};
        float thicknessScale{1.f};
    };

    inline ResolvedEdgeVisual resolveVisual(const Component::UIGraphEdge& edge, const Component::UITheme* th) {
        const glm::vec4 accent  = th ? th->accent      : UI::srgb(0.24f, 0.76f, 0.98f, 1.f);
        const glm::vec4 success = th ? th->success     : UI::srgb(0.22f, 0.82f, 0.48f, 1.f);
        const glm::vec4 warning = th ? th->warning     : UI::srgb(0.96f, 0.74f, 0.20f, 1.f);
        const glm::vec4 muted   = th ? th->panel.border : UI::srgb(0.32f, 0.40f, 0.50f, 1.f);

        ResolvedEdgeVisual v{};
        switch (edge.visualState) {
            case Component::UIEdgeVisualState::Locked:
                v.color = glm::vec4(glm::vec3(muted) * 0.78f, 0.48f);
                v.dashed = true;
                v.thicknessScale = 0.85f;
                break;
            case Component::UIEdgeVisualState::Available:
                v.color = glm::vec4(glm::mix(glm::vec3(muted), glm::vec3(accent), 0.35f), 0.80f);
                v.glowWidth = 5.f;
                v.glowAlpha = 0.22f;
                break;
            case Component::UIEdgeVisualState::Allocated:
                v.color = glm::vec4(glm::vec3(accent), 0.96f);
                v.pulseSpeed = 0.28f;
                v.glowWidth = 9.f;
                v.glowAlpha = 0.48f;
                v.thicknessScale = 1.15f;
                break;
            case Component::UIEdgeVisualState::Highlighted:
                v.color = glm::vec4(glm::vec3(warning), 1.0f);
                v.pulseSpeed = 0.65f;
                v.glowWidth = 12.f;
                v.glowAlpha = 0.68f;
                v.thicknessScale = 1.28f;
                break;
            case Component::UIEdgeVisualState::PathPreview:
                v.color = glm::vec4(glm::vec3(success), 0.96f);
                v.pulseSpeed = 0.55f;
                v.glowWidth = 10.f;
                v.glowAlpha = 0.56f;
                v.thicknessScale = 1.18f;
                break;
            case Component::UIEdgeVisualState::Dimmed:
                v.color = glm::vec4(glm::vec3(muted) * 0.5f, 0.14f);
                v.thicknessScale = 0.80f;
                break;
        }

        if (edge.customColor.a > 0.001f) v.color = edge.customColor;
        if (edge.customPulseSpeed >= 0.f) v.pulseSpeed = edge.customPulseSpeed;
        if (edge.customGlowWidth >= 0.f) v.glowWidth = edge.customGlowWidth;
        if (edge.customGlowAlpha >= 0.f) v.glowAlpha = edge.customGlowAlpha;
        return v;
    }

    inline bool resolveEndpointLocal(flecs::entity endpoint,
                                     const glm::vec2 offset,
                                     const bool autoCenter,
                                     const glm::vec2 fallbackLocal,
                                     const glm::mat4& invEdgeWorld,
                                     glm::vec2& outLocal,
                                     glm::vec2& outHalfSizeLocal) {
        outHalfSizeLocal = {0.f, 0.f};
        if (endpoint.id() == 0) {
            outLocal = fallbackLocal;
            return true;
        }
        if (!endpoint.is_alive()) return false;

        glm::vec2 localPt = offset;
        glm::vec2 rectSize{0.f, 0.f};
        if (const auto* r = endpoint.try_get<Component::UIRect>()) {
            rectSize = r->size;
            if (autoCenter && offset.x == 0.f && offset.y == 0.f) {
                localPt = rectSize * 0.5f;
            }
        }

        if (const auto* ew = endpoint.try_get<Component::WorldTransform2D>()) {
            const glm::mat4 toEdgeLocal = invEdgeWorld * ew->getMatrix();
            outLocal = glm::vec2(toEdgeLocal * glm::vec4(localPt, 0.f, 1.f));
            if (rectSize.x > 0.f && rectSize.y > 0.f) {
                const glm::vec2 dx = glm::vec2(toEdgeLocal * glm::vec4(rectSize.x * 0.5f, 0.f, 0.f, 0.f));
                const glm::vec2 dy = glm::vec2(toEdgeLocal * glm::vec4(0.f, rectSize.y * 0.5f, 0.f, 0.f));
                outHalfSizeLocal = {glm::length(dx), glm::length(dy)};
            }
            return true;
        }
        return false;
    }

    // Computes distance from box/ellipse center along unit direction `dir` to its outer boundary.
    inline float directionalHalfExtent(const glm::vec2 halfSize, const glm::vec2 dir, const bool isRect) {
        if (halfSize.x <= 0.f || halfSize.y <= 0.f) return 0.f;
        const glm::vec2 ad = glm::abs(dir);
        if (isRect) {
            const float tx = (ad.x > 1e-4f) ? (halfSize.x / ad.x) : 1e6f;
            const float ty = (ad.y > 1e-4f) ? (halfSize.y / ad.y) : 1e6f;
            return std::min(tx, ty);
        }
        // Smooth ellipse/circle extent (fits Circle and Hexagon nodes cleanly)
        const glm::vec2 q = ad / glm::max(halfSize, glm::vec2(1e-4f));
        const float denom = glm::length(q);
        return (denom > 1e-4f) ? (1.f / denom) : std::min(halfSize.x, halfSize.y);
    }

    inline void buildParts(flecs::entity e, const Component::UIGraphEdge&) {
        if (auto* prev = e.try_get_mut<Component::UIGraphEdgeState>()) {
            destroyParts(*prev);
        }

        flecs::world w = e.world();
        const auto* th = UI::Style::tryGetTheme(w);
        const flecs::entity quadMesh = UI::Style::resolveMesh(w, flecs::entity{});
        const flecs::entity edgePipe = UI::Style::resolveEdgePipeline(w, flecs::entity{});

        Component::UIGraphEdgeState state{};
        state.appliedThemeVersion = th ? th->version : 0u;

        if (quadMesh.id() != 0 && edgePipe.id() != 0) {
            state.quadT = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.position = {0.f, 0.f}, .positionZ = 0, .scale = {0.f, 0.f}})
                .add<Component::Transform2DGpu>();
            state.quadM = w.entity().set(flecs::Parent{state.quadT})
                .set(Component::Mesh2D{
                    .mesh = quadMesh,
                    .pipeline = edgePipe,
                    .color = {0.f, 0.f, 0.f, 0.f}
                });
        }

        e.set<Component::UIGraphEdgeState>(state);
    }
} // namespace UIGraphEdgeDetail

struct UIGraphEdge {
    explicit UIGraphEdge(flecs::world& world) {
        world.component<Component::UIGraphEdge>();
        world.component<Component::UIGraphEdgeState>();
        world.component<Component::UIGraphEdgeDirty>();

        // 1. Order-independent Dirty-Tag observer pair
        world.observer<const Component::UIGraphEdge>()
            .with<Component::Transform2D>().filter()
            .event(flecs::OnSet)
            .each([](flecs::entity e, const Component::UIGraphEdge&) {
                if (!e.has<Component::UIGraphEdgeState>()) {
                    e.add<Component::UIGraphEdgeDirty>();
                }
            });

        world.observer()
            .with<Component::UIGraphEdge>().filter()
            .with<Component::Transform2D>()
            .event(flecs::OnAdd)
            .each([](flecs::entity e) {
                e.add<Component::UIGraphEdgeDirty>();
            });

        // 2. Immediate PreUpdate Build System
        world.system<const Component::UIGraphEdge, const Component::Transform2D>("Build UIGraphEdge")
            .with<Component::UIGraphEdgeDirty>()
            .kind(flecs::PreUpdate)
            .immediate()
            .run([](flecs::iter& it) {
                struct Pending {
                    flecs::entity e;
                    Component::UIGraphEdge cfg;
                };
                std::vector<Pending> batch;
                while (it.next()) {
                    auto cfgs = it.field<const Component::UIGraphEdge>(0);
                    for (auto row : it) {
                        batch.push_back({it.entity(row), cfgs[row]});
                    }
                }
                for (auto& item : batch) {
                    if (!item.e.is_alive()) continue;
                    UIGraphEdgeDetail::buildParts(item.e, item.cfg);
                    item.e.remove<Component::UIGraphEdgeDirty>();
                }
            });

        // 3. Single multi-term OnRemove observer
        world.observer<const Component::Transform2D, const Component::UIGraphEdge>()
            .event(flecs::OnRemove)
            .each([](flecs::entity e, const Component::Transform2D&, const Component::UIGraphEdge&) {
                if (auto* st = e.try_get_mut<Component::UIGraphEdgeState>()) {
                    UIGraphEdgeDetail::destroyParts(*st);
                }
                e.remove<Component::UIGraphEdgeState>();
                e.remove<Component::UIGraphEdgeDirty>();
            });

        // 4. Per-frame dynamic endpoint tracking & tight bounding quad update (zero rebuilds!)
        world.system<const Component::WorldTransform2D, const Component::UIGraphEdge, Component::UIGraphEdgeState>(
            "Update UIGraphEdge")
            .kind(flecs::OnUpdate)
            .each([](flecs::entity e,
                     const Component::WorldTransform2D& edgeWorld,
                     const Component::UIGraphEdge& cfg,
                     Component::UIGraphEdgeState& s) {
                if (!s.quadT.is_alive() || !s.quadM.is_alive()) return;

                flecs::world w = e.world();
                const auto* th = UI::Style::tryGetTheme(w);

                if (!cfg.enabled) {
                    if (s.appliedSize != glm::vec2(0.f)) {
                        s.appliedSize = {0.f, 0.f};
                        if (auto* qt = s.quadT.try_get_mut<Component::Transform2D>()) qt->scale = {0.f, 0.f};
                    }
                    return;
                }

                const glm::mat4 invEdgeWorld = glm::inverse(edgeWorld.getMatrix());
                glm::vec2 pA{0.f}, pB{0.f};
                glm::vec2 halfA{0.f}, halfB{0.f};
                if (!UIGraphEdgeDetail::resolveEndpointLocal(cfg.from, cfg.fromOffset, cfg.autoCenterEndpoints, cfg.fromPos, invEdgeWorld, pA, halfA) ||
                    !UIGraphEdgeDetail::resolveEndpointLocal(cfg.to, cfg.toOffset, cfg.autoCenterEndpoints, cfg.toPos, invEdgeWorld, pB, halfB)) {
                    return;
                }

                const UIGraphEdgeDetail::ResolvedEdgeVisual vis = UIGraphEdgeDetail::resolveVisual(cfg, th);

                const float worldScale = std::max(0.05f, 0.5f * (std::abs(edgeWorld.scale.x) + std::abs(edgeWorld.scale.y)));
                const float baseThick = std::max(cfg.thickness * vis.thicknessScale, 1.f);
                const float screenThick = cfg.scaleThicknessWithZoom
                    ? std::clamp(baseThick * worldScale, 1.35f, baseThick * 2.2f)
                    : baseThick;
                const float screenGlow = (vis.glowAlpha > 0.001f && vis.glowWidth > 0.5f)
                    ? (cfg.scaleThicknessWithZoom ? std::clamp(vis.glowWidth * std::sqrt(worldScale), 3.f, vis.glowWidth * 1.8f) : vis.glowWidth)
                    : 0.f;
                const float arrowPadPx = cfg.arrowHead ? std::max(screenThick * 3.8f, 14.f) : 0.f;
                const float pixelMargin = screenThick * 0.5f + screenGlow + arrowPadPx + 4.f;
                const float localMargin = pixelMargin / worldScale;

                // Compute control point before trimming so Bezier incoming tangent is accurate
                glm::vec2 ctrl = (pA + pB) * 0.5f;
                if (cfg.curve == Component::UIEdgeCurve::QuadraticBezier) {
                    const glm::vec2 d = pB - pA;
                    const float len = glm::length(d);
                    const glm::vec2 perp = (len > 1e-4f) ? glm::vec2(-d.y, d.x) / len : glm::vec2(0.f, -1.f);
                    const float bend = (std::abs(cfg.curveBend) > 1e-4f) ? cfg.curveBend : (len * 0.18f);
                    ctrl = (pA + pB) * 0.5f + perp * bend;
                }

                // Trim endpoints so arrowheads sit cleanly at the destination node's outer border
                const float distAB = glm::length(pB - pA);
                if (distAB > 4.f) {
                    const bool isOrthoH = (cfg.curve == Component::UIEdgeCurve::OrthogonalH);
                    const bool isOrthoV = (cfg.curve == Component::UIEdgeCurve::OrthogonalV);
                    const bool isOrtho  = isOrthoH || isOrthoV;

                    glm::vec2 outDir{1.f, 0.f};
                    glm::vec2 inDir{1.f, 0.f};
                    if (cfg.curve == Component::UIEdgeCurve::QuadraticBezier) {
                        const glm::vec2 da = ctrl - pA;
                        const glm::vec2 db = pB - ctrl;
                        outDir = (glm::length(da) > 1e-4f) ? glm::normalize(da) : glm::normalize(pB - pA);
                        inDir  = (glm::length(db) > 1e-4f) ? glm::normalize(db) : glm::normalize(pB - pA);
                    } else if (isOrthoH) {
                        const float sx = (pB.x >= pA.x) ? 1.f : -1.f;
                        outDir = {sx, 0.f};
                        inDir  = {sx, 0.f};
                    } else if (isOrthoV) {
                        const float sy = (pB.y >= pA.y) ? 1.f : -1.f;
                        outDir = {0.f, sy};
                        inDir  = {0.f, sy};
                    } else {
                        outDir = glm::normalize(pB - pA);
                        inDir  = outDir;
                    }

                    if (cfg.startInset > 0.f) {
                        pA += outDir * std::min(cfg.startInset, distAB * 0.4f);
                    }

                    float endTrim = cfg.endInset;
                    if (cfg.arrowHead && cfg.autoTrimArrowToBounds && halfB.x > 0.f && halfB.y > 0.f) {
                        const bool useRectBound = isOrtho || (std::abs(halfB.x - halfB.y) > 4.f);
                        endTrim += UIGraphEdgeDetail::directionalHalfExtent(halfB, inDir, useRectBound) + cfg.arrowRimGap;
                    }
                    if (endTrim > 0.f) {
                        pB -= inDir * std::min(endTrim, distAB * 0.48f);
                    }
                }

                glm::vec2 minPt = glm::min(pA, pB);
                glm::vec2 maxPt = glm::max(pA, pB);
                if (cfg.curve == Component::UIEdgeCurve::QuadraticBezier) {
                    minPt = glm::min(minPt, ctrl);
                    maxPt = glm::max(maxPt, ctrl);
                }

                minPt -= glm::vec2(localMargin);
                maxPt += glm::vec2(localMargin);
                const glm::vec2 quadSize = glm::max(maxPt - minPt, glm::vec2(4.f));

                const glm::vec2 aNorm = (pA - minPt) / quadSize;
                const glm::vec2 bNorm = (pB - minPt) / quadSize;
                const glm::vec2 cNorm = (ctrl - minPt) / quadSize;

                int flags = 0;
                if (vis.dashed) flags |= 1;
                if (cfg.arrowHead) flags |= 2;
                if (screenGlow > 0.5f && vis.glowAlpha > 0.001f) flags |= 4;

                const glm::vec4 uvRect{aNorm.x, aNorm.y, bNorm.x, bNorm.y};
                const glm::vec4 params{screenThick, static_cast<float>(cfg.curve), vis.pulseSpeed, static_cast<float>(flags)};
                const glm::vec4 extra{cNorm.x, cNorm.y, screenGlow, vis.glowAlpha};

                if (glm::length(minPt - s.appliedMin) > 0.02f || glm::length(quadSize - s.appliedSize) > 0.02f) {
                    s.appliedMin = minPt;
                    s.appliedSize = quadSize;
                    if (auto* qt = s.quadT.try_get_mut<Component::Transform2D>()) {
                        qt->position = minPt;
                        qt->scale = quadSize;
                    }
                }

                const uint32_t themeVer = th ? th->version : 0u;
                if (themeVer != s.appliedThemeVersion ||
                    vis.color != s.appliedColor ||
                    uvRect != s.appliedUvRect ||
                    params != s.appliedParams ||
                    extra != s.appliedExtra) {
                    s.appliedThemeVersion = themeVer;
                    s.appliedColor = vis.color;
                    s.appliedUvRect = uvRect;
                    s.appliedParams = params;
                    s.appliedExtra = extra;
                    if (const auto* cur = s.quadM.try_get<Component::Mesh2D>()) {
                        auto updated = *cur;
                        updated.color = vis.color;
                        updated.uvRect = uvRect;
                        updated.params = params;
                        updated.extra = extra;
                        s.quadM.set<Component::Mesh2D>(updated);
                    }
                }
            });
    }
};

} // namespace Module
} // namespace Lu
