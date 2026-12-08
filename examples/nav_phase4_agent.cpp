#include "flecs.h"
#include "Shape.hpp"
#include "PhysicsModule.hpp"
#include "CharacterCapsule.hpp"
#include "NavMeshModule.hpp"
#include "NavAgentModule.hpp"

#include <cmath>
#include <iostream>

namespace {

Lu::Component::Transform makeTransform(
    const glm::vec3& pos,
    const glm::vec3& eulerRad = glm::vec3(0.0f),
    const glm::vec3& scale = glm::vec3(1.0f)) {
    return Lu::Component::Transform(pos, eulerRad, scale);
}

float horizDist(const glm::vec3& a, const glm::vec3& b) {
    return std::hypot(b.x - a.x, b.z - a.z);
}

} // namespace

int main() {
    flecs::world world;
    world.import<Lu::Module::PhysicsModule>();
    world.import<Lu::Module::CharacterCapsuleModule>();
    world.import<Lu::Module::NavMeshModule>();
    world.import<Lu::Module::NavAgentModule>();

    const Lu::Shape::Cube unitCube{.halfSize = {0.5f, 0.5f, 0.5f}};
    auto cubeGeom = world.entity("Mesh::Cube").set<Lu::Component::CpuMeshGeometry>({
        Lu::Core::NavSourceMesh::fromVertices(unitCube.getVertices(), unitCube.getIndices()),
        /*isClockwise=*/true
    });

    auto nav = world.entity("ArenaNav").set<Lu::Component::NavMesh>({
        .agentRadius     = 0.35f,
        .agentHeight     = 1.80f,
        .maxSlopeDegrees = 45.0f,
        .maxClimb        = 0.40f,
        .cellSize        = 0.25f,
        .cellHeight      = 0.15f,
        .tileSize        = 32,
    });

    auto spawnBox = [&](const char* name, const glm::vec3& pos, const glm::vec3& size,
                        const glm::vec3& eulerRad = glm::vec3(0.0f), bool addPhysics = false) {
        auto parent = world.entity((std::string(name) + "_Parent").c_str())
            .set<Lu::Component::Transform>(makeTransform(pos, eulerRad, size));
        if (addPhysics) {
            parent.set<Lu::Component::RigidBodyDesc>({
                .shape       = Lu::Component::ShapeKind::Box,
                .kind        = Lu::Component::BodyKind::Static,
                .halfExtents = size * 0.5f,
                .layer       = Lu::Layers::STATIC_ENVIRONMENT,
            });
        }
        return world.entity(name)
            .child_of(parent)
            .set<Lu::Component::Mesh>({cubeGeom, flecs::entity{}})
            .set<Lu::Component::NavSurface>({.area = Lu::NavArea::Walkable})
            .add<Lu::Component::NavMemberOf>(nav);
    };

    // Main 24x24 floor at y = 0 (with Jolt static collider for CharacterCapsule test)
    spawnBox("Floor",     {0.0f, -0.5f, 0.0f},  {24.0f, 1.0f, 24.0f}, {0.0f, 0.0f, 0.0f}, true);
    // Center pillar obstacle (with Jolt static collider)
    spawnBox("Pillar",    {0.0f,  1.5f, 0.0f},  {3.0f,  3.0f, 3.0f},  {0.0f, 0.0f, 0.0f}, true);
    // Upper deck + ramp
    spawnBox("UpperDeck", {5.5f,  0.75f, 7.0f}, {6.0f,  1.5f, 5.0f});
    spawnBox("Ramp",      {5.5f,  0.55f, 2.7f}, {3.0f,  0.4f, 4.5f},  {-0.38f, 0.0f, 0.0f});
    // Disconnected island (unreachable from main floor)
    spawnBox("Island",    {40.0f, -0.5f, 0.0f}, {6.0f,  1.0f, 6.0f});

    // ---- Test 1: DirectTransform agent navigates around pillar & up ramp ----
    int arrivedEventCount = 0;
    world.observer("TestOnArrived")
        .event(flecs::OnAdd)
        .with<Lu::Component::NavArrived>()
        .each([&](flecs::entity e) {
            if (e.name() == "Scout") ++arrivedEventCount;
        });

    auto scout = world.entity("Scout")
        .set<Lu::Component::Transform>(makeTransform({-6.0f, 0.0f, -6.0f}))
        .set<Lu::Component::NavAgent>({.maxSpeed = 6.0f, .stoppingDistance = 0.4f})
        .set<Lu::Component::NavTarget>(Lu::Component::NavTarget::toPoint({5.5f, 1.5f, 7.5f}));

    // ---- Test 2: Chasing a moving entity (NavTarget::toEntity) --------------
    auto runner = world.entity("Runner")
        .set<Lu::Component::Transform>(makeTransform({-8.0f, 0.0f, 4.0f}));
    auto chaser = world.entity("Chaser")
        .set<Lu::Component::Transform>(makeTransform({-8.0f, 0.0f, -4.0f}))
        .set<Lu::Component::NavAgent>({.maxSpeed = 6.5f, .stoppingDistance = 0.5f})
        .set<Lu::Component::NavTarget>(Lu::Component::NavTarget::toEntity(runner, 1.0f));

    // ---- Test 3: Multi-waypoint patrol (non-looping) ------------------------
    auto patroller = world.entity("Patroller")
        .set<Lu::Component::Transform>(makeTransform({-9.0f, 0.0f, -9.0f}))
        .set<Lu::Component::NavAgent>({.maxSpeed = 7.0f, .stoppingDistance = 0.4f})
        .set<Lu::Component::NavTarget>(Lu::Component::NavTarget::followWaypoints({
            {-4.0f, 0.0f, -9.0f},
            {-4.0f, 0.0f, -5.0f},
            {-9.0f, 0.0f, -5.0f},
        }, /*loop=*/false));

    // ---- Test 4: Unreachable island -> NavBlocked ---------------------------
    auto blockedAgent = world.entity("BlockedAgent")
        .set<Lu::Component::Transform>(makeTransform({-7.0f, 0.0f, -7.0f}))
        .set<Lu::Component::NavAgent>({.maxSpeed = 5.0f})
        .set<Lu::Component::NavTarget>(Lu::Component::NavTarget::toPoint({40.0f, 0.0f, -7.0f}));

    // ---- Test 5: Jolt CharacterCapsule locomotion bridge --------------------
    auto hero = world.entity("HeroCapsule")
        .set<Lu::Component::Transform>(makeTransform({-7.0f, 0.05f, 0.0f}))
        .set<Lu::Component::CharacterCapsule>({
            .radius = 0.35f, .halfHeight = 0.55f,
            .maxWalkSpeed = 3.0f, .maxRunSpeed = 6.0f,
        })
        .set<Lu::Component::NavAgent>({
            .radius = 0.35f, .maxSpeed = 5.5f, .stoppingDistance = 0.6f,
            .locomotion = Lu::NavLocomotion::DriveCharacterCapsule,
        })
        .set<Lu::Component::NavTarget>(Lu::Component::NavTarget::toPoint({7.0f, 0.0f, 0.0f}));

    // Simulate 8 seconds at 60 Hz (480 frames)
    constexpr float dt = 1.0f / 60.0f;
    for (int frame = 0; frame < 480; ++frame) {
        // Move runner slowly along +X for the first 2 seconds
        if (frame < 120) {
            if (auto* rtf = runner.try_get_mut<Lu::Component::Transform>()) {
                rtf->position.x += 2.0f * dt;
            }
        }
        world.progress(dt);
    }

    // Verify Test 1: Scout reached upper deck
    const auto& scoutPos = scout.get<Lu::Component::Transform>().position;
    if (!scout.has<Lu::Component::NavArrived>() || arrivedEventCount != 1 ||
        horizDist(scoutPos, {5.5f, 1.5f, 7.5f}) > 0.8f || scoutPos.y < 1.25f) {
        std::cerr << "[FAIL] Test 1 (Scout ramp): arrived=" << scout.has<Lu::Component::NavArrived>()
                  << " events=" << arrivedEventCount
                  << " pos=(" << scoutPos.x << "," << scoutPos.y << "," << scoutPos.z << ")\n";
        return 1;
    }

    // Verify Test 2: Chaser caught moving runner
    const auto& runnerPos = runner.get<Lu::Component::Transform>().position;
    const auto& chaserPos = chaser.get<Lu::Component::Transform>().position;
    if (!chaser.has<Lu::Component::NavArrived>() || horizDist(chaserPos, runnerPos) > 1.5f) {
        std::cerr << "[FAIL] Test 2 (Chaser): arrived=" << chaser.has<Lu::Component::NavArrived>()
                  << " dist=" << horizDist(chaserPos, runnerPos) << '\n';
        return 2;
    }

    // Verify Test 3: Patroller finished all 3 waypoints
    const auto& patrolPos = patroller.get<Lu::Component::Transform>().position;
    if (!patroller.has<Lu::Component::NavArrived>() || horizDist(patrolPos, {-9.0f, 0.0f, -5.0f}) > 0.8f) {
        std::cerr << "[FAIL] Test 3 (Patroller): arrived=" << patroller.has<Lu::Component::NavArrived>()
                  << " pos=(" << patrolPos.x << "," << patrolPos.z << ")\n";
        return 3;
    }

    // Verify Test 4: BlockedAgent detected unreachable island
    if (!blockedAgent.has<Lu::Component::NavBlocked>()) {
        const auto& bp = blockedAgent.get<Lu::Component::Transform>().position;
        const auto* bs = blockedAgent.try_get<Lu::Component::NavState>();
        const auto* bpath = blockedAgent.try_get<Lu::Component::NavPath>();
        std::cerr << "[FAIL] Test 4 (BlockedAgent): expected NavBlocked tag. status="
                  << (bs ? (int)bs->status : -1) << " partial=" << (bpath ? (int)bpath->partial : -1)
                  << " pos=(" << bp.x << "," << bp.z << ") goal=("
                  << (bpath && !bpath->corners.empty() ? bpath->corners.back().x : -999.f) << ","
                  << (bpath && !bpath->corners.empty() ? bpath->corners.back().z : -999.f) << ")\n";
        return 4;
    }

    // Verify Test 5: Jolt CharacterCapsule navigated around center pillar to (+7, 0, 0)
    const auto& heroPos = hero.get<Lu::Component::Transform>().position;
    if (!hero.has<Lu::Component::NavArrived>() || horizDist(heroPos, {7.0f, 0.0f, 0.0f}) > 1.0f) {
        std::cerr << "[FAIL] Test 5 (CharacterCapsule): arrived=" << hero.has<Lu::Component::NavArrived>()
                  << " pos=(" << heroPos.x << "," << heroPos.y << "," << heroPos.z << ")\n";
        return 5;
    }

    std::cout << "[PASS] Phase 4 agent pathfinding & locomotion test succeeded (5/5 scenarios: "
              << "rampY=" << scoutPos.y << "m, heroPos=(" << heroPos.x << "," << heroPos.z << ")).\n";
    return 0;
}
