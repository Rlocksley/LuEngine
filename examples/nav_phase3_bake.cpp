#include "flecs.h"
#include "Shape.hpp"
#include "NavMeshModule.hpp"

#include <DetourNavMesh.h>
#include <DetourNavMeshQuery.h>

#include <cmath>
#include <iostream>

namespace {

Lu::Component::Transform makeTransform(
    const glm::vec3& pos,
    const glm::vec3& eulerRad = glm::vec3(0.0f),
    const glm::vec3& scale = glm::vec3(1.0f)) {
    return Lu::Component::Transform(pos, eulerRad, scale);
}

bool findDetourPath(
    const Lu::Component::NavMeshRuntime& rt,
    const glm::vec3& start,
    const glm::vec3& end,
    int& outPolyPathCount) {
    outPolyPathCount = 0;
    if (!rt.valid()) return false;

    dtQueryFilter filter;
    filter.setIncludeFlags(0xFFFF);
    filter.setExcludeFlags(0);

    const float halfExtents[3] = {2.0f, 4.0f, 2.0f};
    dtPolyRef startRef = 0, endRef = 0;
    float nearestStart[3]{}, nearestEnd[3]{};

    if (dtStatusFailed(rt.query->findNearestPoly(&start.x, halfExtents, &filter, &startRef, nearestStart)) || !startRef) {
        return false;
    }
    if (dtStatusFailed(rt.query->findNearestPoly(&end.x, halfExtents, &filter, &endRef, nearestEnd)) || !endRef) {
        return false;
    }

    dtPolyRef path[256]{};
    int pathCount = 0;
    const dtStatus st = rt.query->findPath(startRef, endRef, nearestStart, nearestEnd, &filter, path, &pathCount, 256);
    if (dtStatusFailed(st) || pathCount <= 0) return false;
    if (path[pathCount - 1] != endRef) return false; // require complete path

    outPolyPathCount = pathCount;
    return true;
}

} // namespace

