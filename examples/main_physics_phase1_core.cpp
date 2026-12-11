// Phase 1 Physics Test & Interactive Demo:
//   - Generic per-game Hit Layers (PhysicsLayerRegistry defined in a game module)
//   - Multi-world isolation (no process-global physics state)
//   - Flecs 4.1 order-independent dirty-tag lifecycle & batched body creation
//   - Fixed-timestep simulation + PhysicsPose render interpolation
//   - Filtered PhysicsRay, PhysicsRayAllHits, PhysicsShapeCast, PhysicsPointQuery
//   - Leak-free teardown & contact relation cleanup
//
// Usage:
//   lu_physics_phase1_core.exe             -> Interactive 3D Vulkan demo (WASD + RMB look)
//   lu_physics_phase1_core.exe --headless  -> Automated headless verification suite

#include "App.hpp"
#include "Shape.hpp"
#include "FlyingCamera.hpp"
#include "PhysicsDebugModule.hpp"

#include <cmath>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>

namespace {

// -----------------------------------------------------------------------------
// Custom per-game Hit Layers defined inside a game Flecs module (NOT hardcoded in engine!)
// -----------------------------------------------------------------------------
struct DemoGameLayers {
    Lu::PhysicsLayer Floor;
    Lu::PhysicsLayer TeamA;
    Lu::PhysicsLayer TeamB;
    Lu::PhysicsLayer Ghost;      // Collides ONLY with Floor; passes through TeamA & TeamB
    Lu::PhysicsLayer Trigger;    // Sensor layer detecting TeamA & TeamB
};

struct DemoLayersModule {
    explicit DemoLayersModule(flecs::world& world) {
        auto& reg = world.ensure<Lu::Component::PhysicsLayerRegistry>();
        DemoGameLayers L{
            .Floor   = reg.define("Floor",   Lu::BroadPhaseKind::NonMoving),
            .TeamA   = reg.define("TeamA",   Lu::BroadPhaseKind::Moving),
            .TeamB   = reg.define("TeamB",   Lu::BroadPhaseKind::Moving),
            .Ghost   = reg.define("Ghost",   Lu::BroadPhaseKind::Moving),
            .Trigger = reg.define("Trigger", Lu::BroadPhaseKind::Sensor),
        };

        reg.allow(L.Floor, L.TeamA);
        reg.allow(L.Floor, L.TeamB);
        reg.allow(L.Floor, L.Ghost);

        reg.allow(L.TeamA, L.TeamA);
        reg.allow(L.TeamA, L.TeamB);
        reg.allow(L.TeamB, L.TeamB);

        reg.allow(L.Trigger, L.TeamA);
        reg.allow(L.Trigger, L.TeamB);

        reg.setDefaultStaticLayer(L.Floor);
        reg.setDefaultDynamicLayer(L.TeamA);
        reg.setDefaultSensorLayer(L.Trigger);

        world.set<DemoGameLayers>(L);
    }
};

// -----------------------------------------------------------------------------
// Headless automated verification suite (--headless)
// -----------------------------------------------------------------------------
#define P1_CHECK(cond, msg)                                                                 \
    do {                                                                                    \
        if (!(cond)) {                                                                      \
            std::cerr << "[FAIL] " << msg << " (" << __FILE__ << ":" << __LINE__ << ")\n";  \
            return 1;                                                                       \
        }                                                                                   \
    } while (0)

int runHeadlessSuite() {
    using namespace Lu::Component;
    std::cout << "=== LuEngine Physics Phase 1 Headless Verification ===\n";

    // 1. Custom game-module layers imported AFTER PhysicsModule + lazy init
    flecs::world world;
    world.import<Lu::Module::PhysicsModule>();
    world.import<DemoLayersModule>();

    auto* phys = Lu::Physics::tryGetPhysics(world);
    P1_CHECK(phys != nullptr && !phys->isInitialized(),
             "PhysicsSystem must be lazily initialized on first PrePhysics, not in PhysicsModule ctor");

    const auto& L = world.get<DemoGameLayers>();

    // Floor
    auto floor = world.entity("Floor")
        .set<Transform>({{0.0f, -0.5f, 0.0f}, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}})
        .set<RigidBodyDesc>({
            .shape = ShapeKind::Box,
            .kind = BodyKind::Static,
            .halfExtents = {30.0f, 0.5f, 30.0f},
            .layer = L.Floor,
        });

