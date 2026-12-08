#pragma once

#include "Global.hpp"
#include "flecs.h"
#include "NavComponents.hpp"
#include "component/CpuMeshGeometry.hpp"
#include "component/Mesh.hpp"
#include "component/Transform.hpp"
#include "PhysicsComponents.hpp"

#include <cfloat>
#include <cstdint>
#include <vector>

namespace Lu::Navigation {

// Flat triangle soup ready to pass directly to Recast (rcMarkWalkableTriangles / rcRasterizeTriangles).
// All triangles are in world space with CCW winding (+Y upward normals for walkable floors).
struct NavExtractedGeometry {
    std::vector<float> vertices;         // x0, y0, z0, x1, y1, z1, ...
    std::vector<int> indices;            // i0, i1, i2, ... (CCW)
    std::vector<uint8_t> triangleAreas;  // one Lu::NavArea per triangle
    glm::vec3 boundsMin{FLT_MAX};
    glm::vec3 boundsMax{-FLT_MAX};

    bool empty() const noexcept {
        return vertices.empty() || indices.size() < 3;
    }

    size_t vertexCount() const noexcept {
        return vertices.size() / 3;
    }

    size_t triangleCount() const noexcept {
        return indices.size() / 3;
    }

    void clear() noexcept {
        vertices.clear();
        indices.clear();
        triangleAreas.clear();
        boundsMin = glm::vec3(FLT_MAX);
        boundsMax = glm::vec3(-FLT_MAX);
    }

    void expandBounds(const glm::vec3& p) noexcept {
        boundsMin = glm::min(boundsMin, p);
        boundsMax = glm::max(boundsMax, p);
    }
};

class NavGeometryExtractor {
public:
    // Resolves the world matrix of `e`, honoring WorldTransform (if maintained by TransformModule),
    // falling back to composing ancestor Transform components, and applying MeshTransform when present.
    static glm::mat4 resolveEntityWorldMatrix(flecs::entity e);

    // Transforms `mesh` into world space, converts winding to Recast CCW (accounting for
    // negative-determinant mirrored scales), and appends triangles + area tags to `out`.
    static void appendSourceMesh(
        NavExtractedGeometry& out,
        const Core::NavSourceMesh& mesh,
        const glm::mat4& worldMatrix,
        bool sourceIsClockwise,
        NavArea area);

    // Triangulates a Jolt/LuEngine TerrainChunk heightfield directly into CCW world-space triangles.
    static void appendTerrainChunk(
        NavExtractedGeometry& out,
        const Component::TerrainChunk& chunk,
        NavArea area);

    // Extracts geometry from a single NavSurface entity (explicit geometry entity, Component::Mesh,
    // TerrainChunk, and/or child Mesh entities when surface.includeChildren is true).
    static void extractSurface(
        NavExtractedGeometry& out,
        flecs::entity surfaceEntity,
        const Component::NavSurface& surface);

    // Collects all NavSurface entities bound to `navMeshEntity` via (NavMemberOf, navMeshEntity),
    // plus unbound NavSurface entities if `navMeshEntity` is the default/first NavMesh.
    // Also supports the single-entity shorthand where `navMeshEntity` itself carries Mesh or TerrainChunk.
    static NavExtractedGeometry extractForNavMesh(
        flecs::world& world,
        flecs::entity navMeshEntity);
};

} // namespace Lu::Navigation