int main() {
    flecs::world world;
    world.import<Lu::Module::NavMeshModule>();

    const Lu::Shape::Cube unitCube{.halfSize = {0.5f, 0.5f, 0.5f}};
    auto cubeGeom = world.entity("Mesh::Cube").set<Lu::Component::CpuMeshGeometry>({
        Lu::Core::NavSourceMesh::fromVertices(unitCube.getVertices(), unitCube.getIndices()),
        /*isClockwise=*/true
    });

    auto spawnBox = [&](const char* name, const glm::vec3& pos, const glm::vec3& size,
                        const glm::vec3& eulerRad, Lu::NavArea area, flecs::entity nav) {
        auto parent = world.entity((std::string(name) + "_Parent").c_str())
            .set<Lu::Component::Transform>(makeTransform(pos, eulerRad, size));
        return world.entity(name)
            .child_of(parent)
            .set<Lu::Component::Mesh>({cubeGeom, flecs::entity{}})
            .set<Lu::Component::NavSurface>({.area = area})
            .add<Lu::Component::NavMemberOf>(nav);
    };

    // ---- Test 1: Single-mesh NavMesh (floor + center pillar + ramp + upper deck) ----
    auto singleNav = world.entity("SingleNav").set<Lu::Component::NavMesh>({
        .agentRadius     = 0.35f,
        .agentHeight     = 1.80f,
        .maxSlopeDegrees = 45.0f,
        .maxClimb        = 0.40f,
        .cellSize        = 0.25f,
        .cellHeight      = 0.15f,
        .tileSize        = 0,
    });

    // 20x20 floor at y = 0 (top face at y = 0)
    spawnBox("Floor", {0.0f, -0.5f, 0.0f}, {20.0f, 1.0f, 20.0f}, {0.0f, 0.0f, 0.0f}, Lu::NavArea::Walkable, singleNav);
    // Center pillar blocking straight line across (0,0,0)
    auto pillar = spawnBox("Pillar", {0.0f, 1.5f, 0.0f}, {3.0f, 3.0f, 3.0f}, {0.0f, 0.0f, 0.0f}, Lu::NavArea::Walkable, singleNav);
    // Road strip along X = -6
    spawnBox("RoadStrip", {-6.0f, -0.45f, 0.0f}, {3.0f, 1.0f, 16.0f}, {0.0f, 0.0f, 0.0f}, Lu::NavArea::Road, singleNav);
    // Elevated platform at Z = +7, top face at y = 1.5
    spawnBox("UpperDeck", {5.0f, 0.75f, 7.0f}, {6.0f, 1.5f, 5.0f}, {0.0f, 0.0f, 0.0f}, Lu::NavArea::Walkable, singleNav);
    // Gentle ramp connecting floor (y=0, z=1.5) to upper deck (y=1.5, z=4.5)
    spawnBox("Ramp", {5.0f, 0.55f, 2.7f}, {3.0f, 0.4f, 4.5f}, {-0.38f, 0.0f, 0.0f}, Lu::NavArea::Walkable, singleNav);

    // Tick ECS once: NavPreUpdate BuildNavMeshes system bakes automatically
    world.progress(1.0f / 60.0f);

    if (!singleNav.has<Lu::Component::NavMeshReady>() || !singleNav.has<Lu::Component::NavMeshState>()) {
        std::cerr << "[FAIL] SingleNav did not reach NavMeshReady after world.progress().\n";
        return 1;
    }

    const auto& singleRt = *singleNav.get<Lu::Component::NavMeshState>().runtime;
    if (singleRt.tileCount != 1 || singleRt.polyCount == 0 || singleRt.version != 1) {
        std::cerr << "[FAIL] SingleNav invalid stats: tiles=" << singleRt.tileCount
                  << " polys=" << singleRt.polyCount << " ver=" << singleRt.version << '\n';
        return 2;
    }

    int pathPolys = 0;
    if (!findDetourPath(singleRt, {-7.0f, 0.0f, -7.0f}, {7.0f, 0.0f, -7.0f}, pathPolys)) {
        std::cerr << "[FAIL] SingleNav failed to find ground path across arena.\n";
        return 3;
    }

    int rampPolys = 0;
    if (!findDetourPath(singleRt, {5.0f, 0.0f, -5.0f}, {5.0f, 1.5f, 7.5f}, rampPolys)) {
        std::cerr << "[FAIL] SingleNav failed to find path up ramp to UpperDeck.\n";
        return 4;
    }

    // Verify Road area survived into Detour polygons
    bool foundRoadPoly = false;
    const dtNavMesh* constSingleMesh = singleRt.navMesh.get();
    const dtMeshTile* tile0 = constSingleMesh->getTile(0);
    for (int p = 0; p < tile0->header->polyCount; ++p) {
        if (tile0->polys[p].getArea() == static_cast<unsigned char>(Lu::NavArea::Road)) {
            foundRoadPoly = true;
            break;
        }
    }
    if (!foundRoadPoly) {
        std::cerr << "[FAIL] SingleNav did not preserve NavArea::Road on baked polygons.\n";
        return 5;
    }

    // ---- Test 2: Dirty-tag automatic rebake when a NavSurface is removed ----
    pillar.remove<Lu::Component::NavSurface>();
    world.progress(1.0f / 60.0f);

    const auto& rebakedRt = *singleNav.get<Lu::Component::NavMeshState>().runtime;
    if (rebakedRt.version != 2) {
        std::cerr << "[FAIL] SingleNav did not automatically rebake after NavSurface removal (ver="
                  << rebakedRt.version << ").\n";
        return 6;
    }

    // ---- Test 3: Tiled NavMesh (tileSize = 32) ------------------------------
    auto tiledNav = world.entity("TiledNav").set<Lu::Component::NavMesh>({
        .agentRadius     = 0.35f,
        .agentHeight     = 1.80f,
        .maxSlopeDegrees = 45.0f,
        .maxClimb        = 0.40f,
        .cellSize        = 0.25f,
        .cellHeight      = 0.15f,
        .tileSize        = 32, // 32 * 0.25 = 8m tiles -> 24x24m floor spans 3x3 = 9 tiles
    });

    spawnBox("TiledFloor", {0.0f, -0.5f, 0.0f}, {24.0f, 1.0f, 24.0f}, {0.0f, 0.0f, 0.0f}, Lu::NavArea::Walkable, tiledNav);
    spawnBox("TiledWall",  {0.0f,  1.5f, 0.0f}, {2.0f,  3.0f, 10.0f}, {0.0f, 0.0f, 0.0f}, Lu::NavArea::Walkable, tiledNav);

    world.progress(1.0f / 60.0f);

    if (!tiledNav.has<Lu::Component::NavMeshReady>()) {
        std::cerr << "[FAIL] TiledNav did not reach NavMeshReady.\n";
        return 7;
    }

    const auto& tiledRt = *tiledNav.get<Lu::Component::NavMeshState>().runtime;
    if (tiledRt.tileCount < 4 || tiledRt.polyCount == 0) {
        std::cerr << "[FAIL] TiledNav expected >=4 tiles, got tiles=" << tiledRt.tileCount
                  << " polys=" << tiledRt.polyCount << '\n';
        return 8;
    }

    int tiledPathPolys = 0;
    if (!findDetourPath(tiledRt, {-9.0f, 0.0f, 0.0f}, {9.0f, 0.0f, 0.0f}, tiledPathPolys)) {
        std::cerr << "[FAIL] TiledNav failed to find cross-tile path around wall.\n";
        return 9;
    }

    std::cout << "[PASS] Phase 3 NavMesh bake test succeeded (single: "
              << rebakedRt.polyCount << " polys, rampPath=" << rampPolys
              << " polys; tiled: " << tiledRt.tileCount << " tiles / "
              << tiledRt.polyCount << " polys, crossTilePath=" << tiledPathPolys << " polys).\n";
    return 0;
}
