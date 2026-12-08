#include "NavBuilder.hpp"

#include <Recast.h>
#include <DetourCommon.h>
#include <DetourNavMeshBuilder.h>
#include <DetourTileCache.h>
#include <DetourTileCacheBuilder.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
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
struct RcHeightfieldLayerSetDeleter {
    void operator()(rcHeightfieldLayerSet* p) const noexcept { if (p) rcFreeHeightfieldLayerSet(p); }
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

using RcHeightfieldPtr         = std::unique_ptr<rcHeightfield, RcHeightfieldDeleter>;
using RcCompactHeightfieldPtr  = std::unique_ptr<rcCompactHeightfield, RcCompactHeightfieldDeleter>;
using RcHeightfieldLayerSetPtr = std::unique_ptr<rcHeightfieldLayerSet, RcHeightfieldLayerSetDeleter>;
using RcContourSetPtr          = std::unique_ptr<rcContourSet, RcContourSetDeleter>;
using RcPolyMeshPtr            = std::unique_ptr<rcPolyMesh, RcPolyMeshDeleter>;
using RcPolyMeshDetailPtr      = std::unique_ptr<rcPolyMeshDetail, RcPolyMeshDetailDeleter>;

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

void applyAreaVolumes(
    Core::NavContext& ctx,
    rcCompactHeightfield& chf,
    const std::vector<NavAreaVolumeDesc>& volumes) {
    for (const auto& vol : volumes) {
        const unsigned char areaId = (vol.area == NavArea::Blocked)
            ? RC_NULL_AREA
            : static_cast<unsigned char>(vol.area);
        if (vol.shape == NavVolumeShape::Cylinder) {
            const float pos[3] = {vol.center.x, vol.center.y - vol.halfExtents.y, vol.center.z};
            rcMarkCylinderArea(&ctx, pos, std::max(vol.halfExtents.x, 0.05f),
                               std::max(vol.halfExtents.y * 2.0f, 0.1f), areaId, chf);
        } else {
            const glm::vec3 bmin = vol.center - vol.halfExtents;
            const glm::vec3 bmax = vol.center + vol.halfExtents;
            rcMarkBoxArea(&ctx, &bmin.x, &bmax.x, areaId, chf);
        }
    }
}

struct PackedOffMeshLinks {
    std::vector<float> verts;
    std::vector<float> radii;
    std::vector<unsigned char> dirs;
    std::vector<unsigned char> areas;
    std::vector<unsigned short> flags;
    std::vector<unsigned int> userIds;

    void pack(const std::vector<NavOffMeshLinkDesc>& links) {
        verts.clear();
        radii.clear();
        dirs.clear();
        areas.clear();
        flags.clear();
        userIds.clear();
        verts.reserve(links.size() * 6);
        radii.reserve(links.size());
        dirs.reserve(links.size());
        areas.reserve(links.size());
        flags.reserve(links.size());
        userIds.reserve(links.size());
        for (size_t i = 0; i < links.size(); ++i) {
            const auto& l = links[i];
            verts.push_back(l.start.x); verts.push_back(l.start.y); verts.push_back(l.start.z);
            verts.push_back(l.end.x);   verts.push_back(l.end.y);   verts.push_back(l.end.z);
            radii.push_back(std::max(l.radius, 0.1f));
            dirs.push_back(l.bidirectional ? DT_OFFMESH_CON_BIDIR : 0);
            const unsigned char areaByte = static_cast<unsigned char>(l.area);
            areas.push_back(areaByte);
            flags.push_back(areaToPolyFlag(areaByte));
            userIds.push_back(l.userId != 0 ? l.userId : static_cast<unsigned int>(1000u + i));
        }
    }

    int count() const noexcept { return static_cast<int>(radii.size()); }

