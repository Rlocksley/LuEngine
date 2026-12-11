// Phase 2 Physics Test & Interactive Demo:
//   - PhysicsShapeCache deduplication
//   - Cylinder, ConvexHull, TriangleMesh (CpuMeshGeometry CW->CCW), Compound, localOffset, centerOfMassOffset
//   - MotionQuality::LinearCast (CCD) vs Discrete against a thin wall
//   - AllowedDOFs::LockPitchRoll upright barrel
//   - Runtime commands: PhysicsImpulse, PhysicsForce, PhysicsVelocity, PhysicsTeleport, PhysicsWake/Sleep
//   - Live RigidBodyDesc mutation (gravityFactor, shape swap) preserving BodyID
//   - Kinematic moving platform (Sweep mode) carrying dynamic crates
//   - PhysicsConstraint: Hinge (with motor/limits) & Distance (spring pendulum)
//
// Usage:
//   lu_physics_phase2_rigidbody.exe            -> Interactive 3D Vulkan demo
//   lu_physics_phase2_rigidbody.exe --headless -> Automated headless verification suite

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

struct Phase2Layers {
    Lu::PhysicsLayer StaticEnv;
    Lu::PhysicsLayer DynamicProp;
    Lu::PhysicsLayer KinematicPlat;
    Lu::PhysicsLayer Projectile;
};

struct Phase2LayersModule {
    explicit Phase2LayersModule(flecs::world& world) {
        auto& reg = world.ensure<Lu::Component::PhysicsLayerRegistry>();
        Phase2Layers L{
            .StaticEnv     = reg.define("StaticEnv",     Lu::BroadPhaseKind::NonMoving),
            .DynamicProp   = reg.define("DynamicProp",   Lu::BroadPhaseKind::Moving),
            .KinematicPlat = reg.define("KinematicPlat", Lu::BroadPhaseKind::Moving),
            .Projectile    = reg.define("Projectile",    Lu::BroadPhaseKind::Moving),
        };
        reg.allow(L.StaticEnv,     L.DynamicProp);
        reg.allow(L.StaticEnv,     L.Projectile);
        reg.allow(L.DynamicProp,   L.DynamicProp);
        reg.allow(L.DynamicProp,   L.KinematicPlat);
        reg.allow(L.DynamicProp,   L.Projectile);
        reg.setDefaultStaticLayer(L.StaticEnv);
        reg.setDefaultDynamicLayer(L.DynamicProp);
        world.set<Phase2Layers>(L);
    }
};

// Build a CpuMeshGeometry flat quad floor (CW winding, matching LuEngine conventions).
flecs::entity createStaticMeshFloorAsset(flecs::world& world, float halfSize) {
    std::vector<glm::vec3> positions = {
        {-halfSize, 0.0f, -halfSize},
        { halfSize, 0.0f, -halfSize},
        { halfSize, 0.0f,  halfSize},
        {-halfSize, 0.0f,  halfSize},
    };
    // LuEngine CW when viewed from +Y: (0,1,2) and (0,2,3) -> cross(p1-p0, p2-p0) points -Y,
    // so PhysicsShapes flips winding to CCW (+Y normal) for Jolt MeshShape!
    std::vector<uint32_t> indices = {0, 1, 2, 0, 2, 3};
    auto mesh = Lu::Core::NavSourceMesh::fromPositions(std::move(positions), std::move(indices));
    return world.entity("MeshAsset::StaticFloor")
        .set<Lu::Component::CpuMeshGeometry>({mesh, /*isClockwise=*/true});
}

#define P2_CHECK(cond, msg)                                                                 \
    do {                                                                                    \
        if (!(cond)) {                                                                      \
            std::cerr << "[FAIL] " << msg << " (" << __FILE__ << ":" << __LINE__ << ")\n";  \
            return 1;                                                                       \
        }                                                                                   \
    } while (0)

