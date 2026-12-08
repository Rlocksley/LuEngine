#include "NavGeometry.hpp"

#include <algorithm>
#include <cmath>
#include <functional>

namespace Lu::Navigation {

namespace {

bool isDefaultNavMesh(flecs::world& world, flecs::entity navMeshEntity) {
    flecs::entity first{};
    world.each<const Component::NavMesh>([&](flecs::entity e, const Component::NavMesh&) {
        if (!first) first = e;
    });
    return first && first == navMeshEntity;
}

bool hasAnyNavMemberOf(flecs::entity e) {
    return e.has<Component::NavMemberOf>(flecs::Wildcard);
}

void extractGeometryEntity(
    NavExtractedGeometry& out,
    flecs::entity geometryEntity,
    const glm::mat4& worldMatrix,
    NavArea area) {
    if (!geometryEntity || !geometryEntity.is_alive()) return;
    const auto* cpuGeom = geometryEntity.try_get<Component::CpuMeshGeometry>();
    if (!cpuGeom || !cpuGeom->data || cpuGeom->data->empty()) return;
    NavGeometryExtractor::appendSourceMesh(
        out, *cpuGeom->data, worldMatrix, cpuGeom->isClockwise, area);
}

} // namespace

glm::mat4 NavGeometryExtractor::resolveEntityWorldMatrix(flecs::entity e) {
    if (!e || !e.is_alive()) return glm::mat4(1.0f);

    // Walk up the parent chain until we either hit an entity with an up-to-date WorldTransform
    // or reach the root.
    std::vector<flecs::entity> chain;
    flecs::entity cur = e;
    glm::mat4 baseWorld(1.0f);
    while (cur && cur.is_alive()) {
        if (const auto* wt = cur.try_get<Component::WorldTransform>()) {
            baseWorld = wt->getMatrix();
            if (const auto* mt = cur.try_get<Component::MeshTransform>()) {
                baseWorld = baseWorld * mt->getMatrix();
            }
            break;
        }
        chain.push_back(cur);
        cur = cur.parent();
    }

    // Compose remaining transforms top-down.
    glm::mat4 result = baseWorld;
    for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
        if (const auto* t = it->try_get<Component::Transform>()) {
            result = result * t->getMatrix();
        }
        if (const auto* mt = it->try_get<Component::MeshTransform>()) {
            result = result * mt->getMatrix();
        }
    }
    return result;
}

void NavGeometryExtractor::appendSourceMesh(
    NavExtractedGeometry& out,
    const Core::NavSourceMesh& mesh,
    const glm::mat4& worldMatrix,
    bool sourceIsClockwise,
    NavArea area) {
    if (mesh.empty()) return;

    const int baseVertex = static_cast<int>(out.vertexCount());
    out.vertices.reserve(out.vertices.size() + mesh.positions.size() * 3);

    for (const glm::vec3& localPos : mesh.positions) {
        const glm::vec4 wp = worldMatrix * glm::vec4(localPos, 1.0f);
        const glm::vec3 p(wp.x, wp.y, wp.z);
        out.vertices.push_back(p.x);
        out.vertices.push_back(p.y);
        out.vertices.push_back(p.z);
        out.expandBounds(p);
    }

    // Recast requires CCW front faces so cross(v1 - v0, v2 - v0) points along +Y for floors.
    // A negative-determinant worldMatrix (mirrored scale) flips winding once already.
    const float det = glm::determinant(glm::mat3(worldMatrix));
    const bool flipWinding = sourceIsClockwise != (det < 0.0f);

    const size_t triCount = mesh.indices.size() / 3;
    out.indices.reserve(out.indices.size() + triCount * 3);
    out.triangleAreas.reserve(out.triangleAreas.size() + triCount);

    const uint8_t areaByte = static_cast<uint8_t>(area);
    const uint32_t maxVert = static_cast<uint32_t>(mesh.positions.size());

    for (size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
        const uint32_t i0 = mesh.indices[i + 0];
        const uint32_t i1 = mesh.indices[i + 1];
        const uint32_t i2 = mesh.indices[i + 2];
        if (i0 >= maxVert || i1 >= maxVert || i2 >= maxVert) continue;

        if (flipWinding) {
            out.indices.push_back(baseVertex + static_cast<int>(i0));
            out.indices.push_back(baseVertex + static_cast<int>(i2));
            out.indices.push_back(baseVertex + static_cast<int>(i1));
        } else {
            out.indices.push_back(baseVertex + static_cast<int>(i0));
            out.indices.push_back(baseVertex + static_cast<int>(i1));
            out.indices.push_back(baseVertex + static_cast<int>(i2));
        }
        out.triangleAreas.push_back(areaByte);
    }
}

