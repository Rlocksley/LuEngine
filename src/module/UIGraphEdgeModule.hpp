#pragma once

#include "flecs.h"
#include "UIGraphEdge.hpp"
#include "UITheme.hpp"
#include "UIAnchor.hpp"
#include "component/Transform2D.hpp"
#include "component/Transform2DGpu.hpp"
#include "component/Mesh2D.hpp"
#include <algorithm>
#include <cmath>

namespace Lu {
namespace Module {

namespace UIGraphEdgeDetail {
    inline void destroyEntity(flecs::entity& e) {
        if (e.id() != 0 && e.is_alive()) e.destruct();
        e = flecs::entity{};
    }

    inline glm::vec2 endpointLocalOffset(flecs::entity node, const glm::vec2 explicitOff, const bool autoCenter) {
        if (explicitOff.x != 0.f || explicitOff.y != 0.f || !autoCenter) return explicitOff;
        if (const auto* r = node.try_get<Component::UIRect>()) {
            return r->size * 0.5f;
        }
        return glm::vec2(0.f);
    }

    inline bool resolveEndpointInEdgeSpace(flecs::entity edgeEntity, flecs::entity node,
                                           const glm::vec2 explicitOff, const bool autoCenter,
                                           glm::vec2& outPos) {
        if (node.id() == 0 || !node.is_alive()) return false;
        const glm::vec2 off = endpointLocalOffset(node, explicitOff, autoCenter);

        // Fast path: node and edge share the same parent or sibling canvas layers (edgeLayer & nodeLayer under world)
        flecs::entity edgeParent = edgeEntity.parent();
        flecs::entity nodeParent = node.parent();
        const bool sameSpace = (edgeParent == nodeParent) ||
            (edgeParent.is_valid() && nodeParent.is_valid() && edgeParent.parent() == nodeParent.parent());
        if (sameSpace) {
            if (const auto* nt = node.try_get<Component::Transform2D>()) {
                outPos = nt->position + off * nt->scale;
                return true;
            }
        }

        // General path: transform node world position into edgeParent local space
        const auto* nw = node.try_get<Component::WorldTransform2D>();
        if (!nw) {
            if (const auto* nt = node.try_get<Component::Transform2D>()) {
                outPos = nt->position + off * nt->scale;
                return true;
            }
            return false;
        }
        const glm::vec2 worldPt = nw->position + off * nw->scale;
        if (edgeParent.is_valid()) {
            if (const auto* pw = edgeParent.try_get<Component::WorldTransform2D>()) {
                outPos = glm::vec2(glm::inverse(pw->getMatrix()) * glm::vec4(worldPt, 0.f, 1.f));
                return true;
            }
        }
        outPos = worldPt;
        return true;
    }