    void attachTo(dtNavMeshCreateParams& params) const {
        if (radii.empty()) return;
        params.offMeshConVerts  = verts.data();
        params.offMeshConRad    = radii.data();
        params.offMeshConDir    = dirs.data();
        params.offMeshConAreas  = areas.data();
        params.offMeshConFlags  = flags.data();
        params.offMeshConUserID = userIds.data();
        params.offMeshConCount  = count();
    }
};

// ---- DetourTileCache Support Adapters ---------------------------------------
struct FastTileCacheAlloc final : public dtTileCacheAlloc {
    void* alloc(const size_t size) override { return dtAlloc(size, DT_ALLOC_TEMP); }
    void free(void* ptr) override { dtFree(ptr); }
};

struct PassThroughCompressor final : public dtTileCacheCompressor {
    int maxCompressedSize(const int bufferSize) override { return bufferSize; }
    dtStatus compress(const unsigned char* buffer, const int bufferSize,
                      unsigned char* compressed, const int maxCompressedSize, int* compressedSize) override {
        if (bufferSize > maxCompressedSize) return DT_FAILURE | DT_BUFFER_TOO_SMALL;
        std::memcpy(compressed, buffer, static_cast<size_t>(bufferSize));
        *compressedSize = bufferSize;
        return DT_SUCCESS;
    }
    dtStatus decompress(const unsigned char* compressed, const int compressedSize,
                        unsigned char* buffer, const int maxBufferSize, int* bufferSize) override {
        if (compressedSize > maxBufferSize) return DT_FAILURE | DT_BUFFER_TOO_SMALL;
        std::memcpy(buffer, compressed, static_cast<size_t>(compressedSize));
        *bufferSize = compressedSize;
        return DT_SUCCESS;
    }
};

struct LuTileCacheMeshProcess final : public dtTileCacheMeshProcess {
    PackedOffMeshLinks offMesh;

