#pragma once

#include "Global.hpp"
#include "flecs.h"
#include "PhysicsLayers.hpp"
#include "Physics.hpp"

#include <Jolt/Physics/Collision/Shape/HeightFieldShape.h>
#include <Jolt/Physics/Collision/PhysicsMaterialSimple.h>
#include <Jolt/Geometry/AABox.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <string>
#include <unordered_map>
#include <vector>

namespace Lu::Component {

// Policy for bodies/sensors overhanging the outer border of a finite terrain grid.
enum class WorldBoundaryPolicy : uint8_t {
    RequireAllChunks,          // Missing chunk outside grid keeps body frozen (infinite streaming worlds)
    IgnoreOutsideWorldBounds,  // Cells outside registered grid do not block thawing (finite maps)
};

// World-scoped streaming configuration (also mirrored by legacy GetStreamingConfig()).
struct PhysicsStreamingConfig {
    float chunkWorldSize{128.f};
    glm::vec2 gridOriginXZ{0.0f, 0.0f};
    float activateRadius{192.f};      // chunk distance <= this => activate
    float deactivateRadius{256.f};    // chunk distance >  this => deactivate (hysteresis!)
    float updateInterval{0.1f};       // seconds (0 = evaluate every frame)
    float freezeAboveTerrain{500.f};  // AABB height above highest chunk sample
    float freezeBelowTerrain{100.f};  // AABB depth below lowest chunk sample
    float seamPadding{0.05f};         // Outward XZ padding so edge/corner bodies never miss border ownership
    uint32_t maxChunkActivationsPerFrame{8};
    uint32_t maxChunkDeactivationsPerFrame{8};
    WorldBoundaryPolicy boundaryPolicy{WorldBoundaryPolicy::IgnoreOutsideWorldBounds};
};
inline PhysicsStreamingConfig& GetStreamingConfig() { static PhysicsStreamingConfig c; return c; }

// Per-cell terrain physics material definition (e.g. Grass, Mud, Ice, Rock).
struct TerrainMaterialDef {
    std::string name{"Default"};
    uint32_t    surfaceId{0};
    float       friction{0.6f};
    float       restitution{0.0f};
};

// Heightfield terrain chunk. Layout remains compatible with NavGeometryExtractor::appendTerrainChunk.
struct TerrainChunk {
    static constexpr float kHoleValue = ::JPH::HeightFieldShapeConstants::cNoCollisionValue;

    glm::ivec2   coord{0};
    glm::vec3    origin{0.f};         // world position of sample (0,0)
    uint32_t     sampleCount{0};      // samples per axis, heights.size() == sampleCount^2
    float        cellSize{1.f};
    float        heightScale{1.f};
    PhysicsLayer layer{PhysicsLayer::kInvalid}; // invalid => registry defaultStaticLayer()
    std::vector<float> heights;       // row-major [z * sampleCount + x]; kHoleValue = collision hole

    // Phase 4.1 extended heightfield settings
    uint32_t blockSize{2};            // Jolt block size: (sampleCount - 1) must be divisible by blockSize
    uint32_t bitsPerSample{8};        // 1..16
    float    activeEdgeCosThresholdAngle{0.996195f}; // cos(5 deg) -> prevents seam/internal edge snags
    std::vector<uint8_t>            materialIndices; // Optional (sampleCount-1)^2 per-cell material indices
    std::vector<TerrainMaterialDef> materials;       // Optional material palette indexed by materialIndices

    float worldSize() const { return (sampleCount > 1) ? static_cast<float>(sampleCount - 1) * cellSize : 0.0f; }

    bool isValidForJolt() const {
        if (sampleCount < 2 || blockSize < 2) return false;
        if (heights.size() != static_cast<size_t>(sampleCount) * sampleCount) return false;
        if (((sampleCount - 1) % blockSize) != 0) return false;
        return true;
    }

