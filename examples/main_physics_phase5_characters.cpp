// Phase 5 Physics Test & Interactive Demo: Rigid Body Character & Virtual Character
//   - Shared CharacterInput / CharacterTuning / CharacterState ECS contract
//   - Rigid Body Character (JPH::Character) with PostSimulation, native broadphase, knockback, crouch
//   - Upgraded Virtual Character (JPH::CharacterVirtual) with fixed-step interpolation,
//     mInnerBodyShape (native raycasts & sensors), CharacterVsCharacterCollisionSimple,
//     WalkStairs, StickToFloor, and crouch with ceiling headroom check
//   - Moving kinematic platform riding for both character types
//
// Usage:
//   lu_physics_phase5_characters.exe            -> Interactive 3D Vulkan demo (Tab switches character)
//   lu_physics_phase5_characters.exe --headless -> Automated headless verification suite

#include "App.hpp"
#include "Shape.hpp"
#include "FlyingCamera.hpp"
#include "PhysicsDebugModule.hpp"

#include <cmath>
#include <cstring>
#include <iostream>
#include <memory>
#include <vector>

namespace {

struct Phase5Layers {
    Lu::PhysicsLayer StaticEnv;
    Lu::PhysicsLayer DynamicProp;
    Lu::PhysicsLayer KinematicPlat;
    Lu::PhysicsLayer Character;
    Lu::PhysicsLayer Trigger;
};

struct Phase5LayersModule {
    explicit Phase5LayersModule(flecs::world& world) {
        auto& reg = world.ensure<Lu::Component::PhysicsLayerRegistry>();
        Phase5Layers L{
            .StaticEnv     = reg.define("StaticEnv",     Lu::BroadPhaseKind::NonMoving),
            .DynamicProp   = reg.define("DynamicProp",   Lu::BroadPhaseKind::Moving),
            .KinematicPlat = reg.define("KinematicPlat", Lu::BroadPhaseKind::Moving),
            .Character     = reg.define("Character",     Lu::BroadPhaseKind::Moving),
            .Trigger       = reg.define("Trigger",       Lu::BroadPhaseKind::Sensor),
        };
        reg.allow(L.StaticEnv,     L.DynamicProp);
        reg.allow(L.StaticEnv,     L.Character);
        reg.allow(L.DynamicProp,   L.DynamicProp);
        reg.allow(L.DynamicProp,   L.KinematicPlat);
        reg.allow(L.DynamicProp,   L.Character);
        reg.allow(L.KinematicPlat, L.Character);
        reg.allow(L.Character,     L.Character);
        reg.allow(L.Trigger,       L.Character);

        reg.setDefaultStaticLayer(L.StaticEnv);
        reg.setDefaultDynamicLayer(L.DynamicProp);
        reg.setDefaultSensorLayer(L.Trigger);
        world.set<Phase5Layers>(L);
    }
};

#define P5_CHECK(cond, msg)                                                                 \
    do {                                                                                    \
        if (!(cond)) {                                                                      \
            std::cerr << "[FAIL] " << msg << " (" << __FILE__ << ":" << __LINE__ << ")\n";  \
            return 1;                                                                       \
        }                                                                                   \
    } while (0)

int runHeadlessSuite() {
    using namespace Lu::Component;
    std::cout << "=== LuEngine Physics Phase 5 Headless Verification ===\n";

    flecs::world world;
    world.import<Lu::Module::PhysicsModule>();
    world.import<Phase5LayersModule>();
    const auto& L = world.get<Phase5Layers>();

    // Main floor
    world.entity("Floor")
        .set<Transform>({{0.0f, -0.5f, 0.0f}, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}})
        .set<RigidBodyDesc>({.shape = ShapeKind::Box, .kind = BodyKind::Static, .halfExtents = {50.0f, 0.5f, 50.0f}, .layer = L.StaticEnv});

    // 1. Spawn a RigidBody Character (JPH::Character) and a Virtual Character (JPH::CharacterVirtual)
    //    sharing the exact same CharacterInput / CharacterTuning contract!
    CharacterTuning sharedTuning{
        .maxWalkSpeed = 4.0f,
        .maxRunSpeed = 7.0f,
        .crouchSpeed = 2.0f,
        .acceleration = 35.0f,
        .deceleration = 35.0f,
        .jumpSpeed = 6.5f,
    };

