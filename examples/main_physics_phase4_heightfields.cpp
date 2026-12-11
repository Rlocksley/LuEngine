// Phase 4 Physics Test & Interactive Demo: Heightfields & Edge/Corner-Safe Streaming
//   - Seamless multi-chunk Jolt HeightFieldShape with validateSeamWith()
//   - Collision holes (TerrainChunk::kHoleValue) & per-cell physics materials (Ice vs Mud)
//   - Budgeted hysteresis streaming around PhysicsFocus
//   - Airtight Edge (2-chunk) and Corner (4-chunk) freeze/thaw for non-static RigidBodies & Sensors
//   - Spawn-on-inactive-chunk guard & velocity preservation across freeze/thaw
//   - Runtime heightfield deformation (TerrainChunkDirtyRegion) waking sleeping bodies
//
// Usage:
//   lu_physics_phase4_heightfields.exe            -> Interactive 3D Vulkan demo
//   lu_physics_phase4_heightfields.exe --headless -> Automated headless verification suite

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

struct Phase4Layers {
    Lu::PhysicsLayer Terrain;
    Lu::PhysicsLayer DynamicProp;
    Lu::PhysicsLayer Trigger;
};

struct Phase4LayersModule {
    explicit Phase4LayersModule(flecs::world& world) {
        auto& reg = world.ensure<Lu::Component::PhysicsLayerRegistry>();
        Phase4Layers L{
            .Terrain     = reg.define("Terrain",     Lu::BroadPhaseKind::NonMoving),
            .DynamicProp = reg.define("DynamicProp", Lu::BroadPhaseKind::Moving),
            .Trigger     = reg.define("Trigger",     Lu::BroadPhaseKind::Sensor),
        };
        reg.allow(L.Terrain,     L.DynamicProp);
        reg.allow(L.DynamicProp, L.DynamicProp);
        reg.allow(L.Trigger,     L.DynamicProp);
        reg.setDefaultStaticLayer(L.Terrain);
        reg.setDefaultDynamicLayer(L.DynamicProp);
        reg.setDefaultSensorLayer(L.Trigger);
        world.set<Phase4Layers>(L);
    }
};

float evalWaveHeight(float wx, float wz) {
    return 0.35f * std::sin(wx * 0.18f) * std::cos(wz * 0.18f);
}

std::vector<float> buildChunkHeights(glm::ivec2 coord, uint32_t sampleCount, float cellSize, bool flat = false) {
    const float worldSize = static_cast<float>(sampleCount - 1) * cellSize;
    const float ox = coord.x * worldSize;
    const float oz = coord.y * worldSize;
    std::vector<float> h(static_cast<size_t>(sampleCount) * sampleCount, 0.0f);
    if (flat) return h;
    for (uint32_t z = 0; z < sampleCount; ++z) {
        for (uint32_t x = 0; x < sampleCount; ++x) {
            h[z * sampleCount + x] = evalWaveHeight(ox + x * cellSize, oz + z * cellSize);
        }
    }
    return h;
}

#define P4_CHECK(cond, msg)                                                                 \
    do {                                                                                    \
        if (!(cond)) {                                                                      \
            std::cerr << "[FAIL] " << msg << " (" << __FILE__ << ":" << __LINE__ << ")\n";  \
            return 1;                                                                       \
        }                                                                                   \
    } while (0)