    void process(dtNavMeshCreateParams* params, unsigned char* polyAreas, unsigned short* polyFlags) override {
        for (int i = 0; i < params->polyCount; ++i) {
            // Preserve custom NavArea values (Walkable=1, Road=2, Mud=3, ...); map legacy DT_TILECACHE_WALKABLE_AREA (63) to Walkable (1).
            if (polyAreas[i] == DT_TILECACHE_WALKABLE_AREA) {
                polyAreas[i] = static_cast<unsigned char>(NavArea::Walkable);
            }
            polyFlags[i] = areaToPolyFlag(polyAreas[i]);
        }
        offMesh.attachTo(*params);
    }
};

struct TileCacheSupportImpl final : public Component::NavTileCacheSupport {
    FastTileCacheAlloc alloc;
    PassThroughCompressor comp;
    LuTileCacheMeshProcess proc;
};

Core::CrowdPtr createCrowd(const Component::NavMesh& config, dtNavMesh* navMesh) {
    if (!navMesh) return nullptr;
    Core::CrowdPtr crowd(dtAllocCrowd());
    if (!crowd) return nullptr;

    const int maxAgents = std::max(1, static_cast<int>(config.maxAgents));
    const float maxRadius = std::max(config.agentRadius * 2.0f, 0.6f);
    if (!crowd->init(maxAgents, maxRadius, navMesh)) {
        return nullptr;
    }

    dtObstacleAvoidanceParams params{};
    params.velBias = 0.4f;
    params.weightDesVel = 2.0f;
    params.weightCurVel = 0.75f;
    params.weightSide = 0.75f;
    params.weightToi = 2.5f;
    params.horizTime = 2.5f;
    params.gridSize = 33;

    params.adaptiveDivs = 5; params.adaptiveRings = 2; params.adaptiveDepth = 1;
    crowd->setObstacleAvoidanceParams(0, &params);
    params.adaptiveDivs = 5; params.adaptiveRings = 2; params.adaptiveDepth = 2;
    crowd->setObstacleAvoidanceParams(1, &params);
    params.adaptiveDivs = 7; params.adaptiveRings = 2; params.adaptiveDepth = 3;
    crowd->setObstacleAvoidanceParams(2, &params);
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

uint32_t countNavMeshPolys(const dtNavMesh* mesh) {
    if (!mesh) return 0;
    uint32_t total = 0;
    const int maxTiles = mesh->getMaxTiles();
    for (int i = 0; i < maxTiles; ++i) {
        const dtMeshTile* tile = mesh->getTile(i);
        if (tile && tile->header) {
            total += static_cast<uint32_t>(tile->header->polyCount);
        }
    }
    return total;
}

} // namespace

NavBuildResult NavBuilder::build(
    const Component::NavMesh& config,
    const NavExtractedGeometry& geom,
    const NavBuildExtras& extras,
    uint32_t maxQueryNodes) {
    if (config.tileSize > 0) {
        return buildTiled(config, geom, extras, maxQueryNodes);
    }
    return buildSingleMesh(config, geom, extras, maxQueryNodes);
}

NavBuildResult NavBuilder::buildSingleMesh(
    const Component::NavMesh& config,
    const NavExtractedGeometry& geom,
    const NavBuildExtras& extras,
    uint32_t maxQueryNodes) {
    NavBuildResult result;
    if (geom.empty()) return result;

    Core::NavContext ctx(true);
    rcConfig cfg = makeBaseConfig(config);
    rcVcopy(cfg.bmin, &geom.boundsMin.x);
    rcVcopy(cfg.bmax, &geom.boundsMax.x);
    rcCalcGridSize(cfg.bmin, cfg.bmax, cfg.cs, &cfg.width, &cfg.height);

    const int nverts = static_cast<int>(geom.vertexCount());
    const int ntris  = static_cast<int>(geom.triangleCount());

    RcHeightfieldPtr solid(rcAllocHeightfield());
    if (!solid || !rcCreateHeightfield(&ctx, *solid, cfg.width, cfg.height, cfg.bmin, cfg.bmax, cfg.cs, cfg.ch)) {
        return result;
    }

    std::vector<unsigned char> triAreas(static_cast<size_t>(ntris), RC_NULL_AREA);
    rcMarkWalkableTriangles(&ctx, cfg.walkableSlopeAngle, geom.vertices.data(), nverts, geom.indices.data(), ntris, triAreas.data());
    for (int i = 0; i < ntris; ++i) {
        if (triAreas[static_cast<size_t>(i)] == RC_WALKABLE_AREA) {
            const uint8_t sArea = geom.triangleAreas[static_cast<size_t>(i)];
            triAreas[static_cast<size_t>(i)] =
                (sArea == static_cast<uint8_t>(NavArea::Blocked)) ? RC_NULL_AREA : sArea;
        }
    }

    if (!rcRasterizeTriangles(&ctx, geom.vertices.data(), nverts, geom.indices.data(), triAreas.data(), ntris, *solid, cfg.walkableClimb)) {
        return result;
    }

    rcFilterLowHangingWalkableObstacles(&ctx, cfg.walkableClimb, *solid);
    rcFilterLedgeSpans(&ctx, cfg.walkableHeight, cfg.walkableClimb, *solid);
    rcFilterWalkableLowHeightSpans(&ctx, cfg.walkableHeight, *solid);

    RcCompactHeightfieldPtr chf(rcAllocCompactHeightfield());
    if (!chf || !rcBuildCompactHeightfield(&ctx, cfg.walkableHeight, cfg.walkableClimb, *solid, *chf)) {
        return result;
    }
    solid.reset();

    if (!rcErodeWalkableArea(&ctx, cfg.walkableRadius, *chf)) return result;
    applyAreaVolumes(ctx, *chf, extras.areaVolumes);

    if (!rcBuildDistanceField(&ctx, *chf)) return result;
    if (!rcBuildRegions(&ctx, *chf, cfg.borderSize, cfg.minRegionArea, cfg.mergeRegionArea)) return result;

    RcContourSetPtr cset(rcAllocContourSet());
    if (!cset || !rcBuildContours(&ctx, *chf, cfg.maxSimplificationError, cfg.maxEdgeLen, *cset) || cset->nconts == 0) {
        return result;
    }

    RcPolyMeshPtr pmesh(rcAllocPolyMesh());
    if (!pmesh || !rcBuildPolyMesh(&ctx, *cset, cfg.maxVertsPerPoly, *pmesh) || pmesh->npolys == 0) {
        return result;
    }

    RcPolyMeshDetailPtr dmesh(rcAllocPolyMeshDetail());
    if (!dmesh || !rcBuildPolyMeshDetail(&ctx, *pmesh, *chf, cfg.detailSampleDist, cfg.detailSampleMaxError, *dmesh)) {
        return result;
    }

    for (int i = 0; i < pmesh->npolys; ++i) {
        pmesh->flags[i] = areaToPolyFlag(pmesh->areas[i]);
    }

    PackedOffMeshLinks offMesh;
    offMesh.pack(extras.offMeshLinks);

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
    params.walkableHeight = config.agentHeight;
    params.walkableRadius = config.agentRadius;
    params.walkableClimb  = config.maxClimb;
    rcVcopy(params.bmin, pmesh->bmin);
    rcVcopy(params.bmax, pmesh->bmax);
    params.cs = cfg.cs;
    params.ch = cfg.ch;
    params.buildBvTree = true;
    offMesh.attachTo(params);

    unsigned char* navData = nullptr;
    int navDataSize = 0;
    if (!dtCreateNavMeshData(&params, &navData, &navDataSize)) return result;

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
    result.tileCount = 1;
    result.polyCount = countNavMeshPolys(navMesh.get());
    result.navMesh = std::move(navMesh);
    result.query = std::move(query);
    result.maxAgents = std::max(1u, config.maxAgents);
    result.boundsMin = geom.boundsMin;
    result.boundsMax = geom.boundsMax;
    return result;
}

NavBuildResult NavBuilder::buildTiled(
    const Component::NavMesh& config,
    const NavExtractedGeometry& geom,
    const NavBuildExtras& extras,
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

    constexpr int kExpectedLayersPerTile = 4;
    const int maxCacheTiles = tw * th * kExpectedLayersPerTile;

    const int tileBits = std::min(static_cast<int>(dtIlog2(dtNextPow2(static_cast<unsigned int>(std::max(1, maxCacheTiles))))), 14);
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

    auto support = std::make_shared<TileCacheSupportImpl>();
    support->proc.offMesh.pack(extras.offMeshLinks);

    dtTileCacheParams tcParams{};
    rcVcopy(tcParams.orig, &geom.boundsMin.x);
    tcParams.cs = baseCfg.cs;
    tcParams.ch = baseCfg.ch;
    tcParams.width = ts;
    tcParams.height = ts;
    tcParams.walkableHeight = config.agentHeight;
    tcParams.walkableRadius = config.agentRadius;
    tcParams.walkableClimb  = config.maxClimb;
    tcParams.maxSimplificationError = baseCfg.maxSimplificationError;
    tcParams.maxTiles = maxCacheTiles;
    tcParams.maxObstacles = 256;

    Core::TileCachePtr tileCache(dtAllocTileCache());
    if (!tileCache || dtStatusFailed(tileCache->init(&tcParams, &support->alloc, &support->comp, &support->proc))) {
        return result;
    }

    const int totalVerts = static_cast<int>(geom.vertexCount());
    const int totalTris  = static_cast<int>(geom.triangleCount());

    std::vector<int> tileTris;
    std::vector<uint8_t> tileAreas;
    uint32_t builtTiles = 0;

    for (int ty = 0; ty < th; ++ty) {
        for (int tx = 0; tx < tw; ++tx) {
            rcConfig tileCfg = baseCfg;
            tileCfg.bmin[0] = geom.boundsMin.x + static_cast<float>(tx) * tileWorldSize - tileCfg.borderSize * tileCfg.cs;
            tileCfg.bmin[1] = geom.boundsMin.y;
            tileCfg.bmin[2] = geom.boundsMin.z + static_cast<float>(ty) * tileWorldSize - tileCfg.borderSize * tileCfg.cs;
            tileCfg.bmax[0] = geom.boundsMin.x + static_cast<float>(tx + 1) * tileWorldSize + tileCfg.borderSize * tileCfg.cs;
            tileCfg.bmax[1] = geom.boundsMax.y;
            tileCfg.bmax[2] = geom.boundsMin.z + static_cast<float>(ty + 1) * tileWorldSize + tileCfg.borderSize * tileCfg.cs;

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

                if (std::max({x0, x1, x2}) < tileCfg.bmin[0] || std::min({x0, x1, x2}) > tileCfg.bmax[0] ||
                    std::max({z0, z1, z2}) < tileCfg.bmin[2] || std::min({z0, z1, z2}) > tileCfg.bmax[2]) {
                    continue;
                }
                tileTris.push_back(i0);
                tileTris.push_back(i1);
                tileTris.push_back(i2);
                tileAreas.push_back(geom.triangleAreas[static_cast<size_t>(t)]);
            }
            if (tileTris.empty()) continue;

            RcHeightfieldPtr solid(rcAllocHeightfield());
            if (!solid || !rcCreateHeightfield(&ctx, *solid, tileCfg.width, tileCfg.height, tileCfg.bmin, tileCfg.bmax, tileCfg.cs, tileCfg.ch)) {
                continue;
            }

            const int nTileTris = static_cast<int>(tileAreas.size());
            std::vector<unsigned char> triAreas(static_cast<size_t>(nTileTris), RC_NULL_AREA);
            rcMarkWalkableTriangles(&ctx, tileCfg.walkableSlopeAngle, geom.vertices.data(), totalVerts, tileTris.data(), nTileTris, triAreas.data());
            for (int i = 0; i < nTileTris; ++i) {
                if (triAreas[static_cast<size_t>(i)] == RC_WALKABLE_AREA) {
                    const uint8_t sArea = tileAreas[static_cast<size_t>(i)];
                    triAreas[static_cast<size_t>(i)] =
                        (sArea == static_cast<uint8_t>(NavArea::Blocked)) ? RC_NULL_AREA : sArea;
                }
            }

            if (!rcRasterizeTriangles(&ctx, geom.vertices.data(), totalVerts, tileTris.data(), triAreas.data(), nTileTris, *solid, tileCfg.walkableClimb)) {
                continue;
            }

            rcFilterLowHangingWalkableObstacles(&ctx, tileCfg.walkableClimb, *solid);
            rcFilterLedgeSpans(&ctx, tileCfg.walkableHeight, tileCfg.walkableClimb, *solid);
            rcFilterWalkableLowHeightSpans(&ctx, tileCfg.walkableHeight, *solid);

            RcCompactHeightfieldPtr chf(rcAllocCompactHeightfield());
            if (!chf || !rcBuildCompactHeightfield(&ctx, tileCfg.walkableHeight, tileCfg.walkableClimb, *solid, *chf)) {
                continue;
            }
            solid.reset();

            if (!rcErodeWalkableArea(&ctx, tileCfg.walkableRadius, *chf)) continue;
            applyAreaVolumes(ctx, *chf, extras.areaVolumes);

            RcHeightfieldLayerSetPtr lset(rcAllocHeightfieldLayerSet());
            if (!lset || !rcBuildHeightfieldLayers(&ctx, *chf, tileCfg.borderSize, tileCfg.walkableHeight, *lset)) {
                continue;
            }

            bool addedLayer = false;
            for (int li = 0; li < lset->nlayers; ++li) {
                const rcHeightfieldLayer& layer = lset->layers[li];
                dtTileCacheLayerHeader header{};
                header.magic = DT_TILECACHE_MAGIC;
                header.version = DT_TILECACHE_VERSION;
                header.tx = tx;
                header.ty = ty;
                header.tlayer = li;
                rcVcopy(header.bmin, layer.bmin);
                rcVcopy(header.bmax, layer.bmax);
                header.width  = static_cast<unsigned char>(layer.width);
                header.height = static_cast<unsigned char>(layer.height);
                header.minx   = static_cast<unsigned char>(layer.minx);
                header.maxx   = static_cast<unsigned char>(layer.maxx);
                header.miny   = static_cast<unsigned char>(layer.miny);
                header.maxy   = static_cast<unsigned char>(layer.maxy);
                header.hmin   = static_cast<unsigned short>(layer.hmin);
                header.hmax   = static_cast<unsigned short>(layer.hmax);

                unsigned char* tileData = nullptr;
                int tileDataSize = 0;
                if (dtStatusFailed(dtBuildTileCacheLayer(&support->comp, &header, layer.heights, layer.areas, layer.cons, &tileData, &tileDataSize))) {
                    continue;
                }
                if (dtStatusFailed(tileCache->addTile(tileData, tileDataSize, DT_COMPRESSEDTILE_FREE_DATA, nullptr))) {
                    dtFree(tileData);
                    continue;
                }
                addedLayer = true;
            }

            if (addedLayer) {
                if (dtStatusSucceed(tileCache->buildNavMeshTilesAt(tx, ty, navMesh.get()))) {
                    ++builtTiles;
                }
            }
        }
    }