    // Validates that adjacent chunks share identical border heights along their shared seam.
    bool validateSeamWith(const TerrainChunk& neighbor, float tolerance = 1e-4f) const {
        if (sampleCount != neighbor.sampleCount || sampleCount < 2) return false;
        const glm::ivec2 d = neighbor.coord - coord;
        auto sampleEqual = [&](float a, float b) {
            if (a == kHoleValue && b == kHoleValue) return true;
            if (a == kHoleValue || b == kHoleValue) return false;
            return std::abs(a * heightScale + origin.y - (b * neighbor.heightScale + neighbor.origin.y)) <= tolerance;
        };
        if (d == glm::ivec2(1, 0)) {
            for (uint32_t z = 0; z < sampleCount; ++z) {
                if (!sampleEqual(heights[z * sampleCount + (sampleCount - 1)],
                                 neighbor.heights[z * sampleCount + 0])) return false;
            }
            return true;
        }
        if (d == glm::ivec2(0, 1)) {
            for (uint32_t x = 0; x < sampleCount; ++x) {
                if (!sampleEqual(heights[(sampleCount - 1) * sampleCount + x],
                                 neighbor.heights[0 * sampleCount + x])) return false;
            }
            return true;
        }
        return false;
    }
};

// Runtime heightfield deformation command: updates Jolt HeightFieldShape in-place via SetHeights()
// and wakes sleeping bodies inside the modified world AABB. Consumed in PrePhysics.
struct TerrainChunkDirtyRegion {
    uint32_t minSampleX{0};
    uint32_t minSampleZ{0};
    uint32_t countX{0}; // 0 => full chunk
    uint32_t countZ{0}; // 0 => full chunk
};

// Tag marking entities that must NEVER be frozen by terrain streaming (e.g. player, global triggers).
struct PhysicsAlwaysActive {};

// Tag distinguishing bodies/sensors frozen by terrain streaming from manually deactivated ones.
struct PhysicsFrozenByTerrain {};

// Command component: "take this body out of the physics world (without destroying it)".
struct Inactivate { flecs::entity_t chunk{0}; };

struct TerrainIndex {
    std::unordered_map<int64_t, flecs::entity_t> chunks;
    static int64_t key(glm::ivec2 c) { return ((int64_t)c.x << 32) ^ (int64_t)(uint32_t)c.y; }
};
inline TerrainIndex& GetTerrainIndex() { static TerrainIndex i; return i; }

struct FrozenRegistry { std::vector<flecs::entity_t> entities; };
inline FrozenRegistry& GetFrozenRegistry() { static FrozenRegistry r; return r; }

} // namespace Lu::Component

namespace Lu::Core {

// Exact inclusive XZ chunk-coordinate footprint covered by a body/sensor's world AABB.
struct ChunkFootprint {
    int32_t x0{0}, z0{0};
    int32_t x1{0}, z1{0};

    bool operator==(const ChunkFootprint&) const = default;
};

// Deduplicated, chunk-bucketed registry of entities frozen by terrain streaming.
// Guarantees every frozen entity is stored at most once (even when 2 or 4 chunks
// deactivate in the same tick) and enables O(K) thaw checks per activating chunk.
class FrozenChunkRegistry {
public:
    struct FrozenEntry {
        ChunkFootprint footprint;
        glm::vec3      linearVelocity{0.0f};
        glm::vec3      angularVelocity{0.0f};
        bool           hasSavedVelocity{false};
    };

    bool contains(flecs::entity_t id) const {
        return frozenEntities_.find(id) != frozenEntities_.end();
    }

    size_t count() const { return frozenEntities_.size(); }

    const ChunkFootprint* findFootprint(flecs::entity_t id) const {
        auto it = frozenEntities_.find(id);
        return (it != frozenEntities_.end()) ? &it->second.footprint : nullptr;
    }

    const FrozenEntry* findEntry(flecs::entity_t id) const {
        auto it = frozenEntities_.find(id);
        return (it != frozenEntities_.end()) ? &it->second : nullptr;
    }

    void insertOrUpdate(flecs::entity_t id, const ChunkFootprint& fp,
                        const glm::vec3& linVel = glm::vec3(0.0f),
                        const glm::vec3& angVel = glm::vec3(0.0f),
                        bool saveVel = false) {
        auto it = frozenEntities_.find(id);
        if (it != frozenEntities_.end()) {
            if (saveVel) {
                it->second.linearVelocity = linVel;
                it->second.angularVelocity = angVel;
                it->second.hasSavedVelocity = true;
            }
            if (it->second.footprint == fp) return;
            removeFromBuckets(id, it->second.footprint);
            it->second.footprint = fp;
        } else {
            frozenEntities_.emplace(id, FrozenEntry{fp, linVel, angVel, saveVel});
        }
        addToBuckets(id, fp);
    }

    void erase(flecs::entity_t id) {
        auto it = frozenEntities_.find(id);
        if (it == frozenEntities_.end()) return;
        removeFromBuckets(id, it->second.footprint);
        frozenEntities_.erase(it);
    }

    void collectBucketCandidates(glm::ivec2 coord, std::vector<flecs::entity_t>& out) const {
        auto it = chunkBuckets_.find(Component::TerrainIndex::key(coord));
        if (it == chunkBuckets_.end()) return;
        out.insert(out.end(), it->second.begin(), it->second.end());
    }

    void pruneDead(const flecs::world& world) {
        std::vector<flecs::entity_t> dead;
        for (const auto& [id, _] : frozenEntities_) {
            if (!world.is_alive(id)) dead.push_back(id);
        }
        for (flecs::entity_t id : dead) erase(id);
    }

    void clear() {
        frozenEntities_.clear();
        chunkBuckets_.clear();
    }

private:
    void addToBuckets(flecs::entity_t id, const ChunkFootprint& fp) {
        for (int32_t x = fp.x0; x <= fp.x1; ++x) {
            for (int32_t z = fp.z0; z <= fp.z1; ++z) {
                auto& bucket = chunkBuckets_[Component::TerrainIndex::key(glm::ivec2(x, z))];
                if (std::find(bucket.begin(), bucket.end(), id) == bucket.end()) {
                    bucket.push_back(id);
                }
            }
        }
    }