int runHeadlessSuite() {
    using namespace Lu::Component;
    std::cout << "=== LuEngine Physics Phase 4 Headless Verification ===\n";

    flecs::world world;
    world.import<Lu::Module::PhysicsModule>();
    world.import<Phase4LayersModule>();
    const auto& L = world.get<Phase4Layers>();

    auto& streamCfg = world.ensure<PhysicsStreamingConfig>();
    streamCfg.chunkWorldSize = 16.0f;
    streamCfg.seamPadding = 0.05f;
    streamCfg.boundaryPolicy = WorldBoundaryPolicy::IgnoreOutsideWorldBounds;

    // 1. Spawn a 2x2 seamless terrain grid: chunks (0,0), (1,0), (0,1), (1,1), each 16m x 16m (17x17 samples)
    const uint32_t N = 17;
    const float cell = 1.0f;
    auto h00 = buildChunkHeights({0, 0}, N, cell, /*flat=*/true);
    // Carve a 2x2 hole at samples (3..4, 3..4) in chunk (0,0)
    h00[3 * N + 3] = TerrainChunk::kHoleValue;
    h00[3 * N + 4] = TerrainChunk::kHoleValue;
    h00[4 * N + 3] = TerrainChunk::kHoleValue;
    h00[4 * N + 4] = TerrainChunk::kHoleValue;

    // Per-cell materials on (0,0): top half (z < 8) = Mud (high friction), bottom half (z >= 8) = Ice (low friction)
    std::vector<uint8_t> matIdx((N - 1) * (N - 1), 0);
    for (uint32_t z = 8; z < N - 1; ++z) {
        for (uint32_t x = 0; x < N - 1; ++x) {
            matIdx[z * (N - 1) + x] = 1; // Ice
        }
    }

    auto c00 = Lu::Module::spawnTerrainChunk(world, {0, 0}, h00, N, cell, 1.0f, 0.0f, /*startActive=*/true, L.Terrain);
    c00.get_mut<TerrainChunk>().materials = {
        {.name = "Mud", .surfaceId = 1, .friction = 1.2f,  .restitution = 0.0f},
        {.name = "Ice", .surfaceId = 2, .friction = 0.01f, .restitution = 0.0f},
    };
    c00.get_mut<TerrainChunk>().materialIndices = std::move(matIdx);

    auto c10 = Lu::Module::spawnTerrainChunk(world, {1, 0}, buildChunkHeights({1, 0}, N, cell, true), N, cell, 1.0f, 0.0f, true, L.Terrain);
    auto c01 = Lu::Module::spawnTerrainChunk(world, {0, 1}, buildChunkHeights({0, 1}, N, cell, true), N, cell, 1.0f, 0.0f, true, L.Terrain);
    auto c11 = Lu::Module::spawnTerrainChunk(world, {1, 1}, buildChunkHeights({1, 1}, N, cell, true), N, cell, 1.0f, 0.0f, true, L.Terrain);

    P4_CHECK(c00.get<TerrainChunk>().validateSeamWith(c10.get<TerrainChunk>()), "Seam (0,0)-(1,0) must match");
    P4_CHECK(c00.get<TerrainChunk>().validateSeamWith(c01.get<TerrainChunk>()), "Seam (0,0)-(0,1) must match");
    P4_CHECK(c10.get<TerrainChunk>().validateSeamWith(c11.get<TerrainChunk>()), "Seam (1,0)-(1,1) must match");
    P4_CHECK(c01.get<TerrainChunk>().validateSeamWith(c11.get<TerrainChunk>()), "Seam (0,1)-(1,1) must match");

    // Hole test ball over (3.5, 2.0, 3.5)
    auto holeBall = world.entity("HoleBall")
        .set<Transform>({{3.5f, 1.5f, 3.5f}, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}})
        .set<RigidBodyDesc>({.shape = ShapeKind::Sphere, .kind = BodyKind::Dynamic, .halfExtents = {0.35f, 0.35f, 0.35f}, .layer = L.DynamicProp});

    // Per-cell material test: Mud crate (z=2) vs Ice crate (z=12), both sliding in +X at 6 m/s
    auto mudCrate = world.entity("MudCrate")
        .set<Transform>({{6.0f, 0.51f, 2.0f}, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}})
        .set<RigidBodyDesc>({.shape = ShapeKind::Box, .kind = BodyKind::Dynamic, .halfExtents = {0.5f, 0.5f, 0.5f}, .friction = 0.8f, .layer = L.DynamicProp, .linearVelocity = {6.0f, 0.0f, 0.0f}});
    auto iceCrate = world.entity("IceCrate")
        .set<Transform>({{6.0f, 0.51f, 12.0f}, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}})
        .set<RigidBodyDesc>({.shape = ShapeKind::Box, .kind = BodyKind::Dynamic, .halfExtents = {0.5f, 0.5f, 0.5f}, .friction = 0.8f, .layer = L.DynamicProp, .linearVelocity = {6.0f, 0.0f, 0.0f}});

    // Step 1 second -> verify hole & ice vs mud friction
    for (int i = 0; i < 60; ++i) world.progress(1.0f / 60.0f);
    const float holeY = holeBall.get<Transform>().position.y;
    const float mudX = mudCrate.get<Transform>().position.x;
    const float iceX = iceCrate.get<Transform>().position.x;
    std::cout << "  [Heightfield] holeBallY=" << holeY << " mudCrateX=" << mudX << " iceCrateX=" << iceX << "\n";
    P4_CHECK(holeY < -1.5f, "Ball above kHoleValue terrain hole must fall through");
    P4_CHECK(iceX > mudX + 1.0f, "Crate sliding on Ice cells must travel significantly farther than on Mud cells");

    holeBall.destruct();
    mudCrate.destruct();
    iceCrate.destruct();
    world.progress(1.0f / 60.0f);

    // 2. Edge (2-chunk) and Corner (4-chunk) RigidBody & Sensor streaming fixtures!
    auto interiorBox = world.entity("InteriorBox")
        .set<Transform>({{8.0f, 0.6f, 8.0f}, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}})
        .set<RigidBodyDesc>({.shape = ShapeKind::Box, .kind = BodyKind::Dynamic, .halfExtents = {0.5f, 0.5f, 0.5f}, .layer = L.DynamicProp});
    auto interiorSensor = world.entity("InteriorSensor")
        .set<Transform>({{8.0f, 1.0f, 4.0f}, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}})
        .set<PhysicsSensor>({.shape = ShapeKind::Sphere, .motionKind = static_cast<uint8_t>(BodyKind::Static), .halfExtents = {1.0f, 1.0f, 1.0f}, .layer = L.Trigger, .streamWithTerrain = true});

    // Straddling exact edge x = 16.0 between (0,0) and (1,0)
    auto edgeBox = world.entity("EdgeBox")
        .set<Transform>({{16.0f, 0.6f, 8.0f}, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}})
        .set<RigidBodyDesc>({.shape = ShapeKind::Box, .kind = BodyKind::Dynamic, .halfExtents = {1.0f, 0.5f, 0.5f}, .layer = L.DynamicProp});
    auto edgeSensor = world.entity("EdgeSensor")
        .set<Transform>({{16.0f, 1.0f, 5.0f}, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}})
        .set<PhysicsSensor>({.shape = ShapeKind::Box, .motionKind = static_cast<uint8_t>(BodyKind::Static), .halfExtents = {1.0f, 1.0f, 1.0f}, .layer = L.Trigger, .streamWithTerrain = true});

    // Straddling exact 4-way corner (16.0, *, 16.0) of (0,0), (1,0), (0,1), (1,1)
    auto cornerBox = world.entity("CornerBox")
        .set<Transform>({{16.0f, 0.6f, 16.0f}, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}})
        .set<RigidBodyDesc>({.shape = ShapeKind::Box, .kind = BodyKind::Dynamic, .halfExtents = {1.0f, 0.5f, 1.0f}, .layer = L.DynamicProp});
    auto cornerSensor = world.entity("CornerSensor")
        .set<Transform>({{16.0f, 1.5f, 16.0f}, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}})
        .set<PhysicsSensor>({.shape = ShapeKind::Sphere, .motionKind = static_cast<uint8_t>(BodyKind::Static), .halfExtents = {1.2f, 1.2f, 1.2f}, .layer = L.Trigger, .streamWithTerrain = true});

    // PhysicsAlwaysActive entity on (0,0) -> must NEVER freeze
    auto alwaysActive = world.entity("AlwaysActiveBox")
        .add<PhysicsAlwaysActive>()
        .set<Transform>({{10.0f, 0.6f, 10.0f}, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}})
        .set<RigidBodyDesc>({.shape = ShapeKind::Box, .kind = BodyKind::Dynamic, .halfExtents = {0.4f, 0.4f, 0.4f}, .layer = L.DynamicProp});

    // Rolling sphere to verify velocity preservation across freeze/thaw
    auto rollingSphere = world.entity("RollingSphere")
        .set<Transform>({{2.0f, 0.5f, 10.0f}, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}})
        .set<RigidBodyDesc>({.shape = ShapeKind::Sphere, .kind = BodyKind::Dynamic, .halfExtents = {0.45f, 0.45f, 0.45f}, .friction = 0.0f, .layer = L.DynamicProp, .linearVelocity = {4.0f, 0.0f, 0.0f}});

    world.progress(1.0f / 60.0f);
    world.progress(1.0f / 60.0f);

    // Test A: Deactivate chunk (1,0) -> edge & corner bodies+sensors MUST freeze; interior MUST stay active!
    c10.remove<PhysicsActive>(); c10.add<PhysicsInactive>();
    world.progress(1.0f / 60.0f);
    P4_CHECK(edgeBox.has<PhysicsFrozenByTerrain>() && edgeBox.has<PhysicsInactive>(), "2-chunk EdgeBox must freeze when (1,0) deactivates");
    P4_CHECK(edgeSensor.has<PhysicsFrozenByTerrain>() && edgeSensor.has<PhysicsInactive>(), "2-chunk EdgeSensor must freeze when (1,0) deactivates");
    P4_CHECK(cornerBox.has<PhysicsFrozenByTerrain>() && cornerBox.has<PhysicsInactive>(), "4-chunk CornerBox must freeze when (1,0) deactivates");
    P4_CHECK(cornerSensor.has<PhysicsFrozenByTerrain>() && cornerSensor.has<PhysicsInactive>(), "4-chunk CornerSensor must freeze when (1,0) deactivates");
    P4_CHECK(interiorBox.has<PhysicsActive>() && !interiorBox.has<PhysicsFrozenByTerrain>(), "InteriorBox on (0,0) must stay active");
    P4_CHECK(interiorSensor.has<PhysicsActive>() && !interiorSensor.has<PhysicsFrozenByTerrain>(), "InteriorSensor on (0,0) must stay active");

    // Test B: Simultaneously deactivate (0,1) AND (1,1) in the same frame -> zero duplicate registry entries!
    c01.remove<PhysicsActive>(); c01.add<PhysicsInactive>();
    c11.remove<PhysicsActive>(); c11.add<PhysicsInactive>();
    world.progress(1.0f / 60.0f);
    const size_t frozenCount = world.get<PhysicsWorldContext>().frozenRegistry.count();
    std::cout << "  [Edge/Corner] frozenRegistry.count()=" << frozenCount << " (expected 4, zero duplicates)\n";
    P4_CHECK(frozenCount == 4, "FrozenChunkRegistry must deduplicate across simultaneous multi-chunk deactivations");

    // Test C: Reactivate (1,0) while (0,1) & (1,1) are still inactive -> Edge thaws, Corner stays frozen!
    c10.remove<PhysicsInactive>(); c10.add<PhysicsActive>();
    world.progress(1.0f / 60.0f);
    P4_CHECK(edgeBox.has<PhysicsActive>() && !edgeBox.has<PhysicsFrozenByTerrain>(), "EdgeBox must thaw once BOTH (0,0) and (1,0) are active");
    P4_CHECK(edgeSensor.has<PhysicsActive>() && !edgeSensor.has<PhysicsFrozenByTerrain>(), "EdgeSensor must thaw once BOTH (0,0) and (1,0) are active");
    P4_CHECK(cornerBox.has<PhysicsFrozenByTerrain>() && cornerBox.has<PhysicsInactive>(), "CornerBox must stay frozen while (0,1)/(1,1) are inactive");
    P4_CHECK(cornerSensor.has<PhysicsFrozenByTerrain>() && cornerSensor.has<PhysicsInactive>(), "CornerSensor must stay frozen while (0,1)/(1,1) are inactive");

    // Test D: Reactivate (0,1) -> 3 of 4 chunks active, Corner MUST STILL STAY FROZEN!
    c01.remove<PhysicsInactive>(); c01.add<PhysicsActive>();
    world.progress(1.0f / 60.0f);
    P4_CHECK(cornerBox.has<PhysicsFrozenByTerrain>() && cornerBox.has<PhysicsInactive>(), "CornerBox must stay frozen when only 3 of 4 chunks are active");
    P4_CHECK(cornerSensor.has<PhysicsFrozenByTerrain>() && cornerSensor.has<PhysicsInactive>(), "CornerSensor must stay frozen when only 3 of 4 chunks are active");

    // Test E: Spawn-on-inactive-chunk guard while (1,1) is STILL inactive!
    auto lateCrate = world.entity("LateSpawnCrate")
        .set<Transform>({{24.0f, 3.0f, 24.0f}, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}})
        .set<RigidBodyDesc>({.shape = ShapeKind::Box, .kind = BodyKind::Dynamic, .halfExtents = {0.5f, 0.5f, 0.5f}, .layer = L.DynamicProp});
    auto lateSensor = world.entity("LateSpawnSensor")
        .set<Transform>({{24.0f, 1.0f, 24.0f}, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}})
        .set<PhysicsSensor>({.shape = ShapeKind::Sphere, .motionKind = static_cast<uint8_t>(BodyKind::Static), .halfExtents = {1.0f, 1.0f, 1.0f}, .layer = L.Trigger});
    world.progress(1.0f / 60.0f);
    P4_CHECK(lateCrate.has<PhysicsFrozenByTerrain>() && lateCrate.has<PhysicsInactive>(),
             "Crate spawned above inactive chunk (1,1) must start frozen instead of falling into void");
    P4_CHECK(lateSensor.has<PhysicsFrozenByTerrain>() && lateSensor.has<PhysicsInactive>(),
             "Sensor spawned above inactive chunk (1,1) must start frozen");
    P4_CHECK(std::abs(lateCrate.get<Transform>().position.y - 3.0f) < 0.01f,
             "Spawn-frozen crate must not fall while chunk is inactive");

    // Test F: Reactivate (1,1) -> ALL 4 chunks active -> Corner + LateSpawn bodies & sensors thaw!
    c11.remove<PhysicsInactive>(); c11.add<PhysicsActive>();
    world.progress(1.0f / 60.0f);
    P4_CHECK(cornerBox.has<PhysicsActive>() && !cornerBox.has<PhysicsFrozenByTerrain>(), "CornerBox must thaw when all 4 chunks are active");
    P4_CHECK(cornerSensor.has<PhysicsActive>() && !cornerSensor.has<PhysicsFrozenByTerrain>(), "CornerSensor must thaw when all 4 chunks are active");
    P4_CHECK(lateCrate.has<PhysicsActive>() && lateSensor.has<PhysicsActive>(), "Late-spawned entities must thaw when (1,1) activates");
    P4_CHECK(world.get<PhysicsWorldContext>().frozenRegistry.count() == 0, "FrozenChunkRegistry must be empty once all chunks are active");

    // Test G: Velocity preservation across freeze/thaw + PhysicsAlwaysActive immunity
    const float rollXBefore = rollingSphere.get<Transform>().position.x;
    c00.remove<PhysicsActive>(); c00.add<PhysicsInactive>();
    world.progress(1.0f / 60.0f);
    P4_CHECK(rollingSphere.has<PhysicsFrozenByTerrain>(), "RollingSphere on (0,0) must freeze");
    P4_CHECK(alwaysActive.has<PhysicsActive>() && !alwaysActive.has<PhysicsFrozenByTerrain>(), "PhysicsAlwaysActive must NOT freeze");
    const float rollXFrozen = rollingSphere.get<Transform>().position.x;
    for (int i = 0; i < 10; ++i) world.progress(1.0f / 60.0f);
    P4_CHECK(std::abs(rollingSphere.get<Transform>().position.x - rollXFrozen) < 1e-4f, "Frozen RollingSphere must not move");
    c00.remove<PhysicsInactive>(); c00.add<PhysicsActive>();
    for (int i = 0; i < 15; ++i) world.progress(1.0f / 60.0f);
    std::cout << "  [Roll] before=" << rollXBefore << " frozen=" << rollXFrozen
              << " after=" << rollingSphere.get<Transform>().position.x
              << " active=" << rollingSphere.has<PhysicsActive>()
              << " stillFrozen=" << rollingSphere.has<PhysicsFrozenByTerrain>() << "\n";
    P4_CHECK(rollingSphere.get<Transform>().position.x > rollXFrozen + 0.5f && rollingSphere.get<Transform>().position.x > rollXBefore,
             "Thawed RollingSphere must resume moving with its preserved pre-freeze velocity");

    // Test H: Runtime heightfield deformation wakes sleeping crate & drops it into crater
    auto craterCrate = world.entity("CraterCrate")
        .set<Transform>({{24.0f, 0.55f, 8.0f}, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}})
        .set<RigidBodyDesc>({.shape = ShapeKind::Box, .kind = BodyKind::Dynamic, .halfExtents = {0.5f, 0.5f, 0.5f}, .layer = L.DynamicProp});
    world.progress(1.0f / 60.0f);
    craterCrate.add<PhysicsSleep>();
    world.progress(1.0f / 60.0f);
    P4_CHECK(craterCrate.has<PhysicsSleeping>(), "CraterCrate should be sleeping before deformation");

    // Carve a 3m deep crater at local (7..9, 7..9) in chunk (1,0) (world x=23..25, z=7..9)
    auto& tc10 = c10.get_mut<TerrainChunk>();
    for (uint32_t z = 6; z <= 10; ++z) {
        for (uint32_t x = 6; x <= 10; ++x) {
            tc10.heights[z * N + x] = -3.0f;
        }
    }
    c10.set<TerrainChunkDirtyRegion>({.minSampleX = 6, .minSampleZ = 6, .countX = 5, .countZ = 5});
    for (int i = 0; i < 40; ++i) world.progress(1.0f / 60.0f);
    const float craterY = craterCrate.get<Transform>().position.y;
    std::cout << "  [Deform] craterCrateY=" << craterY << " (started at y=0.55)\n";
    P4_CHECK(craterY < -1.0f, "Runtime HeightField deformation must wake sleeping crate and drop it into crater");

    std::cout << "[PASS] All Phase 4 headless assertions succeeded!\n";
    return 0;
}

