// Phase 3 Physics Test & Interactive Demo: Dedicated Sensor & Trigger System
//   - Dedicated PhysicsSensor component (Static, Kinematic, Dynamic)
//   - Static sensor detecting Dynamic, Kinematic, AND CharacterVirtual (CharacterCapsule) entities
//   - SensorFilter: PhysicsLayerMask, motion-type filters, ECS requiredTag
//   - Persistent (Overlapping, other) + 1-frame (SensorEnter, other) / (SensorExit, other)
//   - Fast LinearCast projectile passing through thin sensor wall
//   - Teardown reconciliation emitting SensorExit & removing stale Overlapping pairs
//   - One-shot PhysicsOverlapQuery -> PhysicsOverlapResult AoE pulse
//
// Usage:
//   lu_physics_phase3_sensors.exe            -> Interactive 3D Vulkan demo
//   lu_physics_phase3_sensors.exe --headless -> Automated headless verification suite

#include "App.hpp"
#include "Shape.hpp"
#include "FlyingCamera.hpp"
#include "CharacterCapsule.hpp"
#include "PhysicsDebugModule.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iostream>
#include <memory>
#include <vector>

namespace {

struct PlayerTag {};
struct CrateTag {};

struct Phase3Layers {
    Lu::PhysicsLayer StaticEnv;
    Lu::PhysicsLayer DynamicProp;
    Lu::PhysicsLayer KinematicPlat;
    Lu::PhysicsLayer Player;
    Lu::PhysicsLayer Projectile;
    Lu::PhysicsLayer Trigger;
};

struct Phase3LayersModule {
    explicit Phase3LayersModule(flecs::world& world) {
        auto& reg = world.ensure<Lu::Component::PhysicsLayerRegistry>();
        Phase3Layers L{
            .StaticEnv     = reg.define("StaticEnv",     Lu::BroadPhaseKind::NonMoving),
            .DynamicProp   = reg.define("DynamicProp",   Lu::BroadPhaseKind::Moving),
            .KinematicPlat = reg.define("KinematicPlat", Lu::BroadPhaseKind::Moving),
            .Player        = reg.define("Player",        Lu::BroadPhaseKind::Moving),
            .Projectile    = reg.define("Projectile",    Lu::BroadPhaseKind::Moving),
            .Trigger       = reg.define("Trigger",       Lu::BroadPhaseKind::Sensor),
        };

        reg.allow(L.StaticEnv,     L.DynamicProp);
        reg.allow(L.StaticEnv,     L.Player);
        reg.allow(L.DynamicProp,   L.DynamicProp);
        reg.allow(L.DynamicProp,   L.KinematicPlat);
        reg.allow(L.DynamicProp,   L.Player);

        reg.allow(L.Trigger,       L.DynamicProp);
        reg.allow(L.Trigger,       L.KinematicPlat);
        reg.allow(L.Trigger,       L.Player);
        reg.allow(L.Trigger,       L.Projectile);

        reg.setDefaultStaticLayer(L.StaticEnv);
        reg.setDefaultDynamicLayer(L.DynamicProp);
        reg.setDefaultSensorLayer(L.Trigger);

        world.set<Phase3Layers>(L);
    }
};

#define P3_CHECK(cond, msg)                                                                 \
    do {                                                                                    \
        if (!(cond)) {                                                                      \
            std::cerr << "[FAIL] " << msg << " (" << __FILE__ << ":" << __LINE__ << ")\n";  \
            return 1;                                                                       \
        }                                                                                   \
    } while (0)

int runHeadlessSuite() {
    using namespace Lu::Component;
    std::cout << "=== LuEngine Physics Phase 3 Headless Verification ===\n";

    flecs::world world;
    world.import<Lu::Module::PhysicsModule>();
    world.import<Lu::Module::CharacterCapsuleModule>();
    world.import<Phase3LayersModule>();
    world.component<PlayerTag>();
    world.component<CrateTag>();
    const auto& L = world.get<Phase3Layers>();

    // Floor
    world.entity("Floor")
        .set<Transform>({{0.0f, -0.5f, 0.0f}, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}})
        .set<RigidBodyDesc>({.shape = ShapeKind::Box, .kind = BodyKind::Static, .halfExtents = {40.0f, 0.5f, 40.0f}, .layer = L.StaticEnv});

