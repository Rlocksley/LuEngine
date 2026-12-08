// ============================================================================
//  Phase 8.4 Verification Test: Tactical NavQueries, Squad Alerts & Guard AI
//
//  Headless automated test verifying:
//    1. Tactical NavQuery helpers (requestRandomFleePoint, requestWalkableRaycast,
//       requestPathCost + consumeTacticalResult syncing to AIBlackboard).
//    2. Squad Alert propagation via emitSquadAlert (alerts nearby same-squad
//       allies + emits AINoiseEvent, respects cooldown, ignores other squads).
//    3. Full Guard AI graph lifecycle driven purely via ECS components
//       (Patrol -> Investigate on noise -> Chase on sight -> Flee when low HP
//        using NavQuery::RandomPointInRadius -> Patrol when safe).
// ============================================================================
#include "AIModule.hpp"
#include "NavMeshModule.hpp"
#include "NavAgentModule.hpp"
#include "component/CpuMeshGeometry.hpp"
#include "component/Mesh.hpp"
#include "component/Transform.hpp"
#include "flecs.h"

#include <cmath>
#include <iostream>
#include <memory>
#include <vector>

namespace {

int fail(const char* msg) {
    std::cerr << "[FAIL] " << msg << "\n";
    return 1;
}

Lu::Component::Transform makeTf(const glm::vec3& pos) {
    return Lu::Component::Transform(pos, glm::vec3(0.0f), glm::vec3(1.0f));
}

Lu::Component::WorldTransform makeWTf(const glm::vec3& pos) {
    return Lu::Component::WorldTransform(pos, glm::vec3(0.0f), glm::vec3(1.0f));
}

std::shared_ptr<const Lu::Core::NavSourceMesh> makeFloorMesh(float halfX, float halfZ) {
    // LuEngine CW winding on top face (+Y normal after Recast CCW flip)
    return Lu::Core::NavSourceMesh::fromPositions(
        {
            {-halfX, 0.0f, -halfZ},
            { halfX, 0.0f, -halfZ},
            { halfX, 0.0f,  halfZ},
            {-halfX, 0.0f,  halfZ},
        },
        {0, 1, 2, 0, 2, 3});
}

} // namespace

