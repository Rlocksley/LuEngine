#pragma once

#include "Global.hpp"
#include "flecs.h"
#include "Navigation.hpp"

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace Lu {

enum class NavArea : uint8_t {
    Blocked  = 0,
    Walkable = 1,
    Road     = 2,
    Mud      = 3,
    Water    = 4,
    Hazard   = 5,
    Climb    = 6,
    Jump     = 7,
    Count    = 8
};

enum class NavLocomotion : uint8_t {
    Auto = 0,               // DriveCharacterCapsule if CharacterCapsule is present, else DirectTransform
    DirectTransform,        // Writes Transform.position / rotation directly
    DriveCharacterCapsule,  // Drives Lu::Component::CharacterCapsule in NavUpdate / PrePhysics
};

enum class NavStatus : uint8_t {
    Idle = 0,
    Moving,
    Arrived,
    PartialPath,
    Blocked,
    OffMeshLink,
    NoNavMesh,
};

enum class NavTargetKind : uint8_t {
    None = 0,
    Point,
    Entity,
    Waypoints,
};

enum class NavObstacleShape : uint8_t {
    Cylinder = 0,
    Box      = 1,
};

enum class NavVolumeShape : uint8_t {
    Box      = 0,
    Cylinder = 1,
};

enum class NavQueryKind : uint8_t {
    NearestPoint = 0,
    Raycast,
    RandomPointInRadius,
    PathCost,
};

namespace Component {

// ---- NavMesh space & surface geometry ---------------------------------------
struct NavMesh {
    float agentRadius{0.35f};
    float agentHeight{1.80f};
    float maxSlopeDegrees{45.0f};
    float maxClimb{0.40f};
    float cellSize{0.20f};
    float cellHeight{0.15f};
    uint32_t tileSize{0};      // 0 = single static mesh; >0 = tiled (supports dynamic obstacles & streaming)
    uint32_t maxAgents{256};
    bool asyncBake{false};
};

struct NavSurface {
    flecs::entity geometry{};  // optional: overrides Mesh::mesh or provides invisible NavGeometry
    NavArea area{NavArea::Walkable};
    bool includeChildren{false};
};

// Optional Flecs relation: e.add<NavMemberOf>(navMeshEntity)
struct NavMemberOf {};

// Lifecycle tags for NavMesh entities
struct NavMeshDirty {};
struct NavMeshReady {};
struct NavBakePending {};

// Mirroring PhysicsFocus: attach to player or camera so tiled NavMeshes with
// NavStreaming automatically bake nearby tiles and unload distant tiles.
struct NavFocus {};

// Enables open-world tiled NavMesh streaming around NavFocus entities (requires tileSize > 0).
struct NavStreaming {
    float activateRadius{24.0f};    // tiles within this XZ distance of any NavFocus are baked & loaded
    float deactivateRadius{32.0f};  // tiles further than this (hysteresis) are unloaded
    float updateInterval{0.15f};    // seconds between streaming scans
    uint32_t maxTilesPerFrame{2};   // max completed background tiles swapped per ECS frame
};

// Optional binary .lunav cache attached to a NavMesh entity for instant startup loads.
struct NavCacheFile {
    std::string path;
    bool autoLoad{true};
    bool autoSave{true};
};

// Opaque container keeping DetourTileCache allocator/compressor/mesh-process alive
// for the lifetime of NavMeshRuntime.
struct NavTileCacheSupport {
    virtual ~NavTileCacheSupport() = default;
};

// Owned runtime state attached to a NavMesh entity once baked.
// Stored behind std::shared_ptr so Flecs table moves stay O(1) and Phase 7 async swaps are safe.
struct NavMeshRuntime {
    Core::NavMeshPtr navMesh;
    Core::NavMeshQueryPtr query;
    Core::CrowdPtr crowd;
    Core::TileCachePtr tileCache;
    std::shared_ptr<NavTileCacheSupport> tileCacheSupport;
    uint64_t version{0};
    uint64_t geometryVersion{0}; // increments whenever dtTileCache re-bakes a tile (triggers debug refresh & repath)
    uint32_t tileCount{0};
    uint32_t polyCount{0};
    uint32_t maxAgents{256};
    glm::vec3 boundsMin{0.0f};
    glm::vec3 boundsMax{0.0f};

    bool valid() const noexcept {
        return navMesh != nullptr && query != nullptr && polyCount > 0;
    }
};

struct NavMeshState {
    std::shared_ptr<NavMeshRuntime> runtime;
};

// ---- Dynamic Obstacles, Area Volumes & Off-Mesh Links -----------------------

// Runtime dynamic obstacle carved via DetourTileCache (requires NavMesh::tileSize > 0).
struct NavObstacle {
    NavObstacleShape shape{NavObstacleShape::Box};
    glm::vec3 halfExtents{0.5f, 1.0f, 0.5f}; // Box: halfExtents; Cylinder: x = radius, y = halfHeight
    bool active{true};
};

// Runtime handle maintained by NavMeshModule for an active dtTileCache obstacle.
struct NavObstacleHandle {
    dtObstacleRef ref{0};
    flecs::entity navMesh{};
    uint64_t navVersion{0};
    std::weak_ptr<NavMeshRuntime> runtime;
    glm::vec3 lastPos{0.0f};
    float lastYaw{0.0f};
    bool wasActive{false};
};

// Static/bake-time volume overriding the NavArea of walkable spans inside it (Road, Mud, Water, Hazard, Blocked).
struct NavAreaVolume {
    NavVolumeShape shape{NavVolumeShape::Box};
    glm::vec3 halfExtents{2.0f, 1.0f, 2.0f}; // Cylinder: x = radius, y = halfHeight
    NavArea area{NavArea::Mud};
};

// Connects two walkable NavMesh points across a gap or height change (jump pad, ladder, drop-down).
struct NavOffMeshLink {
    glm::vec3 start{0.0f};
    glm::vec3 end{0.0f};
    float radius{0.6f};
    bool bidirectional{true};
    NavArea area{NavArea::Jump};
};

// ---- ECS Spatial Queries (mirroring PhysicsRay / PhysicsRayCast / PhysicsRayHit) ----
struct NavQuery {}; // Tag enabling execution in NavUpdate

struct NavQueryRequest {
    NavQueryKind kind{NavQueryKind::NearestPoint};
    glm::vec3 origin{0.0f};
    glm::vec3 target{0.0f};                  // Used by Raycast and PathCost
    float radius{10.0f};                     // Used by RandomPointInRadius
    glm::vec3 halfExtents{2.5f, 5.0f, 2.5f}; // Nearest-poly search box
    bool oneShot{false};                     // If true, removes NavQuery tag after populating NavQueryResult
};

struct NavQueryResult {
    bool valid{false};
    bool hit{false};          // Raycast hit NavMesh boundary (fraction < 1.0)
    bool partial{false};      // PathCost only reached a partial path
    glm::vec3 point{0.0f};    // NearestPoint / Raycast hit point / RandomPointInRadius
    glm::vec3 normal{0.0f};   // Raycast boundary normal
    float fraction{1.0f};     // Raycast hit fraction in [0, 1]
    float pathCost{0.0f};     // Weighted area cost (PathCost)
    float pathDistance{0.0f}; // Geometric path length in meters (PathCost)
};

// Per-agent DetourCrowd registration handle maintained by NavAgentModule.
struct NavCrowdAgent {
    int index{-1};
    flecs::entity navMesh{};
    uint64_t navVersion{0};
    std::weak_ptr<NavMeshRuntime> runtime;
    bool hasMoveTarget{false};
    glm::vec3 lastRequestedTarget{0.0f};
    float lastAppliedSpeed{0.0f};
    unsigned char filterSlot{0};
};

// ---- Agent capability, command & feedback -----------------------------------
struct NavAgent {
    float radius{0.35f};
    float height{1.80f};
    float maxSpeed{4.5f};
    float maxAcceleration{12.0f};
    float turnSpeed{6.0f};
    float stoppingDistance{0.4f};
    float separationWeight{2.0f};
    uint8_t avoidanceQuality{2}; // 0 = off, 1..3 = low..high
    NavLocomotion locomotion{NavLocomotion::Auto};
};

struct NavTarget {
    NavTargetKind kind{NavTargetKind::None};
    glm::vec3 point{0.0f};
    flecs::entity targetEntity{};
    std::vector<glm::vec3> waypoints;
    bool loopWaypoints{false};
    float desiredSpeed{0.0f};          // <= 0 uses NavAgent::maxSpeed
    float acceptanceRadius{0.4f};
    float repathInterval{0.25f};
    float repathDistanceThreshold{0.5f};
    bool faceTargetOnArrival{false};

    static NavTarget toPoint(const glm::vec3& p, float speed = 0.0f, float acceptRadius = 0.4f) {
        NavTarget t;
        t.kind = NavTargetKind::Point;
        t.point = p;
        t.desiredSpeed = speed;
        t.acceptanceRadius = acceptRadius;
        return t;
    }

    static NavTarget toEntity(flecs::entity target, float acceptRadius = 1.5f, float speed = 0.0f) {
        NavTarget t;
        t.kind = NavTargetKind::Entity;
        t.targetEntity = target;
        t.acceptanceRadius = acceptRadius;
        t.desiredSpeed = speed;
        return t;
    }

    static NavTarget followWaypoints(
        std::vector<glm::vec3> pts,
        bool loop = false,
        float speed = 0.0f,
        float acceptRadius = 0.4f) {
        NavTarget t;
        t.kind = NavTargetKind::Waypoints;
        t.waypoints = std::move(pts);
        t.loopWaypoints = loop;
        t.desiredSpeed = speed;
        t.acceptanceRadius = acceptRadius;
        return t;
    }
};

// Runtime straight-path corridor maintained by NavAgentModule (readable by AI & NavDebugModule).
struct NavPath {
    std::vector<glm::vec3> corners;
    size_t currentCorner{0};
    size_t currentTargetWaypoint{0};
    glm::vec3 resolvedGoal{0.0f};
    uint64_t bakedNavVersion{0};
    uint64_t bakedGeometryVersion{0};
    uint64_t pathVersion{0};
    float repathTimer{0.0f};
    float yaw{0.0f};
    bool hasYaw{false};
    bool partial{false};

    bool valid() const noexcept {
        return !corners.empty() && currentCorner < corners.size();
    }

    void clear() noexcept {
        corners.clear();
        currentCorner = 0;
        partial = false;
        ++pathVersion;
    }
};

struct NavQueryFilter {
    std::array<float, static_cast<size_t>(NavArea::Count)> areaCosts{
        1000.0f, // Blocked
        1.0f,    // Walkable
        0.7f,    // Road
        2.5f,    // Mud
        4.0f,    // Water
        8.0f,    // Hazard
        1.5f,    // Climb
        1.5f     // Jump
    };
    uint16_t includeFlags{0xFFFFu};
    uint16_t excludeFlags{0u};
};

struct NavState {
    NavStatus status{NavStatus::Idle};
    glm::vec3 desiredVelocity{0.0f};
    glm::vec3 actualVelocity{0.0f};
    glm::vec3 nextCorner{0.0f};
    float speed{0.0f};
    float remainingDistance{0.0f};
    float stuckTime{0.0f};
    bool onOffMeshLink{false};
    glm::vec3 offMeshStart{0.0f};
    glm::vec3 offMeshEnd{0.0f};
    NavArea offMeshArea{NavArea::Jump};
};

// Agent lifecycle tags (for Flecs observers & Game AI state transitions)
struct NavAgentDirty {};
struct NavMoving {};
struct NavArrived {};
struct NavBlocked {};
struct NavStuck {};

} // namespace Component
} // namespace Lu