int runHeadlessSuite() {
    using namespace Lu::Component;
    std::cout << "=== LuEngine Physics Phase 2 Headless Verification ===\n";

    flecs::world world;
    world.import<Lu::Module::PhysicsModule>();
    world.import<Phase2LayersModule>();
    const auto& L = world.get<Phase2Layers>();

    // 1. TriangleMesh floor from CpuMeshGeometry (CW -> CCW)
    auto floorAsset = createStaticMeshFloorAsset(world, 40.0f);
    auto floor = world.entity("TriangleMeshFloor")
        .set<Transform>({{0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}})
        .set<RigidBodyDesc>({
            .shape = ShapeKind::TriangleMesh,
            .kind = BodyKind::Static,
            .layer = L.StaticEnv,
            .meshAsset = floorAsset.id(),
        });

    // 2. Shape cache deduplication: 40 identical boxes
    std::vector<flecs::entity> cachedBoxes;
    for (int i = 0; i < 40; ++i) {
        cachedBoxes.push_back(world.entity()
            .set<Transform>({{-15.0f + (i % 10) * 1.2f, 2.0f + (i / 10) * 1.2f, -15.0f}, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}})
            .set<RigidBodyDesc>({.shape = ShapeKind::Box, .kind = BodyKind::Dynamic, .halfExtents = {0.4f, 0.4f, 0.4f}, .layer = L.DynamicProp}));
    }

    // 3. Cylinder, ConvexHull, and Compound barbell with centerOfMassOffset
    auto cyl = world.entity("UprightBarrel")
        .set<Transform>({{0.0f, 1.2f, 0.0f}, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}})
        .set<RigidBodyDesc>({
            .shape = ShapeKind::Cylinder,
            .kind = BodyKind::Dynamic,
            .halfExtents = {0.5f, 0.8f, 0.5f},
            .layer = L.DynamicProp,
            .allowedDOFs = AllowedDOFs::LockPitchRoll,
        });

    std::vector<glm::vec3> pyramidPts = {
        {-0.5f, -0.5f, -0.5f}, {0.5f, -0.5f, -0.5f}, {0.5f, -0.5f, 0.5f}, {-0.5f, -0.5f, 0.5f},
        { 0.0f,  0.7f,  0.0f}
    };
    auto hull = world.entity("ConvexPyramid")
        .set<Transform>({{3.0f, 1.5f, 0.0f}, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}})
        .set<RigidBodyDesc>({
            .shape = ShapeKind::ConvexHull,
            .kind = BodyKind::Dynamic,
            .layer = L.DynamicProp,
            .convexPoints = pyramidPts,
        });

    auto compound = world.entity("CompoundBarbell")
        .set<Transform>({{6.0f, 2.0f, 0.0f}, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}})
        .set<RigidBodyDesc>({
            .shape = ShapeKind::Compound,
            .kind = BodyKind::Dynamic,
            .layer = L.DynamicProp,
            .centerOfMassOffset = {0.0f, -0.3f, 0.0f},
            .subShapes = {
                {.shape = ShapeKind::Box,    .halfExtents = {0.8f, 0.1f, 0.1f}, .localOffset = {0.0f, 0.0f, 0.0f}},
                {.shape = ShapeKind::Sphere, .halfExtents = {0.35f, 0.35f, 0.35f}, .localOffset = {-0.8f, 0.0f, 0.0f}},
                {.shape = ShapeKind::Sphere, .halfExtents = {0.35f, 0.35f, 0.35f}, .localOffset = { 0.8f, 0.0f, 0.0f}},
            },
        });

    // 4. CCD (LinearCast) projectile vs thin static wall at x = 15
    auto thinWall = world.entity("ThinWall")
        .set<Transform>({{15.0f, 2.0f, 10.0f}, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}})
        .set<RigidBodyDesc>({.shape = ShapeKind::Box, .kind = BodyKind::Static, .halfExtents = {0.04f, 4.0f, 4.0f}, .layer = L.StaticEnv});

    auto ccdBullet = world.entity("CCDBullet")
        .set<Transform>({{10.0f, 2.0f, 10.0f}, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}})
        .set<RigidBodyDesc>({
            .shape = ShapeKind::Sphere,
            .kind = BodyKind::Dynamic,
            .halfExtents = {0.15f, 0.15f, 0.15f},
            .restitution = 0.5f,
            .layer = L.Projectile,
            .linearVelocity = {240.0f, 0.0f, 0.0f},
            .motionQuality = MotionQuality::LinearCast,
            .gravityFactor = 0.0f,
        });

    // 5. Kinematic moving platform + resting crate
    auto platform = world.entity("MovingPlatform")
        .set<Transform>({{-10.0f, 0.5f, 10.0f}, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}})
        .set<RigidBodyDesc>({
            .shape = ShapeKind::Box,
            .kind = BodyKind::Kinematic,
            .halfExtents = {2.0f, 0.25f, 2.0f},
            .friction = 1.0f,
            .layer = L.KinematicPlat,
            .kinematicMode = KinematicMoveMode::Sweep,
        });
    auto rider = world.entity("PlatformRider")
        .set<Transform>({{-10.0f, 1.3f, 10.0f}, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}})
        .set<RigidBodyDesc>({
            .shape = ShapeKind::Box,
            .kind = BodyKind::Dynamic,
            .halfExtents = {0.5f, 0.5f, 0.5f},
            .friction = 1.0f,
            .layer = L.DynamicProp,
        });

    // 6. Constraints: Hinge door (anchored to world) & Distance pendulum
    auto door = world.entity("HingeDoor")
        .set<Transform>({{0.0f, 2.0f, -6.0f}, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}})
        .set<RigidBodyDesc>({.shape = ShapeKind::Box, .kind = BodyKind::Dynamic, .halfExtents = {1.0f, 1.5f, 0.1f}, .layer = L.DynamicProp, .gravityFactor = 0.0f});

    auto hingeJoint = world.entity("DoorHinge")
        .set<PhysicsConstraint>({
            .kind = ConstraintKind::Hinge,
            .bodyA = door.id(),
            .bodyB = 0, // anchored to world
            .pivotA = {-1.0f, 2.0f, -6.0f},
            .axisA = {0.0f, 1.0f, 0.0f},
            .useLimits = true,
            .minLimit = -1.2f,
            .maxLimit =  1.2f,
            .enableMotor = true,
            .motorVelocity = 2.0f,
            .maxMotorForce = 50.0f,
        });

    auto pendulum = world.entity("PendulumBob")
        .set<Transform>({{4.0f, 6.0f, -6.0f}, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}})
        .set<RigidBodyDesc>({.shape = ShapeKind::Sphere, .kind = BodyKind::Dynamic, .halfExtents = {0.4f, 0.4f, 0.4f}, .layer = L.DynamicProp});

    auto distJoint = world.entity("PendulumRope")
        .set<PhysicsConstraint>({
            .kind = ConstraintKind::Distance,
            .bodyA = pendulum.id(),
            .bodyB = 0,
            .pivotA = {4.0f, 6.0f, -6.0f},
            .pivotB = {2.0f, 6.0f, -6.0f}, // 2.0m rope
            .minDistance = 0.0f,
            .maxDistance = 2.0f,
        });

    // First tick builds all bodies and constraints
    world.progress(1.0f / 60.0f);

    const auto& ctx = world.get<PhysicsWorldContext>();
    std::cout << "  [ShapeCache] hits=" << ctx.shapeCache.cacheHits()
              << " misses=" << ctx.shapeCache.cacheMisses()
              << " entries=" << ctx.shapeCache.entryCount() << "\n";
    P2_CHECK(ctx.shapeCache.cacheHits() >= 39, "Expected >= 39 PhysicsShapeCache hits for 40 identical boxes");
    P2_CHECK(floor.has<PhysicsBody>() && cyl.has<PhysicsBody>() && hull.has<PhysicsBody>() && compound.has<PhysicsBody>(),
             "TriangleMesh, Cylinder, ConvexHull, and Compound bodies must all build cleanly");
    P2_CHECK(hingeJoint.has<PhysicsConstraintHandle>() && distJoint.has<PhysicsConstraintHandle>(),
             "Hinge and Distance constraints must build in the same frame as their bodies");

    // Apply off-center horizontal impulse to LockPitchRoll cylinder
    cyl.set<PhysicsImpulse>({.impulse = {4.0f, 0.0f, 0.0f}, .point = {0.0f, 1.9f, 0.0f}, .atCenter = false});

    // Step 1 second, moving the kinematic platform in +X
    for (int i = 0; i < 60; ++i) {
        if (i >= 15) {
            platform.get_mut<Transform>().position.x += 0.05f;
        }
        world.progress(1.0f / 60.0f);
    }

    // Check TriangleMesh floor held up Cylinder, ConvexHull, and Compound (none fell below y = 0)
    P2_CHECK(cyl.get<Transform>().position.y > 0.5f, "Cylinder must rest on TriangleMesh floor");
    P2_CHECK(hull.get<Transform>().position.y > 0.2f, "ConvexHull must rest on TriangleMesh floor");
    P2_CHECK(compound.get<Transform>().position.y > 0.1f, "Compound barbell must rest on TriangleMesh floor");

    // Check LockPitchRoll kept cylinder upright
    const glm::vec3 cylUp = cyl.get<Transform>().rotation * glm::vec3(0.0f, 1.0f, 0.0f);
    P2_CHECK(cylUp.y > 0.999f, "AllowedDOFs::LockPitchRoll must prevent cylinder from tipping");

    // Check CCD bullet did NOT tunnel through ThinWall at x = 15
    const float bulletX = ccdBullet.get<Transform>().position.x;
    std::cout << "  [CCD] bulletX=" << bulletX << " (wall at x=15.0)\n";
    P2_CHECK(bulletX < 15.0f, "LinearCast CCD projectile must not tunnel through 0.08m thin wall");

    // Check Kinematic platform carried rider in +X
    const float riderX = rider.get<Transform>().position.x;
    std::cout << "  [Kinematic] platformX=" << platform.get<Transform>().position.x << " riderX=" << riderX << "\n";
    P2_CHECK(riderX > -9.0f, "Sweep kinematic platform must carry resting dynamic crate along +X");

    // Check Hinge door rotated and Distance pendulum stayed within rope length
    const float doorAngle = std::abs(glm::angle(door.get<Transform>().rotation));
    const float ropeDist = glm::length(pendulum.get<Transform>().position - glm::vec3(2.0f, 6.0f, -6.0f));
    std::cout << "  [Constraints] doorAngle=" << doorAngle << " rad, pendulumRopeDist=" << ropeDist << " m\n";
    P2_CHECK(doorAngle > 0.2f && doorAngle < 1.35f, "Motored Hinge door should rotate within its angular limits");
    P2_CHECK(ropeDist <= 2.25f, "Distance constraint must keep pendulum bob within rope length");

    // 7. Live RigidBodyDesc mutation (gravityFactor=0 + shape swap) preserving BodyID & mass
    const ::JPH::BodyID origId = hull.get<PhysicsBody>().id;
    auto mutatedDesc = hull.get<RigidBodyDesc>();
    mutatedDesc.shape = ShapeKind::Sphere;
    mutatedDesc.halfExtents = {0.6f, 0.6f, 0.6f};
    mutatedDesc.gravityFactor = 0.0f;
    hull.set<RigidBodyDesc>(mutatedDesc);
    hull.set<PhysicsTeleport>({.position = {3.0f, 5.0f, 0.0f}, .resetVelocity = true});
    world.progress(1.0f / 60.0f);
    world.progress(1.0f / 60.0f);
    P2_CHECK(hull.get<PhysicsBody>().id == origId, "Live mutation must preserve BodyID");
    P2_CHECK(std::abs(hull.get<Transform>().position.y - 5.0f) < 0.05f,
             "Mutated gravityFactor=0 + PhysicsTeleport must float at y=5.0");

    // Verify Compound live mutation (e.g. toggling gravityFactor) preserves explicit d.mass (doesn't jump to density mass)
    auto mutatedComp = compound.get<RigidBodyDesc>();
    mutatedComp.gravityFactor = 0.0f;
    compound.set<RigidBodyDesc>(mutatedComp);
    world.progress(1.0f / 60.0f);
    const float compYBefore = compound.get<Transform>().position.y;
    compound.set<PhysicsImpulse>({.impulse = {0.0f, 10.0f, 0.0f}});
    for (int i = 0; i < 10; ++i) world.progress(1.0f / 60.0f);
    P2_CHECK(compound.get<Transform>().position.y > compYBefore + 0.8f,
             "Live mutation on Compound must preserve explicit mass so PhysicsImpulse still moves it");

    // 8. Explicit Sleep / Wake commands & PhysicsSleeping tag
    hull.add<PhysicsSleep>();
    world.progress(1.0f / 60.0f);
    P2_CHECK(hull.has<PhysicsSleeping>(), "PhysicsSleep command must put body to sleep and add PhysicsSleeping tag");
    hull.add<PhysicsWake>();
    world.progress(1.0f / 60.0f);
    P2_CHECK(!hull.has<PhysicsSleeping>(), "PhysicsWake command must wake body and remove PhysicsSleeping tag");

    // Clean constraint teardown
    hingeJoint.destruct();
    distJoint.destruct();

    std::cout << "[PASS] All Phase 2 headless assertions succeeded!\n";
    return 0;
}

