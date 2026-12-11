#pragma once

#include "Global.hpp"
#include "flecs.h"
#include "PhysicsLayers.hpp"
#include "PhysicsShapes.hpp"

#include <cstdint>
#include <vector>

namespace Lu::Component {

// Fine-grained filter evaluated when a PhysicsSensor overlaps another entity.
struct SensorFilter {
    PhysicsLayerMask targetLayerMask{PhysicsLayerMask::all()};
    bool detectDynamic{true};
    bool detectKinematic{true};
    bool detectStatic{false};
    bool detectCharacters{true};
    bool detectOtherSensors{false};
    flecs::entity_t requiredTag{0}; // Optional ECS tag/component ID that the other entity must have
};

// Controls how active overlaps are reconciled when a sensor or body is frozen by terrain streaming.
enum class SensorFreezePolicy : uint8_t {
    EmitExitOnFreeze,
    SuspendSilently,
};

// Dedicated trigger/sensor volume decoupled from solid RigidBodyDesc properties.
struct PhysicsSensor {
    ShapeKind        shape{ShapeKind::Box};
    uint8_t          motionKind{0}; // 0 = Static, 1 = Kinematic, 2 = Dynamic (matches BodyKind)
    glm::vec3        halfExtents{0.5f};
    glm::vec3        localOffset{0.0f};
    glm::quat        localRotation{1.0f, 0.0f, 0.0f, 0.0f};
    flecs::entity_t  meshAsset{0};
    glm::vec3        meshScale{1.0f};
    std::vector<glm::vec3>       convexPoints;
    std::vector<PhysicsSubShape> subShapes;

    PhysicsLayer       layer{PhysicsLayer::kInvalid}; // Invalid => PhysicsLayerRegistry::defaultSensorLayer()
    SensorFilter       filter{};
    bool               streamWithTerrain{true};
    SensorFreezePolicy freezePolicy{SensorFreezePolicy::EmitExitOnFreeze};
};

// 1-frame edge relations populated in PostPhysics and cleared in PostFrame:
//   (SensorEnter, other) : fired on the frame an overlap begins (including single-frame fast-projectile pass-through!)
//   (SensorExit,  other) : fired on the frame an overlap ends (including single-frame pass-through & teardown)
struct SensorEnter {};
struct SensorExit {};

// One-shot / on-demand spatial overlap volume (AoE, explosions, melee hitboxes, pickup magnets)
// evaluated in PostPhysics via NarrowPhaseQuery::CollideShape without creating a persistent Jolt body.
struct PhysicsOverlapQuery {
    ShapeKind        shape{ShapeKind::Sphere};
    glm::vec3        halfExtents{1.0f}; // Sphere: x = radius | Box: xyz | Capsule/Cylinder: x = radius, y = half height
    glm::vec3        position{0.0f};
    glm::quat        rotation{1.0f, 0.0f, 0.0f, 0.0f};
    PhysicsLayerMask layerMask{PhysicsLayerMask::all()};
    flecs::entity_t  ignoreEntity{0};
    bool             includeSensors{false};
    bool             oneShot{false}; // If true, PhysicsOverlapQuery is removed after populating PhysicsOverlapResult
};

struct PhysicsOverlapResult {
    std::vector<flecs::entity_t> entities;
};

} // namespace Lu::Component
