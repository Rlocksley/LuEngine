#pragma once
#include "Global.hpp"
#include "flecs.h"
#include "PhysicsLayers.hpp"
#include "Physics.hpp"
#include "PhysicsShapes.hpp"
#include "PhysicsConstraints.hpp"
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
    Core::PhysicsShapeCache shapeCache;
    std::vector<flecs::entity_t> frozenEntities;
    std::unordered_map<int64_t, flecs::entity_t> terrainChunks;
    std::vector<Core::CollisionEvent> scratchEvents;
    glm::vec3 appliedGravity{0.0f, -9.81f, 0.0f};
    uint64_t totalSubSteps{0};
    float interpolationAlpha{1.0f};
};

// ---- body description (what YOU set) ---------------------------------------
enum class BodyKind : uint8_t { Static, Kinematic, Dynamic };
enum class MotionQuality : uint8_t { Discrete, LinearCast };
enum class KinematicMoveMode : uint8_t { Sweep, Teleport };

enum class AllowedDOFs : uint8_t {
    All             = 0x3F, // TranslationX|Y|Z | RotationX|Y|Z
    TranslationOnly = 0x07, // Lock all rotation
    LockPitchRoll   = 0x17, // TranslationX|Y|Z | RotationY (upright barrels/characters)
    PlaneXY         = 0x23, // TranslationX|Y | RotationZ (2D side-scroller)
    PlaneXZ         = 0x15, // TranslationX|Z | RotationY (top-down 2.5D)
};

struct RigidBodyDesc {
    ShapeKind         shape{ShapeKind::Box};
    BodyKind          kind{BodyKind::Dynamic};
    glm::vec3         halfExtents{0.5f};       // Box: xyz | Sphere: x = radius | Capsule/Cylinder: x = radius, y = half height
    float             mass{1.f};
    float             friction{0.5f};
    float             restitution{0.f};
    bool              isSensor{false};         // sensors produce (Overlapping, other) instead of (Touching, other)
    PhysicsLayer      layer{PhysicsLayer::kInvalid}; // invalid => resolved from PhysicsLayerRegistry defaults
    glm::vec3         linearVelocity{0.f};

    // ---- Phase 2 extended properties ----------------------------------------
    MotionQuality     motionQuality{MotionQuality::Discrete};
    AllowedDOFs       allowedDOFs{AllowedDOFs::All};
    KinematicMoveMode kinematicMode{KinematicMoveMode::Sweep};
    float             gravityFactor{1.0f};
    float             linearDamping{0.05f};
    float             angularDamping{0.05f};
    float             maxLinearVelocity{500.0f};
    float             maxAngularVelocity{47.12389f};
    bool              allowSleeping{true};
    bool              startAsleep{false};

    // Local shape offset & center of mass
    glm::vec3         localOffset{0.0f};
    glm::quat         localRotation{1.0f, 0.0f, 0.0f, 0.0f};
    glm::vec3         centerOfMassOffset{0.0f};

    // Complex shapes: ConvexHull / TriangleMesh / Compound
    flecs::entity_t              meshAsset{0}; // Entity carrying Component::CpuMeshGeometry
    glm::vec3                    meshScale{1.0f};
    std::vector<glm::vec3>       convexPoints; // Optional inline points for ShapeKind::ConvexHull
    std::vector<PhysicsSubShape> subShapes;    // Sub-shapes for ShapeKind::Compound
};

// ---- Phase 2 runtime commands (consumed in PrePhysics) ----------------------
struct PhysicsForce {
    glm::vec3 force{0.0f};
    glm::vec3 point{0.0f};
    bool      atCenter{true};
    glm::vec3 torque{0.0f};
};

struct PhysicsImpulse {
    glm::vec3 impulse{0.0f};
    glm::vec3 point{0.0f};
    bool      atCenter{true};
    glm::vec3 angularImpulse{0.0f};
};

// Readable/writable velocity sync component (set applyLinear/applyAngular to push to Jolt).
struct PhysicsVelocity {
    glm::vec3 linear{0.0f};
    glm::vec3 angular{0.0f};
    bool      applyLinear{false};
    bool      applyAngular{false};
};

// Instant warp (bypasses kinematic sweep; resets interpolation pose).
struct PhysicsTeleport {
    glm::vec3 position{0.0f};
    glm::quat rotation{1.0f, 0.0f, 0.0f, 0.0f};
    bool      useRotation{false};
    bool      resetVelocity{true};
};

// One-shot sleep/wake command tags (consumed in PrePhysics).
struct PhysicsWake {};
struct PhysicsSleep {};

// Read-only state tag maintained in PostPhysics for active dynamic bodies.
struct PhysicsSleeping {};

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
struct PhysicsActive {};
struct PhysicsInactive {};

struct PhysicsFocus {};      // e.g. the player / camera: terrain near it gets activated
struct PhysicsDynamic {};    // added automatically from RigidBodyDesc.kind
struct PhysicsKinematic {};

// ---- spatial queries (evaluated in PostPhysics) -----------------------------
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
    glm::vec3    origin{0.f};
    uint32_t     sampleCount{0};
    float        cellSize{1.f};
    float        heightScale{1.f};
    PhysicsLayer layer{PhysicsLayer::kInvalid};
    std::vector<float> heights;
    float worldSize() const { return (float)(sampleCount - 1) * cellSize; }
};

struct Inactivate { flecs::entity_t chunk{0}; };

// ---- contacts (relations, persistent while touching) ------------------------
struct Touching {};
struct Overlapping {};
struct ContactInfo {
    glm::vec3 point{0.f};
    glm::vec3 normal{0.f};
    int  count{0};
    bool sensor{false};
};

struct CharacterHitInfo { glm::vec3 point{0.f}; glm::vec3 normal{0.f}; };

// ---- streaming config & legacy global accessors -----------------------------
struct PhysicsStreamingConfig {
    float chunkWorldSize{128.f};
    float activateRadius{192.f};
    float deactivateRadius{256.f};
    float updateInterval{0.1f};
    float freezeAboveTerrain{500.f};
    float freezeBelowTerrain{100.f};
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
