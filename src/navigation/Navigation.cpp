#include "Navigation.hpp"

#include <iostream>
#include <string_view>

namespace Lu::Core {

void NavContext::doLog(const rcLogCategory category, const char* msg, const int len) {
    if (!msg || len <= 0) return;
    const std::string_view text(msg, static_cast<size_t>(len));
    switch (category) {
    case RC_LOG_ERROR:
        std::cerr << "[Lu::Navigation][Error] " << text << '\n';
        break;
    case RC_LOG_WARNING:
        std::cerr << "[Lu::Navigation][Warn] " << text << '\n';
        break;
    case RC_LOG_PROGRESS:
    default:
        break;
    }
}

bool verifyRecastDetourLinkage() noexcept {
    NavContext ctx(false);
    NavMeshPtr mesh(dtAllocNavMesh());
    NavMeshQueryPtr query(dtAllocNavMeshQuery());
    CrowdPtr crowd(dtAllocCrowd());
    TileCachePtr tileCache(dtAllocTileCache());
    return mesh != nullptr && query != nullptr && crowd != nullptr && tileCache != nullptr;
}

} // namespace Lu::Core
