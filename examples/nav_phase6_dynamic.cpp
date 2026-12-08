#include "flecs.h"
#include "Shape.hpp"
#include "NavMeshModule.hpp"
#include "NavAgentModule.hpp"

#include <cmath>
#include <iostream>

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

    // ---- Test 1: Dynamic NavObstacle (DetourTileCache) gate rerouting -------
    {
        auto nav = world.entity("GateNav").set<Lu::Component::NavMesh>({
            .agentRadius = 0.35f,
            .agentHeight = 1.80f,
            .cellSize    = 0.25f,
            .cellHeight  = 0.15f,
            .tileSize    = 32, // enables dtTileCache
            .maxAgents   = 32,
        });

        // 24x16 floor with a central wall leaving two openings:
        // Main gate at z = 0 (z in [-2, +2]) and side bypass at z = +6 (z in [+4.5, +8])
        spawnBox("GFloor", {0.0f, -0.5f, 0.0f},  {24.0f, 1.0f, 16.0f}, nav);
        spawnBox("GWallS", {0.0f,  1.5f, -5.0f}, {1.2f,  3.0f,  6.0f}, nav); // z in [-8, -2]
        spawnBox("GWallM", {0.0f,  1.5f,  3.25f},{1.2f,  3.0f,  2.5f}, nav); // z in [+2, +4.5]

        // Dynamic gate blocking the main opening (z in [-2.2, +2.2])
        auto gate = world.entity("MainGate")
            .set<Lu::Component::Transform>(makeTransform({0.0f, 1.0f, 0.0f}))
            .set<Lu::Component::NavObstacle>({
                .shape       = Lu::NavObstacleShape::Box,
                .halfExtents = {0.8f, 1.5f, 2.4f},
                .active      = true,
            })
            .add<Lu::Component::NavMemberOf>(nav);

        world.progress(1.0f / 60.0f); // bake NavMesh + carve gate obstacle

        const auto& rt = *nav.get<Lu::Component::NavMeshState>().runtime;
        if (!rt.tileCache) {
            std::cerr << "[FAIL] Test 1: tiled NavMesh did not initialize dtTileCache.\n";
            return 1;
        }

        // With gate CLOSED, shortest path from (-8,0,0) to (+8,0,0) must detour north (z > 4.0)
        auto closedPath = Lu::Navigation::NavPathfinder::findStraightPath(rt, {-8.0f, 0.0f, 0.0f}, {8.0f, 0.0f, 0.0f});
        float maxZClosed = 0.0f;
        for (const auto& c : closedPath.corners) maxZClosed = std::max(maxZClosed, c.z);
        if (!closedPath.found || closedPath.partial || maxZClosed < 4.0f) {
            const auto* gh = gate.try_get<Lu::Component::NavObstacleHandle>();
            std::cerr << "[FAIL] Test 1 (gate closed): expected detour z>=4.0, got found="
                      << closedPath.found << " maxZ=" << maxZClosed
                      << " hasHandle=" << (gh != nullptr)
                      << " gateRef=" << (gh ? gh->ref : 0)
                      << " hasTf=" << gate.has<Lu::Component::Transform>()
                      << " hasObs=" << gate.has<Lu::Component::NavObstacle>()
                      << " geomVer=" << rt.geometryVersion << '\n';
            return 2;
        }

        // Open gate -> path goes straight through z ~ 0!
        gate.set<Lu::Component::NavObstacle>({
            .shape       = Lu::NavObstacleShape::Box,
            .halfExtents = {0.8f, 1.5f, 2.4f},
            .active      = false,
        });
        world.progress(1.0f / 60.0f);

        auto openPath = Lu::Navigation::NavPathfinder::findStraightPath(rt, {-8.0f, 0.0f, 0.0f}, {8.0f, 0.0f, 0.0f});
        float maxZOpen = 0.0f;
        for (const auto& c : openPath.corners) maxZOpen = std::max(maxZOpen, std::fabs(c.z));
        if (!openPath.found || openPath.partial || maxZOpen > 1.5f) {
            std::cerr << "[FAIL] Test 1 (gate open): expected straight path |z|<=1.5, got maxZ=" << maxZOpen << '\n';
            return 3;
        }
    }

    // ---- Test 2: NavAreaVolume (Mud vs Road) + Per-Agent NavQueryFilter -----
    {
        auto nav = world.entity("AreaNav").set<Lu::Component::NavMesh>({
            .agentRadius = 0.35f,
            .agentHeight = 1.80f,
            .cellSize    = 0.25f,
            .cellHeight  = 0.15f,
            .tileSize    = 32,
            .maxAgents   = 32,
        });

        spawnBox("AFloor", {0.0f, -0.5f, 0.0f}, {24.0f, 1.0f, 16.0f}, nav);

        // Central swamp (Mud) directly on z = 0
        world.entity("SwampVol")
            .set<Lu::Component::Transform>(makeTransform({0.0f, 0.0f, 0.0f}))
            .set<Lu::Component::NavAreaVolume>({
                .shape       = Lu::NavVolumeShape::Box,
                .halfExtents = {4.0f, 1.5f, 3.0f},
                .area        = Lu::NavArea::Mud,
            })
            .add<Lu::Component::NavMemberOf>(nav);

        // Road bypass to the north (z = +5)
        world.entity("RoadVol")
            .set<Lu::Component::Transform>(makeTransform({0.0f, 0.0f, 5.0f}))
            .set<Lu::Component::NavAreaVolume>({
                .shape       = Lu::NavVolumeShape::Box,
                .halfExtents = {9.0f, 1.5f, 2.0f},
                .area        = Lu::NavArea::Road,
            })
            .add<Lu::Component::NavMemberOf>(nav);

        world.progress(1.0f / 60.0f);
        const auto& rt = *nav.get<Lu::Component::NavMeshState>().runtime;

        Lu::Component::NavQueryFilter roadFilter{};
        roadFilter.areaCosts[static_cast<size_t>(Lu::NavArea::Mud)]  = 12.0f;
        roadFilter.areaCosts[static_cast<size_t>(Lu::NavArea::Road)] = 0.5f;

        Lu::Component::NavQueryFilter swampFilter{};
        swampFilter.areaCosts[static_cast<size_t>(Lu::NavArea::Mud)]  = 0.8f;
        swampFilter.areaCosts[static_cast<size_t>(Lu::NavArea::Road)] = 1.0f;

        auto soldierPath = Lu::Navigation::NavPathfinder::findStraightPath(rt, {-9.0f, 0.0f, 0.0f}, {9.0f, 0.0f, 0.0f}, &roadFilter);
        auto rangerPath  = Lu::Navigation::NavPathfinder::findStraightPath(rt, {-9.0f, 0.0f, 0.0f}, {9.0f, 0.0f, 0.0f}, &swampFilter);

        float soldierMaxZ = 0.0f;
        for (const auto& c : soldierPath.corners) soldierMaxZ = std::max(soldierMaxZ, std::fabs(c.z));
        float rangerMaxZ = 0.0f;
        for (const auto& c : rangerPath.corners) rangerMaxZ = std::max(rangerMaxZ, std::fabs(c.z));

        if (!soldierPath.found || !rangerPath.found || soldierMaxZ < 2.8f || rangerMaxZ > 1.2f) {
            std::cerr << "[FAIL] Test 2 (AreaVolume): soldierMaxZ=" << soldierMaxZ
                      << " rangerMaxZ=" << rangerMaxZ << '\n';
            return 4;
        }
    }

    // ---- Test 3: NavOffMeshLink jump-pad traversal to disconnected tower ----
    {
        auto nav = world.entity("LinkNav").set<Lu::Component::NavMesh>({
            .agentRadius = 0.35f,
            .agentHeight = 1.80f,
            .cellSize    = 0.25f,
            .cellHeight  = 0.15f,
            .tileSize    = 32,
            .maxAgents   = 16,
        });

        // Ground pad (x in [-8, 0], y = 0) and high tower (x in [+2, +10], y = 2.5) with NO ramp
        spawnBox("GroundPad", {-4.0f, -0.5f, 0.0f}, {8.0f, 1.0f, 8.0f}, nav);
        spawnBox("HighTower", { 6.0f,  2.0f, 0.0f}, {8.0f, 1.0f, 8.0f}, nav);

        world.entity("JumpPadLink")
            .set<Lu::Component::NavOffMeshLink>({
                .start         = {-1.2f, 0.0f, 0.0f},
                .end           = { 3.2f, 2.5f, 0.0f},
                .radius        = 0.75f,
                .bidirectional = true,
                .area          = Lu::NavArea::Jump,
            })
            .add<Lu::Component::NavMemberOf>(nav);

        auto jumper = world.entity("Jumper")
            .set<Lu::Component::Transform>(makeTransform({-6.0f, 0.0f, 0.0f}))
            .set<Lu::Component::NavAgent>({.maxSpeed = 5.0f, .stoppingDistance = 0.5f})
            .set<Lu::Component::NavTarget>(Lu::Component::NavTarget::toPoint({7.0f, 2.5f, 0.0f}))
            .add<Lu::Component::NavMemberOf>(nav);

        bool sawOffMesh = false;
        for (int f = 0; f < 300; ++f) {
            world.progress(1.0f / 60.0f);
            if (const auto* st = jumper.try_get<Lu::Component::NavState>()) {
                if (st->onOffMeshLink) sawOffMesh = true;
            }
        }

        const auto& jPos = jumper.get<Lu::Component::Transform>().position;
        if (!jumper.has<Lu::Component::NavArrived>() || !sawOffMesh || jPos.y < 2.2f || horizDist(jPos, {7.0f, 2.5f, 0.0f}) > 1.0f) {
            std::cerr << "[FAIL] Test 3 (OffMeshLink): arrived=" << jumper.has<Lu::Component::NavArrived>()
                      << " sawOffMesh=" << sawOffMesh
                      << " pos=(" << jPos.x << "," << jPos.y << "," << jPos.z << ")\n";
            return 5;
        }
    }

    // ---- Test 4: ECS NavQuery (NearestPoint, Raycast, RandomPointInRadius, PathCost) ----
    {
        auto nav = world.entity("QueryNav").set<Lu::Component::NavMesh>({
            .agentRadius = 0.35f,
            .agentHeight = 1.80f,
            .cellSize    = 0.25f,
            .cellHeight  = 0.15f,
            .tileSize    = 32,
        });

        spawnBox("QFloor", {0.0f, -0.5f, 0.0f}, {20.0f, 1.0f, 20.0f}, nav);
        spawnBox("QWall",  {0.0f,  1.5f, 0.0f}, { 2.0f, 3.0f,  8.0f}, nav);

        auto qNearest = world.entity("QNearest")
            .add<Lu::Component::NavQuery>()
            .set<Lu::Component::NavQueryRequest>({
                .kind        = Lu::NavQueryKind::NearestPoint,
                .origin      = {-11.0f, 0.0f, 0.0f},
                .halfExtents = {4.0f, 4.0f, 4.0f},
                .oneShot     = true,
            })
            .add<Lu::Component::NavMemberOf>(nav);

        auto qRayHit = world.entity("QRayHit")
            .add<Lu::Component::NavQuery>()
            .set<Lu::Component::NavQueryRequest>({
                .kind   = Lu::NavQueryKind::Raycast,
                .origin = {-6.0f, 0.0f, 0.0f},
                .target = { 6.0f, 0.0f, 0.0f},
            })
            .add<Lu::Component::NavMemberOf>(nav);

        auto qRayClear = world.entity("QRayClear")
            .add<Lu::Component::NavQuery>()
            .set<Lu::Component::NavQueryRequest>({
                .kind   = Lu::NavQueryKind::Raycast,
                .origin = {-6.0f, 0.0f, 7.0f},
                .target = { 6.0f, 0.0f, 7.0f},
            })
            .add<Lu::Component::NavMemberOf>(nav);

        auto qRandom = world.entity("QRandom")
            .add<Lu::Component::NavQuery>()
            .set<Lu::Component::NavQueryRequest>({
                .kind    = Lu::NavQueryKind::RandomPointInRadius,
                .origin  = {-6.0f, 0.0f, 6.0f},
                .radius  = 5.0f,
                .oneShot = true,
            })
            .add<Lu::Component::NavMemberOf>(nav);

        auto qCost = world.entity("QCost")
            .add<Lu::Component::NavQuery>()
            .set<Lu::Component::NavQueryRequest>({
                .kind   = Lu::NavQueryKind::PathCost,
                .origin = {-6.0f, 0.0f, 0.0f},
                .target = { 6.0f, 0.0f, 0.0f},
            })
            .add<Lu::Component::NavMemberOf>(nav);

        world.progress(1.0f / 60.0f);

        const auto& rNearest  = qNearest.get<Lu::Component::NavQueryResult>();
        const auto& rRayHit   = qRayHit.get<Lu::Component::NavQueryResult>();
        const auto& rRayClear = qRayClear.get<Lu::Component::NavQueryResult>();
        const auto& rRandom   = qRandom.get<Lu::Component::NavQueryResult>();
        const auto& rCost     = qCost.get<Lu::Component::NavQueryResult>();

        if (!rNearest.valid || qNearest.has<Lu::Component::NavQuery>()) {
            std::cerr << "[FAIL] Test 4 (NearestPoint / oneShot).\n";
            return 6;
        }
        if (!rRayHit.valid || !rRayHit.hit || rRayHit.fraction >= 0.99f) {
            std::cerr << "[FAIL] Test 4 (Raycast hit): valid=" << rRayHit.valid << " hit=" << rRayHit.hit << " t=" << rRayHit.fraction << '\n';
            return 7;
        }
        if (!rRayClear.valid || rRayClear.hit) {
            std::cerr << "[FAIL] Test 4 (Raycast clear): expected unobstructed ray.\n";
            return 8;
        }
        if (!rRandom.valid || horizDist(rRandom.point, {-6.0f, 0.0f, 6.0f}) > 6.5f || qRandom.has<Lu::Component::NavQuery>()) {
            std::cerr << "[FAIL] Test 4 (RandomPointInRadius).\n";
            return 9;
        }
        if (!rCost.valid || rCost.partial || rCost.pathDistance < 12.5f || rCost.pathCost < 12.5f) {
            std::cerr << "[FAIL] Test 4 (PathCost): dist=" << rCost.pathDistance << " cost=" << rCost.pathCost << '\n';
            return 10;
        }
    }

    std::cout << "[PASS] Phase 6 dynamic worlds test succeeded (TileCache obstacles, AreaVolumes + filters, OffMeshLinks, and 4/4 NavQuery modes).\n";
    return 0;
}
