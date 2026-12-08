#pragma once

#include "Global.hpp"
#include "Vertex.hpp"

#include <cfloat>
#include <cstdint>
#include <memory>
#include <vector>

namespace Lu {
namespace Core {

// Immutable CPU-side triangle soup retained opt-in for Recast/Detour NavMesh baking.
// Stores only positions + indices (12 bytes/vertex) and is shared via std::shared_ptr
// so ECS copies are O(1) and background baking threads can read snapshots lock-free.
struct NavSourceMesh {
    std::vector<glm::vec3> positions;
    std::vector<uint32_t> indices;
    glm::vec3 boundsMin{0.0f};
    glm::vec3 boundsMax{0.0f};

    bool empty() const noexcept {
        return positions.empty() || indices.size() < 3;
    }

    void recomputeBounds() noexcept {
        if (positions.empty()) {
            boundsMin = glm::vec3(0.0f);
            boundsMax = glm::vec3(0.0f);
            return;
        }
        glm::vec3 mn(FLT_MAX);
        glm::vec3 mx(-FLT_MAX);
        for (const auto& p : positions) {
            mn = glm::min(mn, p);
            mx = glm::max(mx, p);
        }
        boundsMin = mn;
        boundsMax = mx;
    }

    static std::shared_ptr<const NavSourceMesh> fromVertices(
        const std::vector<Vertex::Mesh>& vertices,
        const std::vector<uint32_t>& indices) {
        auto mesh = std::make_shared<NavSourceMesh>();
        mesh->positions.reserve(vertices.size());
        for (const auto& v : vertices) {
            mesh->positions.push_back(v.position);
        }
        mesh->indices = indices;
        mesh->recomputeBounds();
        return mesh;
    }

    static std::shared_ptr<const NavSourceMesh> fromPositions(
        std::vector<glm::vec3> positions,
        std::vector<uint32_t> indices) {
        auto mesh = std::make_shared<NavSourceMesh>();
        mesh->positions = std::move(positions);
        mesh->indices = std::move(indices);
        mesh->recomputeBounds();
        return mesh;
    }
};

} // namespace Core

namespace Component {

// Attached to geometry entities when registered with keepForNav = true, or via
// App::registerNavGeometry / App::registerNavShape for invisible nav-only colliders.
struct CpuMeshGeometry {
    std::shared_ptr<const Core::NavSourceMesh> data;
    // LuEngine 3D meshes (Shape::*, Assimp loadModel) use VK_FRONT_FACE_CLOCKWISE.
    // Set to false only when supplying raw CCW triangle indices directly.
    bool isClockwise{true};
};

} // namespace Component
} // namespace Lu