    // 1. Universal Static Sensor (detects Dynamic, Kinematic, and Characters)
    auto universalZone = world.entity("UniversalZone")
        .set<Transform>({{0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}})
        .set<PhysicsSensor>({
            .shape = ShapeKind::Box,
            .motionKind = static_cast<uint8_t>(BodyKind::Static),
            .halfExtents = {2.0f, 1.5f, 2.0f},
            .layer = L.Trigger,
        });

    // 2. Player-only filtered sensor (layerMask + requiredTag) at the SAME location
    auto playerOnlyZone = world.entity("PlayerOnlyZone")
        .set<Transform>({{0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 0.0f}, {1.0f, 1.5f, 2.0f}})
        .set<PhysicsSensor>({
            .shape = ShapeKind::Box,
            .motionKind = static_cast<uint8_t>(BodyKind::Static),
            .halfExtents = {2.0f, 1.5f, 2.0f},
            .layer = L.Trigger,
            .filter = SensorFilter{
                .targetLayerMask = Lu::PhysicsLayerMask::of(L.Player),
                .detectDynamic = false,
                .detectKinematic = false,
                .detectCharacters = true,
                .requiredTag = world.id<PlayerTag>(),
            },
        });

    // Dynamic crate sliding through x = -4 -> +4
    auto crate = world.entity("SlidingCrate")
        .add<CrateTag>()
        .set<Transform>({{-4.0f, 0.55f, 0.0f}, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}})
        .set<RigidBodyDesc>({
            .shape = ShapeKind::Box,
            .kind = BodyKind::Dynamic,
            .halfExtents = {0.45f, 0.45f, 0.45f},
            .friction = 0.0f,
            .layer = L.DynamicProp,
            .linearVelocity = {8.0f, 0.0f, 0.0f},
        });

    // Kinematic shuttle sweeping through z = -4 -> +4
    auto shuttle = world.entity("KinematicShuttle")
        .set<Transform>({{0.0f, 1.2f, -4.0f}, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}})
        .set<RigidBodyDesc>({
            .shape = ShapeKind::Box,
            .kind = BodyKind::Kinematic,
            .halfExtents = {0.5f, 0.5f, 0.5f},
            .layer = L.KinematicPlat,
        });

    // CharacterVirtual walking through x = -4 -> +4
    auto hero = world.entity("Hero")
        .add<PlayerTag>()
        .set<Transform>({{-4.0f, 0.05f, 0.5f}, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}})
        .set<CharacterCapsule>({
            .radius = 0.35f,
            .halfHeight = 0.55f,
            .layer = static_cast<::JPH::ObjectLayer>(L.Player),
            .maxWalkSpeed = 6.0f,
            .acceleration = 40.0f,
        });

    // Track enter/overlap/exit flags in OnUpdate (before PostFrame clears SensorEnter/SensorExit)
    struct Track {
        bool crateEnter{false}, crateOverlap{false}, crateExit{false};
        bool kinEnter{false}, kinOverlap{false}, kinExit{false};
        bool heroEnter{false}, heroOverlap{false}, heroExit{false};
        bool playerOnlySawHero{false}, playerOnlySawCrate{false}, playerOnlySawKin{false};
    };
    auto track = std::make_shared<Track>();

    world.system("Phase3EventObserver").kind(flecs::OnUpdate)
        .run([track, universalZone, playerOnlyZone, crate, shuttle, hero](flecs::iter& it) {
            while (it.next()) {
                if (universalZone.has<SensorEnter>(crate))  track->crateEnter = true;
                if (universalZone.has<Overlapping>(crate))  track->crateOverlap = true;
                if (universalZone.has<SensorExit>(crate))   track->crateExit = true;

                if (universalZone.has<SensorEnter>(shuttle)) track->kinEnter = true;
                if (universalZone.has<Overlapping>(shuttle)) track->kinOverlap = true;
                if (universalZone.has<SensorExit>(shuttle))  track->kinExit = true;

                if (universalZone.has<SensorEnter>(hero))   track->heroEnter = true;
                if (universalZone.has<Overlapping>(hero))   track->heroOverlap = true;
                if (universalZone.has<SensorExit>(hero))    track->heroExit = true;

                if (playerOnlyZone.has<Overlapping>(hero))    track->playerOnlySawHero = true;
                if (playerOnlyZone.has<Overlapping>(crate))   track->playerOnlySawCrate = true;
                if (playerOnlyZone.has<Overlapping>(shuttle)) track->playerOnlySawKin = true;
            }
        });

    for (int i = 0; i < 120; ++i) {
        shuttle.get_mut<Transform>().position.z = -4.0f + static_cast<float>(i) * 0.08f;
        if (auto* cap = hero.try_get_mut<CharacterCapsule>()) {
            cap->setMove({1.0f, 0.0f, 0.0f}, false);
        }
        world.progress(1.0f / 60.0f);
    }

    std::cout << "  [UniversalZone] crate=(" << track->crateEnter << "," << track->crateOverlap << "," << track->crateExit
              << ") kin=(" << track->kinEnter << "," << track->kinOverlap << "," << track->kinExit
              << ") hero=(" << track->heroEnter << "," << track->heroOverlap << "," << track->heroExit << ")\n";
    P3_CHECK(track->crateEnter && track->crateOverlap && track->crateExit,
             "Static PhysicsSensor must emit Enter, Overlapping, and Exit for Dynamic crate");
    P3_CHECK(track->kinEnter && track->kinOverlap && track->kinExit,
             "Static PhysicsSensor must emit Enter, Overlapping, and Exit for Kinematic body");
    P3_CHECK(track->heroEnter && track->heroOverlap && track->heroExit,
             "Static PhysicsSensor must emit Enter, Overlapping, and Exit for CharacterVirtual");
    P3_CHECK(track->playerOnlySawHero && !track->playerOnlySawCrate && !track->playerOnlySawKin,
             "PlayerOnlyZone SensorFilter must detect ONLY PlayerTag/Player layer");

    // 3. Fast LinearCast projectile crossing a thin static sensor wall
    auto thinSensor = world.entity("ThinSensorWall")
        .set<Transform>({{15.0f, 2.0f, 10.0f}, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}})
        .set<PhysicsSensor>({
            .shape = ShapeKind::Box,
            .motionKind = static_cast<uint8_t>(BodyKind::Static),
            .halfExtents = {0.05f, 3.0f, 3.0f},
            .layer = L.Trigger,
        });
    auto fastSpell = world.entity("FastSpell")
        .set<Transform>({{12.0f, 2.0f, 10.0f}, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}})
        .set<RigidBodyDesc>({
            .shape = ShapeKind::Sphere,
            .kind = BodyKind::Dynamic,
            .halfExtents = {0.2f, 0.2f, 0.2f},
            .layer = L.Projectile,
            .linearVelocity = {150.0f, 0.0f, 0.0f},
            .motionQuality = MotionQuality::LinearCast,
            .gravityFactor = 0.0f,
        });

    auto sawSpellEnter = std::make_shared<bool>(false);
    world.system("SpellSensorCheck").kind(flecs::OnUpdate)
        .run([sawSpellEnter, thinSensor, fastSpell](flecs::iter& it) {
            while (it.next()) {
                if (thinSensor.has<SensorEnter>(fastSpell) || thinSensor.has<Overlapping>(fastSpell)) {
                    *sawSpellEnter = true;
                }
            }
        });
    for (int i = 0; i < 10; ++i) world.progress(1.0f / 60.0f);
    P3_CHECK(*sawSpellEnter, "Fast LinearCast projectile must trigger thin PhysicsSensor wall");

    // 4. Moving Kinematic sensor (aura) + teardown SensorExit reconciliation
    auto aura = world.entity("MovingAura")
        .set<Transform>({{-20.0f, 1.0f, -15.0f}, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}})
        .set<PhysicsSensor>({
            .shape = ShapeKind::Sphere,
            .motionKind = static_cast<uint8_t>(BodyKind::Kinematic),
            .halfExtents = {1.5f, 1.5f, 1.5f},
            .layer = L.Trigger,
        });
    auto victim = world.entity("AuraVictim")
        .set<Transform>({{-20.0f, 0.5f, -15.0f}, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}})
        .set<RigidBodyDesc>({.shape = ShapeKind::Box, .kind = BodyKind::Dynamic, .halfExtents = {0.4f, 0.4f, 0.4f}, .layer = L.DynamicProp});

    world.progress(1.0f / 60.0f);
    world.progress(1.0f / 60.0f);
    P3_CHECK(aura.has<Overlapping>(victim), "Moving kinematic sensor aura must overlap victim");

    // Deactivating victim while overlapping must remove Overlapping and emit SensorExit on aura
    bool sawDeactivateExit = false;
    auto exitObs = world.observer<>("DeactivateSensorExitCheck")
        .with<SensorExit>(flecs::Wildcard)
        .event(flecs::OnAdd)
        .each([&](flecs::iter& it, size_t row) {
            if (it.entity(row) == aura && it.pair(0).second() == victim.id()) {
                sawDeactivateExit = true;
            }
        });
    victim.add<PhysicsInactive>();
    world.progress(1.0f / 60.0f);
    exitObs.destruct();
    P3_CHECK(sawDeactivateExit && !aura.has<Overlapping>(victim) && !aura.has<ContactInfo>(victim),
             "Deactivating overlapping entity must emit SensorExit and remove Overlapping/ContactInfo");

    // Re-activate & destroy victim -> verify zero dangling Overlapping / ContactInfo pairs
    victim.add<PhysicsActive>();
    world.progress(1.0f / 60.0f);
    world.progress(1.0f / 60.0f);
    P3_CHECK(aura.has<Overlapping>(victim), "Re-activated victim must re-establish Overlapping with aura");
    victim.destruct();
    P3_CHECK(!aura.has<Overlapping>(victim) && !aura.has<ContactInfo>(victim),
             "Destroying overlapping entity must leave zero dangling Overlapping/ContactInfo pairs");

    // 5. One-shot PhysicsOverlapQuery (AoE sphere pulse)
    auto aoeCrate1 = world.entity("AoECrate1")
        .set<Transform>({{25.0f, 0.5f, -15.0f}, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}})
        .set<RigidBodyDesc>({.shape = ShapeKind::Box, .kind = BodyKind::Dynamic, .halfExtents = {0.5f, 0.5f, 0.5f}, .layer = L.DynamicProp});
    auto aoeCrate2 = world.entity("AoECrate2")
        .set<Transform>({{26.5f, 0.5f, -15.0f}, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}})
        .set<RigidBodyDesc>({.shape = ShapeKind::Box, .kind = BodyKind::Dynamic, .halfExtents = {0.5f, 0.5f, 0.5f}, .layer = L.DynamicProp});
    auto aoePulse = world.entity("AoEPulse")
        .set<PhysicsOverlapQuery>({
            .shape = ShapeKind::Sphere,
            .halfExtents = {3.0f, 3.0f, 3.0f},
            .position = {25.5f, 0.5f, -15.0f},
            .layerMask = Lu::PhysicsLayerMask::of(L.DynamicProp),
            .includeSensors = false,
            .oneShot = true,
        })
        .set<PhysicsOverlapResult>({});

    world.progress(1.0f / 60.0f);
    const auto& aoeRes = aoePulse.get<PhysicsOverlapResult>().entities;
    std::cout << "  [AoE OverlapQuery] hits=" << aoeRes.size() << " oneShotRemoved=" << (!aoePulse.has<PhysicsOverlapQuery>()) << "\n";
    P3_CHECK(aoeRes.size() == 2, "One-shot AoE PhysicsOverlapQuery must return both dynamic crates");
    P3_CHECK(!aoePulse.has<PhysicsOverlapQuery>(), "oneShot=true must remove PhysicsOverlapQuery after evaluation");

    std::cout << "[PASS] All Phase 3 headless assertions succeeded!\n";
    return 0;
}