    auto rbChar = world.entity("RigidBodyHero")
        .set<Transform>({{-4.0f, 0.1f, 0.0f}, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}})
        .set<CharacterRigidBodyDesc>({.standingRadius = 0.35f, .standingHalfHeight = 0.55f, .crouchingHalfHeight = 0.22f, .layer = L.Character})
        .set<CharacterTuning>(sharedTuning);

    auto virtChar = world.entity("VirtualHero")
        .set<Transform>({{4.0f, 0.1f, 0.0f}, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}})
        .set<CharacterVirtualDesc>({.standingRadius = 0.35f, .standingHalfHeight = 0.55f, .crouchingHalfHeight = 0.22f, .stepUpHeight = 0.4f, .enableInnerBody = true, .layer = L.Character})
        .set<CharacterTuning>(sharedTuning);

    // 2. Staircase in front of VirtualHero (+Z at x = 4): 4 steps of 0.25m height, 0.6m depth
    for (int i = 0; i < 4; ++i) {
        const float h = (i + 1) * 0.25f;
        world.entity()
            .set<Transform>({{4.0f, h * 0.5f, 2.0f + i * 0.6f}, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}})
            .set<RigidBodyDesc>({.shape = ShapeKind::Box, .kind = BodyKind::Static, .halfExtents = {1.2f, h * 0.5f, 0.3f}, .layer = L.StaticEnv});
    }
    // Top landing deck (y = 1.0)
    world.entity("StairTop")
        .set<Transform>({{4.0f, 0.5f, 6.0f}, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}})
        .set<RigidBodyDesc>({.shape = ShapeKind::Box, .kind = BodyKind::Static, .halfExtents = {2.0f, 0.5f, 2.0f}, .layer = L.StaticEnv});

    // 3. Low ceiling tunnel at z = 3.5..6.5 for RigidBodyHero (x = -4), ceiling bottom at y = 1.35m
    //    Standing height = 2*(0.55+0.35) = 1.80m (too tall!), Crouching height = 2*(0.22+0.35) = 1.14m (fits!)
    world.entity("LowCeiling")
        .set<Transform>({{-4.0f, 1.60f, 5.0f}, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}})
        .set<RigidBodyDesc>({.shape = ShapeKind::Box, .kind = BodyKind::Static, .halfExtents = {2.0f, 0.25f, 1.5f}, .layer = L.StaticEnv});

    // 4. Native Raycast & Sensor test against BOTH characters
    auto sensorRB = world.entity("SensorRB")
        .set<Transform>({{-4.0f, 1.0f, 1.5f}, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}})
        .set<PhysicsSensor>({.shape = ShapeKind::Box, .motionKind = static_cast<uint8_t>(BodyKind::Static), .halfExtents = {1.0f, 1.0f, 0.5f}, .layer = L.Trigger});
    auto sensorVirt = world.entity("SensorVirt")
        .set<Transform>({{4.0f, 1.0f, 1.2f}, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}})
        .set<PhysicsSensor>({.shape = ShapeKind::Box, .motionKind = static_cast<uint8_t>(BodyKind::Static), .halfExtents = {1.0f, 1.0f, 0.5f}, .layer = L.Trigger});

    auto rayAtRB = world.entity("RayRB")
        .add<PhysicsRayCast>()
        .set<PhysicsRay>({.origin = {-4.0f, 0.9f, -3.0f}, .direction = {0.0f, 0.0f, 1.0f}, .maxDistance = 10.0f, .layerMask = Lu::PhysicsLayerMask::of(L.Character)})
        .set<PhysicsRayHit>({});
    auto rayAtVirt = world.entity("RayVirt")
        .add<PhysicsRayCast>()
        .set<PhysicsRay>({.origin = {4.0f, 0.9f, -3.0f}, .direction = {0.0f, 0.0f, 1.0f}, .maxDistance = 10.0f, .layerMask = Lu::PhysicsLayerMask::of(L.Character)})
        .set<PhysicsRayHit>({});

    // Build & settle
    for (int i = 0; i < 10; ++i) world.progress(1.0f / 60.0f);
    P5_CHECK(rbChar.has<CharacterRigidBody>() && virtChar.has<CharacterVirtual>(), "Both characters must initialize cleanly");
    P5_CHECK(rbChar.get<CharacterState>().onGround && virtChar.get<CharacterState>().onGround, "Both characters must stand on ground");
    P5_CHECK(rayAtRB.get<PhysicsRayHit>().hit && rayAtRB.get<PhysicsRayHit>().entity == rbChar.id(),
             "Raycast must natively hit CharacterRigidBody");
    P5_CHECK(rayAtVirt.get<PhysicsRayHit>().hit && rayAtVirt.get<PhysicsRayHit>().entity == virtChar.id(),
             "Raycast must natively hit CharacterVirtual via mInnerBodyShape");

    // Walk VirtualHero up the stairs AND RigidBodyHero crouched into the low tunnel!
    bool rbHitSensor = false, virtHitSensor = false;
    bool verifiedCeilingBlock = false;
    for (int i = 0; i < 130; ++i) {
        virtChar.get_mut<CharacterInput>().setMove({0.0f, 0.0f, 1.0f}, false);
        auto& rbIn = rbChar.get_mut<CharacterInput>();
        rbIn.setMove({0.0f, 0.0f, 1.0f}, false);
        rbIn.setCrouch(i >= 10 && i < 105); // Crouch entering tunnel (z=3.5..6.5), release crouch while STILL under ceiling!
        world.progress(1.0f / 60.0f);
        if (sensorRB.has<Overlapping>(rbChar))     rbHitSensor = true;
        if (sensorVirt.has<Overlapping>(virtChar)) virtHitSensor = true;

        // At frame 115, RigidBodyHero is inside tunnel (z ~ 4.2..5.5) with wantsCrouch=false -> must STAY crouched!
        if (i == 115) {
            const float z = rbChar.get<Transform>().position.z;
            P5_CHECK(z > 3.6f && z < 6.4f, "RigidBodyHero should be under low ceiling at frame 115");
            P5_CHECK(rbChar.get<CharacterState>().isCrouching,
                     "CharacterRigidBody must stay crouched when ceiling blocks standing up");
            verifiedCeilingBlock = true;
        }
    }
    P5_CHECK(verifiedCeilingBlock, "Expected ceiling-blocked standup check to run");

    const float virtY = virtChar.get<Transform>().position.y;
    const float rbZ = rbChar.get<Transform>().position.z;
    std::cout << "  [Locomotion] VirtualHero stairTopY=" << virtY << " RigidBodyHero tunnelZ=" << rbZ
              << " sensors=(" << rbHitSensor << "," << virtHitSensor << ")\n";
    P5_CHECK(virtY > 0.90f, "CharacterVirtual WalkStairs must climb 1.0m staircase");
    P5_CHECK(rbZ > 3.8f, "CharacterRigidBody must crouch-walk into low tunnel");
    P5_CHECK(rbHitSensor && virtHitSensor, "Both CharacterRigidBody and CharacterVirtual must trigger PhysicsSensor Overlapping");

    // Walk RigidBodyHero out of tunnel (past z = 6.85) -> must automatically stand back up!
    for (int i = 0; i < 120; ++i) {
        auto& rbIn = rbChar.get_mut<CharacterInput>();
        rbIn.setMove({0.0f, 0.0f, 1.0f}, false);
        rbIn.setCrouch(false);
        world.progress(1.0f / 60.0f);
    }
    P5_CHECK(!rbChar.get<CharacterState>().isCrouching, "CharacterRigidBody must stand up automatically after exiting low tunnel");

    // 5. Jump & Knockback impulse verification
    rbChar.get_mut<CharacterInput>().stop();
    virtChar.get_mut<CharacterInput>().stop();
    rbChar.get_mut<CharacterInput>().jump();
    virtChar.get_mut<CharacterInput>().applyImpulse({0.0f, 7.0f, 0.0f});
    for (int i = 0; i < 10; ++i) world.progress(1.0f / 60.0f);
    P5_CHECK(!rbChar.get<CharacterState>().onGround, "CharacterRigidBody must become airborne after jump()");
    P5_CHECK(!virtChar.get<CharacterState>().onGround, "CharacterVirtual must become airborne after applyImpulse()");

    // 6. Character-vs-Character collision (two CharacterVirtuals walking straight into each other)
    auto cvA = world.entity("CharVirtA")
        .set<Transform>({{-15.0f, 0.1f, -10.0f}, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}})
        .set<CharacterVirtualDesc>({.standingRadius = 0.4f, .standingHalfHeight = 0.5f, .layer = L.Character})
        .set<CharacterTuning>(sharedTuning);
    auto cvB = world.entity("CharVirtB")
        .set<Transform>({{-12.0f, 0.1f, -10.0f}, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}})
        .set<CharacterVirtualDesc>({.standingRadius = 0.4f, .standingHalfHeight = 0.5f, .layer = L.Character})
        .set<CharacterTuning>(sharedTuning);
    world.progress(1.0f / 60.0f);

    for (int i = 0; i < 60; ++i) {
        cvA.get_mut<CharacterInput>().setMove({ 1.0f, 0.0f, 0.0f}, false);
        cvB.get_mut<CharacterInput>().setMove({-1.0f, 0.0f, 0.0f}, false);
        world.progress(1.0f / 60.0f);
    }
    const float sep = std::abs(cvB.get<Transform>().position.x - cvA.get<Transform>().position.x);
    std::cout << "  [CharVsChar] xA=" << cvA.get<Transform>().position.x
              << " xB=" << cvB.get<Transform>().position.x << " sep=" << sep << "m (2*r=0.80m)\n";
    P5_CHECK(sep >= 0.72f, "CharacterVsCharacterCollisionSimple must prevent two CharacterVirtuals from passing through each other");

    // 7. Moving Kinematic Platform riding for BOTH character types
    auto plat = world.entity("MovingPlatform")
        .set<Transform>({{20.0f, 0.25f, -10.0f}, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}})
        .set<RigidBodyDesc>({.shape = ShapeKind::Box, .kind = BodyKind::Kinematic, .halfExtents = {3.0f, 0.25f, 3.0f}, .layer = L.KinematicPlat});
    rbChar.get_mut<CharacterInput>().teleport({19.0f, 0.55f, -10.0f});
    virtChar.get_mut<CharacterInput>().teleport({21.0f, 0.55f, -10.0f});
    for (int i = 0; i < 15; ++i) world.progress(1.0f / 60.0f);

    const float rbStartX = rbChar.get<Transform>().position.x;
    const float virtStartX = virtChar.get<Transform>().position.x;
    for (int i = 0; i < 45; ++i) {
        plat.get_mut<Transform>().position.x += 0.06f;
        world.progress(1.0f / 60.0f);
    }
    const float rbDeltaX = rbChar.get<Transform>().position.x - rbStartX;
    const float virtDeltaX = virtChar.get<Transform>().position.x - virtStartX;
    std::cout << "  [PlatformRide] rbDeltaX=" << rbDeltaX << "m virtDeltaX=" << virtDeltaX << "m (platDeltaX=2.70m)\n";
    P5_CHECK(rbDeltaX > 1.8f, "CharacterRigidBody must ride moving kinematic platform");
    P5_CHECK(virtDeltaX > 1.8f, "CharacterVirtual must ride moving kinematic platform");

    std::cout << "[PASS] All Phase 5 headless assertions succeeded!\n";
    return 0;
}