    inline void syncEdge(flecs::entity e, const Component::UIGraphEdge& edge, Component::UIGraphEdgeState& state) {
        glm::vec2 p0{0.f}, p2{0.f};
        if (!resolveEndpointInEdgeSpace(e, edge.from, edge.fromOffset, edge.autoCenter, p0) ||
            !resolveEndpointInEdgeSpace(e, edge.to, edge.toOffset, edge.autoCenter, p2)) {
            return;
        }

        const bool isActive = (edge.state == Component::UIEdgeVisualState::Allocated ||
                               edge.state == Component::UIEdgeVisualState::Highlighted);
        const glm::vec4 strokeColor = isActive ? edge.activeColor : edge.color;

        const bool dirty = (glm::length(p0 - state.appliedP0) > 0.05f ||
                            glm::length(p2 - state.appliedP2) > 0.05f ||
                            edge.state != state.appliedState ||
                            edge.curve != state.appliedCurve ||
                            std::fabs(edge.curveBend - state.appliedBend) > 0.05f ||
                            std::fabs(edge.thickness - state.appliedThickness) > 0.05f ||
                            strokeColor != state.appliedColor ||
                            edge.glowColor != state.appliedGlow ||
                            edge.arrowHead != state.appliedArrow ||
                            edge.dashedWhenLocked != state.appliedDashed);
        if (!dirty) return;

        state.appliedP0 = p0;
        state.appliedP2 = p2;
        state.appliedState = edge.state;
        state.appliedCurve = edge.curve;
        state.appliedBend = edge.curveBend;
        state.appliedThickness = edge.thickness;
        state.appliedColor = strokeColor;
        state.appliedGlow = edge.glowColor;
        state.appliedArrow = edge.arrowHead;
        state.appliedDashed = edge.dashedWhenLocked;

        glm::vec2 minPt = glm::min(p0, p2);
        glm::vec2 maxPt = glm::max(p0, p2);

        glm::vec2 p1 = (p0 + p2) * 0.5f;
        if (edge.curve == Component::UIEdgeCurve::QuadraticBezier) {
            const glm::vec2 d = p2 - p0;
            const float len = glm::length(d);
            const glm::vec2 dir = len > 1e-4f ? (d / len) : glm::vec2(1.f, 0.f);
            const glm::vec2 perp{-dir.y, dir.x};
            p1 = (p0 + p2) * 0.5f + perp * edge.curveBend;
            minPt = glm::min(minPt, p1);
            maxPt = glm::max(maxPt, p1);
        }

        const float margin = std::max(edge.thickness * 4.5f, 18.f) + (edge.arrowHead ? std::max(edge.thickness * 4.f, 14.f) : 0.f);
        minPt -= glm::vec2(margin);
        maxPt += glm::vec2(margin);
        const glm::vec2 quadSize = glm::max(maxPt - minPt, glm::vec2(4.f));

        auto t = e.has<Component::Transform2D>() ? e.get<Component::Transform2D>() : Component::Transform2D{};
        t.position = minPt;
        t.scale = quadSize;
        e.set<Component::Transform2D>(t);
        if (!e.has<Component::Transform2DGpu>()) e.add<Component::Transform2DGpu>();

        const glm::vec2 uv0 = (p0 - minPt) / quadSize;
        const glm::vec2 uv2 = (p2 - minPt) / quadSize;
        const glm::vec2 uv1 = (p1 - minPt) / quadSize;

        // Encode into mesh2d_ui_edge.frag contract
        const uint8_t shaderState = (edge.state == Component::UIEdgeVisualState::Locked && !edge.dashedWhenLocked)
            ? 1u : static_cast<uint8_t>(edge.state);
        const float packedW = static_cast<float>(static_cast<uint8_t>(edge.curve)) * 8.f + static_cast<float>(shaderState);

        const glm::vec4 params = (edge.curve == Component::UIEdgeCurve::QuadraticBezier)
            ? glm::vec4(uv1.x, uv1.y, edge.thickness, packedW)
            : glm::vec4(std::clamp(edge.elbowSplit, 0.1f, 0.9f), 0.f, edge.thickness, packedW);

        const glm::vec4 extra{
            edge.glowColor.r, edge.glowColor.g, edge.glowColor.b,
            std::max(0.f, edge.pulseSpeed) + (edge.arrowHead ? 1000.f : 0.f)
        };

        flecs::world w = e.world();
        const flecs::entity quad = UI::Style::resolveMesh(w, {});
        const flecs::entity edgePipe = UI::Style::resolveEdgePipeline(w, {});
        if (quad.id() == 0 || edgePipe.id() == 0) return;

        Component::Mesh2D meshComp{
            .mesh = quad,
            .pipeline = edgePipe,
            .color = strokeColor,
            .uvRect = glm::vec4(uv0.x, uv0.y, uv2.x, uv2.y),
            .params = params,
            .extra = extra
        };

        if (state.meshLeaf.id() == 0 || !state.meshLeaf.is_alive()) {
            state.meshLeaf = w.entity().set(flecs::Parent{e}).set<Component::Mesh2D>(meshComp);
        } else {
            state.meshLeaf.set<Component::Mesh2D>(meshComp);
        }
    }
} // namespace UIGraphEdgeDetail

struct UIGraphEdge {
    explicit UIGraphEdge(flecs::world& world) {
        world.component<Component::UIGraphEdge>();
        world.component<Component::UIGraphEdgeState>();

        world.observer<const Component::UIGraphEdge>()
            .event(flecs::OnSet)
            .each([](flecs::entity e, const Component::UIGraphEdge& edge) {
                Component::UIGraphEdgeState state;
                if (auto* prev = e.try_get_mut<Component::UIGraphEdgeState>()) {
                    state.meshLeaf = prev->meshLeaf;
                }
                UIGraphEdgeDetail::syncEdge(e, edge, state);
                e.set<Component::UIGraphEdgeState>(state);
            });

        world.observer<const Component::UIGraphEdge>()
            .event(flecs::OnRemove)
            .each([](flecs::entity e, const Component::UIGraphEdge&) {
                if (auto* st = e.try_get_mut<Component::UIGraphEdgeState>()) {
                    UIGraphEdgeDetail::destroyEntity(st->meshLeaf);
                }
                e.remove<Component::UIGraphEdgeState>();
            });

        // Tracks live node motion and visual state updates automatically
        world.system<const Component::UIGraphEdge, Component::UIGraphEdgeState>("UIGraphEdge update")
            .each([](flecs::entity e, const Component::UIGraphEdge& edge, Component::UIGraphEdgeState& state) {
                UIGraphEdgeDetail::syncEdge(e, edge, state);
            });
    }
};

} // namespace Module
} // namespace Lu
