#pragma once

#include "Global.hpp"
#include "Navigation.hpp"
#include "NavComponents.hpp"
#include "NavGeometry.hpp"

#include <cstdint>

namespace Lu::Navigation {

struct NavBuildResult {
    Core::NavMeshPtr navMesh;
    Core::NavMeshQueryPtr query;
    Core::CrowdPtr crowd;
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
    // Dispatches to buildSingleMesh (config.tileSize == 0) or buildTiled (config.tileSize > 0).
    static NavBuildResult build(
        const Component::NavMesh& config,
        const NavExtractedGeometry& geom,
        uint32_t maxQueryNodes = 2048);

    // Builds a single static dtNavMesh covering the entire geometry bounds.
    static NavBuildResult buildSingleMesh(
        const Component::NavMesh& config,
        const NavExtractedGeometry& geom,
        uint32_t maxQueryNodes = 2048);

    // Builds a tiled dtNavMesh (required for streaming and Phase 6 dynamic obstacles).
    static NavBuildResult buildTiled(
        const Component::NavMesh& config,
        const NavExtractedGeometry& geom,
        uint32_t maxQueryNodes = 2048);
};

} // namespace Lu::Navigation
