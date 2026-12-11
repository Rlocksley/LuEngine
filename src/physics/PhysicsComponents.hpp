#pragma once
#include "Global.hpp"
#include "flecs.h"
#include "PhysicsLayers.hpp"
#include "Physics.hpp"
#include <algorithm>
#include <cstdint>
#include <memory>
#include <unordered_map>
#include <vector>

// Physics objects use Lu::Component::Transform for their world position and
// rotation. RigidBodyDesc supplies the physics shape dimensions independently
// of Transform::scale.
namespace Lu::Component {

// ---- world-scoped simulation config & runtime context (Flecs singletons) ----
struct PhysicsSimulationConfig {
    float fixedTimeStep{1.0f / 60.0f};
    int   maxSubSteps{4};
    float timeScale{1.0f};
    bool  paused{false};
    bool  enableInterpolation{true};
    glm::vec3 gravity{0.0f, -9.81f, 0.0f};
};

struct PhysicsWorldContext {
    std::shared_ptr<Core::Physics> physics{std::make_shared<Core::Physics>()};
    std::vector<flecs::entity_t> frozenEntities;
    std::unordered_map<int64_t, flecs::entity_t> terrainChunks;
    std::vector<Core::CollisionEvent> scratchEvents;
    glm::vec3 appliedGravity{0.0f, -9.81f, 0.0f};
    uint64_t totalSubSteps{0};
    float interpolationAlpha{1.0f};
};

// ---- body description (what YOU set) ---------------------------------------
enum class ShapeKind : uint8_t { Box, Sphere, Capsule };
enum class BodyKind  : uint8_t { Static, Kinematic, Dynamic };

struct RigidBodyDesc {
    ShapeKind    shape{ShapeKind::Box};
    BodyKind     kind{BodyKind::Dynamic};
    glm::vec3    halfExtents{0.5f};   // Box: xyz | Sphere: x = radius | Capsule: x = radius, y = half cylinder height
    float        mass{1.f};
    float        friction{0.5f};
    float        restitution{0.f};
    bool         isSensor{false};     // sensors produce (Overlapping, other) instead of (Touching, other)
    PhysicsLayer layer{PhysicsLayer::kInvalid}; // invalid => resolved from PhysicsLayerRegistry defaults
    glm::vec3    linearVelocity{0.f};
};

// ---- runtime handles & interpolation state (what the MODULE sets) -----------
struct PhysicsBody { ::JPH::BodyID id; };

struct PhysicsPose {
    glm::vec3 prevPosition{0.0f};
    glm::quat prevRotation{1.0f, 0.0f, 0.0f, 0.0f};
    glm::vec3 currPosition{0.0f};
    glm::quat currRotation{1.0f, 0.0f, 0.0f, 0.0f};
    bool      initialized{false};
};

// ---- Flecs 4.1 dirty tags (internal lifecycle scheduling) -------------------
struct PhysicsBodyDirty {};
struct PhysicsActivationDirty {};
struct PhysicsConfigDirty {};

// ---- lifecycle tags ---------------------------------------------------------
// Active   => body is in the Jolt world.
// Inactive => body still exists (state kept!) but is removed from the Jolt world.
// Adding one automatically removes the other in PrePhysics.
struct PhysicsActive {};
struct PhysicsInactive {};

struct PhysicsFocus {};      // e.g. the player / camera: terrain near it gets activated
struct PhysicsDynamic {};    // added automatically from RigidBodyDesc.kind
struct PhysicsKinematic {};

// ---- spatial queries (evaluated in PostPhysics) -----------------------------
// Add PhysicsRayCast to an entity and set its PhysicsRay request. PhysicsModule
// updates PhysicsRayHit (and optional PhysicsRayAllHits) after each physics step.
struct PhysicsRay {
    glm::vec3        origin{0.0f};
    glm::vec3        direction{0.0f, 0.0f, -1.0f};
    float            maxDistance{1000.0f};
    PhysicsLayerMask layerMask{PhysicsLayerMask::all()};
    flecs::entity_t  ignoreEntity{0};
    bool             ignoreSensors{false};
    bool             hitBackFaces{false};
};
struct PhysicsRayCast {};
struct PhysicsRayHit {
    bool            hit{false};
    flecs::entity_t entity{0};
    ::JPH::BodyID   bodyId{};
    float           distance{0.0f};
    glm::vec3       point{0.0f};
    glm::vec3       normal{0.0f};
};

// Optional: attach alongside PhysicsRay + PhysicsRayCast to collect ALL hits sorted by distance.
struct PhysicsRayAllHits {
    struct Entry {
        flecs::entity_t entity{0};
        ::JPH::BodyID   bodyId{};
        float           distance{0.0f};
        glm::vec3       point{0.0f};
        glm::vec3       normal{0.0f};
        bool            isSensor{false};
    };
    std::vector<Entry> hits;
};

// Shape sweep query (Sphere / Box / Capsule swept along direction * maxDistance).
struct PhysicsShapeCast {
    ShapeKind        shape{ShapeKind::Sphere};
    glm::vec3        halfExtents{0.5f};
    glm::vec3        origin{0.0f};
    glm::quat        rotation{1.0f, 0.0f, 0.0f, 0.0f};
    glm::vec3        direction{0.0f, 0.0f, -1.0f};
    float            maxDistance{10.0f};
    PhysicsLayerMask layerMask{PhysicsLayerMask::all()};
    flecs::entity_t  ignoreEntity{0};
    bool             ignoreSensors{true};
};
struct PhysicsShapeCastHit {
    bool            hit{false};
    flecs::entity_t entity{0};
    ::JPH::BodyID   bodyId{};
    float           distance{0.0f};
    glm::vec3       point{0.0f};
    glm::vec3       normal{0.0f};
    float           penetrationDepth{0.0f};
};

// Point-in-body/sensor query.
struct PhysicsPointQuery {
    glm::vec3        point{0.0f};
    PhysicsLayerMask layerMask{PhysicsLayerMask::all()};
    flecs::entity_t  ignoreEntity{0};
    bool             ignoreSensors{false};
};
struct PhysicsPointQueryResult {
    std::vector<flecs::entity_t> entities;
};

// ---- terrain ----------------------------------------------------------------
struct TerrainChunk {
    glm::ivec2   coord{0};
    glm::vec3    origin{0.f};        // world position of sample (0,0) (a corner of the chunk)
    uint32_t     sampleCount{0};     // samples per axis, heights.size() == sampleCount^2
    float        cellSize{1.f};
    float        heightScale{1.f};
    PhysicsLayer layer{PhysicsLayer::kInvalid}; // invalid => registry defaultStaticLayer()
    std::vector<float> heights;      // kept in RAM so the chunk can be re-created / inspected
    float worldSize() const { return (float)(sampleCount - 1) * cellSize; }
};

// Command component: "take this body out of the physics world (without destroying it)".
struct Inactivate { flecs::entity_t chunk{0}; };

// ---- contacts (relations, persistent while touching) ------------------------
//   (Touching,    other)  : solid contact
//   (Overlapping, other)  : sensor overlap
//   (ContactInfo, other)  : data, normal points from THIS entity towards `other`
struct Touching {};
struct Overlapping {};
struct ContactInfo {
    glm::vec3 point{0.f};
    glm::vec3 normal{0.f};
    int  count{0};      // number of sub-shape contacts (refcount)
    bool sensor{false};
};

// CharacterVirtual hits: only valid for ONE frame, pair (CharacterHitInfo, other)
struct CharacterHitInfo { glm::vec3 point{0.f}; glm::vec3 normal{0.f}; };

// ---- streaming config & legacy global accessors -----------------------------
struct PhysicsStreamingConfig {
    float chunkWorldSize{128.f};     // set automatically by spawnTerrainChunk
    float activateRadius{192.f};     // chunk (distance to its XZ rectangle) < this => activate
    float deactivateRadius{256.f};   // chunk further than this => deactivate (hysteresis!)
    float updateInterval{0.1f};      // seconds
    float freezeAboveTerrain{500.f}; // AABB of a deactivated chunk: height above the highest sample
    float freezeBelowTerrain{100.f}; // ... and depth below the lowest sample
};
inline PhysicsStreamingConfig& GetStreamingConfig() { static PhysicsStreamingConfig c; return c; }

struct TerrainIndex {
    std::unordered_map<int64_t, flecs::entity_t> chunks;
    static int64_t key(glm::ivec2 c) { return ((int64_t)c.x << 32) ^ (int64_t)(uint32_t)c.y; }
};
inline TerrainIndex& GetTerrainIndex() { static TerrainIndex i; return i; }

struct FrozenRegistry { std::vector<flecs::entity_t> entities; };
inline FrozenRegistry& GetFrozenRegistry() { static FrozenRegistry r; return r; }

} // namespace Lu::Component

