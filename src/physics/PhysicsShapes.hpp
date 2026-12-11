#pragma once

#include "Global.hpp"
#include "flecs.h"
#include "Physics.hpp"
#include "../core/component/CpuMeshGeometry.hpp"

#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/CylinderShape.h>
#include <Jolt/Physics/Collision/Shape/ConvexHullShape.h>
#include <Jolt/Physics/Collision/Shape/MeshShape.h>
#include <Jolt/Physics/Collision/Shape/StaticCompoundShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>
#include <Jolt/Physics/Collision/Shape/OffsetCenterOfMassShape.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <unordered_map>
#include <vector>

namespace Lu::Component {

enum class ShapeKind : uint8_t {
    Box,
    Sphere,
    Capsule,
    Cylinder,
    ConvexHull,
    TriangleMesh,
    Compound
};

// Sub-shape entry for ShapeKind::Compound.
struct PhysicsSubShape {
    ShapeKind shape{ShapeKind::Box};
    glm::vec3 halfExtents{0.5f};      // Box: xyz | Sphere: x = radius | Capsule/Cylinder: x = radius, y = half height
    glm::vec3 localOffset{0.0f};
    glm::quat localRotation{1.0f, 0.0f, 0.0f, 0.0f};
    flecs::entity_t meshAsset{0};     // Optional CpuMeshGeometry entity for ConvexHull
    glm::vec3 meshScale{1.0f};
    std::vector<glm::vec3> convexPoints;
};

} // namespace Lu::Component

namespace Lu::Core {

// Deduplicates immutable JPH::ShapeRefC instances across entities in a world.
class PhysicsShapeCache {
public:
    struct PrimitiveKey {
        Component::ShapeKind kind{Component::ShapeKind::Box};
        int32_t hx{0}, hy{0}, hz{0};
        int32_t ox{0}, oy{0}, oz{0};
        int32_t rx{0}, ry{0}, rz{0}, rw{10000};
        int32_t cx{0}, cy{0}, cz{0};
        flecs::entity_t meshAsset{0};
        int32_t sx{10000}, sy{10000}, sz{10000};

        bool operator==(const PrimitiveKey& o) const = default;
    };

    struct KeyHash {
        size_t operator()(const PrimitiveKey& k) const noexcept {
            uint64_t h = 14695981039346656037ull;
            auto mix = [&](uint64_t v) {
                h ^= v;
                h *= 1099511628211ull;
            };
            mix(static_cast<uint64_t>(k.kind));
            mix(static_cast<uint32_t>(k.hx)); mix(static_cast<uint32_t>(k.hy)); mix(static_cast<uint32_t>(k.hz));
            mix(static_cast<uint32_t>(k.ox)); mix(static_cast<uint32_t>(k.oy)); mix(static_cast<uint32_t>(k.oz));
            mix(static_cast<uint32_t>(k.rx)); mix(static_cast<uint32_t>(k.ry)); mix(static_cast<uint32_t>(k.rz)); mix(static_cast<uint32_t>(k.rw));
            mix(static_cast<uint32_t>(k.cx)); mix(static_cast<uint32_t>(k.cy)); mix(static_cast<uint32_t>(k.cz));
            mix(static_cast<uint64_t>(k.meshAsset));
            mix(static_cast<uint32_t>(k.sx)); mix(static_cast<uint32_t>(k.sy)); mix(static_cast<uint32_t>(k.sz));
            return static_cast<size_t>(h);
        }
    };

    static int32_t quantize(float v) noexcept {
        return static_cast<int32_t>(std::lround(v * 10000.0f));
    }

    static PrimitiveKey makeKey(Component::ShapeKind kind,
                                const glm::vec3& halfExtents,
                                const glm::vec3& localOffset,
                                const glm::quat& localRotation,
                                const glm::vec3& comOffset,
                                flecs::entity_t meshAsset = 0,
                                const glm::vec3& meshScale = glm::vec3(1.0f)) {
        glm::quat q = glm::normalize(localRotation);
        if (q.w < 0.0f) q = -q; // canonical hemisphere so q and -q share cache entry
        return PrimitiveKey{
            kind,
            quantize(halfExtents.x), quantize(halfExtents.y), quantize(halfExtents.z),
            quantize(localOffset.x), quantize(localOffset.y), quantize(localOffset.z),
            quantize(q.x), quantize(q.y), quantize(q.z), quantize(q.w),
            quantize(comOffset.x), quantize(comOffset.y), quantize(comOffset.z),
            meshAsset,
            quantize(meshScale.x), quantize(meshScale.y), quantize(meshScale.z)
        };
    }

