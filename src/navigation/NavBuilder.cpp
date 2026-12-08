#include "NavBuilder.hpp"

#include <Recast.h>
#include <DetourCommon.h>
#include <DetourNavMeshBuilder.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>
#include <vector>

namespace Lu::Navigation {

namespace {

struct RcHeightfieldDeleter {
    void operator()(rcHeightfield* p) const noexcept { if (p) rcFreeHeightField(p); }
};
struct RcCompactHeightfieldDeleter {
    void operator()(rcCompactHeightfield* p) const noexcept { if (p) rcFreeCompactHeightfield(p); }
};
struct RcContourSetDeleter {
    void operator()(rcContourSet* p) const noexcept { if (p) rcFreeContourSet(p); }
};
struct RcPolyMeshDeleter {
    void operator()(rcPolyMesh* p) const noexcept { if (p) rcFreePolyMesh(p); }
};
struct RcPolyMeshDetailDeleter {
    void operator()(rcPolyMeshDetail* p) const noexcept { if (p) rcFreePolyMeshDetail(p); }
};

using RcHeightfieldPtr        = std::unique_ptr<rcHeightfield, RcHeightfieldDeleter>;
using RcCompactHeightfieldPtr = std::unique_ptr<rcCompactHeightfield, RcCompactHeightfieldDeleter>;
using RcContourSetPtr         = std::unique_ptr<rcContourSet, RcContourSetDeleter>;
using RcPolyMeshPtr           = std::unique_ptr<rcPolyMesh, RcPolyMeshDeleter>;
using RcPolyMeshDetailPtr     = std::unique_ptr<rcPolyMeshDetail, RcPolyMeshDetailDeleter>;

rcConfig makeBaseConfig(const Component::NavMesh& config) {
    rcConfig cfg{};
    cfg.cs = std::max(config.cellSize, 0.02f);
    cfg.ch = std::max(config.cellHeight, 0.02f);
    cfg.walkableSlopeAngle = std::clamp(config.maxSlopeDegrees, 1.0f, 89.0f);
    cfg.walkableHeight = std::max(1, static_cast<int>(std::ceil(config.agentHeight / cfg.ch)));
    cfg.walkableClimb  = std::max(0, static_cast<int>(std::floor(config.maxClimb / cfg.ch)));
    cfg.walkableRadius = std::max(0, static_cast<int>(std::ceil(config.agentRadius / cfg.cs)));
    cfg.maxEdgeLen     = static_cast<int>(12.0f / cfg.cs);
    cfg.maxSimplificationError = 1.3f;
    cfg.minRegionArea   = rcSqr(4);
    cfg.mergeRegionArea = rcSqr(16);
    cfg.maxVertsPerPoly = 6;
    cfg.detailSampleDist     = 6.0f * cfg.cs;
    cfg.detailSampleMaxError = 1.0f * cfg.ch;
    return cfg;
}

unsigned short areaToPolyFlag(unsigned char area) {
    if (area == RC_NULL_AREA) return 0;
    const unsigned char bit = std::min<unsigned char>(area, 15);
    return static_cast<unsigned short>(1u << bit);
}

Core::CrowdPtr createCrowd(const Component::NavMesh& config, dtNavMesh* navMesh) {
    if (!navMesh) return nullptr;
    Core::CrowdPtr crowd(dtAllocCrowd());
    if (!crowd) return nullptr;

    const int maxAgents = std::max(1, static_cast<int>(config.maxAgents));
    const float maxRadius = std::max(config.agentRadius * 2.0f, 0.6f);
    if (!crowd->init(maxAgents, maxRadius, navMesh)) {
        return nullptr;
    }

    // Configure 4 obstacle avoidance quality presets (0 = Low .. 3 = High)
    dtObstacleAvoidanceParams params{};
    params.velBias = 0.4f;
    params.weightDesVel = 2.0f;
    params.weightCurVel = 0.75f;
    params.weightSide = 0.75f;
    params.weightToi = 2.5f;
    params.horizTime = 2.5f;
    params.gridSize = 33;

    // 0: Low
    params.adaptiveDivs = 5; params.adaptiveRings = 2; params.adaptiveDepth = 1;
    crowd->setObstacleAvoidanceParams(0, &params);
    // 1: Medium
    params.adaptiveDivs = 5; params.adaptiveRings = 2; params.adaptiveDepth = 2;
    crowd->setObstacleAvoidanceParams(1, &params);
    // 2: Good (default)
    params.adaptiveDivs = 7; params.adaptiveRings = 2; params.adaptiveDepth = 3;
    crowd->setObstacleAvoidanceParams(2, &params);
    // 3: High
    params.adaptiveDivs = 7; params.adaptiveRings = 3; params.adaptiveDepth = 3;
    crowd->setObstacleAvoidanceParams(3, &params);

    if (dtQueryFilter* filter = crowd->getEditableFilter(0)) {
        filter->setIncludeFlags(0xFFFF);
        filter->setExcludeFlags(0);
        const Component::NavQueryFilter defaultFilter{};
        for (size_t i = 0; i < defaultFilter.areaCosts.size(); ++i) {
            filter->setAreaCost(static_cast<int>(i), defaultFilter.areaCosts[i]);
        }
    }

    return crowd;
}

// Rasterizes `verts` / `tris` / `surfaceAreas` into a Detour tile blob.
// Returns nullptr if the region contains no walkable polygons.
unsigned char* buildDetourTileData(
    Core::NavContext& ctx,
    const Component::NavMesh& navCfg,
    const rcConfig& cfg,
    const float* verts,
    int nverts,
    const int* tris,
    const uint8_t* surfaceAreas,
    int ntris,
    int tileX,
    int tileY,
    int& outDataSize,
    uint32_t& outPolyCount) {
    outDataSize = 0;
    outPolyCount = 0;
    if (nverts <= 0 || ntris <= 0) return nullptr;

    RcHeightfieldPtr solid(rcAllocHeightfield());
    if (!solid || !rcCreateHeightfield(&ctx, *solid, cfg.width, cfg.height, cfg.bmin, cfg.bmax, cfg.cs, cfg.ch)) {
        return nullptr;
    }

    std::vector<unsigned char> triAreas(static_cast<size_t>(ntris), RC_NULL_AREA);
    rcMarkWalkableTriangles(&ctx, cfg.walkableSlopeAngle, verts, nverts, tris, ntris, triAreas.data());

    // Preserve per-surface NavArea (Road, Mud, Water, Blocked, etc.) on walkable triangles.
    if (surfaceAreas) {
        for (int i = 0; i < ntris; ++i) {
            if (triAreas[static_cast<size_t>(i)] == RC_WALKABLE_AREA) {
                const uint8_t sArea = surfaceAreas[i];
                triAreas[static_cast<size_t>(i)] =
                    (sArea == static_cast<uint8_t>(NavArea::Blocked)) ? RC_NULL_AREA : sArea;
            }
        }
    }

    if (!rcRasterizeTriangles(&ctx, verts, nverts, tris, triAreas.data(), ntris, *solid, cfg.walkableClimb)) {
        return nullptr;
    }

    rcFilterLowHangingWalkableObstacles(&ctx, cfg.walkableClimb, *solid);
    rcFilterLedgeSpans(&ctx, cfg.walkableHeight, cfg.walkableClimb, *solid);
    rcFilterWalkableLowHeightSpans(&ctx, cfg.walkableHeight, *solid);

    RcCompactHeightfieldPtr chf(rcAllocCompactHeightfield());
    if (!chf || !rcBuildCompactHeightfield(&ctx, cfg.walkableHeight, cfg.walkableClimb, *solid, *chf)) {
        return nullptr;
    }
    solid.reset();

    if (!rcErodeWalkableArea(&ctx, cfg.walkableRadius, *chf)) {
        return nullptr;
    }

    if (!rcBuildDistanceField(&ctx, *chf)) {
        return nullptr;
    }
    if (!rcBuildRegions(&ctx, *chf, cfg.borderSize, cfg.minRegionArea, cfg.mergeRegionArea)) {
        return nullptr;
    }

    RcContourSetPtr cset(rcAllocContourSet());
    if (!cset || !rcBuildContours(&ctx, *chf, cfg.maxSimplificationError, cfg.maxEdgeLen, *cset)) {
        return nullptr;
    }
    if (cset->nconts == 0) {
        return nullptr;
    }

    RcPolyMeshPtr pmesh(rcAllocPolyMesh());
    if (!pmesh || !rcBuildPolyMesh(&ctx, *cset, cfg.maxVertsPerPoly, *pmesh)) {
        return nullptr;
    }
    if (pmesh->npolys == 0) {
        return nullptr;
    }

    RcPolyMeshDetailPtr dmesh(rcAllocPolyMeshDetail());
    if (!dmesh || !rcBuildPolyMeshDetail(&ctx, *pmesh, *chf, cfg.detailSampleDist, cfg.detailSampleMaxError, *dmesh)) {
        return nullptr;
    }

    for (int i = 0; i < pmesh->npolys; ++i) {
        pmesh->flags[i] = areaToPolyFlag(pmesh->areas[i]);
    }

    dtNavMeshCreateParams params{};
    params.verts = pmesh->verts;
    params.vertCount = pmesh->nverts;
    params.polys = pmesh->polys;
    params.polyAreas = pmesh->areas;
    params.polyFlags = pmesh->flags;
    params.polyCount = pmesh->npolys;
    params.nvp = pmesh->nvp;

    params.detailMeshes = dmesh->meshes;
    params.detailVerts = dmesh->verts;
    params.detailVertsCount = dmesh->nverts;
    params.detailTris = dmesh->tris;
    params.detailTriCount = dmesh->ntris;

    params.walkableHeight = navCfg.agentHeight;
    params.walkableRadius = navCfg.agentRadius;
    params.walkableClimb  = navCfg.maxClimb;
    params.tileX = tileX;
    params.tileY = tileY;
    params.tileLayer = 0;
    rcVcopy(params.bmin, pmesh->bmin);
    rcVcopy(params.bmax, pmesh->bmax);
    params.cs = cfg.cs;
    params.ch = cfg.ch;
    params.buildBvTree = true;

    unsigned char* navData = nullptr;
    int navDataSize = 0;
    if (!dtCreateNavMeshData(&params, &navData, &navDataSize)) {
        return nullptr;
    }

    outDataSize = navDataSize;
    outPolyCount = static_cast<uint32_t>(pmesh->npolys);
    return navData;
}

} // namespace

NavBuildResult NavBuilder::build(
    const Component::NavMesh& config,
    const NavExtractedGeometry& geom,
    uint32_t maxQueryNodes) {
    if (config.tileSize > 0) {
        return buildTiled(config, geom, maxQueryNodes);
    }
    return buildSingleMesh(config, geom, maxQueryNodes);
}

NavBuildResult NavBuilder::buildSingleMesh(
    const Component::NavMesh& config,
    const NavExtractedGeometry& geom,
    uint32_t maxQueryNodes) {
    NavBuildResult result;
    if (geom.empty()) return result;

    Core::NavContext ctx(true);
    rcConfig cfg = makeBaseConfig(config);
    rcVcopy(cfg.bmin, &geom.boundsMin.x);
    rcVcopy(cfg.bmax, &geom.boundsMax.x);
    rcCalcGridSize(cfg.bmin, cfg.bmax, cfg.cs, &cfg.width, &cfg.height);

    int navDataSize = 0;
    uint32_t polyCount = 0;
    unsigned char* navData = buildDetourTileData(
        ctx, config, cfg,
        geom.vertices.data(), static_cast<int>(geom.vertexCount()),
        geom.indices.data(), geom.triangleAreas.data(), static_cast<int>(geom.triangleCount()),
        0, 0, navDataSize, polyCount);
    if (!navData) return result;

    Core::NavMeshPtr navMesh(dtAllocNavMesh());
    if (!navMesh || dtStatusFailed(navMesh->init(navData, navDataSize, DT_TILE_FREE_DATA))) {
        dtFree(navData);
        return result;
    }

    Core::NavMeshQueryPtr query(dtAllocNavMeshQuery());
    if (!query || dtStatusFailed(query->init(navMesh.get(), static_cast<int>(maxQueryNodes)))) {
        return result;
    }

    result.crowd = createCrowd(config, navMesh.get());
    result.navMesh = std::move(navMesh);
    result.query = std::move(query);
    result.tileCount = 1;
    result.polyCount = polyCount;
    result.maxAgents = std::max(1u, config.maxAgents);
    result.boundsMin = geom.boundsMin;
    result.boundsMax = geom.boundsMax;
    return result;
}

NavBuildResult NavBuilder::buildTiled(
    const Component::NavMesh& config,
    const NavExtractedGeometry& geom,
    uint32_t maxQueryNodes) {
    NavBuildResult result;
    if (geom.empty()) return result;

    Core::NavContext ctx(true);
    rcConfig baseCfg = makeBaseConfig(config);
    const int ts = std::max(8, static_cast<int>(config.tileSize));
    baseCfg.tileSize = ts;
    baseCfg.borderSize = baseCfg.walkableRadius + 3;
    baseCfg.width  = ts + baseCfg.borderSize * 2;
    baseCfg.height = ts + baseCfg.borderSize * 2;

    int gw = 0, gh = 0;
    rcCalcGridSize(&geom.boundsMin.x, &geom.boundsMax.x, baseCfg.cs, &gw, &gh);
    const int tw = std::max(1, (gw + ts - 1) / ts);
    const int th = std::max(1, (gh + ts - 1) / ts);
    const float tileWorldSize = static_cast<float>(ts) * baseCfg.cs;

    // Detour tile/poly bit budget (standard 22 bits for 32-bit dtPolyRef).
    const int tileBits = std::min(static_cast<int>(dtIlog2(dtNextPow2(static_cast<unsigned int>(tw * th)))), 14);
    const int polyBits = 22 - tileBits;
    const int maxTiles = 1 << tileBits;
    const int maxPolysPerTile = 1 << polyBits;

    dtNavMeshParams navParams{};
    rcVcopy(navParams.orig, &geom.boundsMin.x);
    navParams.tileWidth = tileWorldSize;
    navParams.tileHeight = tileWorldSize;
    navParams.maxTiles = maxTiles;
    navParams.maxPolys = maxPolysPerTile;

    Core::NavMeshPtr navMesh(dtAllocNavMesh());
    if (!navMesh || dtStatusFailed(navMesh->init(&navParams))) {
        return result;
    }

    const int totalVerts = static_cast<int>(geom.vertexCount());
    const int totalTris  = static_cast<int>(geom.triangleCount());

    std::vector<int> tileTris;
    std::vector<uint8_t> tileAreas;

    uint32_t builtTiles = 0;
    uint32_t totalPolys = 0;

    for (int ty = 0; ty < th; ++ty) {
        for (int tx = 0; tx < tw; ++tx) {
            rcConfig tileCfg = baseCfg;
            tileCfg.bmin[0] = geom.boundsMin.x + static_cast<float>(tx) * tileWorldSize - tileCfg.borderSize * tileCfg.cs;
            tileCfg.bmin[1] = geom.boundsMin.y;
            tileCfg.bmin[2] = geom.boundsMin.z + static_cast<float>(ty) * tileWorldSize - tileCfg.borderSize * tileCfg.cs;
            tileCfg.bmax[0] = geom.boundsMin.x + static_cast<float>(tx + 1) * tileWorldSize + tileCfg.borderSize * tileCfg.cs;
            tileCfg.bmax[1] = geom.boundsMax.y;
            tileCfg.bmax[2] = geom.boundsMin.z + static_cast<float>(ty + 1) * tileWorldSize + tileCfg.borderSize * tileCfg.cs;

            // Fast XZ AABB filter per tile
            tileTris.clear();
            tileAreas.clear();
            for (int t = 0; t < totalTris; ++t) {
                const int i0 = geom.indices[static_cast<size_t>(t) * 3 + 0];
                const int i1 = geom.indices[static_cast<size_t>(t) * 3 + 1];
                const int i2 = geom.indices[static_cast<size_t>(t) * 3 + 2];

                const float x0 = geom.vertices[static_cast<size_t>(i0) * 3 + 0];
                const float z0 = geom.vertices[static_cast<size_t>(i0) * 3 + 2];
                const float x1 = geom.vertices[static_cast<size_t>(i1) * 3 + 0];
                const float z1 = geom.vertices[static_cast<size_t>(i1) * 3 + 2];
                const float x2 = geom.vertices[static_cast<size_t>(i2) * 3 + 0];
                const float z2 = geom.vertices[static_cast<size_t>(i2) * 3 + 2];

                const float triMinX = std::min({x0, x1, x2});
                const float triMaxX = std::max({x0, x1, x2});
                const float triMinZ = std::min({z0, z1, z2});
                const float triMaxZ = std::max({z0, z1, z2});

                if (triMaxX < tileCfg.bmin[0] || triMinX > tileCfg.bmax[0] ||
                    triMaxZ < tileCfg.bmin[2] || triMinZ > tileCfg.bmax[2]) {
                    continue;
                }
                tileTris.push_back(i0);
                tileTris.push_back(i1);
                tileTris.push_back(i2);
                tileAreas.push_back(geom.triangleAreas[static_cast<size_t>(t)]);
            }

            if (tileTris.empty()) continue;

            int dataSize = 0;
            uint32_t tilePolys = 0;
            unsigned char* data = buildDetourTileData(
                ctx, config, tileCfg,
                geom.vertices.data(), totalVerts,
                tileTris.data(), tileAreas.data(), static_cast<int>(tileAreas.size()),
                tx, ty, dataSize, tilePolys);
            if (!data) continue;

            navMesh->removeTile(navMesh->getTileRefAt(tx, ty, 0), nullptr, nullptr);
            const dtStatus status = navMesh->addTile(data, dataSize, DT_TILE_FREE_DATA, 0, nullptr);
            if (dtStatusFailed(status)) {
                dtFree(data);
                continue;
            }
            ++builtTiles;
            totalPolys += tilePolys;
        }
    }

    if (builtTiles == 0 || totalPolys == 0) return result;

    Core::NavMeshQueryPtr query(dtAllocNavMeshQuery());
    if (!query || dtStatusFailed(query->init(navMesh.get(), static_cast<int>(maxQueryNodes)))) {
        return result;
    }

    result.crowd = createCrowd(config, navMesh.get());
    result.navMesh = std::move(navMesh);
    result.query = std::move(query);
    result.tileCount = builtTiles;
    result.polyCount = totalPolys;
    result.maxAgents = std::max(1u, config.maxAgents);
    result.boundsMin = geom.boundsMin;
    result.boundsMax = geom.boundsMax;
    return result;
}

} // namespace Lu::Navigation
