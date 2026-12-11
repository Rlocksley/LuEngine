#pragma once

#include "Global.hpp"
#include "flecs.h"
#include "PhysicsLayers.hpp"
#include "Physics.hpp"

#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>
#include <Jolt/Physics/Character/Character.h>
#include <Jolt/Physics/Character/CharacterVirtual.h>

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace Lu::Component {

// -----------------------------------------------------------------------------
// Shared Character ECS Contract (Phase 5.1)
// Works identically with BOTH CharacterRigidBody (JPH::Character) and
// CharacterVirtual (JPH::CharacterVirtual).
// -----------------------------------------------------------------------------
enum class CharacterGroundState : uint8_t {
    OnGround = 0,
    OnSteepGround,
    NotSupported,
    InAir
};

// Command component written by Player controller, AI, or NavAgentModule.
struct CharacterInput {
    glm::vec3 moveDirection{0.0f}; // World-space XZ (Y ignored)
    bool      wantsRun{false};
    bool      wantsJump{false};
    bool      wantsCrouch{false};
    float     yaw{0.0f};           // Facing radians around +Y (forward = +Z rotated by yaw)

    glm::vec3 teleportTarget{0.0f};
    bool      hasTeleport{false};
    glm::vec3 pendingImpulse{0.0f}; // One-shot knockback / jump-pad velocity delta

    void setMove(const glm::vec3& worldDir, bool run = false) {
        moveDirection = glm::vec3(worldDir.x, 0.0f, worldDir.z);
        wantsRun = run;
    }
    void stop() { moveDirection = glm::vec3(0.0f); wantsRun = false; }
    void turn(float radians) { yaw += radians; }
    void jump() { wantsJump = true; }
    void setCrouch(bool crouch) { wantsCrouch = crouch; }
    glm::vec3 forward() const { return glm::vec3(std::sin(yaw), 0.0f, std::cos(yaw)); }
    void moveForward(bool run = false) { setMove(forward(), run); }
    void teleport(const glm::vec3& feetPos) { teleportTarget = feetPos; hasTeleport = true; }
    void applyImpulse(const glm::vec3& deltaVel) { pendingImpulse += deltaVel; }
};

// Live-tunable locomotion parameters (optional: defaults used if omitted).
struct CharacterTuning {
    float maxWalkSpeed{2.5f};
    float maxRunSpeed{6.0f};
    float crouchSpeed{1.4f};
    float acceleration{16.0f};
    float deceleration{20.0f};
    float jumpSpeed{6.5f};
    float coyoteTime{0.12f};
    float jumpBufferTime{0.12f};
    float airControl{0.35f};
    float turnSpeed{8.0f};
    bool  faceMoveDirection{false};
    float maxSlopeDegrees{50.0f};
};

// Read-only runtime feedback written in PostPhysics for AnimationStateMachine,
// CharacterCamera, NavAgentModule, and gameplay systems.
struct CharacterState {
    glm::vec3            velocity{0.0f};
    float                moveSpeed{0.0f};
    bool                 isRunning{false};
    bool                 isCrouching{false};
    CharacterGroundState groundState{CharacterGroundState::InAir};
    bool                 onGround{false};
    glm::vec3            groundNormal{0.0f, 1.0f, 0.0f};
    glm::vec3            groundVelocity{0.0f};
    flecs::entity_t      groundEntity{0};
    float                yaw{0.0f};

    // Internal simulation timers
    float coyoteTimer{0.0f};
    float jumpBufferTimer{0.0f};
    float verticalSpeed{0.0f};
};

// -----------------------------------------------------------------------------
// Rigid Body Character (JPH::Character) — Phase 5.2
// Real Jolt rigid body in the solver: native broadphase participation, native
// sensors & raycasts, two-way momentum exchange, ideal for NPCs / enemies.
// -----------------------------------------------------------------------------
struct CharacterRigidBodyDesc {
    float        standingRadius{0.35f};
    float        standingHalfHeight{0.55f};  // Total standing height = 2*(halfHeight + radius)
    float        crouchingHalfHeight{0.22f}; // Total crouching height = 2*(crouchingHalfHeight + radius)
    float        mass{70.0f};
    float        friction{0.5f};
    float        gravityFactor{1.0f};
    float        maxSlopeDegrees{50.0f};
    float        maxSeparationDistance{0.05f}; // Passed to Character::PostSimulation
    PhysicsLayer layer{PhysicsLayer::kInvalid};
};

struct CharacterRigidBody {
    ::JPH::Ref<::JPH::Character> character;
    ::JPH::ShapeRefC             standingShape;
    ::JPH::ShapeRefC             crouchingShape;
    bool                         isCrouching{false};
};

// -----------------------------------------------------------------------------
// Upgraded Virtual Character (JPH::CharacterVirtual) — Phase 5.3
// Crisp stair-stepping, floor-sticking, zero solver jitter, optional inner rigid
// body for broadphase raycasts/sensors, and Character-vs-Character collisions.
// -----------------------------------------------------------------------------
struct CharacterVirtualDesc {
    float        standingRadius{0.35f};
    float        standingHalfHeight{0.55f};
    float        crouchingHalfHeight{0.22f};
    float        mass{70.0f};
    float        maxStrength{100.0f};
    float        maxSlopeDegrees{50.0f};
    float        stepUpHeight{0.4f};
    float        stickToFloorDistance{0.5f};
    float        predictiveContactDistance{0.1f};
    bool         enableInnerBody{true}; // Registers mInnerBodyShape in Jolt broadphase!
    PhysicsLayer layer{PhysicsLayer::kInvalid};
};

struct CharacterVirtual {
    ::JPH::Ref<::JPH::CharacterVirtual> character;
    ::JPH::ShapeRefC                    standingShape;
    ::JPH::ShapeRefC                    crouchingShape;
    ::JPH::BodyID                       innerBodyId{};
    bool                                isCrouching{false};
};

struct CharacterDirty {};

} // namespace Lu::Component