    const uint32_t totalPolys = countNavMeshPolys(navMesh.get());
    if (builtTiles == 0 || totalPolys == 0) return result;

    Core::NavMeshQueryPtr query(dtAllocNavMeshQuery());
    if (!query || dtStatusFailed(query->init(navMesh.get(), static_cast<int>(maxQueryNodes)))) {
        return result;
    }

    result.crowd = createCrowd(config, navMesh.get());
    result.tileCache = std::move(tileCache);
    result.tileCacheSupport = std::move(support);
    result.navMesh = std::move(navMesh);
    result.query = std::move(query);
    result.tileCount = builtTiles;
    result.polyCount = totalPolys;
    result.maxAgents = std::max(1u, config.maxAgents);
    result.boundsMin = geom.boundsMin;
    result.boundsMax = geom.boundsMax;
    return result;
}

NavBuildResult NavBuilder::initEmptyTiled(
    const Component::NavMesh& config,
    const glm::vec3& boundsMin,
    const glm::vec3& boundsMax,
    int& outTilesX,
    int& outTilesY,
    float& outTileWorldSize,
    uint32_t maxQueryNodes) {
    NavBuildResult result;
    const rcConfig baseCfg = makeBaseConfig(config);
    const int ts = std::max(8, static_cast<int>(config.tileSize > 0 ? config.tileSize : 32));
    int gw = 0, gh = 0;
    rcCalcGridSize(&boundsMin.x, &boundsMax.x, baseCfg.cs, &gw, &gh);
    outTilesX = std::max(1, (gw + ts - 1) / ts);
    outTilesY = std::max(1, (gh + ts - 1) / ts);
    outTileWorldSize = static_cast<float>(ts) * baseCfg.cs;

    const int tileBits = std::min(static_cast<int>(dtIlog2(dtNextPow2(static_cast<unsigned int>(std::max(1, outTilesX * outTilesY))))), 14);
    const int polyBits = 22 - tileBits;
    const int maxTiles = 1 << tileBits;
    const int maxPolysPerTile = 1 << polyBits;

    dtNavMeshParams navParams{};
    rcVcopy(navParams.orig, &boundsMin.x);
    navParams.tileWidth  = outTileWorldSize;
    navParams.tileHeight = outTileWorldSize;
    navParams.maxTiles   = maxTiles;
    navParams.maxPolys   = maxPolysPerTile;

    Core::NavMeshPtr navMesh(dtAllocNavMesh());
    if (!navMesh || dtStatusFailed(navMesh->init(&navParams))) {
        return result;
    }

    Core::NavMeshQueryPtr query(dtAllocNavMeshQuery());
    if (!query || dtStatusFailed(query->init(navMesh.get(), static_cast<int>(maxQueryNodes)))) {
        return result;
    }

    result.crowd = createCrowd(config, navMesh.get());
    result.navMesh = std::move(navMesh);
    result.query = std::move(query);
    result.tileCount = 0;
    result.polyCount = 0;
    result.maxAgents = std::max(1u, config.maxAgents);
    result.boundsMin = boundsMin;
    result.boundsMax = boundsMax;
    return result;
}