    // 2. Order-independent spawning in deferred mode:
    //    Entity A attaches RigidBodyDesc BEFORE Transform; Entity B attaches Transform BEFORE RigidBodyDesc.
    flecs::entity boxA, boxB, ghostBox;
    world.defer_begin();
    boxA = world.entity("TeamA_OrderDescFirst")
        .set<RigidBodyDesc>({.shape = ShapeKind::Box, .kind = BodyKind::Dynamic, .halfExtents = {0.5f, 0.5f, 0.5f}, .layer = L.TeamA})
        .set<Transform>({{0.0f, 0.55f, 0.0f}, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}});

    boxB = world.entity("TeamB_OrderTransformFirst")
        .set<Transform>({{0.0f, 2.2f, 0.0f}, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}})
        .set<RigidBodyDesc>({.shape = ShapeKind::Box, .kind = BodyKind::Dynamic, .halfExtents = {0.5f, 0.5f, 0.5f}, .layer = L.TeamB});

    // Ghost box starts directly above boxA at the same XZ — should fall THROUGH boxA and land on Floor (y ~= 0.5)!
    ghostBox = world.entity("GhostBox")
        .set<Transform>({{0.0f, 4.0f, 0.0f}, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}})
        .set<RigidBodyDesc>({.shape = ShapeKind::Box, .kind = BodyKind::Dynamic, .halfExtents = {0.45f, 0.45f, 0.45f}, .layer = L.Ghost});
    world.defer_end();

    // First tick finalizes registry, initializes Jolt, and builds all 4 bodies in a batch
    world.progress(1.0f / 60.0f);
    P1_CHECK(phys->isInitialized(), "PhysicsSystem should be initialized after first tick");
    P1_CHECK(world.get<PhysicsLayerRegistry>().isFinalized(), "PhysicsLayerRegistry should be finalized");
    P1_CHECK(boxA.has<PhysicsBody>() && boxB.has<PhysicsBody>() && ghostBox.has<PhysicsBody>(),
             "Order-independent deferred spawning must create PhysicsBody on all entities");
    P1_CHECK(phys->getBodyTable().activeCount() == 4, "Expected exactly 4 mapped bodies in BodyEntityTable");
    P1_CHECK(phys->broadPhaseOptimizeCount() >= 1, "Adding static floor should trigger automatic OptimizeBroadPhase");

    // Step 2 seconds so boxB lands on boxA (y ~= 1.5), while ghostBox passes through both and lands on Floor (y ~= 0.45).
    // Note: Jolt removes contacts when bodies go to sleep after ~0.5s, so observe Touching while awake.
    bool sawTeamABTouch = false;
    bool sawGhostTouchAB = false;
    for (int i = 0; i < 120; ++i) {
        world.progress(1.0f / 60.0f);
        if (boxA.has<Touching>(boxB) && boxB.has<Touching>(boxA)) sawTeamABTouch = true;
        if (ghostBox.has<Touching>(boxA) || ghostBox.has<Touching>(boxB)) sawGhostTouchAB = true;
    }
    const float yA = boxA.get<Transform>().position.y;
    const float yB = boxB.get<Transform>().position.y;
    const float yG = ghostBox.get<Transform>().position.y;
    std::cout << "  [Layers] yA=" << yA << " yB=" << yB << " yGhost=" << yG << "\n";
    P1_CHECK(yA > 0.35f && yA < 0.70f, "TeamA box should rest on Floor");
    P1_CHECK(yB > 1.30f && yB < 1.75f, "TeamB box should stack on top of TeamA box");
    P1_CHECK(yG > 0.30f && yG < 0.65f, "Ghost box should pass through TeamA/TeamB and rest on Floor");
    P1_CHECK(sawTeamABTouch, "TeamA and TeamB should have produced a Touching relation while awake");
    P1_CHECK(!sawGhostTouchAB, "Ghost must never touch TeamA/TeamB");

    // 3. Spatial queries: filtered PhysicsRay, PhysicsRayAllHits, PhysicsShapeCast, PhysicsPointQuery
    auto sensorZone = world.entity("SensorZone")
        .set<Transform>({{6.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}})
        .set<RigidBodyDesc>({
            .shape = ShapeKind::Box,
            .kind = BodyKind::Static,
            .halfExtents = {1.0f, 1.0f, 1.0f},
            .isSensor = true,
            .layer = L.Trigger,
        });

    auto target1 = world.entity("Target1")
        .set<Transform>({{10.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}})
        .set<RigidBodyDesc>({.shape = ShapeKind::Box, .kind = BodyKind::Static, .halfExtents = {0.5f, 1.0f, 1.0f}, .layer = L.TeamA});
    auto target2 = world.entity("Target2")
        .set<Transform>({{14.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}})
        .set<RigidBodyDesc>({.shape = ShapeKind::Box, .kind = BodyKind::Static, .halfExtents = {0.5f, 1.0f, 1.0f}, .layer = L.TeamB});

    auto rayAll = world.entity("RayAll")
        .add<PhysicsRayCast>()
        .set<PhysicsRay>({.origin = {2.0f, 1.0f, 0.0f}, .direction = {1.0f, 0.0f, 0.0f}, .maxDistance = 30.0f})
        .set<PhysicsRayAllHits>({});

    auto rayFiltered = world.entity("RayFiltered")
        .add<PhysicsRayCast>()
        .set<PhysicsRay>({
            .origin = {2.0f, 1.0f, 0.0f},
            .direction = {1.0f, 0.0f, 0.0f},
            .maxDistance = 30.0f,
            .layerMask = Lu::PhysicsLayerMask::of(L.TeamB),
            .ignoreSensors = true,
        })
        .set<PhysicsRayHit>({});

    auto shapeCast = world.entity("ShapeCast")
        .set<PhysicsShapeCast>({
            .shape = ShapeKind::Sphere,
            .halfExtents = {0.4f, 0.4f, 0.4f},
            .origin = {2.0f, 1.0f, 0.0f},
            .direction = {1.0f, 0.0f, 0.0f},
            .maxDistance = 30.0f,
            .ignoreSensors = true,
        })
        .set<PhysicsShapeCastHit>({});

    auto pointQuery = world.entity("PointQuery")
        .set<PhysicsPointQuery>({.point = {6.0f, 1.0f, 0.0f}, .ignoreSensors = false})
        .set<PhysicsPointQueryResult>({});

    rayAll.set<PhysicsRayHit>({});
    world.progress(1.0f / 60.0f);

    const auto& allHits = rayAll.get<PhysicsRayAllHits>().hits;
    P1_CHECK(allHits.size() == 3, "PhysicsRayAllHits should hit SensorZone, Target1, and Target2");
    P1_CHECK(allHits[0].entity == sensorZone.id() && allHits[0].isSensor, "First hit should be SensorZone");
    P1_CHECK(allHits[1].entity == target1.id(), "Second hit should be Target1");
    P1_CHECK(allHits[2].entity == target2.id(), "Third hit should be Target2");

    const auto& filteredHit = rayFiltered.get<PhysicsRayHit>();
    P1_CHECK(filteredHit.hit && filteredHit.entity == target2.id(),
             "Filtered ray with PhysicsLayerMask::of(TeamB) should skip SensorZone & Target1 and hit Target2");

    const auto& scHit = shapeCast.get<PhysicsShapeCastHit>();
    P1_CHECK(scHit.hit && scHit.entity == target1.id(),
             "Sphere shape cast with ignoreSensors=true should hit Target1");

    const auto& pqRes = pointQuery.get<PhysicsPointQueryResult>();
    P1_CHECK(pqRes.entities.size() == 1 && pqRes.entities[0] == sensorZone.id(),
             "PointQuery inside SensorZone should return SensorZone");
    std::cout << "  [Queries] AllHits=3, FilteredRay=Target2, ShapeCast=Target1, PointQuery=SensorZone\n";

    // 4. Fixed-timestep interpolation & pause verification
    auto fallingBox = world.entity("InterpBox")
        .set<Transform>({{-8.0f, 20.0f, 0.0f}, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}})
        .set<RigidBodyDesc>({.shape = ShapeKind::Box, .kind = BodyKind::Dynamic, .halfExtents = {0.5f, 0.5f, 0.5f}, .layer = L.TeamA});
    world.progress(1.0f / 60.0f); // create & step 1
    world.progress(1.0f / 60.0f); // step 2 so velocity > 0
    world.progress(0.5f / 60.0f); // half substep => alpha ~= 0.5
    const auto& ctx = world.get<PhysicsWorldContext>();
    const auto& pose = fallingBox.get<PhysicsPose>();
    const float interpY = fallingBox.get<Transform>().position.y;
    std::cout << "  [Interp] alpha=" << ctx.interpolationAlpha
              << " prevY=" << pose.prevPosition.y << " currY=" << pose.currPosition.y << " tfY=" << interpY << "\n";
    P1_CHECK(ctx.interpolationAlpha > 0.3f && ctx.interpolationAlpha < 0.7f, "Expected ~0.5 interpolation alpha");
    P1_CHECK(interpY <= pose.prevPosition.y + 1e-4f && interpY >= pose.currPosition.y - 1e-4f,
             "Interpolated Transform.y must lie between prevPosition.y and currPosition.y");

    world.get_mut<PhysicsSimulationConfig>().paused = true;
    const uint64_t subStepsBeforePause = world.get<PhysicsWorldContext>().totalSubSteps;
    world.progress(1.0f / 30.0f);
    P1_CHECK(world.get<PhysicsWorldContext>().totalSubSteps == subStepsBeforePause,
             "Paused PhysicsSimulationConfig must not advance substeps");
    world.get_mut<PhysicsSimulationConfig>().paused = false;

    // 5. Bulk batch spawn (500 boxes) + clean teardown verification
    std::vector<flecs::entity> bulk;
    bulk.reserve(500);
    world.defer_begin();
    for (int i = 0; i < 500; ++i) {
        const float x = -12.0f + static_cast<float>(i % 20) * 1.15f;
        const float z = -12.0f + static_cast<float>(i / 20) * 1.15f;
        bulk.push_back(world.entity()
            .set<Transform>({{x, 6.0f + (i % 5) * 1.1f, z}, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}})
            .set<RigidBodyDesc>({.shape = ShapeKind::Box, .kind = BodyKind::Dynamic, .halfExtents = {0.4f, 0.4f, 0.4f}, .layer = L.TeamA}));
    }
    world.defer_end();
    world.progress(1.0f / 60.0f);
    P1_CHECK(phys->getBodyTable().activeCount() == 508, "Expected 508 mapped bodies after 500-box batch spawn");

    // Wake boxA & boxB so they actively hold Touching/ContactInfo, then destroy boxA -> verify immediate cleanup
    phys->getBodyInterface().ActivateBody(boxA.get<PhysicsBody>().id);
    phys->getBodyInterface().ActivateBody(boxB.get<PhysicsBody>().id);
    world.progress(1.0f / 60.0f);
    P1_CHECK(boxA.has<Touching>(boxB) && boxB.has<Touching>(boxA),
             "Awakened stacked boxes must hold active Touching relation before teardown test");
    boxA.destruct();
    P1_CHECK(!boxB.has<Touching>(boxA) && !boxB.has<ContactInfo>(boxA),
             "Destroying boxA must clean up reciprocal Touching & ContactInfo on boxB");

    // Destroy all remaining physics entities -> BodyEntityTable must reach 0
    for (auto e : bulk) e.destruct();
    boxB.destruct();
    ghostBox.destruct();
    sensorZone.destruct();
    target1.destruct();
    target2.destruct();
    fallingBox.destruct();
    floor.destruct();
    P1_CHECK(phys->getBodyTable().activeCount() == 0, "BodyEntityTable activeCount must be 0 after destroying all bodies");

    // 6. Multi-world isolation: spin up a second independent world with a completely different layer registry
    {
        flecs::world world2;
        world2.import<Lu::Module::PhysicsModule>();
        auto& reg2 = world2.ensure<PhysicsLayerRegistry>();
        const auto layerOnly = reg2.define("SoloLayer", Lu::BroadPhaseKind::Moving);
        reg2.allow(layerOnly, layerOnly);

        auto e2 = world2.entity("SoloBox")
            .set<Transform>({{0.0f, 5.0f, 0.0f}, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}})
            .set<RigidBodyDesc>({.shape = ShapeKind::Sphere, .kind = BodyKind::Dynamic, .halfExtents = {0.5f, 0.5f, 0.5f}, .layer = layerOnly});
        world2.progress(1.0f / 60.0f);
        auto* phys2 = Lu::Physics::tryGetPhysics(world2);
        P1_CHECK(phys2 != nullptr && phys2 != phys && phys2->isInitialized(), "Second world must have its own Physics instance");
        P1_CHECK(phys2->getBodyTable().activeCount() == 1, "Second world must track its own BodyEntityTable");
        P1_CHECK(phys->getBodyTable().activeCount() == 0, "First world must remain unaffected by second world");
    }

    std::cout << "[PASS] All Phase 1 headless assertions succeeded!\n";
    return 0;
}

