#pragma once

#include "Global.hpp"
#include "flecs.h"
#include "Navigation.hpp"
#include "NavComponents.hpp"
#include "NavMeshModule.hpp"
#include "NavPathfinder.hpp"
#include "CharacterCapsule.hpp"
#include "component/Transform.hpp"

#include <DetourCrowd.h>

#include <algorithm>
#include <cmath>
#include <unordered_set>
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

inline dtCrowdAgentParams makeCrowdParams(
    const Component::NavAgent& agent,
    float effectiveSpeed,
    unsigned char filterSlot = 0) {
    dtCrowdAgentParams p{};
    p.radius = std::max(agent.radius, 0.05f);
    p.height = std::max(agent.height, 0.2f);
    p.maxAcceleration = std::max(agent.maxAcceleration, 0.5f);
    p.maxSpeed = std::max(effectiveSpeed, 0.05f);
    p.collisionQueryRange = p.radius * 12.0f;
    p.pathOptimizationRange = p.radius * 30.0f;
    p.separationWeight = std::max(agent.separationWeight, 0.0f);
    p.obstacleAvoidanceType = std::min<unsigned char>(agent.avoidanceQuality, 3);
    p.queryFilterType = std::min<unsigned char>(filterSlot, static_cast<unsigned char>(DT_CROWD_MAX_QUERY_FILTER_TYPE - 1));
    p.updateFlags = DT_CROWD_ANTICIPATE_TURNS |
                    DT_CROWD_OPTIMIZE_VIS |
                    DT_CROWD_OPTIMIZE_TOPO |
                    DT_CROWD_SEPARATION;
    if (agent.avoidanceQuality > 0) {
        p.updateFlags |= DT_CROWD_OBSTACLE_AVOIDANCE;
    }
    return p;
}

inline unsigned char configureCrowdFilterSlot(
    dtCrowd& crowd,
    flecs::entity e,
    const Component::NavQueryFilter* filter) {
    if (!filter) return 0;
    // Map entity into one of DetourCrowd's custom filter slots [1..15]
    const unsigned char slot = static_cast<unsigned char>(1u + (e.id() % (DT_CROWD_MAX_QUERY_FILTER_TYPE - 1)));
    if (dtQueryFilter* dtF = crowd.getEditableFilter(slot)) {
        dtF->setIncludeFlags(filter->includeFlags);
        dtF->setExcludeFlags(filter->excludeFlags);
        for (size_t i = 0; i < filter->areaCosts.size(); ++i) {
            dtF->setAreaCost(static_cast<int>(i), std::max(filter->areaCosts[i], 0.01f));
        }
    }
    return slot;
}