unsigned char* NavBuilder::buildSingleTileBlob(
    const Component::NavMesh& config,
    const NavExtractedGeometry& geom,
    const NavBuildExtras& extras,
    int tx,
    int ty,
    float tileWorldSize,
    int& outDataSize,
    uint32_t& outPolyCount) {
    outDataSize = 0;
    outPolyCount = 0;
    if (geom.empty()) return nullptr;

    Core::NavContext ctx(false);
    rcConfig tileCfg = makeBaseConfig(config);
    const int ts = std::max(8, static_cast<int>(config.tileSize > 0 ? config.tileSize : 32));
    tileCfg.tileSize   = ts;
    tileCfg.borderSize = tileCfg.walkableRadius + 3;
    tileCfg.width      = ts + tileCfg.borderSize * 2;
    tileCfg.height     = ts + tileCfg.borderSize * 2;

    tileCfg.bmin[0] = geom.boundsMin.x + static_cast<float>(tx) * tileWorldSize - tileCfg.borderSize * tileCfg.cs;
    tileCfg.bmin[1] = geom.boundsMin.y;
    tileCfg.bmin[2] = geom.boundsMin.z + static_cast<float>(ty) * tileWorldSize - tileCfg.borderSize * tileCfg.cs;
    tileCfg.bmax[0] = geom.boundsMin.x + static_cast<float>(tx + 1) * tileWorldSize + tileCfg.borderSize * tileCfg.cs;
    tileCfg.bmax[1] = geom.boundsMax.y;
    tileCfg.bmax[2] = geom.boundsMin.z + static_cast<float>(ty + 1) * tileWorldSize + tileCfg.borderSize * tileCfg.cs;

    const int totalVerts = static_cast<int>(geom.vertexCount());
    const int totalTris  = static_cast<int>(geom.triangleCount());

    std::vector<int> tileTris;
    std::vector<uint8_t> tileAreas;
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

        if (std::max({x0, x1, x2}) < tileCfg.bmin[0] || std::min({x0, x1, x2}) > tileCfg.bmax[0] ||
            std::max({z0, z1, z2}) < tileCfg.bmin[2] || std::min({z0, z1, z2}) > tileCfg.bmax[2]) {
            continue;
        }
        tileTris.push_back(i0);
        tileTris.push_back(i1);
        tileTris.push_back(i2);
        tileAreas.push_back(geom.triangleAreas[static_cast<size_t>(t)]);
    }
    if (tileTris.empty()) return nullptr;

    RcHeightfieldPtr solid(rcAllocHeightfield());
    if (!solid || !rcCreateHeightfield(&ctx, *solid, tileCfg.width, tileCfg.height, tileCfg.bmin, tileCfg.bmax, tileCfg.cs, tileCfg.ch)) {
        return nullptr;
    }

    const int nTileTris = static_cast<int>(tileAreas.size());
    std::vector<unsigned char> triAreas(static_cast<size_t>(nTileTris), RC_NULL_AREA);
    rcMarkWalkableTriangles(&ctx, tileCfg.walkableSlopeAngle, geom.vertices.data(), totalVerts, tileTris.data(), nTileTris, triAreas.data());
    for (int i = 0; i < nTileTris; ++i) {
        if (triAreas[static_cast<size_t>(i)] == RC_WALKABLE_AREA) {
            const uint8_t sArea = tileAreas[static_cast<size_t>(i)];
            triAreas[static_cast<size_t>(i)] =
                (sArea == static_cast<uint8_t>(NavArea::Blocked)) ? RC_NULL_AREA : sArea;
        }
    }

    if (!rcRasterizeTriangles(&ctx, geom.vertices.data(), totalVerts, tileTris.data(), triAreas.data(), nTileTris, *solid, tileCfg.walkableClimb)) {
        return nullptr;
    }

    rcFilterLowHangingWalkableObstacles(&ctx, tileCfg.walkableClimb, *solid);
    rcFilterLedgeSpans(&ctx, tileCfg.walkableHeight, tileCfg.walkableClimb, *solid);
    rcFilterWalkableLowHeightSpans(&ctx, tileCfg.walkableHeight, *solid);

    RcCompactHeightfieldPtr chf(rcAllocCompactHeightfield());
    if (!chf || !rcBuildCompactHeightfield(&ctx, tileCfg.walkableHeight, tileCfg.walkableClimb, *solid, *chf)) {
        return nullptr;
    }
    solid.reset();

    if (!rcErodeWalkableArea(&ctx, tileCfg.walkableRadius, *chf)) return nullptr;
    applyAreaVolumes(ctx, *chf, extras.areaVolumes);

    if (!rcBuildDistanceField(&ctx, *chf)) return nullptr;
    if (!rcBuildRegions(&ctx, *chf, tileCfg.borderSize, tileCfg.minRegionArea, tileCfg.mergeRegionArea)) return nullptr;

    RcContourSetPtr cset(rcAllocContourSet());
    if (!cset || !rcBuildContours(&ctx, *chf, tileCfg.maxSimplificationError, tileCfg.maxEdgeLen, *cset) || cset->nconts == 0) {
        return nullptr;
    }

    RcPolyMeshPtr pmesh(rcAllocPolyMesh());
    if (!pmesh || !rcBuildPolyMesh(&ctx, *cset, tileCfg.maxVertsPerPoly, *pmesh) || pmesh->npolys == 0) {
        return nullptr;
    }

    RcPolyMeshDetailPtr dmesh(rcAllocPolyMeshDetail());
    if (!dmesh || !rcBuildPolyMeshDetail(&ctx, *pmesh, *chf, tileCfg.detailSampleDist, tileCfg.detailSampleMaxError, *dmesh)) {
        return nullptr;
    }

    for (int i = 0; i < pmesh->npolys; ++i) {
        pmesh->flags[i] = areaToPolyFlag(pmesh->areas[i]);
    }

    PackedOffMeshLinks offMesh;
    offMesh.pack(extras.offMeshLinks);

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
    params.walkableHeight = config.agentHeight;
    params.walkableRadius = config.agentRadius;
    params.walkableClimb  = config.maxClimb;
    params.tileX = tx;
    params.tileY = ty;
    params.tileLayer = 0;
    rcVcopy(params.bmin, pmesh->bmin);
    rcVcopy(params.bmax, pmesh->bmax);
    params.cs = tileCfg.cs;
    params.ch = tileCfg.ch;
    params.buildBvTree = true;
    offMesh.attachTo(params);

    unsigned char* navData = nullptr;
    int navDataSize = 0;
    if (!dtCreateNavMeshData(&params, &navData, &navDataSize)) {
        return nullptr;
    }

    outDataSize = navDataSize;
    outPolyCount = static_cast<uint32_t>(pmesh->npolys);
    return navData;
}

