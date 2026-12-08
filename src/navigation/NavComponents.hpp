#pragma once

#include "Global.hpp"
#include "flecs.h"
#include "Navigation.hpp"

#include <array>
#include <cstdint>
#include <memory>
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

// Owned runtime state attached to a NavMesh entity once baked.
// Stored behind std::shared_ptr so Flecs table moves stay O(1) and Phase 7 async swaps are safe.
struct NavMeshRuntime {
    Core::NavMeshPtr navMesh;
    Core::NavMeshQueryPtr query;
    Core::CrowdPtr crowd;
    uint64_t version{0};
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

// Per-agent DetourCrowd registration handle maintained by NavAgentModule.
struct NavCrowdAgent {
    int index{-1};
    flecs::entity navMesh{};
    uint64_t navVersion{0};
    std::weak_ptr<NavMeshRuntime> runtime;
    bool hasMoveTarget{false};
    glm::vec3 lastRequestedTarget{0.0f};
    float lastAppliedSpeed{0.0f};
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
};

// Agent lifecycle tags (for Flecs observers & Game AI state transitions)
struct NavAgentDirty {};
struct NavMoving {};
struct NavArrived {};
struct NavBlocked {};
struct NavStuck {};

} // namespace Component
} // namespace Lu