    ::JPH::ShapeRefC find(const PrimitiveKey& key) {
        auto it = cache_.find(key);
        if (it != cache_.end()) {
            ++hits_;
            return it->second;
        }
        ++misses_;
        return nullptr;
    }

    void insert(const PrimitiveKey& key, ::JPH::ShapeRefC shape) {
        if (shape) cache_[key] = std::move(shape);
    }

    void clear() {
        cache_.clear();
        hits_ = 0;
        misses_ = 0;
    }

    size_t entryCount() const { return cache_.size(); }
    uint64_t cacheHits() const { return hits_; }
    uint64_t cacheMisses() const { return misses_; }

private:
    std::unordered_map<PrimitiveKey, ::JPH::ShapeRefC, KeyHash> cache_;
    uint64_t hits_{0};
    uint64_t misses_{0};
};

namespace ShapeDetail {

inline bool isNonZeroVec(const glm::vec3& v) {
    return glm::dot(v, v) > 1e-10f;
}

inline bool isNonIdentityQuat(const glm::quat& q) {
    const glm::quat n = glm::normalize(q);
    return std::abs(std::abs(n.w) - 1.0f) > 1e-5f;
}

inline ::JPH::ShapeRefC wrapDecorators(::JPH::ShapeRefC base,
                                       const glm::vec3& localOffset,
                                       const glm::quat& localRotation,
                                       const glm::vec3& comOffset) {
    if (!base) return nullptr;
    ::JPH::ShapeRefC current = base;

    if (isNonZeroVec(localOffset) || isNonIdentityQuat(localRotation)) {
        ::JPH::RotatedTranslatedShapeSettings rt(
            toJoltVec3(localOffset), toJoltQuat(glm::normalize(localRotation)), current);
        auto res = rt.Create();
        if (!res.HasError()) current = res.Get();
    }

    if (isNonZeroVec(comOffset)) {
        ::JPH::OffsetCenterOfMassShapeSettings com(toJoltVec3(comOffset), current);
        auto res = com.Create();
        if (!res.HasError()) current = res.Get();
    }

    return current;
}

inline ::JPH::ShapeRefC buildConvexHullFromPoints(const std::vector<glm::vec3>& pts, const glm::vec3& scale) {
    if (pts.size() < 4) return nullptr;
    ::JPH::Array<::JPH::Vec3> joltPts;
    joltPts.reserve(pts.size());
    for (const auto& p : pts) {
        joltPts.push_back(toJoltVec3(p * scale));
    }
    ::JPH::ConvexHullShapeSettings settings(joltPts);
    auto res = settings.Create();
    return res.HasError() ? nullptr : res.Get();
}

inline ::JPH::ShapeRefC buildTriangleMeshFromCpuGeo(const Component::CpuMeshGeometry& geo, const glm::vec3& scale) {
    if (!geo.data || geo.data->empty()) return nullptr;
    const auto& src = *geo.data;
    const float detSign = scale.x * scale.y * scale.z;
    // Jolt MeshShape expects CCW front-facing triangles; LuEngine meshes are CW by default.
    const bool flipWinding = (geo.isClockwise && detSign >= 0.0f) || (!geo.isClockwise && detSign < 0.0f);

    ::JPH::VertexList vertices;
    vertices.reserve(src.positions.size());
    for (const auto& p : src.positions) {
        const glm::vec3 sp = p * scale;
        vertices.push_back(::JPH::Float3(sp.x, sp.y, sp.z));
    }

    ::JPH::IndexedTriangleList triangles;
    triangles.reserve(src.indices.size() / 3);
    for (size_t i = 0; i + 2 < src.indices.size(); i += 3) {
        const uint32_t i0 = src.indices[i];
        const uint32_t i1 = src.indices[i + 1];
        const uint32_t i2 = src.indices[i + 2];
        if (flipWinding) triangles.push_back(::JPH::IndexedTriangle(i0, i2, i1));
        else             triangles.push_back(::JPH::IndexedTriangle(i0, i1, i2));
    }
    if (triangles.empty()) return nullptr;

    ::JPH::MeshShapeSettings settings(std::move(vertices), std::move(triangles));
    auto res = settings.Create();
    return res.HasError() ? nullptr : res.Get();
}

inline ::JPH::ShapeRefC buildBaseShape(flecs::world world,
                                       Component::ShapeKind kind,
                                       const glm::vec3& halfExtents,
                                       flecs::entity_t meshAsset,
                                       const glm::vec3& meshScale,
                                       const std::vector<glm::vec3>& convexPoints) {
    switch (kind) {
    case Component::ShapeKind::Box: {
        const glm::vec3 he = glm::max(halfExtents, glm::vec3(0.01f));
        const float convexRadius = std::min({0.05f, he.x * 0.5f, he.y * 0.5f, he.z * 0.5f});
        return new ::JPH::BoxShape(toJoltVec3(he), convexRadius);
    }
    case Component::ShapeKind::Sphere:
        return new ::JPH::SphereShape(std::max(halfExtents.x, 0.01f));
    case Component::ShapeKind::Capsule:
        return new ::JPH::CapsuleShape(std::max(halfExtents.y, 0.01f), std::max(halfExtents.x, 0.01f));
    case Component::ShapeKind::Cylinder: {
        const float r = std::max(halfExtents.x, 0.01f);
        const float hh = std::max(halfExtents.y, 0.01f);
        const float convexRadius = std::min({0.05f, r * 0.5f, hh * 0.5f});
        return new ::JPH::CylinderShape(hh, r, convexRadius);
    }
    case Component::ShapeKind::ConvexHull: {
        if (!convexPoints.empty()) {
            return buildConvexHullFromPoints(convexPoints, meshScale);
        }
        if (meshAsset != 0) {
            flecs::entity asset(world, meshAsset);
            if (const auto* geo = asset.is_alive() ? asset.try_get<Component::CpuMeshGeometry>() : nullptr) {
                if (geo->data) return buildConvexHullFromPoints(geo->data->positions, meshScale);
            }
        }
        return nullptr;
    }
    case Component::ShapeKind::TriangleMesh: {
        if (meshAsset != 0) {
            flecs::entity asset(world, meshAsset);
            if (const auto* geo = asset.is_alive() ? asset.try_get<Component::CpuMeshGeometry>() : nullptr) {
                return buildTriangleMeshFromCpuGeo(*geo, meshScale);
            }
        }
        return nullptr;
    }
    case Component::ShapeKind::Compound:
        return nullptr;
    }
    return nullptr;
}

} // namespace ShapeDetail

// Builds (or retrieves from PhysicsShapeCache) a complete Jolt shape including
// localOffset, localRotation, and centerOfMassOffset.
inline ::JPH::ShapeRefC buildOrGetShape(
    flecs::world world,
    PhysicsShapeCache& cache,
    Component::ShapeKind kind,
    const glm::vec3& halfExtents,
    const glm::vec3& localOffset = glm::vec3(0.0f),
    const glm::quat& localRotation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f),
    const glm::vec3& comOffset = glm::vec3(0.0f),
    flecs::entity_t meshAsset = 0,
    const glm::vec3& meshScale = glm::vec3(1.0f),
    const std::vector<glm::vec3>& convexPoints = {},
    const std::vector<Component::PhysicsSubShape>& subShapes = {}) {

    // Compound shapes are built from their sub-shape array (not keyed by primitive key)
    if (kind == Component::ShapeKind::Compound) {
        if (subShapes.empty()) return nullptr;
        ::JPH::StaticCompoundShapeSettings compound;
        for (const auto& sub : subShapes) {
            ::JPH::ShapeRefC subShape = ShapeDetail::buildBaseShape(
                world, sub.shape, sub.halfExtents, sub.meshAsset, sub.meshScale, sub.convexPoints);
            if (!subShape) continue;
            compound.AddShape(
                toJoltVec3(sub.localOffset),
                toJoltQuat(glm::normalize(sub.localRotation)),
                subShape.GetPtr());
        }
        auto res = compound.Create();
        if (res.HasError()) return nullptr;
        return ShapeDetail::wrapDecorators(res.Get(), localOffset, localRotation, comOffset);
    }

    // Inline convex point clouds are not cached by PrimitiveKey (could differ with same meshAsset=0)
    const bool cacheable = (kind != Component::ShapeKind::ConvexHull || convexPoints.empty());
    if (cacheable) {
        const auto key = PhysicsShapeCache::makeKey(
            kind, halfExtents, localOffset, localRotation, comOffset, meshAsset, meshScale);
        if (::JPH::ShapeRefC hit = cache.find(key)) {
            return hit;
        }
        ::JPH::ShapeRefC base = ShapeDetail::buildBaseShape(
            world, kind, halfExtents, meshAsset, meshScale, convexPoints);
        ::JPH::ShapeRefC finalShape = ShapeDetail::wrapDecorators(base, localOffset, localRotation, comOffset);
        if (finalShape) cache.insert(key, finalShape);
        return finalShape;
    }

    ::JPH::ShapeRefC base = ShapeDetail::buildBaseShape(
        world, kind, halfExtents, meshAsset, meshScale, convexPoints);
    return ShapeDetail::wrapDecorators(base, localOffset, localRotation, comOffset);
}

} // namespace Lu::Core