namespace Lu::Physics {

inline Component::PhysicsWorldContext* tryGetContext(const flecs::world& world) {
    return world.try_get_mut<Component::PhysicsWorldContext>();
}

inline Core::Physics* tryGetPhysics(const flecs::world& world) {
    if (auto* ctx = tryGetContext(world)) return ctx->physics.get();
    return nullptr;
}

// Preserves all surviving/persistent entities and their Jolt bodies while pruning
// dead (!is_alive()) entries from world-scoped registries and pending contact events.
inline void pruneDeadState(const flecs::world& world, bool optimizeBroadPhaseAfter = true) {
    if (auto* ctx = tryGetContext(world)) {
        auto& frozen = ctx->frozenEntities;
        frozen.erase(
            std::remove_if(frozen.begin(), frozen.end(), [&](flecs::entity_t id) {
                return !world.is_alive(id);
            }),
            frozen.end());

        auto& chunks = ctx->terrainChunks;
        for (auto it = chunks.begin(); it != chunks.end(); ) {
            if (!world.is_alive(it->second)) it = chunks.erase(it);
            else ++it;
        }

        if (ctx->physics) {
            ctx->physics->pruneDeadContacts(world);
            ctx->physics->resetAccumulator();
            if (optimizeBroadPhaseAfter && ctx->physics->isInitialized()) {
                ctx->physics->optimizeBroadPhase();
            }
        }
    }

    // Also prune legacy global registries if any old caller wrote to them.
    auto& legacyFrozen = Component::GetFrozenRegistry().entities;
    legacyFrozen.erase(
        std::remove_if(legacyFrozen.begin(), legacyFrozen.end(), [&](flecs::entity_t id) {
            return !world.is_alive(id);
        }),
        legacyFrozen.end());
    auto& legacyChunks = Component::GetTerrainIndex().chunks;
    for (auto it = legacyChunks.begin(); it != legacyChunks.end(); ) {
        if (!world.is_alive(it->second)) it = legacyChunks.erase(it);
        else ++it;
    }
}

} // namespace Lu::Physics
