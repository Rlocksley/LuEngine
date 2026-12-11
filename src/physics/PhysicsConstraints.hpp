#pragma once

#include "Global.hpp"
#include "flecs.h"
#include "Physics.hpp"

#include <Jolt/Physics/Constraints/Constraint.h>
#include <Jolt/Physics/Constraints/FixedConstraint.h>
#include <Jolt/Physics/Constraints/PointConstraint.h>
#include <Jolt/Physics/Constraints/HingeConstraint.h>
#include <Jolt/Physics/Constraints/SliderConstraint.h>
#include <Jolt/Physics/Constraints/DistanceConstraint.h>
#include <Jolt/Physics/Body/BodyLock.h>
#include <Jolt/Physics/Body/BodyLockMulti.h>

#include <cmath>
#include <cstdint>

namespace Lu::Component {

enum class ConstraintKind : uint8_t {
    Fixed,
    Point,
    Hinge,
    Slider,
    Distance
};

// Declarative two-body (or single-body-to-world when bodyB == 0) physics joint.
// All pivots and axes are in WORLD space by default (autoDetectPoint optional for Fixed).
struct PhysicsConstraint {
    ConstraintKind  kind{ConstraintKind::Fixed};
    flecs::entity_t bodyA{0};
    flecs::entity_t bodyB{0};          // 0 => anchored to JPH::Body::sFixedToWorld

    glm::vec3 pivotA{0.0f};            // World-space anchor on bodyA (also shared pivot for Point/Hinge)
    glm::vec3 pivotB{0.0f};            // World-space anchor on bodyB (used by Distance)
    glm::vec3 axisA{0.0f, 1.0f, 0.0f}; // World-space hinge/slider axis
    glm::vec3 normalAxis{1.0f, 0.0f, 0.0f}; // World-space perpendicular reference axis for Hinge/Slider

    bool  autoDetectPoint{false};      // FixedConstraint: automatically anchor at current relative pose
    bool  useLimits{false};            // Hinge (radians) or Slider (meters)
    float minLimit{-3.14159265f};
    float maxLimit{ 3.14159265f};

    float minDistance{-1.0f};          // DistanceConstraint: < 0 => use initial distance between pivots
    float maxDistance{-1.0f};
    float frequency{0.0f};             // Spring frequency in Hz (0 = rigid)
    float damping{0.0f};               // Spring damping ratio (0..1)

    bool  enableMotor{false};          // Hinge (rad/s) or Slider (m/s)
    float motorVelocity{0.0f};
    float maxMotorForce{100.0f};       // Max torque (Hinge) or max force (Slider)
};

// Runtime handle managed by PhysicsModule.
struct PhysicsConstraintHandle {
    ::JPH::Ref<::JPH::Constraint> constraint;
};

struct PhysicsConstraintDirty {};

} // namespace Lu::Component