uint64_t NavBuilder::computeConfigHash(
    const Component::NavMesh& config,
    const NavExtractedGeometry& geom,
    const NavBuildExtras& extras) noexcept {
    // FNV-1a 64-bit hash over config + geometry summary + extras count
    uint64_t h = 14695981039346656037ull;
    auto mixBytes = [&](const void* data, size_t len) {
        const auto* p = static_cast<const uint8_t*>(data);
        for (size_t i = 0; i < len; ++i) {
            h ^= p[i];
            h *= 1099511628211ull;
        }
    };
    auto mixVal = [&](const auto& v) { mixBytes(&v, sizeof(v)); };

    mixVal(config.agentRadius);
    mixVal(config.agentHeight);
    mixVal(config.maxSlopeDegrees);
    mixVal(config.maxClimb);
    mixVal(config.cellSize);
    mixVal(config.cellHeight);
    mixVal(config.tileSize);
    mixVal(config.maxAgents);

    const size_t vc = geom.vertexCount();
    const size_t tc = geom.triangleCount();
    mixVal(vc);
    mixVal(tc);
    mixVal(geom.boundsMin);
    mixVal(geom.boundsMax);

    const size_t volCount  = extras.areaVolumes.size();
    const size_t linkCount = extras.offMeshLinks.size();
    mixVal(volCount);
    mixVal(linkCount);
    return h;
}

