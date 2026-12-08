#pragma once

#include "Global.hpp"
#include "Navigation.hpp"
#include "NavComponents.hpp"
#include "NavGeometry.hpp"

#include <cstdint>
#include <memory>
#include <vector>

namespace Lu::Navigation {

struct NavAreaVolumeDesc {
    NavVolumeShape shape{NavVolumeShape::Box};
    glm::vec3 center{0.0f};
    glm::vec3 halfExtents{1.0f}; // Cylinder: x = radius, y = halfHeight
    NavArea area{NavArea::Mud};
};

struct NavOffMeshLinkDesc {
    glm::vec3 start{0.0f};
    glm::vec3 end{0.0f};
    float radius{0.6f};
    bool bidirectional{true};
    NavArea area{NavArea::Jump};
    uint32_t userId{0};
};

struct NavBuildExtras {
    std::vector<NavAreaVolumeDesc> areaVolumes;
    std::vector<NavOffMeshLinkDesc> offMeshLinks;
};

struct NavBuildResult {
    Core::NavMeshPtr navMesh;
    Core::NavMeshQueryPtr query;
    Core::CrowdPtr crowd;
    Core::TileCachePtr tileCache;
    std::shared_ptr<Component::NavTileCacheSupport> tileCacheSupport;
    uint32_t tileCount{0};
    uint32_t polyCount{0};
    uint32_t maxAgents{256};
    glm::vec3 boundsMin{0.0f};
    glm::vec3 boundsMax{0.0f};

    bool valid() const noexcept {
        return navMesh != nullptr && query != nullptr && polyCount > 0;
    }
};

class NavBuilder {
public:
    // Dispatches to buildSingleMesh (config.tileSize == 0) or buildTiled (config.tileSize > 0, with dtTileCache).
    static NavBuildResult build(
        const Component::NavMesh& config,
        const NavExtractedGeometry& geom,
        const NavBuildExtras& extras = {},
        uint32_t maxQueryNodes = 2048);

    // Builds a single static dtNavMesh covering the entire geometry bounds.
    static NavBuildResult buildSingleMesh(
        const Component::NavMesh& config,
        const NavExtractedGeometry& geom,
        const NavBuildExtras& extras = {},
        uint32_t maxQueryNodes = 2048);

    // Builds a tiled dtNavMesh backed by dtTileCache (supports runtime NavObstacle carving).
    static NavBuildResult buildTiled(
        const Component::NavMesh& config,
        const NavExtractedGeometry& geom,
        const NavBuildExtras& extras = {},
        uint32_t maxQueryNodes = 2048);

    // Initializes an empty tiled dtNavMesh + query + crowd ready for incremental NavFocus streaming.
    static NavBuildResult initEmptyTiled(
        const Component::NavMesh& config,
        const glm::vec3& boundsMin,
        const glm::vec3& boundsMax,
        int& outTilesX,
        int& outTilesY,
        float& outTileWorldSize,
        uint32_t maxQueryNodes = 2048);

    // Builds a single Detour tile blob (tx, ty) for background open-world streaming.
    // Returns nullptr if the tile contains no walkable polygons; caller transfers ownership to dtNavMesh::addTile.
    static unsigned char* buildSingleTileBlob(
        const Component::NavMesh& config,
        const NavExtractedGeometry& geom,
        const NavBuildExtras& extras,
        int tx,
        int ty,
        float tileWorldSize,
        int& outDataSize,
        uint32_t& outPolyCount);

    // Computes a deterministic hash of NavMesh config + extracted geometry bounds/counts for cache validation.
    static uint64_t computeConfigHash(
        const Component::NavMesh& config,
        const NavExtractedGeometry& geom,
        const NavBuildExtras& extras = {}) noexcept;

    // Serializes a baked dtNavMesh to a .lunav binary cache file.
    static bool saveBinary(
        const std::string& path,
        const Component::NavMeshRuntime& runtime,
        uint64_t configHash);

    // Loads a baked dtNavMesh from a .lunav binary cache file (validating expectedConfigHash if non-zero).
    static NavBuildResult loadBinary(
        const std::string& path,
        const Component::NavMesh& config,
        uint64_t expectedConfigHash = 0,
        uint32_t maxQueryNodes = 2048);
};

} // namespace Lu::Navigation