// -----------------------------------------------------------------------------
// Interactive 3D Vulkan Demo
// -----------------------------------------------------------------------------
struct Phase2InteractiveModule {
    explicit Phase2InteractiveModule(flecs::world& world) {
        using namespace Lu::Component;
        world.import<Lu::Module::FlyingCamera>();

        const auto& L = world.get<Phase2Layers>();
        const auto cubeMesh = world.lookup("Mesh::Cube");
        const auto pipe     = world.lookup("MeshPipe::Simple");

        const glm::vec3 camPos{0.0f, 10.0f, -20.0f};
        world.entity("Camera")
            .set<Transform>({camPos, glm::vec3(0.0f), glm::vec3(1.0f)})
            .add<InputState>()
            .set<FlyingCamera>({
                .position      = camPos,
                .angle         = FlyingCamera::lookAt(camPos, {0.0f, 2.0f, 0.0f}),
                .speed         = 14.0f,
                .rotationSpeed = 0.004f,
                .fov           = glm::radians(60.0f),
                .nearClip      = 0.1f,
                .farClip       = 300.0f,
                .direction     = glm::normalize(glm::vec3(0.0f, 2.0f, 0.0f) - camPos),
            });

        auto sunParent = world.entity("SunParent")
            .set<Transform>(Transform({0.0f, 25.0f, 0.0f}, {-0.8f, 0.4f, 0.0f}, {1.0f, 1.0f, 1.0f}))
            .add<TransformGpu>();
        world.entity("Sun")
            .child_of(sunParent)
            .set<Light>({.type = Lu::LightType::Directional, .color = {1.0f, 0.97f, 0.92f}, .intensity = 2.2f});

        // TriangleMesh floor
        auto floorAsset = createStaticMeshFloorAsset(world, 25.0f);
        auto floor = world.entity("Floor")
            .set<Transform>(Transform({0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}, {50.0f, 0.1f, 50.0f}))
            .add<TransformGpu>()
            .set<RigidBodyDesc>({.shape = ShapeKind::TriangleMesh, .kind = BodyKind::Static, .layer = L.StaticEnv, .meshAsset = floorAsset.id()});
        Material floorMat{}; floorMat.albedo = {0.25f, 0.28f, 0.32f, 1.0f}; floorMat.ambient = {0.08f, 0.09f, 0.10f, 1.0f};
        world.entity("FloorVisual").child_of(floor).set<Mesh>({cubeMesh, pipe}).set<Material>(floorMat);

        // Thin wall for CCD test (with solid visual mesh so it is clearly visible)
        auto thinWall = world.entity("ThinWall")
            .set<Transform>(Transform({8.0f, 2.5f, 4.0f}, {0.0f, 0.0f, 0.0f}, {0.1f, 5.0f, 6.0f}))
            .add<TransformGpu>()
            .set<RigidBodyDesc>({.shape = ShapeKind::Box, .kind = BodyKind::Static, .halfExtents = {0.04f, 2.5f, 3.0f}, .layer = L.StaticEnv});
        Material wallMat{}; wallMat.albedo = {0.75f, 0.25f, 0.22f, 1.0f}; wallMat.ambient = {0.20f, 0.07f, 0.06f, 1.0f};
        world.entity("ThinWallVisual").child_of(thinWall).set<Mesh>({cubeMesh, pipe}).set<Material>(wallMat);

        // Shape gallery: Cylinder (LockPitchRoll), Compound barbell, ConvexHull, stack of boxes
        world.entity("UprightBarrel")
            .set<Transform>(Transform({-4.0f, 1.5f, 0.0f}, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}))
            .set<RigidBodyDesc>({.shape = ShapeKind::Cylinder, .kind = BodyKind::Dynamic, .halfExtents = {0.5f, 0.8f, 0.5f}, .restitution = 0.35f, .layer = L.DynamicProp, .allowedDOFs = AllowedDOFs::LockPitchRoll});