namespace {

constexpr uint32_t kLuNavMagic   = 0x56414E4Cu; // 'LNAV'
constexpr uint32_t kLuNavVersion = 1u;

struct LuNavBinaryHeader {
    uint32_t magic{kLuNavMagic};
    uint32_t version{kLuNavVersion};
    uint64_t configHash{0};
    dtNavMeshParams navParams{};
    uint32_t tileCount{0};
    glm::vec3 boundsMin{0.0f};
    glm::vec3 boundsMax{0.0f};
};

} // namespace

bool NavBuilder::saveBinary(
    const std::string& path,
    const Component::NavMeshRuntime& runtime,
    uint64_t configHash) {
    if (path.empty() || !runtime.valid()) return false;

    const std::filesystem::path fsPath(path);
    if (fsPath.has_parent_path()) {
        std::error_code ec;
        std::filesystem::create_directories(fsPath.parent_path(), ec);
    }

    std::ofstream out(fsPath, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) return false;

    const dtNavMesh* mesh = runtime.navMesh.get();
    uint32_t activeTiles = 0;
    for (int i = 0; i < mesh->getMaxTiles(); ++i) {
        const dtMeshTile* tile = mesh->getTile(i);
        if (tile && tile->header && tile->dataSize > 0) {
            ++activeTiles;
        }
    }

    LuNavBinaryHeader header{};
    header.configHash = configHash;
    header.navParams  = *mesh->getParams();
    header.tileCount  = activeTiles;
    header.boundsMin  = runtime.boundsMin;
    header.boundsMax  = runtime.boundsMax;

    out.write(reinterpret_cast<const char*>(&header), sizeof(header));

    for (int i = 0; i < mesh->getMaxTiles(); ++i) {
        const dtMeshTile* tile = mesh->getTile(i);
        if (!tile || !tile->header || tile->dataSize <= 0) continue;
        const uint32_t sz = static_cast<uint32_t>(tile->dataSize);
        out.write(reinterpret_cast<const char*>(&sz), sizeof(sz));
        out.write(reinterpret_cast<const char*>(tile->data), sz);
    }

    return out.good();
}