// -----------------------------------------------------------------------------
// Interactive 3D Vulkan Demo
// -----------------------------------------------------------------------------
struct Phase1InteractiveModule {
    explicit Phase1InteractiveModule(flecs::world& world) {
        using namespace Lu::Component;
        world.import<Lu::Module::FlyingCamera>();

        const auto& L = world.get<DemoGameLayers>();
        const auto cubeMesh = world.lookup("Mesh::Cube");
        const auto pipe     = world.lookup("MeshPipe::Simple");

        const glm::vec3 camPos{0.0f, 14.0f, -24.0f};
        auto cam = world.entity("Camera")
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

        // Static floor
        auto floor = world.entity("Floor")
            .set<Transform>(Transform({0.0f, -0.5f, 0.0f}, {0.0f, 0.0f, 0.0f}, {40.0f, 1.0f, 40.0f}))
            .add<TransformGpu>()
            .set<RigidBodyDesc>({
                .shape = ShapeKind::Box,
                .kind = BodyKind::Static,
                .halfExtents = {20.0f, 0.5f, 20.0f},
                .layer = L.Floor,
            });
        Lu::Component::Material floorMat{};
        floorMat.albedo = {0.26f, 0.29f, 0.33f, 1.0f};
        floorMat.ambient = {0.08f, 0.09f, 0.10f, 1.0f};
        floorMat.roughness = 0.85f;
        world.entity("FloorVisual")
            .child_of(floor)
            .set<Mesh>({cubeMesh, pipe})
            .set<Material>(floorMat);

        // Spawn a 200-box batch using custom TeamA / TeamB / Ghost layers
        struct RespawnTag {};
        world.component<RespawnTag>();

        auto spawnBatch = [cubeMesh, pipe, L](flecs::world& w, int count) {
            for (int i = 0; i < count; ++i) {
                const int col = i % 10;
                const int row = (i / 10) % 10;
                const int lvl = i / 100;
                const glm::vec3 pos{-9.0f + col * 2.0f, 1.5f + lvl * 2.2f + (col % 3) * 0.4f, -9.0f + row * 2.0f};

                Lu::PhysicsLayer layer = (i % 5 == 0) ? L.Ghost : ((i % 2 == 0) ? L.TeamA : L.TeamB);
                glm::vec4 color = (i % 5 == 0)
                    ? glm::vec4(0.35f, 0.85f, 0.95f, 1.0f)
                    : ((i % 2 == 0) ? glm::vec4(0.85f, 0.35f, 0.25f, 1.0f) : glm::vec4(0.30f, 0.78f, 0.38f, 1.0f));

                auto e = w.entity().add<RespawnTag>();
                if (i % 2 == 0) {
                    // Order A: RigidBodyDesc before Transform
                    e.set<RigidBodyDesc>({.shape = ShapeKind::Box, .kind = BodyKind::Dynamic, .halfExtents = {0.45f, 0.45f, 0.45f}, .layer = layer})
                     .set<Transform>(Transform(pos, glm::vec3(0.0f), glm::vec3(0.9f)))
                     .add<TransformGpu>();
                } else {
                    // Order B: Transform before RigidBodyDesc
                    e.set<Transform>(Transform(pos, glm::vec3(0.0f), glm::vec3(0.9f)))
                     .add<TransformGpu>()
                     .set<RigidBodyDesc>({.shape = ShapeKind::Box, .kind = BodyKind::Dynamic, .halfExtents = {0.45f, 0.45f, 0.45f}, .layer = layer});
                }

                Material mat{};
                mat.albedo = color;
                mat.ambient = glm::vec4(glm::vec3(color) * 0.25f, 1.0f);
                mat.roughness = 0.6f;
                w.entity().child_of(e).set<Mesh>({cubeMesh, pipe}).set<Material>(mat);
            }
        };

        spawnBatch(world, 200);

        // Camera-aimed filtered raycast & sphere shape-cast probe
        auto rayEntity = world.entity("CameraRay")
            .add<PhysicsRayCast>()
            .set<PhysicsRay>({.origin = camPos, .direction = {0.0f, 0.0f, 1.0f}, .maxDistance = 100.0f})
            .set<PhysicsRayHit>({})
            .set<PhysicsRayAllHits>({});

        auto castEntity = world.entity("CameraShapeCast")
            .set<PhysicsShapeCast>({.shape = ShapeKind::Sphere, .halfExtents = {0.4f, 0.4f, 0.4f}, .origin = camPos, .direction = {0.0f, 0.0f, 1.0f}, .maxDistance = 100.0f})
            .set<PhysicsShapeCastHit>({});

        struct DemoState {
            int filterMode{0}; // 0 = All, 1 = TeamA only, 2 = TeamB only, 3 = Ghost only
            float printTimer{0.0f};
        };
        auto state = std::make_shared<DemoState>();

        std::cout << "\n=== Phase 1 Physics Interactive Demo Controls ===\n"
                  << "  WASD + RMB : Fly camera\n"
                  << "  P          : Pause / Resume PhysicsSimulationConfig\n"
                  << "  I          : Toggle PhysicsPose render interpolation\n"
                  << "  [ / ]      : Decrease / Increase timeScale\n"
                  << "  L          : Cycle raycast PhysicsLayerMask (All / TeamA / TeamB / Ghost)\n"
                  << "  R          : Destroy & respawn 200 boxes (verifies teardown + batching)\n\n";

        auto qRespawn = world.query<RespawnTag>();
        world.system<const FlyingCamera, const InputState>("Phase1DemoController")
            .kind(flecs::OnUpdate)
            .each([state, rayEntity, castEntity, qRespawn, spawnBatch, L](
                      flecs::iter& it, size_t, const FlyingCamera& fc, const InputState& in) {
                flecs::world w = it.world();
                auto& cfg = w.ensure<PhysicsSimulationConfig>();

                if (in.keys[GLFW_KEY_P].pressedThisFrame) {
                    cfg.paused = !cfg.paused;
                    std::cout << "[Demo] paused=" << (cfg.paused ? "true" : "false") << "\n";
                }
                if (in.keys[GLFW_KEY_I].pressedThisFrame) {
                    cfg.enableInterpolation = !cfg.enableInterpolation;
                    std::cout << "[Demo] interpolation=" << (cfg.enableInterpolation ? "ON" : "OFF") << "\n";
                }
                if (in.keys[GLFW_KEY_LEFT_BRACKET].pressedThisFrame) {
                    cfg.timeScale = std::max(0.1f, cfg.timeScale * 0.5f);
                    std::cout << "[Demo] timeScale=" << cfg.timeScale << "\n";
                }
                if (in.keys[GLFW_KEY_RIGHT_BRACKET].pressedThisFrame) {
                    cfg.timeScale = std::min(4.0f, cfg.timeScale * 2.0f);
                    std::cout << "[Demo] timeScale=" << cfg.timeScale << "\n";
                }
                if (in.keys[GLFW_KEY_L].pressedThisFrame) {
                    state->filterMode = (state->filterMode + 1) % 4;
                    const char* names[] = {"All", "TeamA", "TeamB", "Ghost"};
                    std::cout << "[Demo] raycast layerMask=" << names[state->filterMode] << "\n";
                }
                if (in.keys[GLFW_KEY_R].pressedThisFrame) {
                    std::vector<flecs::entity> toKill;
                    qRespawn.each([&](flecs::entity e, RespawnTag) { toKill.push_back(e); });
                    for (auto e : toKill) e.destruct();
                    spawnBatch(w, 200);
                    if (auto* phys = Lu::Physics::tryGetPhysics(w)) {
                        std::cout << "[Demo] Respawned 200 boxes. BodyTable activeCount="
                                  << phys->getBodyTable().activeCount() << "\n";
                    }
                }

                Lu::PhysicsLayerMask mask = Lu::PhysicsLayerMask::all();
                if (state->filterMode == 1) mask = Lu::PhysicsLayerMask::of(L.TeamA);
                else if (state->filterMode == 2) mask = Lu::PhysicsLayerMask::of(L.TeamB);
                else if (state->filterMode == 3) mask = Lu::PhysicsLayerMask::of(L.Ghost);

                if (auto* ray = rayEntity.try_get_mut<PhysicsRay>()) {
                    ray->origin = fc.position;
                    ray->direction = fc.direction;
                    ray->layerMask = mask;
                }
                if (auto* sc = castEntity.try_get_mut<PhysicsShapeCast>()) {
                    sc->origin = fc.position;
                    sc->direction = fc.direction;
                    sc->layerMask = mask;
                }

                state->printTimer += it.delta_time();
                if (state->printTimer >= 1.0f) {
                    state->printTimer = 0.0f;
                    const auto* rh = rayEntity.try_get<PhysicsRayHit>();
                    const auto* ra = rayEntity.try_get<PhysicsRayAllHits>();
                    const auto* sh = castEntity.try_get<PhysicsShapeCastHit>();
                    if (auto* phys = Lu::Physics::tryGetPhysics(w)) {
                        std::cout << "[Telemetry] bodies=" << phys->getBodyTable().activeCount()
                                  << " bpOpt=" << phys->broadPhaseOptimizeCount()
                                  << " rayHits=" << (ra ? ra->hits.size() : 0)
                                  << " closestDist=" << (rh && rh->hit ? rh->distance : -1.0f)
                                  << " shapeCastDist=" << (sh && sh->hit ? sh->distance : -1.0f)
                                  << "\n";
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

    Lu::App("LuEngine — Physics Phase 1 Core (Generic Hit Layers, Batching, Interp, Queries)", false, 1280, 720)
        .registerMeshPipe(Lu::GraphicsPipelineConfig{
            .name           = "MeshPipe::Simple",
            .capacity       = 4096,
            .vertexShader   = "shader/mesh_basic.vert.spv",
            .fragmentShader = "shader/mesh_pbr.frag.spv",
            .cullMode       = VK_CULL_MODE_NONE,
        })
        .registerShape("Mesh::Cube", Lu::Shape::Cube{.halfSize = glm::vec3(0.5f)})
        .importModule<DemoLayersModule>()
        .importModule<Lu::Module::PhysicsDebug>()
        .importModule<Phase1InteractiveModule>()
        .run();

    return 0;
}
