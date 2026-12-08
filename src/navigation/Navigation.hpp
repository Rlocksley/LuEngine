#pragma once

#include "Global.hpp"

#include <Recast.h>
#include <DetourNavMesh.h>
#include <DetourNavMeshQuery.h>
#include <DetourCrowd.h>
#include <DetourTileCache.h>

#include <cstdint>
#include <memory>

namespace Lu::Core {

// Custom rcContext routing Recast warnings/errors through LuEngine logging.
class NavContext final : public rcContext {
public:
    explicit NavContext(bool enableLog = true) : rcContext(enableLog) {}

protected:
    void doLog(const rcLogCategory category, const char* msg, const int len) override;
};

struct DetourNavMeshDeleter {
    void operator()(dtNavMesh* ptr) const noexcept {
        if (ptr) dtFreeNavMesh(ptr);
    }
};

struct DetourNavMeshQueryDeleter {
    void operator()(dtNavMeshQuery* ptr) const noexcept {
        if (ptr) dtFreeNavMeshQuery(ptr);
    }
};

struct DetourCrowdDeleter {
    void operator()(dtCrowd* ptr) const noexcept {
        if (ptr) dtFreeCrowd(ptr);
    }
};

struct DetourTileCacheDeleter {
    void operator()(dtTileCache* ptr) const noexcept {
        if (ptr) dtFreeTileCache(ptr);
    }
};

using NavMeshPtr      = std::unique_ptr<dtNavMesh, DetourNavMeshDeleter>;
using NavMeshQueryPtr = std::unique_ptr<dtNavMeshQuery, DetourNavMeshQueryDeleter>;
using CrowdPtr        = std::unique_ptr<dtCrowd, DetourCrowdDeleter>;
using TileCachePtr    = std::unique_ptr<dtTileCache, DetourTileCacheDeleter>;

// Verifies Recast/Detour allocators link and initialize cleanly.
bool verifyRecastDetourLinkage() noexcept;

} // namespace Lu::Core