NavBuildResult NavBuilder::loadBinary(
    const std::string& path,
    const Component::NavMesh& config,
    uint64_t expectedConfigHash,
    uint32_t maxQueryNodes) {
    NavBuildResult result;
    if (path.empty()) return result;

    std::ifstream in(path, std::ios::binary);
    if (!in.is_open()) return result;

    LuNavBinaryHeader header{};
    in.read(reinterpret_cast<char*>(&header), sizeof(header));
    if (!in.good() || header.magic != kLuNavMagic || header.version != kLuNavVersion) {
        return result;
    }
    if (expectedConfigHash != 0 && header.configHash != expectedConfigHash) {
        return result;
    }

    Core::NavMeshPtr navMesh(dtAllocNavMesh());
    if (!navMesh || dtStatusFailed(navMesh->init(&header.navParams))) {
        return result;
    }

    uint32_t loadedTiles = 0;
    for (uint32_t i = 0; i < header.tileCount; ++i) {
        uint32_t sz = 0;
        in.read(reinterpret_cast<char*>(&sz), sizeof(sz));
        if (!in.good() || sz == 0) return NavBuildResult{};

        unsigned char* data = static_cast<unsigned char*>(dtAlloc(sz, DT_ALLOC_PERM));
        if (!data) return NavBuildResult{};
        in.read(reinterpret_cast<char*>(data), sz);
        if (!in.good()) {
            dtFree(data);
            return NavBuildResult{};
        }

        if (dtStatusFailed(navMesh->addTile(data, static_cast<int>(sz), DT_TILE_FREE_DATA, 0, nullptr))) {
            dtFree(data);
            return NavBuildResult{};
        }
        ++loadedTiles;
    }

    const uint32_t totalPolys = countNavMeshPolys(navMesh.get());
    if (loadedTiles == 0 || totalPolys == 0) return result;

    Core::NavMeshQueryPtr query(dtAllocNavMeshQuery());
    if (!query || dtStatusFailed(query->init(navMesh.get(), static_cast<int>(maxQueryNodes)))) {
        return result;
    }

    result.crowd = createCrowd(config, navMesh.get());
    result.navMesh = std::move(navMesh);
    result.query = std::move(query);
    result.tileCount = loadedTiles;
    result.polyCount = totalPolys;
    result.maxAgents = std::max(1u, config.maxAgents);
    result.boundsMin = header.boundsMin;
    result.boundsMax = header.boundsMax;
    return result;
}

} // namespace Lu::Navigation