namespace Lu::Core {

inline ::JPH::Ref<::JPH::Constraint> createJoltConstraint(
    Physics& phys,
    const Component::PhysicsConstraint& c,
    ::JPH::BodyID idA,
    ::JPH::BodyID idB) {
    if (!phys.isInitialized() || idA.IsInvalid()) return nullptr;

    auto buildFromBodies = [&](::JPH::Body& b1, ::JPH::Body& b2) -> ::JPH::Ref<::JPH::Constraint> {
        const glm::vec3 axis = glm::length(c.axisA) > 1e-5f
            ? glm::normalize(c.axisA)
            : glm::vec3(0.0f, 1.0f, 0.0f);

        glm::vec3 norm = glm::length(c.normalAxis) > 1e-5f
            ? glm::normalize(c.normalAxis)
            : glm::vec3(1.0f, 0.0f, 0.0f);
        if (std::abs(glm::dot(axis, norm)) > 0.99f) {
            norm = (std::abs(axis.x) < 0.9f) ? glm::vec3(1.0f, 0.0f, 0.0f) : glm::vec3(0.0f, 0.0f, 1.0f);
        }
        norm = glm::normalize(norm - axis * glm::dot(norm, axis));

        switch (c.kind) {
        case Component::ConstraintKind::Fixed: {
            ::JPH::FixedConstraintSettings s;
            s.mSpace = ::JPH::EConstraintSpace::WorldSpace;
            s.mAutoDetectPoint = c.autoDetectPoint;
            if (!c.autoDetectPoint) {
                s.mPoint1 = ::JPH::RVec3(c.pivotA.x, c.pivotA.y, c.pivotA.z);
                s.mPoint2 = ::JPH::RVec3(c.pivotA.x, c.pivotA.y, c.pivotA.z);
            }
            return s.Create(b1, b2);
        }
        case Component::ConstraintKind::Point: {
            ::JPH::PointConstraintSettings s;
            s.mSpace = ::JPH::EConstraintSpace::WorldSpace;
            s.mPoint1 = ::JPH::RVec3(c.pivotA.x, c.pivotA.y, c.pivotA.z);
            s.mPoint2 = ::JPH::RVec3(c.pivotA.x, c.pivotA.y, c.pivotA.z);
            return s.Create(b1, b2);
        }
        case Component::ConstraintKind::Hinge: {
            ::JPH::HingeConstraintSettings s;
            s.mSpace = ::JPH::EConstraintSpace::WorldSpace;
            s.mPoint1 = ::JPH::RVec3(c.pivotA.x, c.pivotA.y, c.pivotA.z);
            s.mPoint2 = ::JPH::RVec3(c.pivotA.x, c.pivotA.y, c.pivotA.z);
            s.mHingeAxis1 = toJoltVec3(axis);
            s.mHingeAxis2 = toJoltVec3(axis);
            s.mNormalAxis1 = toJoltVec3(norm);
            s.mNormalAxis2 = toJoltVec3(norm);
            if (c.useLimits) {
                s.mLimitsMin = c.minLimit;
                s.mLimitsMax = c.maxLimit;
            }
            if (c.enableMotor) {
                s.mMotorSettings.SetTorqueLimit(c.maxMotorForce);
            }
            auto* hinge = static_cast<::JPH::HingeConstraint*>(s.Create(b1, b2));
            if (hinge && c.enableMotor) {
                hinge->SetMotorState(::JPH::EMotorState::Velocity);
                hinge->SetTargetAngularVelocity(c.motorVelocity);
            }
            return hinge;
        }
        case Component::ConstraintKind::Slider: {
            ::JPH::SliderConstraintSettings s;
            s.mSpace = ::JPH::EConstraintSpace::WorldSpace;
            s.mAutoDetectPoint = c.autoDetectPoint;
            if (!c.autoDetectPoint) {
                s.mPoint1 = ::JPH::RVec3(c.pivotA.x, c.pivotA.y, c.pivotA.z);
                s.mPoint2 = ::JPH::RVec3(c.pivotA.x, c.pivotA.y, c.pivotA.z);
            }
            s.SetSliderAxis(toJoltVec3(axis));
            if (c.useLimits) {
                s.mLimitsMin = c.minLimit;
                s.mLimitsMax = c.maxLimit;
            }
            if (c.enableMotor) {
                s.mMotorSettings.SetForceLimit(c.maxMotorForce);
            }
            auto* slider = static_cast<::JPH::SliderConstraint*>(s.Create(b1, b2));
            if (slider && c.enableMotor) {
                slider->SetMotorState(::JPH::EMotorState::Velocity);
                slider->SetTargetVelocity(c.motorVelocity);
            }
            return slider;
        }
        case Component::ConstraintKind::Distance: {
            ::JPH::DistanceConstraintSettings s;
            s.mSpace = ::JPH::EConstraintSpace::WorldSpace;
            s.mPoint1 = ::JPH::RVec3(c.pivotA.x, c.pivotA.y, c.pivotA.z);
            s.mPoint2 = ::JPH::RVec3(c.pivotB.x, c.pivotB.y, c.pivotB.z);
            s.mMinDistance = c.minDistance;
            s.mMaxDistance = c.maxDistance;
            if (c.frequency > 0.0f) {
                s.mLimitsSpringSettings.mMode = ::JPH::ESpringMode::FrequencyAndDamping;
                s.mLimitsSpringSettings.mFrequency = c.frequency;
                s.mLimitsSpringSettings.mDamping = c.damping;
            }
            return s.Create(b1, b2);
        }
        }
        return nullptr;
    };

    ::JPH::Ref<::JPH::Constraint> created;
    auto& lockInterface = phys.getPhysicsSystem().GetBodyLockInterface();
    if (idB.IsInvalid()) {
        ::JPH::BodyLockWrite lockA(lockInterface, idA);
        if (lockA.Succeeded()) {
            created = buildFromBodies(lockA.GetBody(), ::JPH::Body::sFixedToWorld);
        }
    } else {
        ::JPH::BodyID ids[2] = {idA, idB};
        ::JPH::BodyLockMultiWrite lock(lockInterface, ids, 2);
        ::JPH::Body* b1 = lock.GetBody(0);
        ::JPH::Body* b2 = lock.GetBody(1);
        if (b1 && b2) {
            created = buildFromBodies(*b1, *b2);
        }
    }

    if (created) {
        phys.getPhysicsSystem().AddConstraint(created.GetPtr());
    }
    return created;
}

} // namespace Lu::Core
