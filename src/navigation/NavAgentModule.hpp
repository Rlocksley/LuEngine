#pragma once

#include "Global.hpp"
#include "flecs.h"
#include "Navigation.hpp"
#include "NavComponents.hpp"
#include "NavMeshModule.hpp"
#include "NavPathfinder.hpp"
#include "CharacterCapsule.hpp"
#include "component/Transform.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

namespace Lu::Navigation {

namespace AgentDetail {

constexpr float kPi    = 3.14159265358979323846f;
constexpr float kTwoPi = 6.28318530717958647692f;

inline float wrapAngle(float a) noexcept {
    while (a >  kPi) a -= kTwoPi;
    while (a < -kPi) a += kTwoPi;
    return a;
}

inline float moveAngleTowards(float current, float target, float maxDelta) noexcept {
    const float diff = wrapAngle(target - current);
    if (std::fabs(diff) <= maxDelta) return target;
    return wrapAngle(current + (diff > 0.0f ? maxDelta : -maxDelta));
}

inline float horizDist(const glm::vec3& a, const glm::vec3& b) noexcept {
    const float dx = b.x - a.x;
    const float dz = b.z - a.z;
    return std::sqrt(dx * dx + dz * dz);
}

inline flecs::entity resolveNavMeshForAgent(flecs::world& world, flecs::entity agent) {
    flecs::entity bound{};
    agent.each<Component::NavMemberOf>([&](flecs::entity target) {
        if (!bound && target.is_alive() && target.has<Component::NavMesh>()) {
            bound = target;
        }
    });
    if (bound) return bound;

    flecs::entity first{};
    world.each<const Component::NavMesh>([&](flecs::entity e, const Component::NavMesh&) {
        if (!first) first = e;
    });
    return first;
}

inline bool usesCharacterCapsule(flecs::entity e, const Component::NavAgent& agent) {
    if (agent.locomotion == NavLocomotion::DirectTransform) return false;
    if (agent.locomotion == NavLocomotion::DriveCharacterCapsule) return e.has<Component::CharacterCapsule>();
    return e.has<Component::CharacterCapsule>();
}

inline void syncStatusTags(flecs::entity e, NavStatus status, bool stuck) {
    const bool wantMoving  = (status == NavStatus::Moving || status == NavStatus::PartialPath || status == NavStatus::OffMeshLink);
    const bool wantArrived = (status == NavStatus::Arrived);
    const bool wantBlocked = (status == NavStatus::Blocked || status == NavStatus::NoNavMesh);

    if (wantMoving  != e.has<Component::NavMoving>())  { if (wantMoving)  e.add<Component::NavMoving>();  else e.remove<Component::NavMoving>(); }
    if (wantArrived != e.has<Component::NavArrived>()) { if (wantArrived) e.add<Component::NavArrived>(); else e.remove<Component::NavArrived>(); }
    if (wantBlocked != e.has<Component::NavBlocked>()) { if (wantBlocked) e.add<Component::NavBlocked>(); else e.remove<Component::NavBlocked>(); }
    if (stuck       != e.has<Component::NavStuck>())   { if (stuck)       e.add<Component::NavStuck>();   else e.remove<Component::NavStuck>(); }
}

inline float computeRemainingDistance(const glm::vec3& pos, const Component::NavPath& path) {
    if (!path.valid()) return 0.0f;
    float total = horizDist(pos, path.corners[path.currentCorner]);
    for (size_t i = path.currentCorner; i + 1 < path.corners.size(); ++i) {
        total += horizDist(path.corners[i], path.corners[i + 1]);
    }
    return total;
}

inline bool resolveGoalPoint(
    const Component::NavTarget& target,
    Component::NavPath& path,
    glm::vec3& outGoal) {
    switch (target.kind) {
    case NavTargetKind::Point:
        outGoal = target.point;
        return true;
    case NavTargetKind::Entity:
        if (!target.targetEntity || !target.targetEntity.is_alive()) return false;
        if (const auto* wt = target.targetEntity.try_get<Component::WorldTransform>()) {
            outGoal = wt->position;
            return true;
        }
        if (const auto* t = target.targetEntity.try_get<Component::Transform>()) {
            outGoal = t->position;
            return true;
        }
        return false;
    case NavTargetKind::Waypoints:
        if (target.waypoints.empty()) return false;
        if (path.currentTargetWaypoint >= target.waypoints.size()) {
            path.currentTargetWaypoint = 0;
        }
        outGoal = target.waypoints[path.currentTargetWaypoint];
        return true;
    case NavTargetKind::None:
    default:
        return false;
    }
}

} // namespace AgentDetail
} // namespace Lu::Navigation

