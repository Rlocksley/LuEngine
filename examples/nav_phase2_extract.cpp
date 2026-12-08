#include "flecs.h"
#include "Shape.hpp"
#include "NavMeshModule.hpp"
#include "NavGeometry.hpp"

#include <Recast.h>

#include <cmath>
#include <iostream>
#include <vector>

namespace {

bool approx(float a, float b, float eps = 1e-4f) {
    return std::fabs(a - b) <= eps;
}

bool approxVec3(const glm::vec3& a, const glm::vec3& b, float eps = 1e-4f) {
    return approx(a.x, b.x, eps) && approx(a.y, b.y, eps) && approx(a.z, b.z, eps);
}

Lu::Component::Transform makeTransform(
    const glm::vec3& pos,
    const glm::vec3& scale = glm::vec3(1.0f)) {
    return Lu::Component::Transform(pos, glm::vec3(0.0f), scale);
}

Lu::Component::MeshTransform makeMeshTransform(
    const glm::vec3& pos,
    const glm::vec3& scale = glm::vec3(1.0f)) {
    return Lu::Component::MeshTransform(pos, glm::vec3(0.0f), scale);
}

int countRecastWalkable(const Lu::Navigation::NavExtractedGeometry& geom, float maxSlopeDeg = 45.0f) {
    if (geom.empty()) return 0;
    Lu::Core::NavContext ctx(false);
    std::vector<unsigned char> areas(geom.triangleCount(), 0);
    rcMarkWalkableTriangles(
        &ctx,
        maxSlopeDeg,
        geom.vertices.data(),
        static_cast<int>(geom.vertexCount()),
        geom.indices.data(),
        static_cast<int>(geom.triangleCount()),
        areas.data());

    int walkable = 0;
    for (unsigned char a : areas) {
        if (a == RC_WALKABLE_AREA) ++walkable;
    }
    return walkable;
}

} // namespace