// -----------------------------------------------------------------------------
// Interactive 3D Vulkan Demo
// -----------------------------------------------------------------------------
struct Phase4InteractiveModule {
    explicit Phase4InteractiveModule(flecs::world& world) {
        using namespace Lu::Component;
        world.import<Lu::Module::FlyingCamera>();

        const auto& L = world.get<Phase4Layers>();

        auto& streamCfg = world.ensure<PhysicsStreamingConfig>();
        streamCfg.chunkWorldSize = 16.0f;
        streamCfg.activateRadius = 14.0f;
        streamCfg.deactivateRadius = 18.0f;
        streamCfg.updateInterval = 0.05f;
        streamCfg.seamPadding = 0.05f;

        const glm::vec3 camPos{16.0f, 16.0f, -10.0f};
        auto cam = world.entity("Camera")
            .add<PhysicsFocus>()
            .set<Transform>({camPos, glm::vec3(0.0f), glm::vec3(1.0f)})
            .add<InputState>()
            .set<FlyingCamera>({
                .position      = camPos,
                .angle         = FlyingCamera::lookAt(camPos, {16.0f, 0.0f, 16.0f}),
                .speed         = 14.0f,
                .rotationSpeed = 0.004f,
                .fov           = glm::radians(60.0f),
                .nearClip      = 0.1f,
                .farClip       = 300.0f,
                .direction     = glm::normalize(glm::vec3(16.0f, 0.0f, 16.0f) - camPos),
            });

        auto sunParent = world.entity("SunParent")
            .set<Transform>(Transform({0.0f, 30.0f, 0.0f}, {-0.8f, 0.4f, 0.0f}, {1.0f, 1.0f, 1.0f}))
            .add<TransformGpu>();
        world.entity("Sun").child_of(sunParent)
            .set<Light>({.type = Lu::LightType::Directional, .color = {1.0f, 0.97f, 0.92f}, .intensity = 2.2f});

        // 4x4 seamless wave terrain grid (64m x 64m total)
        const uint32_t N = 17;
        const float cell = 1.0f;
        for (int cz = 0; cz < 4; ++cz) {
            for (int cx = 0; cx < 4; ++cx) {
                auto heights = buildChunkHeights({cx, cz}, N, cell, false);
                Lu::Module::spawnTerrainChunk(world, {cx, cz}, std::move(heights), N, cell, 1.0f, 0.0f, false, L.Terrain);
            }
        }

        // Edge & Corner fixtures on seams
        for (int i = 1; i <= 3; ++i) {
            const float seam = i * 16.0f;
            // Edge box + sensor on X seam
            world.entity()
                .set<Transform>(Transform({seam, 2.0f, 8.0f}, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}))
                .set<RigidBodyDesc>({.shape = ShapeKind::Box, .kind = BodyKind::Dynamic, .halfExtents = {1.2f, 0.5f, 0.5f}, .layer = L.DynamicProp});
            world.entity()
                .set<Transform>(Transform({seam, 1.5f, 24.0f}, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}))
                .set<PhysicsSensor>({.shape = ShapeKind::Sphere, .motionKind = static_cast<uint8_t>(BodyKind::Static), .halfExtents = {1.2f, 1.2f, 1.2f}, .layer = L.Trigger});
            // 4-way corner box + sensor
            world.entity()
                .set<Transform>(Transform({seam, 2.5f, seam}, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}))
                .set<RigidBodyDesc>({.shape = ShapeKind::Box, .kind = BodyKind::Dynamic, .halfExtents = {1.2f, 0.6f, 1.2f}, .layer = L.DynamicProp});
            world.entity()
                .set<Transform>(Transform({seam, 2.0f, seam}, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}))
                .set<PhysicsSensor>({.shape = ShapeKind::Sphere, .motionKind = static_cast<uint8_t>(BodyKind::Static), .halfExtents = {1.5f, 1.5f, 1.5f}, .layer = L.Trigger});
        }

        auto printTimer = std::make_shared<float>(0.0f);
        std::cout << "\n=== Phase 4 Heightfields & Streaming Demo Controls ===\n"
                  << "  WASD + RMB : Fly camera (PhysicsFocus) across 4x4 terrain chunks\n"
                  << "               Green chunk = Active, Gray chunk = Inactive, Cyan body/sensor = Frozen\n"
                  << "  N          : Spawn a crate above distant chunk (3,3) to test spawn-on-inactive guard\n\n";

        world.system<const FlyingCamera, const InputState>("Phase4DemoController")
            .kind(flecs::OnUpdate)
            .each([printTimer, L](flecs::iter& it, size_t, const FlyingCamera& fc, const InputState& in) {
                flecs::world w = it.world();
                if (in.keys[GLFW_KEY_N].pressedThisFrame) {
                    w.entity()
                        .set<Transform>(Transform({56.0f, 4.0f, 56.0f}, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}))
                        .set<RigidBodyDesc>({.shape = ShapeKind::Box, .kind = BodyKind::Dynamic, .halfExtents = {0.6f, 0.6f, 0.6f}, .layer = L.DynamicProp});
                    std::cout << "[Demo] Spawned crate at (56, 4, 56) over chunk (3,3)\n";
                }
                *printTimer += it.delta_time();
                if (*printTimer >= 1.5f) {
                    *printTimer = 0.0f;
                    if (const auto* ctx = Lu::Physics::tryGetContext(w)) {
                        std::cout << "[Streaming] focus=(" << fc.position.x << ", " << fc.position.z
                                  << ") frozenEntities=" << ctx->frozenRegistry.count() << "\n";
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

    Lu::App("LuEngine — Physics Phase 4 Heightfields & Edge/Corner-Safe Streaming", false, 1280, 720)
        .registerMeshPipe(Lu::GraphicsPipelineConfig{
            .name           = "MeshPipe::Simple",
            .capacity       = 4096,
            .vertexShader   = "shader/mesh_basic.vert.spv",
            .fragmentShader = "shader/mesh_pbr.frag.spv",
            .cullMode       = VK_CULL_MODE_NONE,
        })
        .registerShape("Mesh::Cube", Lu::Shape::Cube{.halfSize = glm::vec3(0.5f)})
        .importModule<Phase4LayersModule>()
        .importModule<Lu::Module::PhysicsDebug>()
        .importModule<Phase4InteractiveModule>()
        .run();

    return 0;
}
