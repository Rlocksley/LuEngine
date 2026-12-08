#include "NavPathfinder.hpp"

#include <DetourCommon.h>

#include <algorithm>
#include <cmath>

namespace Lu::Navigation {

dtQueryFilter NavPathfinder::buildFilter(const Component::NavQueryFilter* filter) {
    dtQueryFilter dtFilter;
    if (!filter) {
        dtFilter.setIncludeFlags(0xFFFF);
        dtFilter.setExcludeFlags(0);
        return dtFilter;
    }
    dtFilter.setIncludeFlags(filter->includeFlags);
    dtFilter.setExcludeFlags(filter->excludeFlags);
    for (size_t i = 0; i < filter->areaCosts.size(); ++i) {
        dtFilter.setAreaCost(static_cast<int>(i), std::max(filter->areaCosts[i], 0.01f));
    }
    return dtFilter;
}

NavPathResult NavPathfinder::findStraightPath(
    const Component::NavMeshRuntime& runtime,
    const glm::vec3& start,
    const glm::vec3& end,
    const Component::NavQueryFilter* filter) {
    NavPathResult result;
    if (!runtime.valid()) return result;

    const dtQueryFilter dtFilter = buildFilter(filter);
    const float halfExtents[3] = {2.5f, 5.0f, 2.5f};

    dtPolyRef startRef = 0;
    dtPolyRef endRef = 0;
    float nearestStart[3]{};
    float nearestEnd[3]{};

    if (dtStatusFailed(runtime.query->findNearestPoly(&start.x, halfExtents, &dtFilter, &startRef, nearestStart)) || !startRef) {
        return result;
    }
    if (dtStatusFailed(runtime.query->findNearestPoly(&end.x, halfExtents, &dtFilter, &endRef, nearestEnd)) || !endRef) {
        return result;
    }

    constexpr int kMaxPolys = 512;
    dtPolyRef polys[kMaxPolys]{};
    int polyCount = 0;
    const dtStatus pathStatus = runtime.query->findPath(
        startRef, endRef, nearestStart, nearestEnd, &dtFilter, polys, &polyCount, kMaxPolys);
    if (dtStatusFailed(pathStatus) || polyCount <= 0) {
        return result;
    }

    float targetPos[3] = {nearestEnd[0], nearestEnd[1], nearestEnd[2]};
    result.partial = (polys[polyCount - 1] != endRef) || ((pathStatus & DT_PARTIAL_RESULT) != 0);
    if (result.partial) {
        runtime.query->closestPointOnPoly(polys[polyCount - 1], nearestEnd, targetPos, nullptr);
    }

    constexpr int kMaxStraight = 512;
    float straightPath[kMaxStraight * 3]{};
    unsigned char straightFlags[kMaxStraight]{};
    dtPolyRef straightPolys[kMaxStraight]{};
    int straightCount = 0;

    const dtStatus straightStatus = runtime.query->findStraightPath(
        nearestStart, targetPos, polys, polyCount,
        straightPath, straightFlags, straightPolys, &straightCount,
        kMaxStraight, DT_STRAIGHTPATH_AREA_CROSSINGS);
    if (dtStatusFailed(straightStatus) || straightCount <= 0) {
        return result;
    }

    result.corners.reserve(static_cast<size_t>(straightCount));
    for (int i = 0; i < straightCount; ++i) {
        const glm::vec3 pt(
            straightPath[i * 3 + 0],
            straightPath[i * 3 + 1],
            straightPath[i * 3 + 2]);
        // Skip initial corner if it is virtually identical to start (keep at least 1 corner)
        if (i == 0 && straightCount > 1) {
            const glm::vec2 d(pt.x - start.x, pt.z - start.z);
            if (glm::length(d) < 0.05f) continue;
        }
        result.corners.push_back(pt);
    }

    if (result.corners.empty()) {
        result.corners.emplace_back(targetPos[0], targetPos[1], targetPos[2]);
    }
    result.snappedEnd = glm::vec3(targetPos[0], targetPos[1], targetPos[2]);
    result.found = true;
    return result;
}

bool NavPathfinder::sampleHeight(
    const Component::NavMeshRuntime& runtime,
    const glm::vec3& pos,
    float& outY,
    const Component::NavQueryFilter* filter) {
    if (!runtime.valid()) return false;

    const dtQueryFilter dtFilter = buildFilter(filter);
    const float halfExtents[3] = {1.5f, 4.0f, 1.5f};

    dtPolyRef ref = 0;
    float nearest[3]{};
    if (dtStatusFailed(runtime.query->findNearestPoly(&pos.x, halfExtents, &dtFilter, &ref, nearest)) || !ref) {
        return false;
    }

    float h = nearest[1];
    if (dtStatusSucceed(runtime.query->getPolyHeight(ref, &pos.x, &h))) {
        outY = h;
        return true;
    }
    outY = nearest[1];
    return true;
}

} // namespace Lu::Navigation