namespace Lu::Core {

inline Component::CharacterGroundState toCharacterGroundState(::JPH::CharacterBase::EGroundState gs) {
    using E = ::JPH::CharacterBase::EGroundState;
    switch (gs) {
    case E::OnGround:      return Component::CharacterGroundState::OnGround;
    case E::OnSteepGround: return Component::CharacterGroundState::OnSteepGround;
    case E::NotSupported:  return Component::CharacterGroundState::NotSupported;
    case E::InAir:         return Component::CharacterGroundState::InAir;
    }
    return Component::CharacterGroundState::InAir;
}

inline ::JPH::ShapeRefC makeFeetOriginCapsule(float radius, float halfHeight) {
    const float r = std::max(radius, 0.05f);
    const float h = std::max(halfHeight, 0.01f);
    const float lift = h + r;
    ::JPH::RefConst<::JPH::Shape> cap = new ::JPH::CapsuleShape(h, r);
    auto res = ::JPH::RotatedTranslatedShapeSettings(
        ::JPH::Vec3(0.0f, lift, 0.0f), ::JPH::Quat::sIdentity(), cap).Create();
    return res.HasError() ? nullptr : res.Get();
}

// Shared locomotion velocity computation used by both CharacterRigidBody and CharacterVirtual.
inline glm::vec3 computeCharacterSubstepVelocity(
    Component::CharacterInput& in,
    const Component::CharacterTuning& tuning,
    Component::CharacterState& st,
    bool isGrounded,
    const glm::vec3& groundVel,
    const glm::vec3& gravity,
    float dt) {

    const float inputLen = glm::length(glm::vec3(in.moveDirection.x, 0.0f, in.moveDirection.z));
    const bool hasInput = inputLen > 1e-4f;
    const glm::vec3 dir = hasInput ? glm::vec3(in.moveDirection.x, 0.0f, in.moveDirection.z) / inputLen : glm::vec3(0.0f);

    if (tuning.faceMoveDirection && hasInput) {
        const float targetYaw = std::atan2(dir.x, dir.z);
        const float delta = std::remainder(targetYaw - in.yaw, 6.28318530718f);
        const float maxStep = tuning.turnSpeed * dt;
        in.yaw += std::clamp(delta, -maxStep, maxStep);
    }
    st.yaw = in.yaw;

    // Coyote time & jump buffer
    if (isGrounded) st.coyoteTimer = tuning.coyoteTime;
    else            st.coyoteTimer = std::max(0.0f, st.coyoteTimer - dt);

    if (in.wantsJump) {
        st.jumpBufferTimer = tuning.jumpBufferTime;
        in.wantsJump = false;
    } else {
        st.jumpBufferTimer = std::max(0.0f, st.jumpBufferTimer - dt);
    }

    // Horizontal speed
    st.isRunning = hasInput && in.wantsRun && !st.isCrouching;
    const float maxSpd = st.isCrouching
        ? tuning.crouchSpeed
        : (st.isRunning ? tuning.maxRunSpeed : tuning.maxWalkSpeed);
    const float targetSpeed = hasInput ? maxSpd * std::min(inputLen, 1.0f) : 0.0f;
    const float accelRate = (targetSpeed > st.moveSpeed ? tuning.acceleration : tuning.deceleration)
                          * (isGrounded ? 1.0f : tuning.airControl);
    if (st.moveSpeed < targetSpeed) st.moveSpeed = std::min(st.moveSpeed + accelRate * dt, targetSpeed);
    else                            st.moveSpeed = std::max(st.moveSpeed - accelRate * dt, targetSpeed);

    glm::vec3 horizDir = hasInput ? dir : in.forward();
    if (!hasInput && st.moveSpeed < 1e-3f) horizDir = glm::vec3(0.0f);

    glm::vec3 vel(horizDir.x * st.moveSpeed, st.verticalSpeed, horizDir.z * st.moveSpeed);
    if (isGrounded) {
        // Inherit moving platform horizontal velocity while grounded
        vel.x += groundVel.x;
        vel.z += groundVel.z;
        vel.y = std::max(0.0f, groundVel.y);
    } else {
        vel.y += gravity.y * dt;
    }

    // Consume buffered jump if within coyote window
    if (st.jumpBufferTimer > 0.0f && st.coyoteTimer > 0.0f) {
        vel.y = tuning.jumpSpeed;
        st.jumpBufferTimer = 0.0f;
        st.coyoteTimer = 0.0f;
    }

    // Apply one-shot knockback / jump-pad impulse
    if (glm::dot(in.pendingImpulse, in.pendingImpulse) > 1e-8f) {
        vel += in.pendingImpulse;
        in.pendingImpulse = glm::vec3(0.0f);
    }

    st.verticalSpeed = vel.y;
    return vel;
}

} // namespace Lu::Core
