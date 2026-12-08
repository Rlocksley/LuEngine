#pragma once

#include "Global.hpp"
#include "NavComponents.hpp"

#include <DetourNavMeshQuery.h>

#include <vector>

namespace Lu::Navigation {

struct NavPathResult {
    bool found{false};
    bool partial{false};
    std::vector<glm::vec3> corners;
    glm::vec3 snappedEnd{0.0f};
};

class NavPathfinder {
public:
    // Builds a Detour query filter from an optional Lu::Component::NavQueryFilter.
    static dtQueryFilter buildFilter(const Component::NavQueryFilter* filter);

    // Computes a funneled straight path from `start` to `end` on `runtime`.
    static NavPathResult findStraightPath(
        const Component::NavMeshRuntime& runtime,
        const glm::vec3& start,
        const glm::vec3& end,
        const Component::NavQueryFilter* filter = nullptr);

    // Samples the exact NavMesh surface Y height at XZ position `pos`.
    static bool sampleHeight(
        const Component::NavMeshRuntime& runtime,
        const glm::vec3& pos,
        float& outY,
        const Component::NavQueryFilter* filter = nullptr);
};

} // namespace Lu::Navigation