inline void unregisterCrowdAgent(Component::NavCrowdAgent& ca) {
    if (ca.index >= 0) {
        if (auto rt = ca.runtime.lock(); rt && rt->crowd) {
            rt->crowd->removeAgent(ca.index);
        }
    }
    ca.index = -1;
    ca.navMesh = flecs::entity{};
    ca.navVersion = 0;
    ca.runtime.reset();
    ca.hasMoveTarget = false;
    ca.lastAppliedSpeed = 0.0f;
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

// Manages NavAgent pathfinding, DetourCrowd RVO local avoidance, lifecycle tags
// (NavMoving / NavArrived / NavBlocked / NavStuck), and locomotion bridges for
// both DirectTransform and Jolt CharacterCapsule.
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
        world.component<NavCrowdAgent>();
        world.component<NavAgentDirty>();
        world.component<NavMoving>();
        world.component<NavArrived>();
        world.component<NavBlocked>();
        world.component<NavStuck>();

        // Always remove agent from dtCrowd when NavCrowdAgent is removed or entity is destructed.
        world.component<NavCrowdAgent>().on_remove([](flecs::entity, NavCrowdAgent& ca) {
            unregisterCrowdAgent(ca);
        });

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
                e.remove<NavCrowdAgent>();
                e.remove<NavState>();
                e.remove<NavPath>();
                e.remove<NavAgentDirty>();
                e.remove<NavMoving>();
                e.remove<NavArrived>();
                e.remove<NavBlocked>();
                e.remove<NavStuck>();
            });

        // ---- NavUpdate: crowd sync, target requests, dtCrowd::update, capsule input ----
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
                std::vector<std::shared_ptr<NavMeshRuntime>> activeCrowds;
                std::unordered_set<const NavMeshRuntime*> seenCrowds;

                // ---- Pass 1: register agents in dtCrowd & issue move targets ----
                for (flecs::entity e : agents) {
                    if (!e.is_alive()) continue;

                    // Structural mutations FIRST before acquiring component pointers.
                    if (!e.has<NavState>())      e.set<NavState>({});
                    if (!e.has<NavPath>())       e.set<NavPath>({});
                    if (!e.has<NavCrowdAgent>()) e.set<NavCrowdAgent>({});

                    const bool wasDirty = e.has<NavAgentDirty>();
                    if (wasDirty) e.remove<NavAgentDirty>();

                    const auto* agent  = e.try_get<NavAgent>();
                    const auto* tf     = e.try_get<Lu::Component::Transform>();
                    auto* state        = e.try_get_mut<NavState>();
                    auto* path         = e.try_get_mut<NavPath>();
                    auto* crowdAgent   = e.try_get_mut<NavCrowdAgent>();
                    if (!agent || !tf || !state || !path || !crowdAgent) continue;

                    const auto* target = e.try_get<NavTarget>();
                    const auto* filter = e.try_get<NavQueryFilter>();
                    const bool useCap  = usesCharacterCapsule(e, *agent);
                    auto* capsule      = useCap ? e.try_get_mut<CharacterCapsule>() : nullptr;

                    if (wasDirty) {
                        path->currentTargetWaypoint = 0;
                        path->repathTimer = 0.0f;
                    }

                    // Resolve NavMesh + dtCrowd runtime
                    const flecs::entity navEntity = resolveNavMeshForAgent(w, e);
                    const auto* navState = navEntity ? navEntity.try_get<NavMeshState>() : nullptr;
                    if (!navState || !navState->runtime || !navState->runtime->valid() || !navState->runtime->crowd) {
                        unregisterCrowdAgent(*crowdAgent);
                        state->status = NavStatus::NoNavMesh;
                        state->desiredVelocity = glm::vec3(0.0f);
                        if (capsule) capsule->stop();
                        syncStatusTags(e, state->status, false);
                        continue;
                    }
                    const std::shared_ptr<NavMeshRuntime>& rtPtr = navState->runtime;
                    const NavMeshRuntime& rt = *rtPtr;

                    if (seenCrowds.insert(rtPtr.get()).second) {
                        activeCrowds.push_back(rtPtr);
                    }

                    const float effectiveSpeed = (target && target->desiredSpeed > 0.0f)
                        ? std::min(target->desiredSpeed, agent->maxSpeed)
                        : agent->maxSpeed;
                    const unsigned char filterSlot = configureCrowdFilterSlot(*rt.crowd, e, filter);

                    // Register or re-register when NavMesh changed, rebuilt, or a streaming tile finally loaded under an invalid agent
                    const dtCrowdAgent* curCrowdAg = (crowdAgent->index >= 0 &&
                        crowdAgent->navMesh == navEntity &&
                        crowdAgent->navVersion == rt.version)
                        ? rt.crowd->getAgent(crowdAgent->index)
                        : nullptr;
                    const bool invalidInCrowd = !curCrowdAg || !curCrowdAg->active ||
                        (curCrowdAg->state == DT_CROWDAGENT_STATE_INVALID);

                    if (crowdAgent->index < 0 ||
                        crowdAgent->navMesh != navEntity ||
                        crowdAgent->navVersion != rt.version ||
                        invalidInCrowd) {
                        unregisterCrowdAgent(*crowdAgent);
                        const dtCrowdAgentParams params = makeCrowdParams(*agent, effectiveSpeed, filterSlot);
                        const int idx = rt.crowd->addAgent(&tf->position.x, &params);
                        if (idx >= 0) {
                            crowdAgent->index = idx;
                            crowdAgent->navMesh = navEntity;
                            crowdAgent->navVersion = rt.version;
                            crowdAgent->runtime = rtPtr;
                            crowdAgent->hasMoveTarget = false;
                            crowdAgent->lastAppliedSpeed = effectiveSpeed;
                            crowdAgent->filterSlot = filterSlot;
                        }
                    } else if (wasDirty ||
                               std::fabs(crowdAgent->lastAppliedSpeed - effectiveSpeed) > 1e-3f ||
                               crowdAgent->filterSlot != filterSlot) {
                        const dtCrowdAgentParams params = makeCrowdParams(*agent, effectiveSpeed, filterSlot);
                        rt.crowd->updateAgentParameters(crowdAgent->index, &params);
                        crowdAgent->lastAppliedSpeed = effectiveSpeed;
                        crowdAgent->filterSlot = filterSlot;
                    }

                    if (crowdAgent->index < 0) {
                        state->status = NavStatus::Blocked;
                        state->desiredVelocity = glm::vec3(0.0f);
                        if (capsule) capsule->stop();
                        syncStatusTags(e, state->status, false);
                        continue;
                    }

                    // No active target -> Idle & resetMoveTarget
                    if (!target || target->kind == NavTargetKind::None) {
                        if (crowdAgent->hasMoveTarget) {
                            rt.crowd->resetMoveTarget(crowdAgent->index);
                            crowdAgent->hasMoveTarget = false;
                        }
                        if (!path->corners.empty()) path->clear();
                        state->status = NavStatus::Idle;
                        state->desiredVelocity = glm::vec3(0.0f);
                        state->remainingDistance = 0.0f;
                        state->stuckTime = 0.0f;
                        if (capsule) capsule->stop();
                        syncStatusTags(e, state->status, false);
                        continue;
                    }

                    glm::vec3 goal(0.0f);
                    if (!resolveGoalPoint(*target, *path, goal)) {
                        if (crowdAgent->hasMoveTarget) {
                            rt.crowd->resetMoveTarget(crowdAgent->index);
                            crowdAgent->hasMoveTarget = false;
                        }
                        if (!path->corners.empty()) path->clear();
                        state->status = NavStatus::Blocked;
                        state->desiredVelocity = glm::vec3(0.0f);
                        if (capsule) capsule->stop();
                        syncStatusTags(e, state->status, false);
                        continue;
                    }

                    // If already Arrived or Blocked and target/navmesh/tilecache did not change, hold state
                    // (don't re-request or re-fire NavArrived / NavBlocked every frame).
                    const bool tileCacheChanged = (path->bakedGeometryVersion != rt.geometryVersion);
                    if (!wasDirty && !tileCacheChanged &&
                        (state->status == NavStatus::Arrived || state->status == NavStatus::Blocked) &&
                        path->bakedNavVersion == rt.version) {
                        const float finalAccept = std::max(target->acceptanceRadius, agent->stoppingDistance);
                        const bool targetMovedAway = (target->kind == NavTargetKind::Entity) &&
                            (horizDist(goal, tf->position) > finalAccept + target->repathDistanceThreshold);
                        if (!targetMovedAway) {
                            continue;
                        }
                    }

                    // Decide whether to (re)request move target
                    path->repathTimer += dt;
                    bool needRequest = wasDirty ||
                        tileCacheChanged ||
                        (path->bakedNavVersion != rt.version) ||
                        !crowdAgent->hasMoveTarget;

                    if (!needRequest && target->kind == NavTargetKind::Entity &&
                        path->repathTimer >= std::max(target->repathInterval, 0.02f)) {
                        if (horizDist(goal, crowdAgent->lastRequestedTarget) >= target->repathDistanceThreshold) {
                            needRequest = true;
                        }
                        path->repathTimer = 0.0f;
                    }

                    if (needRequest) {
                        const dtCrowdAgent* curAg = rt.crowd->getAgent(crowdAgent->index);
                        const glm::vec3 startPos = (curAg && curAg->active)
                            ? glm::vec3(curAg->npos[0], curAg->npos[1], curAg->npos[2])
                            : tf->position;

                        NavPathResult res = NavPathfinder::findStraightPath(rt, startPos, goal, filter);
                        path->bakedNavVersion = rt.version;
                        path->bakedGeometryVersion = rt.geometryVersion;
                        path->resolvedGoal = goal;
                        path->repathTimer = 0.0f;

                        if (!res.found || res.corners.empty()) {
                            rt.crowd->resetMoveTarget(crowdAgent->index);
                            crowdAgent->hasMoveTarget = false;
                            path->clear();
                            state->status = NavStatus::Blocked;
                            state->desiredVelocity = glm::vec3(0.0f);
                            state->remainingDistance = 0.0f;
                            if (capsule) capsule->stop();
                            syncStatusTags(e, state->status, false);
                            continue;
                        }

                        const dtQueryFilter dtFilter = NavPathfinder::buildFilter(filter);
                        const float ext[3] = {2.5f, 5.0f, 2.5f};
                        dtPolyRef endRef = 0;
                        float nearestEnd[3]{};
                        if (dtStatusSucceed(rt.query->findNearestPoly(&res.snappedEnd.x, ext, &dtFilter, &endRef, nearestEnd)) && endRef) {
                            rt.crowd->requestMoveTarget(crowdAgent->index, endRef, nearestEnd);
                            crowdAgent->hasMoveTarget = true;
                            crowdAgent->lastRequestedTarget = goal;
                        }

                        path->corners = std::move(res.corners);
                        path->currentCorner = 0;
                        path->partial = res.partial;
                        ++path->pathVersion;
                    }
                }

                // ---- Pass 2: step each active dtCrowd once ---------------------
                if (dt > 0.0f) {
                    for (const auto& rtPtr : activeCrowds) {
                        if (rtPtr && rtPtr->crowd) {
                            rtPtr->crowd->update(dt, nullptr);
                        }
                    }
                }

                // ---- Pass 3: read crowd steering, arrival & feed CharacterCapsule ----
                for (flecs::entity e : agents) {
                    if (!e.is_alive()) continue;
                    const auto* agent      = e.try_get<NavAgent>();
                    const auto* tf         = e.try_get<Lu::Component::Transform>();
                    const auto* target     = e.try_get<NavTarget>();
                    auto* state            = e.try_get_mut<NavState>();
                    auto* path             = e.try_get_mut<NavPath>();
                    auto* crowdAgent       = e.try_get_mut<NavCrowdAgent>();
                    if (!agent || !tf || !state || !path || !crowdAgent) continue;
                    if (!target || target->kind == NavTargetKind::None) continue;
                    if (crowdAgent->index < 0 || !crowdAgent->hasMoveTarget) continue;

                    auto rtPtr = crowdAgent->runtime.lock();
                    if (!rtPtr || !rtPtr->crowd) continue;
                    const dtCrowdAgent* ag = rtPtr->crowd->getAgent(crowdAgent->index);
                    if (!ag || !ag->active) continue;

                    const bool useCap = usesCharacterCapsule(e, *agent);
                    auto* capsule     = useCap ? e.try_get_mut<CharacterCapsule>() : nullptr;

                    const glm::vec3 curPos = useCap
                        ? tf->position
                        : glm::vec3(ag->npos[0], ag->npos[1], ag->npos[2]);

                    const glm::vec3 finalGoal = path->corners.empty() ? path->resolvedGoal : path->corners.back();
                    const float finalAccept   = std::max(target->acceptanceRadius, agent->stoppingDistance);
                    // Partial paths end on a NavMesh boundary edge where crowd radius prevents reaching exact edge.
                    const float reachAccept   = path->partial ? (finalAccept + agent->radius) : finalAccept;
                    const float distToGoal    = horizDist(curPos, finalGoal);

                    if (distToGoal <= reachAccept) {
                        if (target->kind == NavTargetKind::Waypoints && !target->waypoints.empty()) {
                            const bool hasNext = (path->currentTargetWaypoint + 1 < target->waypoints.size());
                            if (hasNext || target->loopWaypoints) {
                                path->currentTargetWaypoint = (path->currentTargetWaypoint + 1) % target->waypoints.size();
                                crowdAgent->hasMoveTarget = false;
                                path->clear();
                                state->status = NavStatus::Moving;
                                state->desiredVelocity = glm::vec3(0.0f);
                                syncStatusTags(e, state->status, false);
                                continue;
                            }
                        }

                        const bool unreachablePartial = path->partial &&
                            (horizDist(finalGoal, path->resolvedGoal) > finalAccept + agent->radius);

                        rtPtr->crowd->resetMoveTarget(crowdAgent->index);
                        if (dtCrowdAgent* editAg = rtPtr->crowd->getEditableAgent(crowdAgent->index)) {
                            editAg->vel[0] = editAg->vel[1] = editAg->vel[2] = 0.0f;
                            editAg->dvel[0] = editAg->dvel[1] = editAg->dvel[2] = 0.0f;
                        }
                        crowdAgent->hasMoveTarget = false;
                        state->status = unreachablePartial ? NavStatus::Blocked : NavStatus::Arrived;
                        state->desiredVelocity = glm::vec3(0.0f);
                        state->remainingDistance = 0.0f;
                        state->stuckTime = 0.0f;
                        if (capsule) capsule->stop();
                        syncStatusTags(e, state->status, false);
                        continue;
                    }

                    // Extract crowd avoidance velocity & off-mesh link state
                    const bool onOffMesh = (ag->state == DT_CROWDAGENT_STATE_OFFMESH);
                    state->onOffMeshLink = onOffMesh;

                    glm::vec3 vel(ag->vel[0], 0.0f, ag->vel[2]);
                    if (glm::length(vel) < 1e-3f) {
                        vel = glm::vec3(ag->dvel[0], 0.0f, ag->dvel[2]);
                    }
                    const float velLen = glm::length(vel);
                    const glm::vec3 dir = velLen > 1e-4f ? (vel / velLen) : glm::vec3(0.0f);

                    state->status = onOffMesh
                        ? NavStatus::OffMeshLink
                        : (path->partial ? NavStatus::PartialPath : NavStatus::Moving);
                    state->desiredVelocity = vel;
                    state->remainingDistance = distToGoal;
                    if (ag->ncorners > 0) {
                        state->nextCorner = glm::vec3(ag->cornerVerts[0], ag->cornerVerts[1], ag->cornerVerts[2]);
                    } else {
                        state->nextCorner = finalGoal;
                    }

                    if (capsule) {
                        if (onOffMesh) {
                            capsule->stop();
                            capsule->teleport(glm::vec3(ag->npos[0], ag->npos[1], ag->npos[2]));
                        } else if (velLen > 1e-3f) {
                            const bool wantsRun = velLen > (capsule->maxWalkSpeed * 1.05f);
                            capsule->setMove(dir, wantsRun);
                            const float targetYaw = std::atan2(dir.x, dir.z);
                            capsule->yaw = moveAngleTowards(capsule->yaw, targetYaw, agent->turnSpeed * dt);
                        } else {
                            capsule->stop();
                        }
                    }

                    syncStatusTags(e, state->status, state->stuckTime >= 1.5f);
                }
            });

        // ---- NavPostUpdate: write DirectTransform & hybrid-sync CharacterCapsule ----
        world.system<const NavAgent, Lu::Component::Transform, NavState, NavPath, NavCrowdAgent>("NavAgentPostUpdate")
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

                for (flecs::entity e : agents) {
                    if (!e.is_alive()) continue;
                    const auto* agent = e.try_get<NavAgent>();
                    auto* tf          = e.try_get_mut<Lu::Component::Transform>();
                    auto* state       = e.try_get_mut<NavState>();
                    auto* path        = e.try_get_mut<NavPath>();
                    auto* crowdAgent  = e.try_get_mut<NavCrowdAgent>();
                    if (!agent || !tf || !state || !path || !crowdAgent) continue;

                    const bool isMoving = (state->status == NavStatus::Moving ||
                                           state->status == NavStatus::PartialPath);
                    const bool useCap = usesCharacterCapsule(e, *agent);

                    auto rtPtr = crowdAgent->runtime.lock();
                    const dtCrowdAgent* ag = (rtPtr && rtPtr->crowd && crowdAgent->index >= 0)
                        ? rtPtr->crowd->getAgent(crowdAgent->index)
                        : nullptr;

                    if (useCap) {
                        if (const auto* capsule = e.try_get<CharacterCapsule>()) {
                            state->actualVelocity = capsule->velocity;
                            state->speed = capsule->moveSpeed;
                        }
                        // Hybrid drift sync: if Jolt pushed/blocked the capsule far from dtCrowd,
                        // snap the crowd agent back to the physical capsule feet.
                        if (ag && ag->active && rtPtr && rtPtr->crowd) {
                            const glm::vec3 crowdPos(ag->npos[0], ag->npos[1], ag->npos[2]);
                            if (horizDist(tf->position, crowdPos) > std::max(agent->radius * 2.0f, 0.75f)) {
                                const float spd = crowdAgent->lastAppliedSpeed > 0.0f
                                    ? crowdAgent->lastAppliedSpeed
                                    : agent->maxSpeed;
                                rtPtr->crowd->removeAgent(crowdAgent->index);
                                const dtCrowdAgentParams params = makeCrowdParams(*agent, spd);
                                crowdAgent->index = rtPtr->crowd->addAgent(&tf->position.x, &params);
                                crowdAgent->hasMoveTarget = false; // re-request on next NavUpdate
                            }
                        }
                    } else if (ag && ag->active) {
                        // DirectTransform: dtCrowd integrates position with RVO avoidance & height clamping
                        tf->position = glm::vec3(ag->npos[0], ag->npos[1], ag->npos[2]);
                        const glm::vec3 vel(ag->vel[0], ag->vel[1], ag->vel[2]);
                        const float horizSpeed = std::hypot(vel.x, vel.z);
                        if (horizSpeed > 0.05f && dt > 0.0f) {
                            const float targetYaw = std::atan2(vel.x, vel.z);
                            if (!path->hasYaw) {
                                path->yaw = targetYaw;
                                path->hasYaw = true;
                            } else {
                                path->yaw = moveAngleTowards(path->yaw, targetYaw, agent->turnSpeed * dt);
                            }
                            tf->rotation = glm::angleAxis(path->yaw, glm::vec3(0.0f, 1.0f, 0.0f));
                        }
                        state->actualVelocity = vel;
                        state->speed = horizSpeed;
                    } else {
                        state->actualVelocity = glm::vec3(0.0f);
                        state->speed = 0.0f;
                    }

                    // Stuck detection
                    const float desiredSpd = std::hypot(state->desiredVelocity.x, state->desiredVelocity.z);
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