int main() {
    using namespace Lu;
    using namespace Lu::Component;

    flecs::world world;
    world.import<Module::NavMeshModule>();
    world.import<Module::NavAgentModule>();
    world.import<Module::AIModule>();

    // ---- Build a 30x30 walkable floor NavMesh ------------------------------
    auto nav = world.entity("TestNav").set<NavMesh>({
        .agentRadius     = 0.35f,
        .agentHeight     = 1.8f,
        .maxSlopeDegrees = 45.0f,
        .maxClimb        = 0.4f,
        .cellSize        = 0.25f,
        .cellHeight      = 0.15f,
        .tileSize        = 0,
        .maxAgents       = 32,
    });

    auto floorGeom = world.entity("FloorGeom")
        .set<CpuMeshGeometry>({makeFloorMesh(15.0f, 15.0f), true});
    world.entity("Floor")
        .set<Transform>(makeTf({0.0f, 0.0f, 0.0f}))
        .set<WorldTransform>(makeWTf({0.0f, 0.0f, 0.0f}))
        .set<Mesh>({floorGeom, flecs::entity{}})
        .set<NavSurface>({.area = NavArea::Walkable})
        .add<NavMemberOf>(nav);

    // Step once to bake NavMesh
    world.progress(0.016f);
    if (!nav.has<NavMeshReady>()) {
        return fail("NavMesh failed to bake for Phase 8.4 test");
    }

    // ---- Test 1: Tactical NavQuery helpers ---------------------------------
    auto scout = world.entity("Scout")
        .set<Transform>(makeTf({0.0f, 0.0f, 0.0f}))
        .set<WorldTransform>(makeWTf({0.0f, 0.0f, 0.0f}))
        .set<AIBlackboard>({});

    // 1a. Random flee point away from threat at (0, 0, 5)
    AI::requestRandomFleePoint(scout, {0.0f, 0.0f, 5.0f}, 6.0f, 4.0f, nav);
    world.progress(0.016f);

    NavQueryResult fleeRes{};
    {
        auto* bb = scout.try_get_mut<AIBlackboard>();
        if (!bb || !AI::consumeTacticalResult(scout, *bb, &fleeRes)) {
            return fail("Test 1a: consumeTacticalResult failed for RandomPointInRadius");
        }
        const auto& tk = AI::TacticalBlackboardKeys::get();
        if (!bb->getBool(tk.hasTacticalPoint, false)) {
            return fail("Test 1a: blackboard hasTacticalPoint not set");
        }
        if (glm::length(fleeRes.point - glm::vec3(0.0f, 0.0f, 5.0f)) < 1.5f) {
            return fail("Test 1a: flee point was too close to threat");
        }
    }

    // 1b. Walkable raycast across clear floor
    AI::requestWalkableRaycast(scout, {-5.0f, 0.0f, 0.0f}, {5.0f, 0.0f, 0.0f}, nav);
    world.progress(0.016f);
    NavQueryResult rayRes{};
    {
        auto* bb = scout.try_get_mut<AIBlackboard>();
        if (!bb || !AI::consumeTacticalResult(scout, *bb, &rayRes)) {
            return fail("Test 1b: consumeTacticalResult failed for Raycast");
        }
        if (rayRes.hit) {
            return fail("Test 1b: raycast on clear floor unexpectedly hit boundary");
        }
    }

    // 1c. PathCost across floor
    AI::requestPathCost(scout, {-6.0f, 0.0f, 0.0f}, {6.0f, 0.0f, 0.0f}, nav);
    world.progress(0.016f);
    NavQueryResult costRes{};
    {
        auto* bb = scout.try_get_mut<AIBlackboard>();
        if (!bb || !AI::consumeTacticalResult(scout, *bb, &costRes)) {
            return fail("Test 1c: consumeTacticalResult failed for PathCost");
        }
        if (costRes.pathCost < 10.0f || costRes.pathCost > 14.0f) {
            return fail("Test 1c: unexpected PathCost across 12m flat floor");
        }
    }

    // ---- Test 2: Squad Alert Propagation -----------------------------------
    auto player = world.entity("Player")
        .set<Transform>(makeTf({0.0f, 0.0f, 8.0f}))
        .set<WorldTransform>(makeWTf({0.0f, 0.0f, 8.0f}))
        .set<AIPerceivable>({.faction = 1, .targetOffset = {0.0f, 1.0f, 0.0f}, .visibility = 1.0f});

    auto leader = world.entity("Leader")
        .set<Transform>(makeTf({0.0f, 0.0f, 0.0f}))
        .set<WorldTransform>(makeWTf({0.0f, 0.0f, 0.0f}))
        .set<AIBlackboard>({})
        .set<AISquadMember>({.squadId = 7, .alertRadius = 15.0f, .alertCooldown = 2.0f});

    auto allyNear = world.entity("AllyNear")
        .set<Transform>(makeTf({6.0f, 0.0f, 0.0f}))
        .set<WorldTransform>(makeWTf({6.0f, 0.0f, 0.0f}))
        .set<AIBlackboard>({})
        .set<AISquadMember>({.squadId = 7, .alertRadius = 15.0f});

    auto otherSquad = world.entity("OtherSquad")
        .set<Transform>(makeTf({4.0f, 0.0f, 0.0f}))
        .set<WorldTransform>(makeWTf({4.0f, 0.0f, 0.0f}))
        .set<AIBlackboard>({})
        .set<AISquadMember>({.squadId = 99, .alertRadius = 15.0f});

    if (!AI::emitSquadAlert(leader, {0.0f, 0.0f, 8.0f}, player)) {
        return fail("Test 2: emitSquadAlert returned false on fresh leader");
    }
    // Immediate second call should be blocked by cooldown
    if (AI::emitSquadAlert(leader, {0.0f, 0.0f, 8.0f}, player)) {
        return fail("Test 2: emitSquadAlert ignored alertCooldown");
    }

    const auto& tk = AI::TacticalBlackboardKeys::get();
    const auto& sk = AI::Detail::StandardBlackboardKeys::get();
    if (!allyNear.get<AIBlackboard>().getBool(tk.squadAlerted, false) ||
        !allyNear.get<AIBlackboard>().getBool(sk.hasHeardNoise, false)) {
        return fail("Test 2: nearby squadmate was not alerted");
    }
    if (otherSquad.get<AIBlackboard>().getBool(tk.squadAlerted, false)) {
        return fail("Test 2: different squad entity was erroneously squad-alerted");
    }

    // ---- Test 3: Full Guard AI Lifecycle (Patrol -> Investigate -> Chase -> Flee -> Patrol) ----
    const auto kHpRatio = Core::internAIKey("hpRatio");

    AIGraphBuilder("GuardTacticsTest")
        .state<AIState::Patrol>("Patrol")
            .onEnter([](flecs::entity e, AIBlackboard&) {
                AI::moveToPoint(e, {-8.0f, 0.0f, -8.0f}, 3.0f, 0.6f);
            })
        .state<AIState::Investigate>("Investigate")
            .onEnter([&](flecs::entity e, AIBlackboard& bb) {
                AI::moveToPoint(e, bb.getVec3(sk.heardNoisePos, {0.0f, 0.0f, 0.0f}), 3.5f, 0.8f);
            })
        .state<AIState::Chase>("Chase")
            .onEnter([&](flecs::entity e, AIBlackboard& bb) {
                auto tgt = bb.getEntity(e.world(), sk.target);
                if (tgt.is_alive()) {
                    AI::chaseEntity(e, tgt, 5.0f, 1.2f);
                    AI::emitSquadAlert(e, bb.getVec3(sk.lastKnownTargetPos, {0.0f, 0.0f, 0.0f}), tgt);
                }
            })
        .state<AIState::Flee>("Flee")
            .onEnter([&, nav](flecs::entity e, AIBlackboard& bb) {
                bb.setBool(tk.hasTacticalPoint, false);
                AI::requestRandomFleePoint(e, bb.getVec3(sk.lastKnownTargetPos, {0.0f, 0.0f, 0.0f}), 8.0f, 4.0f, nav);
            })
            .onUpdate([&](flecs::entity e, AIBlackboard& bb, float) {
                NavQueryResult res{};
                if (AI::consumeTacticalResult(e, bb, &res)) {
                    AI::moveToPoint(e, res.point, 5.5f, 0.7f);
                }
            })

        .transition("Patrol", "Investigate")
            .when([&](flecs::entity, const AIBlackboard& bb) {
                return bb.getBool(sk.hasHeardNoise, false);
            })
            .utility([](flecs::entity, const AIBlackboard&) { return 0.6f; })
        .transition("Patrol", "Chase")
            .when([&](flecs::entity, const AIBlackboard& bb) {
                return bb.getBool(sk.hasVisualTarget, false);
            })
            .utility([](flecs::entity, const AIBlackboard&) { return 0.9f; })
        .transition("Investigate", "Chase")
            .when([&](flecs::entity, const AIBlackboard& bb) {
                return bb.getBool(sk.hasVisualTarget, false);
            })
            .utility([](flecs::entity, const AIBlackboard&) { return 0.95f; })
        .transition("Investigate", "Patrol")
            .when([&](flecs::entity, const AIBlackboard& bb) {
                return !bb.getBool(sk.hasHeardNoise, false);
            })
            .utility([](flecs::entity, const AIBlackboard&) { return 0.3f; })
        .transition("Chase", "Patrol")
            .when([&](flecs::entity, const AIBlackboard& bb) {
                return !bb.getBool(sk.hasVisualTarget, false) && bb.getFloat(sk.alertLevel, 0.0f) < 0.05f;
            })
            .utility([](flecs::entity, const AIBlackboard&) { return 0.5f; })
        .transition("Flee", "Patrol")
            .when([&](flecs::entity, const AIBlackboard& bb) {
                return bb.getFloat(kHpRatio, 1.0f) >= 0.5f;
            })
            .utility([](flecs::entity, const AIBlackboard&) { return 0.8f; })
        .transitionAny("Flee")
            .when([&](flecs::entity, const AIBlackboard& bb) {
                return bb.getFloat(kHpRatio, 1.0f) < 0.3f;
            })
            .utility([](flecs::entity, const AIBlackboard&) { return 1.0f; })

        .start("Patrol")
        .build();

    // Place player far behind guard initially
    player.set<Transform>(makeTf({0.0f, 0.0f, -12.0f}));
    player.set<WorldTransform>(makeWTf({0.0f, 0.0f, -12.0f}));

    auto guard = world.entity("Guard")
        .set<Transform>(makeTf({0.0f, 0.0f, 0.0f}))
        .set<WorldTransform>(makeWTf({0.0f, 0.0f, 0.0f}))
        .set<NavAgent>({.radius = 0.35f, .height = 1.8f, .maxSpeed = 5.0f, .locomotion = NavLocomotion::DirectTransform})
        .add<NavMemberOf>(nav)
        .set<AIVisionSensor>({.range = 12.0f, .fovDegrees = 100.0f, .losCheck = false})
        .set<AIHearingSensor>({.range = 15.0f, .minLoudness = 0.2f})
        .set<AISquadMember>({.squadId = 1, .alertRadius = 15.0f})
        .set<AIBlackboard>({})
        .set<AIBrain>(AIBrain::create("GuardTacticsTest", 0.0f));
    guard.try_get_mut<AIBlackboard>()->setFloat(kHpRatio, 1.0f);

    // Tick 1: starts in Patrol
    world.progress(0.05f);
    if (!guard.has<AIState::Patrol>()) {
        return fail("Test 3: guard did not start in Patrol");
    }

    // Emit noise -> should enter Investigate
    AI::emitNoise(world, {3.0f, 0.0f, 2.0f}, 12.0f, 1.0f);
    world.progress(0.05f);
    if (!guard.has<AIState::Investigate>()) {
        return fail("Test 3: guard did not transition to Investigate after noise");
    }

    // Move player directly in front of guard (+Z) -> should spot & enter Chase
    const glm::vec3 gPos = guard.get<Transform>().position;
    const glm::quat gRot = guard.get<Transform>().rotation;
    const glm::vec3 gFwd = glm::normalize(gRot * glm::vec3(0.0f, 0.0f, 1.0f));
    const glm::vec3 inFront = gPos + gFwd * 5.0f;
    player.set<Transform>(makeTf(inFront));
    player.set<WorldTransform>(makeWTf(inFront));
    world.progress(0.05f);
    if (!guard.has<AIState::Chase>()) {
        return fail("Test 3: guard did not transition to Chase upon seeing player");
    }

    // Injure guard -> should transitionAny to Flee and resolve a tactical flee point
    guard.try_get_mut<AIBlackboard>()->setFloat(kHpRatio, 0.15f);
    world.progress(0.05f);
    if (!guard.has<AIState::Flee>()) {
        return fail("Test 3: injured guard did not transition to Flee");
    }
    // Next frame executes NavUpdate (RandomPointInRadius) + AIAct (consumeTacticalResult -> moveToPoint)
    world.progress(0.05f);
    if (!guard.get<AIBlackboard>().getBool(tk.hasTacticalPoint, false)) {
        return fail("Test 3: fleeing guard did not receive tactical RandomPointInRadius result");
    }

    // Heal guard -> should return to Patrol
    guard.try_get_mut<AIBlackboard>()->setFloat(kHpRatio, 1.0f);
    world.progress(0.05f);
    if (!guard.has<AIState::Patrol>()) {
        return fail("Test 3: healed guard did not return to Patrol");
    }

    std::cout << "[PASS] Phase 8.4 Tactical NavQueries, Squad Alerts & Guard AI test succeeded.\n";
    return 0;
}