// -----------------------------------------------------------------------------
// Interactive 3D Vulkan Demo
// -----------------------------------------------------------------------------
struct Phase3InteractiveModule {
    explicit Phase3InteractiveModule(flecs::world& world) {
        using namespace Lu::Component;
        world.import<Lu::Module::FlyingCamera>();
        world.import<Lu::Module::CharacterCapsuleModule>();
        world.component<PlayerTag>();
        world.component<CrateTag>();

        const auto& L = world.get<Phase3Layers>();
        const auto cubeMesh = world.lookup("Mesh::Cube");
        const auto pipe     = world.lookup("MeshPipe::Simple");

        const glm::vec3 camPos{0.0f, 11.0f, -19.0f};
        world.entity("Camera")
            .set<Transform>({camPos, glm::vec3(0.0f), glm::vec3(1.0f)})
            .add<InputState>()
            .set<FlyingCamera>({
                .position      = camPos,
                .angle         = FlyingCamera::lookAt(camPos, {0.0f, 1.5f, 0.0f}),
                .speed         = 14.0f,
                .rotationSpeed = 0.004f,
                .fov           = glm::radians(60.0f),
                .nearClip      = 0.1f,
                .farClip       = 300.0f,
                .direction     = glm::normalize(glm::vec3(0.0f, 1.5f, 0.0f) - camPos),
            });

        auto sunParent = world.entity("SunParent")
            .set<Transform>(Transform({0.0f, 25.0f, 0.0f}, {-0.8f, 0.4f, 0.0f}, {1.0f, 1.0f, 1.0f}))
            .add<TransformGpu>();
        world.entity("Sun").child_of(sunParent)
            .set<Light>({.type = Lu::LightType::Directional, .color = {1.0f, 0.97f, 0.92f}, .intensity = 2.2f});

        // Floor
        auto floor = world.entity("Floor")
            .set<Transform>(Transform({0.0f, -0.5f, 0.0f}, {0.0f, 0.0f, 0.0f}, {40.0f, 1.0f, 40.0f}))
            .add<TransformGpu>()
            .set<RigidBodyDesc>({.shape = ShapeKind::Box, .kind = BodyKind::Static, .halfExtents = {20.0f, 0.5f, 20.0f}, .layer = L.StaticEnv});
        Material floorMat{}; floorMat.albedo = {0.24f, 0.27f, 0.31f, 1.0f}; floorMat.ambient = {0.08f, 0.09f, 0.10f, 1.0f};
        world.entity("FloorVisual").child_of(floor).set<Mesh>({cubeMesh, pipe}).set<Material>(floorMat);

        // Universal sensor zone (center)
        auto centerZone = world.entity("CenterZone")
            .set<Transform>(Transform({0.0f, 1.5f, 0.0f}, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}))
            .set<PhysicsSensor>({.shape = ShapeKind::Box, .motionKind = static_cast<uint8_t>(BodyKind::Static), .halfExtents = {2.5f, 1.5f, 2.5f}, .layer = L.Trigger});