namespace Lu::Module {

// Manages NavAgent pathfinding (dtNavMeshQuery::findPath + findStraightPath),
// lifecycle tags (NavMoving / NavArrived / NavBlocked / NavStuck), and
// locomotion bridges for both DirectTransform and Jolt CharacterCapsule.
struct NavAgentModule {
    explicit NavAgentModule(flecs::world& world) {
        using namespace Component;
        using namespace Navigation;
        using namespace Navigation::AgentDetail;

        world.import<NavMeshModule>();

        world.component<NavAgent>();
        world.component<NavTarget>();
        world.component<NavQueryFilter>();
        world.component<NavState>();
        world.component<NavPath>();
        world.component<NavAgentDirty>();
        world.component<NavMoving>();
        world.component<NavArrived>();
        world.component<NavBlocked>();
        world.component<NavStuck>();

        const flecs::entity navUpdate     = world.lookup("NavUpdate");
        const flecs::entity navPostUpdate = world.lookup("NavPostUpdate");
        LU_ASSERT(navUpdate && navPostUpdate,
            "NavAgentModule", "NavAgentModule",
            "Navigation phases must be registered by NavMeshModule.");

        // ---- Flecs 4.1 Dirty-Tag Observers ---------------------------------
        world.observer<const NavAgent>("NavAgentMarkDirty")
            .event(flecs::OnAdd)
            .event(flecs::OnSet)
            .each([](flecs::entity e, const NavAgent&) {
                e.add<NavAgentDirty>();
            });

        world.observer<const NavTarget>("NavTargetMarkDirty")
            .event(flecs::OnAdd)
            .event(flecs::OnSet)
            .each([](flecs::entity e, const NavTarget&) {
                e.add<NavAgentDirty>();
            });

        world.observer<const NavTarget>("NavTargetRemoved")
            .event(flecs::OnRemove)
            .each([](flecs::entity e, const NavTarget&) {
                if (auto* cap = e.try_get_mut<CharacterCapsule>()) {
                    cap->stop();
                }
                e.add<NavAgentDirty>();
            });

        world.observer<const NavAgent>("NavAgentCleanup")
            .event(flecs::OnRemove)
            .each([](flecs::entity e, const NavAgent&) {
                e.remove<NavState>();
                e.remove<NavPath>();
                e.remove<NavAgentDirty>();
                e.remove<NavMoving>();
                e.remove<NavArrived>();
                e.remove<NavBlocked>();
                e.remove<NavStuck>();
            });

        // ---- NavUpdate: pathing + steering + CharacterCapsule input --------
        world.system<const NavAgent, const Lu::Component::Transform>("NavAgentUpdate")
            .kind(navUpdate)
            .immediate()
            .run([](flecs::iter& it) {
                const float dt = std::min(std::max(it.delta_time(), 0.0f), 0.1f);
                std::vector<flecs::entity> agents;
                while (it.next()) {
                    for (auto i : it) {
                        agents.push_back(it.entity(i));
                    }
                }

                flecs::world w = it.world();
                for (flecs::entity e : agents) {
                    if (!e.is_alive()) continue;

                    // Perform structural mutations BEFORE acquiring component pointers
                    // (in immediate mode, add/remove/set moves the entity between Flecs tables).
                    if (!e.has<NavState>()) e.set<NavState>({});
                    if (!e.has<NavPath>())  e.set<NavPath>({});

                    const bool wasDirty = e.has<NavAgentDirty>();
                    if (wasDirty) {
                        e.remove<NavAgentDirty>();
                    }

                    const auto* agent  = e.try_get<NavAgent>();
                    const auto* tf     = e.try_get<Lu::Component::Transform>();
                    auto* state        = e.try_get_mut<NavState>();
                    auto* path         = e.try_get_mut<NavPath>();
                    if (!agent || !tf || !state || !path) continue;

                    const auto* target = e.try_get<NavTarget>();
                    const auto* filter = e.try_get<NavQueryFilter>();
                    const bool useCap  = usesCharacterCapsule(e, *agent);
                    auto* capsule      = useCap ? e.try_get_mut<CharacterCapsule>() : nullptr;

                    if (wasDirty) {
                        path->currentTargetWaypoint = 0;
                        path->repathTimer = 0.0f;
                    }

                    // No active target -> Idle
                    if (!target || target->kind == NavTargetKind::None) {
                        if (!path->corners.empty()) path->clear();
                        state->status = NavStatus::Idle;
                        state->desiredVelocity = glm::vec3(0.0f);
                        state->remainingDistance = 0.0f;
                        state->stuckTime = 0.0f;
                        if (capsule) capsule->stop();
                        syncStatusTags(e, state->status, false);
                        continue;
                    }

                    // Resolve NavMesh runtime
                    const flecs::entity navEntity = resolveNavMeshForAgent(w, e);
                    const auto* navState = navEntity ? navEntity.try_get<NavMeshState>() : nullptr;
                    if (!navState || !navState->runtime || !navState->runtime->valid()) {
                        state->status = NavStatus::NoNavMesh;
                        state->desiredVelocity = glm::vec3(0.0f);
                        if (capsule) capsule->stop();
                        syncStatusTags(e, state->status, false);
                        continue;
                    }
                    const NavMeshRuntime& rt = *navState->runtime;

                    glm::vec3 goal(0.0f);
                    if (!resolveGoalPoint(*target, *path, goal)) {
                        if (!path->corners.empty()) path->clear();
                        state->status = NavStatus::Blocked;
                        state->desiredVelocity = glm::vec3(0.0f);
                        if (capsule) capsule->stop();
                        syncStatusTags(e, state->status, false);
                        continue;
                    }

                    // Determine if a new path must be computed
                    path->repathTimer += dt;
                    bool needRepath = wasDirty ||
                        (path->bakedNavVersion != rt.version) ||
                        !path->valid();

                    if (!needRepath && target->kind == NavTargetKind::Entity &&
                        path->repathTimer >= std::max(target->repathInterval, 0.02f)) {
                        if (horizDist(goal, path->resolvedGoal) >= target->repathDistanceThreshold) {
                            needRepath = true;
                        }
                        path->repathTimer = 0.0f;
                    }

                    if (needRepath) {
                        NavPathResult res = NavPathfinder::findStraightPath(rt, tf->position, goal, filter);
                        path->bakedNavVersion = rt.version;
                        path->resolvedGoal = goal;
                        path->repathTimer = 0.0f;
                        if (!res.found || res.corners.empty()) {
                            path->clear();
                            state->status = NavStatus::Blocked;
                            state->desiredVelocity = glm::vec3(0.0f);
                            state->remainingDistance = 0.0f;
                            if (capsule) capsule->stop();
                            syncStatusTags(e, state->status, false);
                            continue;
                        }
                        path->corners = std::move(res.corners);
                        path->currentCorner = 0;
                        path->partial = res.partial;
                        ++path->pathVersion;
                    }

                    // Advance through reached intermediate corners
                    const float finalAccept = std::max(target->acceptanceRadius, agent->stoppingDistance);
                    const float cornerAccept = std::max(0.15f, agent->radius * 0.6f);

                    while (path->currentCorner + 1 < path->corners.size() &&
                           horizDist(tf->position, path->corners[path->currentCorner]) <= cornerAccept) {
                        ++path->currentCorner;
                    }

                    const float distToFinal = computeRemainingDistance(tf->position, *path);
                    const bool atEndOfPath = (path->currentCorner + 1 >= path->corners.size()) &&
                                             (horizDist(tf->position, path->corners.back()) <= finalAccept);

                    if (atEndOfPath) {
                        if (target->kind == NavTargetKind::Waypoints && !target->waypoints.empty()) {
                            const bool hasNext = (path->currentTargetWaypoint + 1 < target->waypoints.size());
                            if (hasNext || target->loopWaypoints) {
                                path->currentTargetWaypoint = (path->currentTargetWaypoint + 1) % target->waypoints.size();
                                path->clear();
                                // Will repath immediately on next tick; keep Moving to avoid flicker
                                state->status = NavStatus::Moving;
                                state->desiredVelocity = glm::vec3(0.0f);
                                syncStatusTags(e, state->status, false);
                                continue;
                            }
                        }

                        // If partial path ended far from requested goal -> Blocked, else Arrived
                        const bool unreachablePartial = path->partial &&
                            (horizDist(path->corners.back(), goal) > finalAccept + agent->radius);

                        state->status = unreachablePartial ? NavStatus::Blocked : NavStatus::Arrived;
                        state->desiredVelocity = glm::vec3(0.0f);
                        state->remainingDistance = 0.0f;
                        state->stuckTime = 0.0f;
                        if (capsule) capsule->stop();
                        syncStatusTags(e, state->status, false);
                        continue;
                    }

                    // Compute desired horizontal velocity toward next corner
                    const glm::vec3 nextCorner = path->corners[path->currentCorner];
                    glm::vec3 toCorner = nextCorner - tf->position;
                    toCorner.y = 0.0f;
                    const float cornerLen = glm::length(toCorner);
                    const glm::vec3 dir = cornerLen > 1e-4f ? (toCorner / cornerLen) : glm::vec3(0.0f);

                    float desiredSpeed = (target->desiredSpeed > 0.0f)
                        ? std::min(target->desiredSpeed, agent->maxSpeed)
                        : agent->maxSpeed;

                    // Gentle deceleration when approaching final waypoint
                    const float slowRadius = std::max(finalAccept * 2.0f, 0.8f);
                    if (distToFinal < slowRadius && slowRadius > 1e-4f) {
                        const float factor = std::clamp(distToFinal / slowRadius, 0.25f, 1.0f);
                        desiredSpeed *= factor;
                    }

                    state->status = path->partial ? NavStatus::PartialPath : NavStatus::Moving;
                    state->nextCorner = nextCorner;
                    state->remainingDistance = distToFinal;
                    state->desiredVelocity = dir * desiredSpeed;

                    if (capsule) {
                        const bool wantsRun = desiredSpeed > (capsule->maxWalkSpeed * 1.05f);
                        capsule->setMove(dir, wantsRun);
                        if (cornerLen > 1e-4f) {
                            const float targetYaw = std::atan2(dir.x, dir.z);
                            capsule->yaw = moveAngleTowards(capsule->yaw, targetYaw, agent->turnSpeed * dt);
                        }
                    }

                    syncStatusTags(e, state->status, state->stuckTime >= 1.5f);
                }
            });

        // ---- NavPostUpdate: integrate DirectTransform & sync physics state --
        world.system<const NavAgent, Lu::Component::Transform, NavState, NavPath>("NavAgentPostUpdate")
            .kind(navPostUpdate)
            .immediate()
            .run([](flecs::iter& it) {
                const float dt = std::min(std::max(it.delta_time(), 0.0f), 0.1f);
                std::vector<flecs::entity> agents;
                while (it.next()) {
                    for (auto i : it) {
                        agents.push_back(it.entity(i));
                    }
                }

                flecs::world w = it.world();
                for (flecs::entity e : agents) {
                    if (!e.is_alive()) continue;
                    const auto* agent = e.try_get<NavAgent>();
                    auto* tf          = e.try_get_mut<Lu::Component::Transform>();
                    auto* state       = e.try_get_mut<NavState>();
                    auto* path        = e.try_get_mut<NavPath>();
                    if (!agent || !tf || !state || !path) continue;

                    const bool isMoving = (state->status == NavStatus::Moving ||
                                           state->status == NavStatus::PartialPath);
                    const bool useCap = usesCharacterCapsule(e, *agent);

                    if (useCap) {
                        if (const auto* capsule = e.try_get<CharacterCapsule>()) {
                            state->actualVelocity = capsule->velocity;
                            state->speed = capsule->moveSpeed;
                        }
                    } else if (isMoving && dt > 0.0f) {
                        const glm::vec3 step = state->desiredVelocity * dt;
                        tf->position.x += step.x;
                        tf->position.z += step.z;

                        // Clamp Y to NavMesh surface so agent walks smoothly up ramps & terrain
                        const flecs::entity navEntity = resolveNavMeshForAgent(w, e);
                        if (const auto* navState = navEntity ? navEntity.try_get<NavMeshState>() : nullptr) {
                            if (navState->runtime && navState->runtime->valid()) {
                                float sampledY = tf->position.y;
                                if (NavPathfinder::sampleHeight(*navState->runtime, tf->position, sampledY,
                                                                e.try_get<NavQueryFilter>())) {
                                    tf->position.y = sampledY;
                                }
                            }
                        }

                        const float horizSpeed = glm::length(glm::vec2(state->desiredVelocity.x, state->desiredVelocity.z));
                        if (horizSpeed > 1e-4f) {
                            const float targetYaw = std::atan2(state->desiredVelocity.x, state->desiredVelocity.z);
                            if (!path->hasYaw) {
                                path->yaw = targetYaw;
                                path->hasYaw = true;
                            } else {
                                path->yaw = moveAngleTowards(path->yaw, targetYaw, agent->turnSpeed * dt);
                            }
                            tf->rotation = glm::angleAxis(path->yaw, glm::vec3(0.0f, 1.0f, 0.0f));
                        }

                        state->actualVelocity = state->desiredVelocity;
                        state->speed = horizSpeed;
                    } else {
                        state->actualVelocity = glm::vec3(0.0f);
                        state->speed = 0.0f;
                    }

                    // Stuck detection
                    const float desiredSpd = glm::length(glm::vec2(state->desiredVelocity.x, state->desiredVelocity.z));
                    if (isMoving && desiredSpd > 0.2f && state->speed < 0.08f) {
                        state->stuckTime += dt;
                    } else {
                        state->stuckTime = 0.0f;
                    }
                    const bool isStuck = state->stuckTime >= 1.5f;
                    if (isStuck != e.has<NavStuck>()) {
                        if (isStuck) e.add<NavStuck>(); else e.remove<NavStuck>();
                    }
                }
            });
    }
};

} // namespace Lu::Module