    void removeFromBuckets(flecs::entity_t id, const ChunkFootprint& fp) {
        for (int32_t x = fp.x0; x <= fp.x1; ++x) {
            for (int32_t z = fp.z0; z <= fp.z1; ++z) {
                const int64_t k = Component::TerrainIndex::key(glm::ivec2(x, z));
                auto it = chunkBuckets_.find(k);
                if (it == chunkBuckets_.end()) continue;
                auto& bucket = it->second;
                bucket.erase(std::remove(bucket.begin(), bucket.end(), id), bucket.end());
                if (bucket.empty()) chunkBuckets_.erase(it);
            }
        }
    }

    std::unordered_map<flecs::entity_t, FrozenEntry> frozenEntities_;
    std::unordered_map<int64_t, std::vector<flecs::entity_t>> chunkBuckets_;
};

// Custom Jolt physics material carrying per-cell friction/restitution/surfaceId.
class TerrainPhysicsMaterial final : public ::JPH::PhysicsMaterialSimple {
public:
    TerrainPhysicsMaterial(std::string_view name, uint32_t surfaceId, float friction, float restitution)
        : ::JPH::PhysicsMaterialSimple(name, ::JPH::Color::sGrey),
          surfaceId_(surfaceId), friction_(friction), restitution_(restitution) {}

    uint32_t surfaceId() const { return surfaceId_; }
    float friction() const { return friction_; }
    float restitution() const { return restitution_; }

private:
    uint32_t surfaceId_{0};
    float friction_{0.6f};
    float restitution_{0.0f};
};

inline ChunkFootprint computeChunkFootprint(const ::JPH::AABox& bounds,
                                            const Component::PhysicsStreamingConfig& cfg) {
    const float cs = std::max(cfg.chunkWorldSize, 1e-3f);
    const float pad = std::max(cfg.seamPadding, 0.0f);
    const float minX = bounds.mMin.GetX() - pad - cfg.gridOriginXZ.x;
    const float maxX = bounds.mMax.GetX() + pad - cfg.gridOriginXZ.x;
    const float minZ = bounds.mMin.GetZ() - pad - cfg.gridOriginXZ.y;
    const float maxZ = bounds.mMax.GetZ() + pad - cfg.gridOriginXZ.y;
    ChunkFootprint fp{};
    fp.x0 = static_cast<int32_t>(std::floor(minX / cs));
    fp.x1 = static_cast<int32_t>(std::floor(maxX / cs));
    fp.z0 = static_cast<int32_t>(std::floor(minZ / cs));
    fp.z1 = static_cast<int32_t>(std::floor(maxZ / cs));
    return fp;
}

inline ::JPH::BodyID buildHeightfieldBody(Physics& phys,
                                          const Component::PhysicsLayerRegistry& reg,
                                          flecs::entity e,
                                          const Component::TerrainChunk& c) {
    if (!c.isValidForJolt()) return ::JPH::BodyID();

    const uint32_t expectedCells = (c.sampleCount - 1) * (c.sampleCount - 1);
    const bool hasMaterials = !c.materials.empty() && c.materialIndices.size() == expectedCells;

    ::JPH::PhysicsMaterialList matList;
    if (hasMaterials) {
        matList.reserve(c.materials.size());
        for (const auto& m : c.materials) {
            matList.push_back(new TerrainPhysicsMaterial(m.name, m.surfaceId, m.friction, m.restitution));
        }
    }

    ::JPH::HeightFieldShapeSettings hf(
        c.heights.data(),
        ::JPH::Vec3::sZero(),
        ::JPH::Vec3(c.cellSize, c.heightScale, c.cellSize),
        c.sampleCount,
        hasMaterials ? c.materialIndices.data() : nullptr,
        matList);
    hf.mBlockSize = c.blockSize;
    hf.mBitsPerSample = c.bitsPerSample;
    hf.mActiveEdgeCosThresholdAngle = c.activeEdgeCosThresholdAngle;

    auto result = hf.Create();
    if (result.HasError()) return ::JPH::BodyID();

    const PhysicsLayer layer = c.layer.isValid() ? c.layer : reg.defaultStaticLayer();
    ::JPH::BodyCreationSettings s(
        result.Get(),
        ::JPH::RVec3(c.origin.x, c.origin.y, c.origin.z),
        ::JPH::Quat::sIdentity(),
        ::JPH::EMotionType::Static,
        static_cast<::JPH::ObjectLayer>(layer));
    if (!c.materials.empty()) {
        s.mFriction = c.materials[0].friction;
        s.mRestitution = c.materials[0].restitution;
    }
    return phys.createBody(s, e.id());
}

} // namespace Lu::Core