void NavGeometryExtractor::appendTerrainChunk(
    NavExtractedGeometry& out,
    const Component::TerrainChunk& chunk,
    NavArea area) {
    const uint32_t n = chunk.sampleCount;
    if (n < 2 || chunk.heights.size() < static_cast<size_t>(n) * n) return;

    const int baseVertex = static_cast<int>(out.vertexCount());
    const size_t vertCount = static_cast<size_t>(n) * n;
    const size_t cellCount = static_cast<size_t>(n - 1) * (n - 1);

    out.vertices.reserve(out.vertices.size() + vertCount * 3);
    out.indices.reserve(out.indices.size() + cellCount * 6);
    out.triangleAreas.reserve(out.triangleAreas.size() + cellCount * 2);

    for (uint32_t z = 0; z < n; ++z) {
        for (uint32_t x = 0; x < n; ++x) {
            const float h = chunk.heights[static_cast<size_t>(z) * n + x];
            const glm::vec3 p(
                chunk.origin.x + static_cast<float>(x) * chunk.cellSize,
                chunk.origin.y + h * chunk.heightScale,
                chunk.origin.z + static_cast<float>(z) * chunk.cellSize);
            out.vertices.push_back(p.x);
            out.vertices.push_back(p.y);
            out.vertices.push_back(p.z);
            out.expandBounds(p);
        }
    }

    // Grid cell corners: p00=(x,z), p10=(x+1,z), p01=(x,z+1), p11=(x+1,z+1).
    // cross(p01 - p00, p10 - p00) = cross((0,dy,+s), (+s,dy,0)) = (0, +s^2, 0) -> CCW +Y normal.
    const uint8_t areaByte = static_cast<uint8_t>(area);
    for (uint32_t z = 0; z + 1 < n; ++z) {
        for (uint32_t x = 0; x + 1 < n; ++x) {
            const int p00 = baseVertex + static_cast<int>(z * n + x);
            const int p10 = baseVertex + static_cast<int>(z * n + (x + 1));
            const int p01 = baseVertex + static_cast<int>((z + 1) * n + x);
            const int p11 = baseVertex + static_cast<int>((z + 1) * n + (x + 1));

            out.indices.push_back(p00);
            out.indices.push_back(p01);
            out.indices.push_back(p10);
            out.triangleAreas.push_back(areaByte);

            out.indices.push_back(p10);
            out.indices.push_back(p01);
            out.indices.push_back(p11);
            out.triangleAreas.push_back(areaByte);
        }
    }
}

void NavGeometryExtractor::extractSurface(
    NavExtractedGeometry& out,
    flecs::entity surfaceEntity,
    const Component::NavSurface& surface) {
    if (!surfaceEntity || !surfaceEntity.is_alive()) return;

    // 1. Explicit geometry entity (invisible nav-only geometry or reused mesh)
    if (surface.geometry && surface.geometry.is_alive()) {
        extractGeometryEntity(
            out, surface.geometry, resolveEntityWorldMatrix(surfaceEntity), surface.area);
    } else if (const auto* meshComp = surfaceEntity.try_get<Component::Mesh>()) {
        // 2. Visual Mesh component on this entity
        extractGeometryEntity(
            out, meshComp->mesh, resolveEntityWorldMatrix(surfaceEntity), surface.area);
    }

    // 3. TerrainChunk heightfield on this entity
    if (const auto* terrain = surfaceEntity.try_get<Component::TerrainChunk>()) {
        appendTerrainChunk(out, *terrain, surface.area);
    }

    // 4. Recursive child Mesh collection (e.g. loadModel prefab instances)
    if (surface.includeChildren) {
        std::function<void(flecs::entity)> visitChildren = [&](flecs::entity parent) {
            parent.children([&](flecs::entity child) {
                if (!child.is_alive()) return;
                // Skip children that declare their own NavSurface (avoid double-extraction).
                if (child.has<Component::NavSurface>()) return;

                if (const auto* childMesh = child.try_get<Component::Mesh>()) {
                    extractGeometryEntity(
                        out, childMesh->mesh, resolveEntityWorldMatrix(child), surface.area);
                }
                if (const auto* childTerrain = child.try_get<Component::TerrainChunk>()) {
                    appendTerrainChunk(out, *childTerrain, surface.area);
                }
                visitChildren(child);
            });
        };
        visitChildren(surfaceEntity);
    }
}

NavExtractedGeometry NavGeometryExtractor::extractForNavMesh(
    flecs::world& world,
    flecs::entity navMeshEntity) {
    NavExtractedGeometry out;
    if (!navMeshEntity || !navMeshEntity.is_alive()) return out;

    const bool isDefault = isDefaultNavMesh(world, navMeshEntity);

    world.each<const Component::NavSurface>([&](flecs::entity e, const Component::NavSurface& surface) {
        const bool explicitlyBound = e.has<Component::NavMemberOf>(navMeshEntity);
        const bool implicitlyBound = isDefault && !hasAnyNavMemberOf(e);
        if (explicitlyBound || implicitlyBound) {
            extractSurface(out, e, surface);
        }
    });

    // Single-entity shorthand: NavMesh placed directly on a Mesh or TerrainChunk entity
    // without a separate NavSurface component.
    if (!navMeshEntity.has<Component::NavSurface>()) {
        if (const auto* meshComp = navMeshEntity.try_get<Component::Mesh>()) {
            extractGeometryEntity(
                out, meshComp->mesh, resolveEntityWorldMatrix(navMeshEntity), NavArea::Walkable);
        }
        if (const auto* terrain = navMeshEntity.try_get<Component::TerrainChunk>()) {
            appendTerrainChunk(out, *terrain, NavArea::Walkable);
        }
    }

    return out;
}

} // namespace Lu::Navigation
