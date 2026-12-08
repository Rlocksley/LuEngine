#include "flecs.h"
#include "Shape.hpp"
#include "NavMeshModule.hpp"
#include "NavAgentModule.hpp"

#include <cmath>
#include <iostream>
#include <vector>

namespace {

Lu::Component::Transform makeTransform(
    const glm::vec3& pos,
    const glm::vec3& scale = glm::vec3(1.0f)) {
    return Lu::Component::Transform(pos, glm::vec3(0.0f), scale);
}

float horizDist(const glm::vec3& a, const glm::vec3& b) {
    return std::hypot(b.x - a.x, b.z - a.z);
}

} // namespace

int main() {
    flecs::world world;
    world.import<Lu::Module::NavMeshModule>();
    world.import<Lu::Module::NavAgentModule>();

    const Lu::Shape::Cube unitCube{.halfSize = {0.5f, 0.5f, 0.5f}};
    auto cubeGeom = world.entity("Mesh::Cube").set<Lu::Component::CpuMeshGeometry>({
        Lu::Core::NavSourceMesh::fromVertices(unitCube.getVertices(), unitCube.getIndices()),
        /*isClockwise=*/true
    });

    auto spawnBox = [&](const char* name, const glm::vec3& pos, const glm::vec3& size, flecs::entity nav) {
        auto parent = world.entity((std::string(name) + "_P").c_str())
            .set<Lu::Component::Transform>(makeTransform(pos, size));
        return world.entity(name)
            .child_of(parent)
            .set<Lu::Component::Mesh>({cubeGeom, flecs::entity{}})
            .set<Lu::Component::NavSurface>({.area = Lu::NavArea::Walkable})
            .add<Lu::Component::NavMemberOf>(nav);
    };

    // ---- Test 1: 40 opposing agents crossing a 4.5m central doorway ---------
    auto doorNav = world.entity("DoorNav").set<Lu::Component::NavMesh>({
        .agentRadius = 0.35f,
        .agentHeight = 1.80f,
        .cellSize    = 0.25f,
        .cellHeight  = 0.15f,
        .tileSize    = 32,
        .maxAgents   = 128,
    });

    spawnBox("DoorFloor", {0.0f, -0.5f, 0.0f},  {32.0f, 1.0f, 20.0f}, doorNav);
    // Left and right wall halves at x = 0 leaving a 6.0m central doorway (z in [-3.0, +3.0])
    spawnBox("DoorWallN", {0.0f, 1.5f,  6.5f}, {1.2f, 3.0f, 7.0f}, doorNav);
    spawnBox("DoorWallS", {0.0f, 1.5f, -6.5f}, {1.2f, 3.0f, 7.0f}, doorNav);

    std::vector<flecs::entity> doorAgents;
    for (int i = 0; i < 20; ++i) {
        const float row = static_cast<float>(i / 5);
        const float col = static_cast<float>(i % 5) - 2.0f;
        const float z   = col * 1.4f;
        // Left squad -> Right side (front row marches to back of destination formation)
        doorAgents.push_back(world.entity()
            .set<Lu::Component::Transform>(makeTransform({-9.5f - row * 1.6f, 0.0f, z}))
            .set<Lu::Component::NavAgent>({.radius = 0.35f, .maxSpeed = 5.0f, .stoppingDistance = 1.0f})
            .set<Lu::Component::NavTarget>(Lu::Component::NavTarget::toPoint({14.0f - row * 1.6f, 0.0f, z}, 0.0f, 1.2f))
            .add<Lu::Component::NavMemberOf>(doorNav));
        // Right squad -> Left side (slight Z offset breaks exact mathematical mirror symmetry)
        doorAgents.push_back(world.entity()
            .set<Lu::Component::Transform>(makeTransform({9.5f + row * 1.6f, 0.0f, z + 0.25f}))
            .set<Lu::Component::NavAgent>({.radius = 0.35f, .maxSpeed = 5.0f, .stoppingDistance = 1.0f})
            .set<Lu::Component::NavTarget>(Lu::Component::NavTarget::toPoint({-14.0f + row * 1.6f, 0.0f, z + 0.25f}, 0.0f, 1.2f))
            .add<Lu::Component::NavMemberOf>(doorNav));
    }

    // ---- Test 2: 100-agent crowd crossing an open arena with pillars --------
    auto bigNav = world.entity("BigArenaNav").set<Lu::Component::NavMesh>({
        .agentRadius = 0.35f,
        .agentHeight = 1.80f,
        .cellSize    = 0.30f,
        .cellHeight  = 0.15f,
        .tileSize    = 32,
        .maxAgents   = 128,
    });

    spawnBox("BigFloor",   {0.0f, -0.5f, 0.0f},  {40.0f, 1.0f, 40.0f}, bigNav);
    spawnBox("BigPillar1", {-5.0f, 1.5f, 0.0f},  {2.5f,  3.0f, 2.5f},  bigNav);
    spawnBox("BigPillar2", { 5.0f, 1.5f, 0.0f},  {2.5f,  3.0f, 2.5f},  bigNav);

    std::vector<flecs::entity> bigAgents;
    bigAgents.reserve(100);
    for (int i = 0; i < 100; ++i) {
        const float angle = 6.2831853f * static_cast<float>(i) / 100.0f;
        const float r = 15.0f + (i % 2) * 1.5f;
        const glm::vec3 start(std::cos(angle) * r, 0.0f, std::sin(angle) * r);
        const glm::vec3 goal(-start.x, 0.0f, -start.z);
        bigAgents.push_back(world.entity()
            .set<Lu::Component::Transform>(makeTransform(start))
            .set<Lu::Component::NavAgent>({.radius = 0.35f, .maxSpeed = 5.5f, .stoppingDistance = 1.0f})
            .set<Lu::Component::NavTarget>(Lu::Component::NavTarget::toPoint(goal, 0.0f, 1.0f))
            .add<Lu::Component::NavMemberOf>(bigNav));
    }

    // ---- Test 3: 10-agent squad chasing a moving target entity --------------
    auto runner = world.entity("CrowdRunner")
        .set<Lu::Component::Transform>(makeTransform({-12.0f, 0.0f, -12.0f}));
    std::vector<flecs::entity> chasers;
    for (int i = 0; i < 10; ++i) {
        chasers.push_back(world.entity()
            .set<Lu::Component::Transform>(makeTransform({-14.0f + (i % 5) * 1.2f, 0.0f, 10.0f + (i / 5) * 1.2f}))
            .set<Lu::Component::NavAgent>({.radius = 0.35f, .maxSpeed = 6.0f, .stoppingDistance = 1.6f})
            .set<Lu::Component::NavTarget>(Lu::Component::NavTarget::toEntity(runner, 2.2f))
            .add<Lu::Component::NavMemberOf>(bigNav));
    }

    // Simulate 20 seconds at 30 Hz (600 frames)
    constexpr float dt = 1.0f / 30.0f;
    int severeOverlaps = 0;
    for (int frame = 0; frame < 600; ++frame) {
        if (frame < 90) {
            if (auto* rtf = runner.try_get_mut<Lu::Component::Transform>()) {
                rtf->position.x += 4.0f * dt;
            }
        }
        world.progress(dt);

        // Sample pairwise separation on the doorway crowd mid-crossing
        if (frame == 120) {
            for (size_t i = 0; i < doorAgents.size(); ++i) {
                const auto& pi = doorAgents[i].get<Lu::Component::Transform>().position;
                for (size_t j = i + 1; j < doorAgents.size(); ++j) {
                    const auto& pj = doorAgents[j].get<Lu::Component::Transform>().position;
                    if (horizDist(pi, pj) < 0.25f) {
                        ++severeOverlaps;
                    }
                }
            }
        }
    }

    int doorArrived = 0;
    for (auto e : doorAgents) {
        if (e.has<Lu::Component::NavArrived>()) ++doorArrived;
    }

    int bigArrived = 0;
    for (auto e : bigAgents) {
        if (e.has<Lu::Component::NavArrived>()) ++bigArrived;
    }

    int chasersArrived = 0;
    for (auto e : chasers) {
        if (e.has<Lu::Component::NavArrived>()) ++chasersArrived;
    }

    if (doorArrived < 38 || severeOverlaps > 2) {
        std::cerr << "[FAIL] Test 1 (Doorway crowd): arrived=" << doorArrived << "/40 severeOverlaps=" << severeOverlaps << '\n';
        return 1;
    }
    if (bigArrived < 95) {
        std::cerr << "[FAIL] Test 2 (100-agent crowd): arrived=" << bigArrived << "/100\n";
        return 2;
    }
    if (chasersArrived < 9) {
        std::cerr << "[FAIL] Test 3 (Moving-target crowd): arrived=" << chasersArrived << "/10\n";
        return 3;
    }

    std::cout << "[PASS] Phase 5 DetourCrowd test succeeded (doorway=" << doorArrived << "/40 overlaps="
              << severeOverlaps << ", bigCrowd=" << bigArrived << "/100, chasers=" << chasersArrived << "/10).\n";
    return 0;
}