// -----------------------------------------------------------------------------
// Interactive 3D Vulkan Demo (Tab switches between RigidBody & Virtual Character)
// -----------------------------------------------------------------------------
struct Phase5InteractiveModule {
    explicit Phase5InteractiveModule(flecs::world& world) {
        using namespace Lu::Component;
        world.import<Lu::Module::FlyingCamera>();

        const auto& L = world.get<Phase5Layers>();
        const auto cubeMesh = world.lookup("Mesh::Cube");
        const auto pipe     = world.lookup("MeshPipe::Simple");

        const glm::vec3 camPos{0.0f, 11.0f, -18.0f};
        world.entity("Camera")
            .set<Transform>({camPos, glm::vec3(0.0f), glm::vec3(1.0f)})
            .add<InputState>()
            .set<FlyingCamera>({
                .position      = camPos,
                .angle         = FlyingCamera::lookAt(camPos, {0.0f, 1.5f, 3.0f}),
                .speed         = 14.0f,
                .rotationSpeed = 0.004f,
                .fov           = glm::radians(60.0f),
                .nearClip      = 0.1f,
                .farClip       = 300.0f,
                .direction     = glm::normalize(glm::vec3(0.0f, 1.5f, 3.0f) - camPos),
            });

        auto sunParent = world.entity("SunParent")
            .set<Transform>(Transform({0.0f, 25.0f, 0.0f}, {-0.8f, 0.4f, 0.0f}, {1.0f, 1.0f, 1.0f}))
            .add<TransformGpu>();
        world.entity("Sun").child_of(sunParent)
            .set<Light>({.type = Lu::LightType::Directional, .color = {1.0f, 0.97f, 0.92f}, .intensity = 2.2f});

        // Floor
        auto floor = world.entity("Floor")
            .set<Transform>(Transform({0.0f, -0.5f, 0.0f}, {0.0f, 0.0f, 0.0f}, {44.0f, 1.0f, 44.0f}))
            .add<TransformGpu>()
            .set<RigidBodyDesc>({.shape = ShapeKind::Box, .kind = BodyKind::Static, .halfExtents = {22.0f, 0.5f, 22.0f}, .layer = L.StaticEnv});
        Material floorMat{}; floorMat.albedo = {0.25f, 0.28f, 0.32f, 1.0f}; floorMat.ambient = {0.08f, 0.09f, 0.10f, 1.0f};
        world.entity("FloorVisual").child_of(floor).set<Mesh>({cubeMesh, pipe}).set<Material>(floorMat);

        // Staircase (right)
        for (int i = 0; i < 6; ++i) {
            const float h = (i + 1) * 0.25f;
            world.entity()
                .set<Transform>(Transform({5.0f, h * 0.5f, 2.0f + i * 0.65f}, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}))
                .set<RigidBodyDesc>({.shape = ShapeKind::Box, .kind = BodyKind::Static, .halfExtents = {1.5f, h * 0.5f, 0.32f}, .layer = L.StaticEnv});
        }