int main() {
    flecs::world world;
    world.import<Lu::Module::NavMeshModule>();

    // Register a Cube geometry entity with CpuMeshGeometry (mimics App::registerShape(..., keepForNav=true))
    const Lu::Shape::Cube cubeShape{.halfSize = {1.0f, 0.5f, 1.0f}};
    auto cubeGeom = world.entity("Mesh::Cube").set<Lu::Component::CpuMeshGeometry>({
        Lu::Core::NavSourceMesh::fromVertices(cubeShape.getVertices(), cubeShape.getIndices()),
        /*isClockwise=*/true
    });

    // ---- Test 1: Shape::Cube with parent Transform + MeshTransform ----------
    {
        auto nav = world.entity("Nav_Cube").set<Lu::Component::NavMesh>({});
        auto parent = world.entity("CubeParent")
            .set<Lu::Component::Transform>(makeTransform({10.0f, 2.0f, -4.0f}))
            .set<Lu::Component::MeshTransform>(makeMeshTransform({0.0f, 0.5f, 0.0f}, {2.0f, 1.0f, 3.0f}));

        world.entity("CubeMesh")
            .child_of(parent)
            .set<Lu::Component::Mesh>({cubeGeom, flecs::entity{}})
            .set<Lu::Component::NavSurface>({.area = Lu::NavArea::Road})
            .add<Lu::Component::NavMemberOf>(nav);

        const auto geom = Lu::Navigation::NavGeometryExtractor::extractForNavMesh(world, nav);
        if (geom.triangleCount() != 12) {
            std::cerr << "[FAIL] Test 1: expected 12 tris, got " << geom.triangleCount() << '\n';
            return 1;
        }
        const int walkable = countRecastWalkable(geom);
        if (walkable != 2) {
            std::cerr << "[FAIL] Test 1: expected 2 walkable top-face tris, got " << walkable << '\n';
            return 2;
        }
        // halfSize=(1,0.5,1) * scale=(2,1,3) -> (-2,-0.5,-3)..(2,0.5,3) + (10,2.5,-4) = (8,2,-7)..(12,3,-1)
        if (!approxVec3(geom.boundsMin, {8.0f, 2.0f, -7.0f}) ||
            !approxVec3(geom.boundsMax, {12.0f, 3.0f, -1.0f})) {
            std::cerr << "[FAIL] Test 1: bounds mismatch.\n";
            return 3;
        }
        if (geom.triangleAreas[0] != static_cast<uint8_t>(Lu::NavArea::Road)) {
            std::cerr << "[FAIL] Test 1: NavArea mismatch.\n";
            return 4;
        }
    }

    // ---- Test 2: Mirrored-scale Cube (negative determinant) -----------------
    {
        auto nav = world.entity("Nav_Mirrored").set<Lu::Component::NavMesh>({});
        auto parent = world.entity("MirroredParent")
            .set<Lu::Component::Transform>(makeTransform({0.0f, 0.0f, 0.0f}, {-2.0f, 1.0f, 1.0f}));

        world.entity("MirroredMesh")
            .child_of(parent)
            .set<Lu::Component::Mesh>({cubeGeom, flecs::entity{}})
            .set<Lu::Component::NavSurface>({.area = Lu::NavArea::Walkable})
            .add<Lu::Component::NavMemberOf>(nav);

        const auto geom = Lu::Navigation::NavGeometryExtractor::extractForNavMesh(world, nav);
        const int walkable = countRecastWalkable(geom);
        if (walkable != 2) {
            std::cerr << "[FAIL] Test 2 (mirrored scale): expected 2 walkable tris, got " << walkable << '\n';
            return 5;
        }
    }

    // ---- Test 3: Invisible nav-only geometry (no Component::Mesh) -----------
    {
        auto nav = world.entity("Nav_Invisible").set<Lu::Component::NavMesh>({});
        // Raw CCW floor quad in XZ plane at y = 0
        std::vector<glm::vec3> pts = {
            {0.0f, 0.0f, 0.0f},
            {0.0f, 0.0f, 4.0f},
            {4.0f, 0.0f, 4.0f},
            {4.0f, 0.0f, 0.0f}
        };
        std::vector<uint32_t> idxs = {0, 1, 2, 0, 2, 3};
        auto invGeom = world.entity("Nav::InvisibleBridge").set<Lu::Component::CpuMeshGeometry>({
            Lu::Core::NavSourceMesh::fromPositions(std::move(pts), std::move(idxs)),
            /*isClockwise=*/false
        });

        world.entity("BridgeCollider")
            .set<Lu::Component::Transform>(makeTransform({0.0f, 3.0f, 0.0f}))
            .set<Lu::Component::NavSurface>({.geometry = invGeom, .area = Lu::NavArea::Walkable})
            .add<Lu::Component::NavMemberOf>(nav);

        const auto geom = Lu::Navigation::NavGeometryExtractor::extractForNavMesh(world, nav);
        if (geom.triangleCount() != 2 || countRecastWalkable(geom) != 2) {
            std::cerr << "[FAIL] Test 3 (invisible nav geometry): expected 2/2 walkable tris.\n";
            return 6;
        }
        if (!approxVec3(geom.boundsMin, {0.0f, 3.0f, 0.0f}) ||
            !approxVec3(geom.boundsMax, {4.0f, 3.0f, 4.0f})) {
            std::cerr << "[FAIL] Test 3: bounds mismatch.\n";
            return 7;
        }
    }

    // ---- Test 4: Recursive child Mesh collection (prefab-style) -------------
    {
        auto nav = world.entity("Nav_Prefab").set<Lu::Component::NavMesh>({});
        auto prefabRoot = world.entity("DungeonRoot")
            .set<Lu::Component::Transform>(makeTransform({5.0f, 0.0f, 0.0f}))
            .set<Lu::Component::NavSurface>({.area = Lu::NavArea::Walkable, .includeChildren = true})
            .add<Lu::Component::NavMemberOf>(nav);

        world.entity("ChildFloorA").child_of(prefabRoot)
            .set<Lu::Component::Transform>(makeTransform({0.0f, 0.0f, 0.0f}))
            .set<Lu::Component::Mesh>({cubeGeom, flecs::entity{}});
        world.entity("ChildFloorB").child_of(prefabRoot)
            .set<Lu::Component::Transform>(makeTransform({4.0f, 0.0f, 0.0f}))
            .set<Lu::Component::Mesh>({cubeGeom, flecs::entity{}});

        const auto geom = Lu::Navigation::NavGeometryExtractor::extractForNavMesh(world, nav);
        if (geom.triangleCount() != 24 || countRecastWalkable(geom) != 4) {
            std::cerr << "[FAIL] Test 4 (includeChildren): expected 24 tris / 4 walkable, got "
                      << geom.triangleCount() << " / " << countRecastWalkable(geom) << '\n';
            return 8;
        }
    }

    // ---- Test 5: TerrainChunk heightfield triangulation ---------------------
    {
        auto nav = world.entity("Nav_Terrain").set<Lu::Component::NavMesh>({});
        Lu::Component::TerrainChunk chunk;
        chunk.coord = {0, 0};
        chunk.origin = {-4.0f, 1.0f, -4.0f};
        chunk.sampleCount = 5; // 4x4 cells = 32 triangles
        chunk.cellSize = 2.0f;
        chunk.heightScale = 0.5f;
        chunk.heights.assign(25, 0.0f);
        chunk.heights[12] = 0.4f; // gentle hill in the center

        world.entity("Terrain0")
            .set<Lu::Component::TerrainChunk>(std::move(chunk))
            .set<Lu::Component::NavSurface>({.area = Lu::NavArea::Walkable})
            .add<Lu::Component::NavMemberOf>(nav);

        const auto geom = Lu::Navigation::NavGeometryExtractor::extractForNavMesh(world, nav);
        const int walkable = countRecastWalkable(geom);
        if (geom.triangleCount() != 32 || walkable != 32) {
            std::cerr << "[FAIL] Test 5 (TerrainChunk): expected 32/32 walkable tris, got "
                      << geom.triangleCount() << " / " << walkable << '\n';
            return 9;
        }
        if (!approxVec3(geom.boundsMin, {-4.0f, 1.0f, -4.0f}) ||
            !approxVec3(geom.boundsMax, {4.0f, 1.2f, 4.0f})) {
            std::cerr << "[FAIL] Test 5: terrain bounds mismatch.\n";
            return 10;
        }
    }

    // ---- Test 6: Single-entity NavMesh shorthand ----------------------------
    {
        auto arenaParent = world.entity("SoloParent")
            .set<Lu::Component::Transform>(makeTransform({0.0f, 0.0f, 0.0f}));
        auto soloNav = world.entity("SoloArena")
            .child_of(arenaParent)
            .set<Lu::Component::Mesh>({cubeGeom, flecs::entity{}})
            .set<Lu::Component::NavMesh>({.agentRadius = 0.35f});

        const auto geom = Lu::Navigation::NavGeometryExtractor::extractForNavMesh(world, soloNav);
        if (geom.triangleCount() != 12 || countRecastWalkable(geom) != 2) {
            std::cerr << "[FAIL] Test 6 (single-entity shorthand): expected 12 tris / 2 walkable.\n";
            return 11;
        }
    }

    std::cout << "[PASS] Phase 2 geometry extraction test succeeded (all 6/6 scenarios verified with Recast).\n";
    return 0;
}