        // Player-only filtered sensor zone (right)
        auto playerZone = world.entity("PlayerOnlyZone")
            .set<Transform>(Transform({6.0f, 1.5f, 0.0f}, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}))
            .set<PhysicsSensor>({
                .shape = ShapeKind::Sphere,
                .motionKind = static_cast<uint8_t>(BodyKind::Static),
                .halfExtents = {2.0f, 2.0f, 2.0f},
                .layer = L.Trigger,
                .filter = SensorFilter{
                    .targetLayerMask = Lu::PhysicsLayerMask::of(L.Player),
                    .detectDynamic = false,
                    .detectKinematic = false,
                    .detectCharacters = true,
                    .requiredTag = world.id<PlayerTag>(),
                },
            });

        // Thin sensor gate for fast spell test (back)
        auto thinGate = world.entity("ThinSensorGate")
            .set<Transform>(Transform({0.0f, 2.0f, 7.0f}, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}))
            .set<PhysicsSensor>({.shape = ShapeKind::Box, .motionKind = static_cast<uint8_t>(BodyKind::Static), .halfExtents = {0.06f, 2.0f, 2.5f}, .layer = L.Trigger});

        // Moving kinematic sensor aura (left)
        auto aura = world.entity("MovingAura")
            .set<Transform>(Transform({-7.0f, 1.2f, 0.0f}, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}))
            .set<PhysicsSensor>({.shape = ShapeKind::Sphere, .motionKind = static_cast<uint8_t>(BodyKind::Kinematic), .halfExtents = {1.8f, 1.8f, 1.8f}, .layer = L.Trigger});

        // Dynamic crates scattered around
        for (int i = 0; i < 8; ++i) {
            const float x = -8.0f + i * 2.2f;
            world.entity().add<CrateTag>()
                .set<Transform>(Transform({x, 1.0f, -3.5f + (i % 3) * 2.5f}, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}))
                .set<RigidBodyDesc>({.shape = ShapeKind::Box, .kind = BodyKind::Dynamic, .halfExtents = {0.45f, 0.45f, 0.45f}, .restitution = 0.4f, .layer = L.DynamicProp});
        }

        // Controllable CharacterVirtual (arrow keys)
        auto hero = world.entity("Hero")
            .add<PlayerTag>()
            .set<Transform>(Transform({-4.0f, 0.2f, -4.0f}, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}))
            .set<CharacterCapsule>({
                .radius = 0.35f, .halfHeight = 0.55f,
                .layer = static_cast<::JPH::ObjectLayer>(L.Player),
                .maxWalkSpeed = 5.5f, .faceMoveDirection = true,
            });

        // Log SensorEnter / SensorExit events in OnUpdate
        world.system<const PhysicsSensor>("LogSensorEvents")
            .kind(flecs::OnUpdate)
            .each([](flecs::entity sensor, const PhysicsSensor&) {
                sensor.each<SensorEnter>([&](flecs::entity other) {
                    std::cout << "[SensorEnter] " << (sensor.name().length() ? sensor.name().c_str() : "Sensor")
                              << " <- " << (other.name().length() ? other.name().c_str() : "Entity") << "\n";
                });
                sensor.each<SensorExit>([&](flecs::entity other) {
                    std::cout << "[SensorExit]  " << (sensor.name().length() ? sensor.name().c_str() : "Sensor")
                              << " <- " << (other.name().length() ? other.name().c_str() : "Entity") << "\n";
                });
            });

        auto aoePulseEnt = world.entity("AoEPulse").set<PhysicsOverlapResult>({});
        auto simTime = std::make_shared<float>(0.0f);
        auto spellCounter = std::make_shared<int>(0);

        std::cout << "\n=== Phase 3 Sensors Demo Controls ===\n"
                  << "  WASD + RMB  : Fly camera\n"
                  << "  Arrow Keys  : Move Hero CharacterVirtual into CenterZone & PlayerOnlyZone\n"
                  << "  F           : Shoot fast LinearCast spell through ThinSensorGate\n"
                  << "  Space       : Trigger one-shot PhysicsOverlapQuery AoE pulse around Hero\n\n";

        world.system<const InputState>("Phase3DemoController")
            .kind(flecs::OnUpdate)
            .each([hero, aura, aoePulseEnt, simTime, spellCounter, L](flecs::iter& it, size_t, const InputState& in) {
                flecs::world w = it.world();
                *simTime += it.delta_time();

                // Oscillate kinematic aura sensor
                if (auto* atf = aura.try_get_mut<Transform>()) {
                    atf->position.z = std::sin(*simTime * 1.4f) * 4.5f;
                }

                // Drive CharacterVirtual with Arrow Keys
                if (auto* cap = hero.try_get_mut<CharacterCapsule>()) {
                    glm::vec3 dir(0.0f);
                    if (in.keys[GLFW_KEY_UP].down)    dir.z += 1.0f;
                    if (in.keys[GLFW_KEY_DOWN].down)  dir.z -= 1.0f;
                    if (in.keys[GLFW_KEY_LEFT].down)  dir.x -= 1.0f;
                    if (in.keys[GLFW_KEY_RIGHT].down) dir.x += 1.0f;
                    cap->setMove(dir, false);
                }

                // Fire fast LinearCast spell through ThinSensorGate (unique entity per shot!)
                if (in.keys[GLFW_KEY_F].pressedThisFrame) {
                    const std::string spellName = "FastSpell_" + std::to_string(++(*spellCounter));
                    w.entity(spellName.c_str())
                        .set<Transform>(Transform({-6.0f, 2.0f, 7.0f}, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}))
                        .set<RigidBodyDesc>({
                            .shape = ShapeKind::Sphere, .kind = BodyKind::Dynamic,
                            .halfExtents = {0.2f, 0.2f, 0.2f}, .layer = L.Projectile,
                            .linearVelocity = {120.0f, 0.0f, 0.0f},
                            .motionQuality = MotionQuality::LinearCast, .gravityFactor = 0.0f,
                        });
                }

                // Trigger one-shot AoE overlap pulse around Hero
                if (in.keys[GLFW_KEY_SPACE].pressedThisFrame) {
                    const glm::vec3 origin = hero.get<Transform>().position + glm::vec3(0.0f, 0.8f, 0.0f);
                    aoePulseEnt.set<PhysicsOverlapQuery>({
                        .shape = ShapeKind::Sphere,
                        .halfExtents = {5.0f, 5.0f, 5.0f},
                        .position = origin,
                        .layerMask = Lu::PhysicsLayerMask::of(L.DynamicProp),
                        .includeSensors = false,
                        .oneShot = true,
                    });
                }

                // Apply upward impulse to any entities returned by the AoE overlap query
                if (auto* res = aoePulseEnt.try_get_mut<PhysicsOverlapResult>(); res && !res->entities.empty()) {
                    std::cout << "[AoE Pulse] Launching " << res->entities.size() << " dynamic bodies!\n";
                    for (flecs::entity_t id : res->entities) {
                        flecs::entity target(w, id);
                        if (target.is_alive()) {
                            target.set<PhysicsImpulse>({.impulse = {0.0f, 9.0f, 0.0f}});
                        }
                    }
                    res->entities.clear();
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

    Lu::App("LuEngine — Physics Phase 3 Dedicated Sensors, Filters & AoE Overlaps", false, 1280, 720)
        .registerMeshPipe(Lu::GraphicsPipelineConfig{
            .name           = "MeshPipe::Simple",
            .capacity       = 4096,
            .vertexShader   = "shader/mesh_basic.vert.spv",
            .fragmentShader = "shader/mesh_pbr.frag.spv",
            .cullMode       = VK_CULL_MODE_NONE,
        })
        .registerShape("Mesh::Cube", Lu::Shape::Cube{.halfSize = glm::vec3(0.5f)})
        .importModule<Phase3LayersModule>()
        .importModule<Lu::Module::PhysicsDebug>()
        .importModule<Phase3InteractiveModule>()
        .run();

    return 0;
}