        // Low crouch tunnel (left)
        world.entity("LowTunnelCeiling")
            .set<Transform>(Transform({-5.0f, 1.6f, 4.0f}, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}))
            .set<RigidBodyDesc>({.shape = ShapeKind::Box, .kind = BodyKind::Static, .halfExtents = {2.0f, 0.25f, 2.5f}, .layer = L.StaticEnv});

        // Moving kinematic platform (center-back)
        auto platform = world.entity("MovingPlatform")
            .set<Transform>(Transform({0.0f, 0.25f, 10.0f}, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}))
            .set<RigidBodyDesc>({.shape = ShapeKind::Box, .kind = BodyKind::Kinematic, .halfExtents = {2.5f, 0.25f, 2.5f}, .layer = L.KinematicPlat});

        // Pushable crates + Sensor gate
        for (int i = 0; i < 4; ++i) {
            world.entity()
                .set<Transform>(Transform({-1.5f + i * 1.0f, 0.55f, 4.0f}, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}))
                .set<RigidBodyDesc>({.shape = ShapeKind::Box, .kind = BodyKind::Dynamic, .halfExtents = {0.4f, 0.4f, 0.4f}, .mass = 8.0f, .layer = L.DynamicProp});
        }
        world.entity("TriggerGate")
            .set<Transform>(Transform({0.0f, 1.5f, -3.0f}, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}))
            .set<PhysicsSensor>({.shape = ShapeKind::Box, .motionKind = static_cast<uint8_t>(BodyKind::Static), .halfExtents = {2.0f, 1.5f, 1.0f}, .layer = L.Trigger});

        // Both characters!
        CharacterTuning tuning{.maxWalkSpeed = 4.5f, .maxRunSpeed = 8.0f, .crouchSpeed = 2.2f, .jumpSpeed = 6.8f, .faceMoveDirection = true};
        auto rbHero = world.entity("RigidBodyHero")
            .set<Transform>(Transform({-2.5f, 0.2f, -5.0f}, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}))
            .set<CharacterRigidBodyDesc>({.layer = L.Character})
            .set<CharacterTuning>(tuning);

        auto virtHero = world.entity("VirtualHero")
            .set<Transform>(Transform({2.5f, 0.2f, -5.0f}, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}))
            .set<CharacterVirtualDesc>({.enableInnerBody = true, .layer = L.Character})
            .set<CharacterTuning>(tuning);

        auto controlVirtual = std::make_shared<bool>(true);
        auto simTime = std::make_shared<float>(0.0f);

        std::cout << "\n=== Phase 5 Characters Demo Controls ===\n"
                  << "  WASD + RMB  : Fly camera\n"
                  << "  Arrow Keys  : Move active character (Shift=Run, Space=Jump, C=Crouch)\n"
                  << "  Tab         : Switch control between VirtualHero (orange) and RigidBodyHero (gold)\n"
                  << "  K           : Apply knockback impulse to active character\n\n";

        world.system<const InputState>("Phase5DemoController")
            .kind(flecs::OnUpdate)
            .each([rbHero, virtHero, platform, controlVirtual, simTime](flecs::iter& it, size_t, const InputState& in) {
                *simTime += it.delta_time();
                if (auto* ptf = platform.try_get_mut<Transform>()) {
                    ptf->position.x = std::sin(*simTime * 1.1f) * 4.5f;
                }

                if (in.keys[GLFW_KEY_TAB].pressedThisFrame) {
                    *controlVirtual = !*controlVirtual;
                    std::cout << "[Demo] Active character: " << (*controlVirtual ? "VirtualHero (JPH::CharacterVirtual)" : "RigidBodyHero (JPH::Character)") << "\n";
                }

                flecs::entity active = *controlVirtual ? virtHero : rbHero;
                flecs::entity idle   = *controlVirtual ? rbHero : virtHero;
                if (auto* idleIn = idle.try_get_mut<CharacterInput>()) idleIn->stop();

                if (auto* cin = active.try_get_mut<CharacterInput>()) {
                    glm::vec3 dir(0.0f);
                    if (in.keys[GLFW_KEY_UP].down)    dir.z += 1.0f;
                    if (in.keys[GLFW_KEY_DOWN].down)  dir.z -= 1.0f;
                    if (in.keys[GLFW_KEY_LEFT].down)  dir.x -= 1.0f;
                    if (in.keys[GLFW_KEY_RIGHT].down) dir.x += 1.0f;
                    cin->setMove(dir, in.keys[GLFW_KEY_LEFT_SHIFT].down);
                    cin->setCrouch(in.keys[GLFW_KEY_C].down);
                    if (in.keys[GLFW_KEY_SPACE].pressedThisFrame) cin->jump();
                    if (in.keys[GLFW_KEY_K].pressedThisFrame) {
                        cin->applyImpulse({0.0f, 6.0f, -6.0f});
                        std::cout << "[Demo] Applied knockback impulse!\n";
                    }
                }
            });
    }
};

} // namespace

int main(int argc, char** argv) {
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--headless") == 0) {
            return runHeadlessSuite();
        }
    }

    Lu::App("LuEngine — Physics Phase 5 Rigid Body Character & Virtual Character", false, 1280, 720)
        .registerMeshPipe(Lu::GraphicsPipelineConfig{
            .name           = "MeshPipe::Simple",
            .capacity       = 4096,
            .vertexShader   = "shader/mesh_basic.vert.spv",
            .fragmentShader = "shader/mesh_pbr.frag.spv",
            .cullMode       = VK_CULL_MODE_NONE,
        })
        .registerShape("Mesh::Cube", Lu::Shape::Cube{.halfSize = glm::vec3(0.5f)})
        .importModule<Phase5LayersModule>()
        .importModule<Lu::Module::PhysicsDebug>()
        .importModule<Phase5InteractiveModule>()
        .run();

    return 0;
}