        world.entity("CompoundBarbell")
            .set<Transform>(Transform({0.0f, 3.0f, 0.0f}, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}))
            .set<RigidBodyDesc>({
                .shape = ShapeKind::Compound,
                .kind = BodyKind::Dynamic,
                .restitution = 0.55f,
                .layer = L.DynamicProp,
                .centerOfMassOffset = {0.0f, -0.35f, 0.0f},
                .subShapes = {
                    {.shape = ShapeKind::Box,    .halfExtents = {1.0f, 0.12f, 0.12f}, .localOffset = {0.0f, 0.0f, 0.0f}},
                    {.shape = ShapeKind::Sphere, .halfExtents = {0.4f, 0.4f, 0.4f},   .localOffset = {-1.0f, 0.0f, 0.0f}},
                    {.shape = ShapeKind::Sphere, .halfExtents = {0.4f, 0.4f, 0.4f},   .localOffset = { 1.0f, 0.0f, 0.0f}},
                },
            });

        // Kinematic shuttle platform + crates
        auto platform = world.entity("ShuttlePlatform")
            .set<Transform>(Transform({-8.0f, 0.5f, 5.0f}, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}))
            .set<RigidBodyDesc>({.shape = ShapeKind::Box, .kind = BodyKind::Kinematic, .halfExtents = {2.0f, 0.25f, 2.0f}, .friction = 1.0f, .layer = L.KinematicPlat});
        for (int i = 0; i < 3; ++i) {
            world.entity()
                .set<Transform>(Transform({-8.0f, 1.3f + i * 1.05f, 5.0f}, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}))
                .set<RigidBodyDesc>({.shape = ShapeKind::Box, .kind = BodyKind::Dynamic, .halfExtents = {0.45f, 0.45f, 0.45f}, .friction = 1.0f, .layer = L.DynamicProp});
        }

        // Motored hinge door + distance spring pendulum
        auto door = world.entity("HingeDoor")
            .set<Transform>(Transform({0.0f, 2.0f, -6.0f}, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}))
            .set<RigidBodyDesc>({.shape = ShapeKind::Box, .kind = BodyKind::Dynamic, .halfExtents = {1.2f, 1.5f, 0.12f}, .layer = L.DynamicProp, .gravityFactor = 0.0f});
        world.entity("DoorHinge").set<PhysicsConstraint>({
            .kind = ConstraintKind::Hinge, .bodyA = door.id(), .bodyB = 0,
            .pivotA = {-1.2f, 2.0f, -6.0f}, .axisA = {0.0f, 1.0f, 0.0f},
            .useLimits = true, .minLimit = -1.4f, .maxLimit = 1.4f,
            .enableMotor = true, .motorVelocity = 1.2f, .maxMotorForce = 40.0f,
        });

        auto bob = world.entity("SpringPendulum")
            .set<Transform>(Transform({5.5f, 5.0f, -5.0f}, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}))
            .set<RigidBodyDesc>({.shape = ShapeKind::Sphere, .kind = BodyKind::Dynamic, .halfExtents = {0.45f, 0.45f, 0.45f}, .layer = L.DynamicProp});
        world.entity("PendulumSpring").set<PhysicsConstraint>({
            .kind = ConstraintKind::Distance, .bodyA = bob.id(), .bodyB = 0,
            .pivotA = {5.5f, 5.0f, -5.0f}, .pivotB = {3.5f, 6.0f, -5.0f},
            .minDistance = 0.0f, .maxDistance = 2.5f, .frequency = 2.0f, .damping = 0.15f,
        });

        auto simTime = std::make_shared<float>(0.0f);
        auto zeroG = std::make_shared<bool>(false);

        std::cout << "\n=== Phase 2 Rigid Body Demo Controls ===\n"
                  << "  WASD + RMB : Fly camera\n"
                  << "  F          : Fire Discrete vs LinearCast (CCD) bullets at ThinWall\n"
                  << "  E          : Radial PhysicsImpulse explosion\n"
                  << "  G          : Toggle zero-gravity via live RigidBodyDesc mutation\n\n";

        auto qDyn = world.query<const Transform, RigidBodyDesc, const PhysicsBody>();
        world.system<const InputState>("Phase2DemoController")
            .kind(flecs::OnUpdate)
            .each([platform, simTime, zeroG, qDyn, L](flecs::iter& it, size_t, const InputState& in) {
                flecs::world w = it.world();
                *simTime += it.delta_time();
                if (auto* ptf = platform.try_get_mut<Transform>()) {
                    ptf->position.x = -8.0f + std::sin(*simTime * 1.2f) * 3.5f;
                }

                if (in.keys[GLFW_KEY_F].pressedThisFrame) {
                    // 65 m/s = 1.08 m/substep: Discrete tunnels the 0.08m wall while LinearCast CCD visibly bounces!
                    w.entity()
                        .set<Transform>(Transform({-2.0f, 2.5f, 3.2f}, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}))
                        .set<RigidBodyDesc>({.shape = ShapeKind::Sphere, .kind = BodyKind::Dynamic, .halfExtents = {0.2f, 0.2f, 0.2f}, .restitution = 0.7f, .layer = L.Projectile, .linearVelocity = {65.0f, 0.0f, 0.0f}, .motionQuality = MotionQuality::Discrete, .gravityFactor = 0.0f});
                    w.entity()
                        .set<Transform>(Transform({-2.0f, 2.5f, 4.8f}, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}))
                        .set<RigidBodyDesc>({.shape = ShapeKind::Sphere, .kind = BodyKind::Dynamic, .halfExtents = {0.2f, 0.2f, 0.2f}, .restitution = 0.7f, .layer = L.Projectile, .linearVelocity = {65.0f, 0.0f, 0.0f}, .motionQuality = MotionQuality::LinearCast, .gravityFactor = 0.0f});
                    std::cout << "[Demo] Fired Discrete (z=3.2, tunnels) & LinearCast CCD (z=4.8, bounces) bullets at 65 m/s!\n";
                }

                if (in.keys[GLFW_KEY_E].pressedThisFrame) {
                    qDyn.each([](flecs::entity e, const Transform& tf, RigidBodyDesc& d, const PhysicsBody&) {
                        if (d.kind != BodyKind::Dynamic) return;
                        glm::vec3 dir = tf.position - glm::vec3(0.0f, 0.5f, 0.0f);
                        const float dist = std::max(glm::length(dir), 0.5f);
                        dir = glm::normalize(dir + glm::vec3(0.0f, 1.0f, 0.0f));
                        e.set<PhysicsImpulse>({.impulse = dir * (12.0f / std::sqrt(dist))});
                    });
                    std::cout << "[Demo] Applied radial PhysicsImpulse!\n";
                }

                if (in.keys[GLFW_KEY_G].pressedThisFrame) {
                    *zeroG = !*zeroG;
                    const float gf = *zeroG ? 0.0f : 1.0f;
                    qDyn.each([gf](flecs::entity e, const Transform&, RigidBodyDesc& d, const PhysicsBody&) {
                        if (d.kind != BodyKind::Dynamic) return;
                        d.gravityFactor = gf;
                        e.set<RigidBodyDesc>(d);
                        e.add<PhysicsWake>();
                    });
                    std::cout << "[Demo] Live-mutated gravityFactor=" << gf << "\n";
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

    Lu::App("LuEngine — Physics Phase 2 Rigid Bodies, Shapes, CCD & Constraints", false, 1280, 720)
        .registerMeshPipe(Lu::GraphicsPipelineConfig{
            .name           = "MeshPipe::Simple",
            .capacity       = 4096,
            .vertexShader   = "shader/mesh_basic.vert.spv",
            .fragmentShader = "shader/mesh_pbr.frag.spv",
            .cullMode       = VK_CULL_MODE_NONE,
        })
        .registerShape("Mesh::Cube", Lu::Shape::Cube{.halfSize = glm::vec3(0.5f)})
        .importModule<Phase2LayersModule>()
        .importModule<Lu::Module::PhysicsDebug>()
        .importModule<Phase2InteractiveModule>()
        .run();

    return 0;
}
