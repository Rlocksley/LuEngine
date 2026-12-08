#pragma once

#include "Global.hpp"
#include "flecs.h"
#include "AIBlackboard.hpp"
#include "AIComponents.hpp"
#include "AIPerception.hpp"
#include "NavComponents.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace Lu::Component {

// Squad membership for coordinated tactical alerts between allied AI entities.
struct AISquadMember {
    uint32_t squadId{1};
    float alertRadius{18.0f};
    float alertCooldown{3.0f};
    float alertTimer{0.0f};
};

} // namespace Lu::Component

namespace Lu::AI {

// Standard tactical blackboard keys (interned once, zero heap allocation per frame).
struct TacticalBlackboardKeys {
    Core::AIKeyId tacticalPoint{Core::kInvalidAIKey};
    Core::AIKeyId hasTacticalPoint{Core::kInvalidAIKey};
    Core::AIKeyId tacticalPathCost{Core::kInvalidAIKey};
    Core::AIKeyId tacticalHit{Core::kInvalidAIKey};
    Core::AIKeyId squadAlerted{Core::kInvalidAIKey};

    static const TacticalBlackboardKeys& get() {
        static const TacticalBlackboardKeys keys{
            Core::internAIKey("tacticalPoint"),
            Core::internAIKey("hasTacticalPoint"),
            Core::internAIKey("tacticalPathCost"),
            Core::internAIKey("tacticalHit"),
            Core::internAIKey("squadAlerted"),
        };
        return keys;
    }
};

// ---- Pure-ECS Navigation Intent Helpers (zero Recast/Detour calls) --------

inline void moveToPoint(
    flecs::entity e,
    const glm::vec3& point,
    float speed = -1.0f,
    float acceptanceRadius = 0.5f) {
    e.set<Component::NavTarget>(Component::NavTarget::toPoint(point, speed, acceptanceRadius));
}

inline void chaseEntity(
    flecs::entity e,
    flecs::entity target,
    float speed = -1.0f,
    float acceptanceRadius = 1.25f) {
    if (!target || !target.is_alive()) return;
    e.set<Component::NavTarget>(Component::NavTarget::toEntity(target, acceptanceRadius, speed));
}

inline void stopMovement(flecs::entity e) {
    if (e.has<Component::NavTarget>()) {
        e.remove<Component::NavTarget>();
    }
}

// ---- Tactical NavQuery Helpers (ECS NavQueryRequest -> NavQueryResult) ----

inline void requestTacticalQuery(
    flecs::entity e,
    const Component::NavQueryRequest& req,
    flecs::entity navMesh = flecs::entity{}) {
    if (navMesh && navMesh.is_alive() && !e.has<Component::NavMemberOf>(navMesh)) {
        e.add<Component::NavMemberOf>(navMesh);
    }
    Component::NavQueryRequest r = req;
    r.oneShot = true;
    e.set<Component::NavQueryRequest>(r);
    if (!e.has<Component::NavQuery>()) {
        e.add<Component::NavQuery>();
    }
}

// Requests a random reachable NavMesh point offset away from `threatPos`.
inline void requestRandomFleePoint(
    flecs::entity e,
    const glm::vec3& threatPos,
    float fleeDistance = 10.0f,
    float searchRadius = 6.0f,
    flecs::entity navMesh = flecs::entity{}) {
    const glm::vec3 selfPos = Detail::resolveWorldPos(e);
    glm::vec3 away = selfPos - threatPos;
    away.y = 0.0f;
    const float len = glm::length(away);
    if (len < 1e-3f) {
        away = glm::vec3(1.0f, 0.0f, 0.0f);
    } else {
        away /= len;
    }

    Component::NavQueryRequest req{};
    req.kind   = NavQueryKind::RandomPointInRadius;
    req.origin = selfPos + away * fleeDistance;
    req.radius = std::max(searchRadius, 1.0f);
    requestTacticalQuery(e, req, navMesh);
}

// Requests a NavMesh surface raycast from `from` to `to` (e.g., line-of-walkability / cover check).
inline void requestWalkableRaycast(
    flecs::entity e,
    const glm::vec3& from,
    const glm::vec3& to,
    flecs::entity navMesh = flecs::entity{}) {
    Component::NavQueryRequest req{};
    req.kind   = NavQueryKind::Raycast;
    req.origin = from;
    req.target = to;
    requestTacticalQuery(e, req, navMesh);
}

// Requests the NavMesh path cost from `from` to `to` (e.g., flanking / reachability evaluation).
inline void requestPathCost(
    flecs::entity e,
    const glm::vec3& from,
    const glm::vec3& to,
    flecs::entity navMesh = flecs::entity{}) {
    Component::NavQueryRequest req{};
    req.kind   = NavQueryKind::PathCost;
    req.origin = from;
    req.target = to;
    requestTacticalQuery(e, req, navMesh);
}

// Consumes a completed oneShot NavQueryResult on `e`, writes tactical facts into `bb`,
// and returns true if a fresh valid result was consumed.
inline bool consumeTacticalResult(
    flecs::entity e,
    Component::AIBlackboard& bb,
    Component::NavQueryResult* outResult = nullptr) {
    // Still pending execution in NavUpdate
    if (e.has<Component::NavQuery>()) return false;

    const auto* res = e.try_get<Component::NavQueryResult>();
    if (!res || !res->valid) return false;

    const auto& keys = TacticalBlackboardKeys::get();
    bb.setVec3(keys.tacticalPoint, res->point);
    bb.setBool(keys.hasTacticalPoint, true);
    bb.setFloat(keys.tacticalPathCost, res->pathCost);
    bb.setBool(keys.tacticalHit, res->hit);

    if (outResult) {
        *outResult = *res;
    }

    e.remove<Component::NavQueryResult>();
    return true;
}

// ---- Squad Alert Propagation ----------------------------------------------

// Emits an AINoiseEvent at `caller`'s position and propagates the alert to
// nearby AISquadMember allies sharing the same squadId (respecting alertCooldown).
inline bool emitSquadAlert(
    flecs::entity caller,
    const glm::vec3& threatPos,
    flecs::entity threatEntity = flecs::entity{},
    float radiusOverride = -1.0f) {
    auto world = caller.world();
    const glm::vec3 callerPos = Detail::resolveWorldPos(caller);

    uint32_t squadId = 0;
    float radius = radiusOverride > 0.0f ? radiusOverride : 16.0f;

    if (auto* sm = caller.try_get_mut<Component::AISquadMember>()) {
        if (sm->alertTimer > 0.0f) {
            return false; // still on cooldown
        }
        squadId = sm->squadId;
        if (radiusOverride <= 0.0f) {
            radius = sm->alertRadius;
        }
        sm->alertTimer = sm->alertCooldown;
    }

    // 1. Emit a standard one-frame AINoiseEvent so any AIHearingSensor hears the shout.
    emitNoise(world, threatPos, radius, 1.0f, threatEntity.is_alive() ? threatEntity : caller);

    // 2. Directly notify nearby squadmates with the same squadId (even without hearing sensor).
    if (squadId != 0) {
        const auto& stdKeys = Detail::StandardBlackboardKeys::get();
        const auto& tacKeys = TacticalBlackboardKeys::get();
        const float rSq = radius * radius;

        world.each([&](flecs::entity ally, const Component::AISquadMember& allySquad, Component::AIBlackboard& allyBB) {
            if (ally == caller || allySquad.squadId != squadId) return;
            const glm::vec3 allyPos = Detail::resolveWorldPos(ally);
            const glm::vec3 diff = allyPos - callerPos;
            if (glm::dot(diff, diff) > rSq) return;

            allyBB.setVec3(stdKeys.heardNoisePos, threatPos);
            allyBB.setBool(stdKeys.hasHeardNoise, true);
            allyBB.setVec3(stdKeys.lastKnownTargetPos, threatPos);
            allyBB.setBool(tacKeys.squadAlerted, true);
            if (threatEntity.is_alive() && !allyBB.getBool(stdKeys.hasVisualTarget, false)) {
                allyBB.setEntity(stdKeys.target, threatEntity);
            }
            const float curAlert = allyBB.getFloat(stdKeys.alertLevel, 0.0f);
            allyBB.setFloat(stdKeys.alertLevel, std::max(curAlert, 0.75f));
        });
    }

    return true;
}

namespace Detail {

inline void installTacticalSystems(flecs::world& world, flecs::entity aiSense) {
    world.component<Component::AISquadMember>();
    (void)TacticalBlackboardKeys::get();

    // Tick down squad alert cooldowns each frame during AISense
    world.system<Component::AISquadMember>("AISquadCooldownTick")
        .kind(aiSense)
        .each([](flecs::iter& it, size_t, Component::AISquadMember& sm) {
            if (sm.alertTimer > 0.0f) {
                sm.alertTimer = std::max(0.0f, sm.alertTimer - it.delta_time());
            }
        });
}

} // namespace Detail

} // namespace Lu::AI
