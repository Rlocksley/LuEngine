#include "App.hpp"
#include "ResourceHelpers.hpp"
#include "Shape.hpp"
#include "CharacterCamera.hpp"
#include "PhysicsModule.hpp"
#include "CharacterCapsule.hpp"
#include "GrassModule.hpp"
#include "FireVfxModule.hpp"
#include "fantasy/FantasyWorldConfig.hpp"
#include "fantasy/FantasyTerrainGen.hpp"
#include "fantasy/FantasyTerrainStreaming.hpp"
#include "fantasy/FantasyGrassStreaming.hpp"
#include "fantasy/FantasyShapes.hpp"
#include "fantasy/FantasyTextures.hpp"
#include "fantasy/FantasyVegetationStreaming.hpp"
#include "component/AnimationStateMachine.hpp"
#include "component/InputState.hpp"
#include "component/Light.hpp"
#include "component/Material.hpp"
#include "component/Mesh.hpp"
#include "component/Skeleton.hpp"
#include "component/Transform.hpp"
#include "component/TransformGpu.hpp"

#include <cmath>
#include <cstring>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

// =============================================================================
// LuEngine Open-World Fantasy Landscape — Phase 1:
//   * Playable animated Adventurer (CharacterCapsule + AnimationStateMachine +
//     GrassTrampler + PhysicsFocus) followed by third-person CharacterCamera
//   * Deterministic seeded multi-biome terrain generator (Sunlit Meadow,
//     Ancient Pine Forest, Oak Glade, Mossy Valley, Rocky Highlands)
//   * Flecs-driven streaming of visual terrain meshes AND Jolt HeightField
//     TerrainChunks with hysteresis, per-frame budgets, seam continuity, and
//     clean GPU/physics eviction
//   * Spawn clearing campfire (FireVfxModule) as a central landmark
//
// Controls:
//   W / A / D   : walk forward / turn left & right
//   Shift       : run (sprint across the open world)
//   Space       : jump
//   Left Click  : wave
//   Right Drag  : orbit CharacterCamera      Scroll : zoom
//
// Usage:
//   lu_example4.exe            -> Interactive 3D Vulkan open-world demo
//   lu_example4.exe --headless -> Automated Phase 1 streaming & seam verification
// =============================================================================

namespace {

    constexpr const char* kModel = "AdventurerFantasy";
    constexpr const char* kModelFile = "asset\\adventurer\\Adventurer.gltf";
    constexpr const char* kUpperBodyRoot = "Torso";
    constexpr float kMeshScale = 0.6f;
    constexpr float kMeshFrontYawDegrees = 180.0f;

    struct HeroTag {};
    struct SkyDomeTag {};

    // Builds an inverted atmospheric sky dome with golden-hour horizon-to-zenith gradient & sun glow.
    void buildSkyDomeGeometry(std::vector<Lu::Vertex::Mesh>& verts,
                              std::vector<uint32_t>& indices,
                              float radius,
                              const glm::vec3& sunDirToSky) {
        verts.clear();
        indices.clear();
        constexpr int lats = 24;
        constexpr int lons = 40;
        constexpr float kPi = 3.14159265358979323846f;
        const glm::vec3 sunDir = glm::normalize(sunDirToSky);

        for (int y = 0; y <= lats; ++y) {
            const float v = static_cast<float>(y) / static_cast<float>(lats);
            const float phi = v * kPi;
            const float sinP = std::sin(phi);
            const float cosP = std::cos(phi);

            for (int x = 0; x <= lons; ++x) {
                const float u = static_cast<float>(x) / static_cast<float>(lons);
                const float theta = u * 2.0f * kPi;
                const glm::vec3 dir(sinP * std::cos(theta), cosP, sinP * std::sin(theta));

                const float elev = std::clamp(dir.y, -0.25f, 1.0f);
                const float tZenith = std::clamp(std::pow(std::max(elev, 0.0f), 0.52f), 0.0f, 1.0f);
                const float tBelow  = std::clamp(-elev * 4.0f, 0.0f, 1.0f);

                const glm::vec3 horizonCol(0.95f, 0.78f, 0.58f);
                const glm::vec3 midSkyCol (0.36f, 0.62f, 0.88f);
                const glm::vec3 zenithCol (0.14f, 0.30f, 0.62f);
                const glm::vec3 groundHaze(0.45f, 0.42f, 0.36f);

                glm::vec3 sky = (tZenith < 0.38f)
                    ? glm::mix(horizonCol, midSkyCol, tZenith / 0.38f)
                    : glm::mix(midSkyCol, zenithCol, (tZenith - 0.38f) / 0.62f);
                sky = glm::mix(sky, groundHaze, tBelow);

                // Warm golden sun halo & solar disc
                const float sunDot = std::max(glm::dot(dir, sunDir), 0.0f);
                sky += glm::vec3(1.0f, 0.68f, 0.35f) * std::pow(sunDot, 10.0f) * 0.42f;
                sky += glm::vec3(1.0f, 0.94f, 0.78f) * std::pow(sunDot, 220.0f) * 1.15f;

                verts.push_back(Lu::Vertex::Mesh{
                    dir * radius,
                    -dir,
                    glm::vec4(sky, 1.0f),
                    {u, v}
                });
            }
        }

        const int stride = lons + 1;
        for (int y = 0; y < lats; ++y) {
            for (int x = 0; x < lons; ++x) {
                const uint32_t i00 = static_cast<uint32_t>(y * stride + x);
                const uint32_t i10 = i00 + 1u;
                const uint32_t i01 = i00 + static_cast<uint32_t>(stride);
                const uint32_t i11 = i01 + 1u;
                // Inward-facing winding for interior sky dome
                indices.push_back(i00); indices.push_back(i01); indices.push_back(i10);
                indices.push_back(i10); indices.push_back(i01); indices.push_back(i11);
            }
        }
    }

    void createCampfireLog(flecs::world& world, flecs::entity cubeMesh, flecs::entity meshPipe,
                           const std::string& name, float angle, float radius, float baseY) {
        const glm::vec3 position(radius * std::cos(angle), baseY + 0.28f, radius * std::sin(angle));
        const float yaw = std::atan2(-std::cos(angle), -std::sin(angle));
        Lu::Component::Transform t{};
        t.position = position;
        t.rotation = glm::angleAxis(yaw, glm::vec3(0, 1, 0)) * glm::angleAxis(-0.85f, glm::vec3(1, 0, 0));
        t.scale = glm::vec3(0.15f, 0.15f, 1.2f);

        const auto logEnt = world.entity(name.c_str())
            .set(t)
            .add<Lu::Component::TransformGpu>();
        world.entity((name + "_Mesh").c_str())
            .child_of(logEnt)
            .set(Lu::Component::Mesh{.mesh = cubeMesh, .pipeline = meshPipe})
            .set(Lu::Component::Material{
                .albedo    = glm::vec4(0.16f, 0.09f, 0.05f, 1.0f),
                .ambient   = glm::vec4(0.03f, 0.02f, 0.014f, 1.0f),
                .emission  = glm::vec4(0.22f, 0.045f, 0.006f, 1.0f),
                .roughness = 0.85f,
                .metallic  = 0.0f
            });
    }

    struct FantasyWorldPhase1Module {
        explicit FantasyWorldPhase1Module(flecs::world& world) {
            world.import<Lu::Module::CharacterCamera>();
            world.import<Lu::Module::CharacterCapsuleModule>();
            world.import<Lu::Module::Grass>();
            world.import<Lu::Module::FireVfx>();
            world.import<Fantasy::TerrainStreamingModule>();
            world.import<Fantasy::GrassStreamingModule>();
            world.import<Fantasy::VegetationStreamingModule>();

            const flecs::entity skyPipe = Lu::Assets::registerMeshPipe(world, Lu::GraphicsPipelineConfig{
                .name = "MeshPipe::FantasySkyDome",
                .capacity = 4,
                .vertexShader = "shader/mesh_basic.vert.spv",
                .fragmentShader = "shader/mesh_basic.frag.spv",
                .cullMode = VK_CULL_MODE_NONE
            });

            const flecs::entity propPipe = Lu::Assets::registerMeshPipe(world, Lu::GraphicsPipelineConfig{
                .name = "MeshPipe::FantasyPropBasic",
                .capacity = 256,
                .vertexShader = "shader/mesh_basic.vert.spv",
                .fragmentShader = "shader/mesh_pbr.frag.spv"
            });

            const flecs::entity cubeMesh = Lu::Assets::registerShape(
                world, "Mesh::FantasyCampLogCube",
                Lu::Shape::Cube{.halfSize = glm::vec3(0.5f), .offset = glm::vec3(0.0f), .color = glm::vec4(1.0f)});

            // ---- Phase 3 & 4: Register procedural shapes & custom PBR texture palette ----
            const auto shapes = Fantasy::Shapes::registerAllFantasyShapes(world);
            world.set<Fantasy::Shapes::ShapeCatalog>(shapes);

            const auto palette = Fantasy::Textures::registerFantasyMaterialPalette(world);
            world.set<Fantasy::Textures::MaterialPalette>(palette);
            world.get_mut<Fantasy::TerrainStreamingState>().terrainMaterial = palette.terrain;

            // ---- Prewarm initial physics, visual terrain, grass & open-world vegetation ----
            const auto& gen = world.get<Fantasy::TerrainStreamingState>().generator;
            world.get_mut<Fantasy::GrassStreamingState>().extraExclusionMask =
                [&gen](float x, float z) {
                    return Fantasy::VegetationStreamingModule::isInsideAnyCampfirePit(gen, x, z);
                };

            const float spawnY = gen.sampleHeight(0.0f, 4.5f);
            const glm::vec3 heroSpawn(0.0f, spawnY + 0.20f, 4.5f);
            Fantasy::TerrainStreamingModule::prewarmAround(world, heroSpawn, /*initialVisualRadius=*/3);
            Fantasy::GrassStreamingModule::prewarmAround(world, heroSpawn, /*initialRadius=*/2);
            Fantasy::VegetationStreamingModule::prewarmAround(world, heroSpawn, /*initialRadius=*/2);

            // ---- Atmospheric Golden-Hour Sky Dome following the Adventurer ----
            {
                const glm::vec3 sunToSky = glm::normalize(glm::vec3(0.55f, 0.42f, 0.45f));
                std::vector<Lu::Vertex::Mesh> skyVerts;
                std::vector<uint32_t> skyIndices;
                buildSkyDomeGeometry(skyVerts, skyIndices, 380.0f, sunToSky);
                const flecs::entity skyMesh = Lu::Assets::registerMeshGeometry(
                    world, "Mesh::FantasySkyDome", skyVerts, skyIndices);

                const auto skyEnt = world.entity("FantasySkyDome")
                    .add<SkyDomeTag>()
                    .set(Lu::Component::Transform{heroSpawn, glm::vec3(0.0f), glm::vec3(1.0f)})
                    .add<Lu::Component::TransformGpu>();
                world.entity("FantasySkyDome_Mesh")
                    .child_of(skyEnt)
                    .set(Lu::Component::Mesh{.mesh = skyMesh, .pipeline = skyPipe})
                    .set(Lu::Component::Material{
                        .albedo   = glm::vec4(1.0f),
                        .ambient  = glm::vec4(1.0f),
                        .emission = glm::vec4(0.0f)
                    });
            }

            auto heroSkyQuery = world.query<const Lu::Component::Transform, const HeroTag>();
            world.system<Lu::Component::Transform>("FantasySkyDomeFollow")
                .with<SkyDomeTag>()
                .kind(flecs::OnUpdate)
                .each([heroSkyQuery](flecs::iter& it, size_t i, Lu::Component::Transform& skyT) {
                    heroSkyQuery.each([&](const Lu::Component::Transform& heroT, const HeroTag&) {
                        skyT.position = glm::vec3(heroT.position.x, heroT.position.y * 0.25f, heroT.position.z);
                        it.entity(i).modified<Lu::Component::Transform>();
                    });
                });

            // ---- Adventurer Animation Graph & Playable Character ----
            auto& library = Lu::Core::GetAnimationLibrary(world);
            library.createMaskFromNode("AdventurerFantasy::UpperBody", kModel, kUpperBodyRoot);

            Lu::AnimationGraphBuilder("AdventurerFantasyGraph", kModel)
                .clip("Idle", "Idle")
                .clip("Walk", "Walk")
                .clip("Run",  "Run")
                .blend1D("Locomotion", "speed", {{"Idle", 0.0f}, {"Walk", 0.5f}, {"Run", 1.0f}})
                .clip("Wave", "Wave", /*looping=*/false)
                .layer("Interaction", "Wave", "Locomotion", "AdventurerFantasy::UpperBody",
                       0.1f, 0.15f, "Locomotion")
                .start("Locomotion")
                .build();

            const flecs::entity hero = world.entity("AdventurerHero")
                .is_a(world.lookup((std::string("Skeleton::") + kModel).c_str()))
                .add<HeroTag>()
                .set<Lu::Component::Transform>({heroSpawn, 0.0f, glm::vec3(0, 1, 0), glm::vec3(1.0f)})
                .set<Lu::Component::MeshTransform>(Lu::Component::MeshTransform(
                    glm::vec3(0.0f), glm::radians(kMeshFrontYawDegrees),
                    glm::vec3(0, 1, 0), glm::vec3(kMeshScale)))
                .set<Lu::Component::AnimationStateMachine>(
                    Lu::Component::AnimationStateMachine::create("AdventurerFantasyGraph"))
                .set<Lu::Component::CharacterCapsule>({
                    .radius = 0.35f,
                    .halfHeight = 0.55f,
                    .maxWalkSpeed = 3.6f,
                    .maxRunSpeed = 8.5f
                })
                .set<Lu::Component::GrassTrampler>({.radius = 1.45f, .strength = 1.35f})
                .add<Lu::Component::PhysicsFocus>();

            // ---- Third-Person CharacterCamera ----
            world.entity("HeroCamera")
                .set(Lu::Component::CharacterCamera{
                    .target = hero,
                    .yaw = 0.0f,
                    .pitch = 0.28f,
                    .distance = 6.8f,
                    .minDistance = 2.2f,
                    .maxDistance = 24.0f,
                    .fov = glm::radians(60.0f),
                    .nearClip = 0.1f,
                    .farClip = 450.0f,
                    .targetOffset = glm::vec3(0.0f, 1.35f, 0.0f)
                })
                .add<Lu::Component::Transform>();

            // ---- Adventurer Controller System (WASD + Shift + Space + LeftClick) ----
            const auto probe = Lu::Component::AnimationStateMachine::create("AdventurerFantasyGraph");
            const Lu::Core::ParamId speedParam = probe.findParam("speed");
            const Lu::Core::StateId waveState = probe.findState("Interaction");

            flecs::entity prePhysics = world.lookup("PrePhysics");
            world.system<Lu::Component::CharacterCapsule, Lu::Component::AnimationStateMachine, const Lu::Component::InputState>("FantasyHeroController")
                .with<HeroTag>()
                .kind(prePhysics)
                .each([=](Lu::Component::CharacterCapsule& capsule,
                          Lu::Component::AnimationStateMachine& anim,
                          const Lu::Component::InputState& input) {
                    using Lu::KeyCode;
                    const float dt = 1.0f / 60.0f;
                    if (input.isKeyDown(KeyCode::keyA)) capsule.turn(2.5f * dt);
                    if (input.isKeyDown(KeyCode::keyD)) capsule.turn(-2.5f * dt);

                    if (input.isKeyDown(KeyCode::keyW)) {
                        capsule.moveForward(input.isKeyDown(KeyCode::keyShift));
                    } else {
                        capsule.stop();
                    }

                    if (input.wasKeyPressedThisFrame(KeyCode::keySpace)) {
                        capsule.jump();
                    }

                    const float walk = capsule.maxWalkSpeed;
                    const float run = capsule.maxRunSpeed;
                    const float s = capsule.moveSpeed;
                    anim.setParam(speedParam, s <= walk ? 0.5f * s / walk : 0.5f + 0.5f * (s - walk) / (run - walk));

                    if (input.wasMouseButtonPressedThisFrame(Lu::MouseButton::mouseLeft) &&
                        anim.activeState() != waveState) {
                        anim.setState(waveState);
                    }
                });

            // ---- Warm Golden-Hour Sunlight + Soft Sky Fill ----
            {
                Lu::Component::Transform sunT{};
                sunT.rotation = glm::quatLookAt(glm::normalize(glm::vec3(-0.55f, -0.62f, -0.45f)), glm::vec3(0, 1, 0));
                world.entity("FantasySunLight")
                    .set(sunT)
                    .add<Lu::Component::TransformGpu>()
                    .set(Lu::Component::Light{
                        .type = Lu::LightType::Directional,
                        .color = glm::vec3(1.0f, 0.92f, 0.78f),
                        .intensity = 2.4f
                    });

                Lu::Component::Transform fillT{};
                fillT.rotation = glm::quatLookAt(glm::normalize(glm::vec3(0.45f, -0.50f, 0.65f)), glm::vec3(0, 1, 0));
                world.entity("FantasySkyFillLight")
                    .set(fillT)
                    .add<Lu::Component::TransformGpu>()
                    .set(Lu::Component::Light{
                        .type = Lu::LightType::Directional,
                        .color = glm::vec3(0.55f, 0.72f, 0.95f),
                        .intensity = 0.55f
                    });
            }

            // ---- Spawn Clearing Campfire Landmark ----
            const float fireBaseY = gen.sampleHeight(0.0f, 0.0f);
            for (int i = 0; i < 6; ++i) {
                createCampfireLog(world, cubeMesh, propPipe, "SpawnCampLog_" + std::to_string(i),
                                  6.2831853f * static_cast<float>(i) / 6.0f + 0.25f, 0.52f, fireBaseY);
            }
            world.entity("SpawnCampfire")
                .set(Lu::Component::Transform{glm::vec3(0.0f, fireBaseY, 0.0f), glm::vec3(0.0f), glm::vec3(1.0f)})
                .add<Lu::Component::TransformGpu>()
                .set(Lu::Component::FireEmitter{
                    .preset = Lu::FirePreset::MagicBlue,
                    .scale = 1.0f,
                    .intensity = 1.25f,
                    .smokeCount = 64,
                    .sparkCount = 56,
                    .enablePointLight = true,
                    .seed = 0.5f
                });

            // ---- Phase 3 Showcase Grove Framing the Spawn Clearing ----
            auto spawnProp = [&](const char* name, flecs::entity mesh, float x, float z,
                                 float yaw, float scale, const Lu::Component::Material& mat, float yBias = 0.0f) {
                const float y = gen.sampleHeight(x, z) + yBias;
                Lu::Component::Transform t{};
                t.position = glm::vec3(x, y, z);
                t.rotation = glm::angleAxis(yaw, glm::vec3(0, 1, 0));
                t.scale = glm::vec3(scale);
                const auto p = world.entity(name).set(t).add<Lu::Component::TransformGpu>();
                world.entity((std::string(name) + "_Mesh").c_str())
                    .child_of(p)
                    .set(Lu::Component::Mesh{.mesh = mesh, .pipeline = propPipe})
                    .set(mat);
            };

            // Trees around the clearing perimeter (textured with Phase 4 PBR maps)
            spawnProp("GrovePineA_Trunk",  shapes.pineTrunkA,  -10.5f, -7.5f, 0.4f, 1.05f, palette.pineBarkMat);
            spawnProp("GrovePineA_Canopy", shapes.pineCanopyA, -10.5f, -7.5f, 0.4f, 1.05f, palette.pineLeafMat);
            spawnProp("GrovePineB_Trunk",  shapes.pineTrunkB,  -13.2f, -2.5f, 1.8f, 0.95f, palette.pineBarkMat);
            spawnProp("GrovePineB_Canopy", shapes.pineCanopyB, -13.2f, -2.5f, 1.8f, 0.95f, palette.pineLeafMat);
            spawnProp("GroveOakA_Trunk",   shapes.oakTrunkA,    11.0f, -6.5f, 0.9f, 1.00f, palette.oakBarkMat);
            spawnProp("GroveOakA_Canopy",  shapes.oakCanopyA,   11.0f, -6.5f, 0.9f, 1.00f, palette.oakLeafMat);
            spawnProp("GroveBirch_Trunk",  shapes.birchTrunk,    9.2f,  6.2f, 2.3f, 1.00f, palette.birchBarkMat);
            spawnProp("GroveBirch_Canopy", shapes.birchCanopy,   9.2f,  6.2f, 2.3f, 1.00f, palette.birchLeafMat);

            // Fallen log, mushrooms, ferns, bushes, flowers, boulders & standing stone
            spawnProp("GroveFallenLog",    shapes.fallenLog,    -6.8f,  4.2f, 0.65f, 1.0f, palette.oakBarkMat);
            spawnProp("GroveMushroomRed",  shapes.mushroomRed,  -5.6f,  3.7f, 0.20f, 1.2f, palette.mushroomMat);
            spawnProp("GroveMushroomAmb",  shapes.mushroomAmber,-7.6f,  4.9f, 1.40f, 1.1f, palette.mushroomMat);
            spawnProp("GroveBushA",        shapes.bushA,        -8.2f, -5.2f, 0.30f, 1.0f, palette.bushMat);
            spawnProp("GroveBushB",        shapes.bushB,         8.6f, -4.4f, 2.10f, 0.9f, palette.bushMat);
            spawnProp("GroveFernA",        shapes.fernRosette,  -8.4f, -3.4f, 0.80f, 1.1f, palette.fernMat);
            spawnProp("GroveFernB",        shapes.fernRosette,   7.5f, -5.8f, 2.40f, 1.0f, palette.fernMat);
            spawnProp("GroveFlowerGold",   shapes.wildflowerGold,     4.8f,  2.8f, 0.5f, 1.15f, palette.wildflowerMat);
            spawnProp("GroveFlowerLav",    shapes.wildflowerLavender, 5.6f,  1.2f, 1.7f, 1.15f, palette.wildflowerMat);
            spawnProp("GroveFlowerCrim",   shapes.wildflowerCrimson, -4.6f, -3.2f, 2.5f, 1.15f, palette.wildflowerMat);
            spawnProp("GroveBoulderA",     shapes.boulderA,      6.5f, -8.8f, 0.70f, 1.1f, palette.stoneMat, -0.10f);
            spawnProp("GroveBoulderB",     shapes.boulderB,     -7.2f, -9.4f, 2.20f, 0.9f, palette.stoneMat, -0.12f);
            spawnProp("GrovePebbles",      shapes.pebbleCluster, 5.2f, -7.2f, 0.40f, 1.2f, palette.stoneMat);
            spawnProp("GroveStandingStone",shapes.standingStone, 0.0f,-11.5f, 0.15f, 1.0f, palette.standingStoneMat);

            // ---- Periodic Open-World Streaming Telemetry ----
            auto logTimer = std::make_shared<float>(0.0f);
            world.system<const Lu::Component::Transform>("FantasyWorldTelemetry")
                .with<HeroTag>()
                .kind(flecs::OnUpdate)
                .each([logTimer](flecs::iter& it, size_t, const Lu::Component::Transform& tr) {
                    *logTimer += it.delta_time();
                    if (*logTimer < 2.0f) return;
                    *logTimer = 0.0f;

                    const auto& st = it.world().get<Fantasy::TerrainStreamingState>();
                    const auto& gs = it.world().get<Fantasy::GrassStreamingState>();
                    const auto& vs = it.world().get<Fantasy::VegetationStreamingState>();
                    const auto biome = st.generator.sampleBiome(tr.position.x, tr.position.z);
                    std::cout << "[FantasyWorld] pos=(" << tr.position.x << ", " << tr.position.y << ", " << tr.position.z
                              << ") chunk=(" << st.lastFocusChunk.x << ", " << st.lastFocusChunk.y
                              << ") biome=" << Fantasy::biomeName(biome.dominant)
                              << " chunks[V:" << st.visualChunks.size()
                              << " P:" << st.physicsChunks.size()
                              << " G:" << gs.grassChunks.size()
                              << " Prop:" << vs.propChunks.size()
                              << "] blades=" << gs.activeBladeCount
                              << " props=" << vs.activeInstanceCount
                              << " colliders=" << vs.activeColliderCount << "\n";
                });
        }
    };

#define F1_CHECK(cond, msg)                                                                 \
    do {                                                                                    \
        if (!(cond)) {                                                                      \
            std::cerr << "[FAIL] " << msg << " (" << __FILE__ << ":" << __LINE__ << ")\n";  \
            return 1;                                                                       \
        }                                                                                   \
    } while (0)

    int runHeadlessPhase1Test() {
        std::cout << std::unitbuf;
        std::cout << "=== LuEngine Fantasy World Phase 1 Headless Verification ===\n";

        flecs::world world;
        world.import<Lu::Module::PhysicsModule>();

        // Disable visual GPU mesh & MultiMesh registration in headless mode (no Vulkan renderer attached).
        Fantasy::TerrainStreamingState initState{};
        initState.enableVisuals = false;
        world.set<Fantasy::TerrainStreamingState>(std::move(initState));
        world.import<Fantasy::TerrainStreamingModule>();

        Fantasy::GrassStreamingState initGrass{};
        initGrass.enableMultiMesh = false;
        world.set<Fantasy::GrassStreamingState>(std::move(initGrass));
        world.import<Fantasy::GrassStreamingModule>();

        Fantasy::VegetationStreamingState initVeg{};
        initVeg.enableVisuals = false;
        initVeg.enableColliders = true;
        world.set<Fantasy::VegetationStreamingState>(std::move(initVeg));
        world.import<Fantasy::VegetationStreamingModule>();

        const auto& gen = world.get<Fantasy::TerrainStreamingState>().generator;
        const float startY = gen.sampleHeight(0.0f, 0.0f);

        auto focus = world.entity("HeadlessFocus")
            .add<Lu::Component::PhysicsFocus>()
            .set<Lu::Component::Transform>({{0.0f, startY + 1.0f, 0.0f}, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}});

        Fantasy::TerrainStreamingModule::prewarmAround(world, glm::vec3(0.0f, startY, 0.0f), 0);
        Fantasy::GrassStreamingModule::prewarmAround(world, glm::vec3(0.0f, startY, 0.0f), 2);
        Fantasy::VegetationStreamingModule::prewarmAround(world, glm::vec3(0.0f, startY, 0.0f), 2);
        world.progress(1.0f / 60.0f);

        // 1. Validate exact heightfield seam continuity across adjacent chunks (+X and +Z)
        {
            const auto& st = world.get<Fantasy::TerrainStreamingState>();
            const auto k00 = Fantasy::TerrainGenerator::chunkKey({0, 0});
            const auto k10 = Fantasy::TerrainGenerator::chunkKey({1, 0});
            const auto k01 = Fantasy::TerrainGenerator::chunkKey({0, 1});
            const auto k11 = Fantasy::TerrainGenerator::chunkKey({1, 1});
            F1_CHECK(st.physicsChunks.count(k00) && st.physicsChunks.count(k10) &&
                     st.physicsChunks.count(k01) && st.physicsChunks.count(k11),
                     "Prewarmed 5x5 physics grid must contain (0,0), (1,0), (0,1), (1,1)");

            const auto& tc00 = st.physicsChunks.at(k00).chunkEntity.get<Lu::Component::TerrainChunk>();
            const auto& tc10 = st.physicsChunks.at(k10).chunkEntity.get<Lu::Component::TerrainChunk>();
            const auto& tc01 = st.physicsChunks.at(k01).chunkEntity.get<Lu::Component::TerrainChunk>();
            const auto& tc11 = st.physicsChunks.at(k11).chunkEntity.get<Lu::Component::TerrainChunk>();

            F1_CHECK(tc00.isValidForJolt(), "TerrainChunk (0,0) must be valid for Jolt");
            F1_CHECK(tc00.validateSeamWith(tc10), "Seam (0,0)-(1,0) must match exactly");
            F1_CHECK(tc00.validateSeamWith(tc01), "Seam (0,0)-(0,1) must match exactly");
            F1_CHECK(tc10.validateSeamWith(tc11), "Seam (1,0)-(1,1) must match exactly");
            F1_CHECK(tc01.validateSeamWith(tc11), "Seam (0,1)-(1,1) must match exactly");
        }

        // 2. Traverse 520 meters diagonally across 16+ chunks and verify bounded chunk count & zero leaks
        const int totalSteps = 260;
        const float stepMeters = 2.0f;
        for (int step = 0; step < totalSteps; ++step) {
            const float wx = static_cast<float>(step) * stepMeters;
            const float wz = static_cast<float>(step) * stepMeters * 0.65f;
            const float wy = gen.sampleHeight(wx, wz) + 1.0f;
            focus.set<Lu::Component::Transform>({{wx, wy, wz}, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}});
            world.progress(1.0f / 60.0f);
        }

        // Let streaming settle for a few frames
        for (int i = 0; i < 20; ++i) world.progress(1.0f / 60.0f);

        const auto& st = world.get<Fantasy::TerrainStreamingState>();
        const size_t expectedMaxActive = static_cast<size_t>((2 * gen.config().physicsEvictRadiusChunks + 1) *
                                                             (2 * gen.config().physicsEvictRadiusChunks + 1));
        std::cout << "  [Streaming] finalChunk=(" << st.lastFocusChunk.x << ", " << st.lastFocusChunk.y
                  << ") activePhysicsChunks=" << st.physicsChunks.size()
                  << " totalCreated=" << st.totalPhysicsCreated
                  << " totalEvicted=" << st.totalPhysicsEvicted << "\n";

        F1_CHECK(st.lastFocusChunk.x >= 15, "Focus must have traversed at least 15 chunks in +X");
        F1_CHECK(st.totalPhysicsCreated > 80, "Long traversal must dynamically create many physics chunks");
        F1_CHECK(st.totalPhysicsEvicted > 50, "Long traversal must evict distant physics chunks");
        F1_CHECK(st.physicsChunks.size() <= expectedMaxActive,
                 "Active physics chunk count must remain bounded by eviction radius (no leaks)");

        // Verify terrainChunks index in PhysicsWorldContext matches active physicsChunks
        const auto& physCtx = world.get<Lu::Component::PhysicsWorldContext>();
        F1_CHECK(physCtx.terrainChunks.size() == st.physicsChunks.size(),
                 "PhysicsWorldContext::terrainChunks must stay in sync with TerrainStreamingState");

        // Verify Phase 2 grass chunk streaming & eviction bounds
        const auto& gs = world.get<Fantasy::GrassStreamingState>();
        const size_t expectedMaxGrass = static_cast<size_t>((2 * gen.config().grassEvictRadiusChunks + 1) *
                                                            (2 * gen.config().grassEvictRadiusChunks + 1));
        std::cout << "  [GrassStream] finalGrassChunk=(" << gs.lastFocusGrassChunk.x << ", " << gs.lastFocusGrassChunk.y
                  << ") activeGrassChunks=" << gs.grassChunks.size()
                  << " activeBlades=" << gs.activeBladeCount
                  << " totalCreated=" << gs.totalGrassChunksCreated
                  << " totalEvicted=" << gs.totalGrassChunksEvicted << "\n";
        F1_CHECK(gs.totalGrassChunksCreated > 150, "Long traversal must dynamically create many grass chunks");
        F1_CHECK(gs.totalGrassChunksEvicted > 100, "Long traversal must evict distant grass chunks");
        F1_CHECK(gs.grassChunks.size() <= expectedMaxGrass,
                 "Active grass chunk count must remain bounded by eviction radius");
        F1_CHECK(gs.activeBladeCount > 50000,
                 "Active grass blanket around player must maintain dense Foliage48 blade count");

        // 3. Verify Phase 3 procedural 3D shapes (non-empty, valid indices, finite unit normals)
        auto verifyShape = [](const char* name, const Fantasy::Shapes::MeshData& md) -> bool {
            if (md.vertices.empty() || md.indices.empty() || (md.indices.size() % 3u) != 0u) {
                std::cerr << "[FAIL] Shape " << name << " has empty or non-triangle geometry\n";
                return false;
            }
            for (uint32_t idx : md.indices) {
                if (idx >= md.vertices.size()) {
                    std::cerr << "[FAIL] Shape " << name << " has out-of-range index\n";
                    return false;
                }
            }
            for (const auto& v : md.vertices) {
                const float nLen = glm::length(v.normal);
                if (!std::isfinite(nLen) || std::abs(nLen - 1.0f) > 0.05f) {
                    std::cerr << "[FAIL] Shape " << name << " has invalid normal length " << nLen << "\n";
                    return false;
                }
            }
            return true;
        };
        F1_CHECK(verifyShape("PineTrunk",         Fantasy::Shapes::PineTrunk{}.build()),         "PineTrunk invalid");
        F1_CHECK(verifyShape("PineCanopy",        Fantasy::Shapes::PineCanopy{}.build()),        "PineCanopy invalid");
        F1_CHECK(verifyShape("OakTrunk",          Fantasy::Shapes::OakTrunk{}.build()),          "OakTrunk invalid");
        F1_CHECK(verifyShape("OakCanopy",         Fantasy::Shapes::OakCanopy{}.build()),         "OakCanopy invalid");
        F1_CHECK(verifyShape("BirchTrunk",        Fantasy::Shapes::BirchTrunk{}.build()),        "BirchTrunk invalid");
        F1_CHECK(verifyShape("BirchCanopy",       Fantasy::Shapes::BirchCanopy{}.build()),       "BirchCanopy invalid");
        F1_CHECK(verifyShape("FallenLog",         Fantasy::Shapes::FallenLog{}.build()),         "FallenLog invalid");
        F1_CHECK(verifyShape("BushCluster",       Fantasy::Shapes::BushCluster{}.build()),       "BushCluster invalid");
        F1_CHECK(verifyShape("FernRosette",       Fantasy::Shapes::FernRosette{}.build()),       "FernRosette invalid");
        F1_CHECK(verifyShape("WildflowerCluster", Fantasy::Shapes::WildflowerCluster{}.build()), "WildflowerCluster invalid");
        F1_CHECK(verifyShape("MushroomCluster",   Fantasy::Shapes::MushroomCluster{}.build()),   "MushroomCluster invalid");
        F1_CHECK(verifyShape("FacetedBoulder",    Fantasy::Shapes::FacetedBoulder{}.build()),    "FacetedBoulder invalid");
        F1_CHECK(verifyShape("PebbleCluster",     Fantasy::Shapes::PebbleCluster{}.build()),     "PebbleCluster invalid");
        F1_CHECK(verifyShape("StandingStone",     Fantasy::Shapes::StandingStone{}.build()),     "StandingStone invalid");
        std::cout << "  [Shapes] All 14 procedural vegetation & stone shapes verified!\n";

        // 4. Verify Phase 4 procedural PBR textures exist in asset/texture/fantasy/ and load via TextureCpu
        F1_CHECK(Fantasy::Textures::ensureGeneratedTexturesOnDisk(),
                 "Failed to generate procedural PBR textures in asset/texture/fantasy/");
        const std::array<const char*, 7> texSets = {
            "terrain_ground", "pine_bark", "oak_bark", "birch_bark",
            "pine_needles", "foliage_leaves", "mossy_stone"
        };
        const std::array<const char*, 3> suffixes = {"_albedo.png", "_normal.png", "_roughness.png"};
        for (const char* set : texSets) {
            for (const char* suf : suffixes) {
                const std::string p = std::string(Fantasy::Textures::kAssetDir) + "/" + set + suf;
                Lu::Core::TextureCpu tex(p);
                F1_CHECK(tex.width == Fantasy::Textures::kTexSize &&
                         tex.height == Fantasy::Textures::kTexSize &&
                         tex.pixels != nullptr,
                         "Generated PBR texture failed to load via stbi_load");
            }
        }
        std::cout << "  [Textures] All 21 custom 512x512 PBR PNGs verified in "
                  << Fantasy::Textures::kAssetDir << "!\n";

        // 5. Verify Phase 5 open-world vegetation streaming & static trunk/boulder collider bounds
        const auto& vs = world.get<Fantasy::VegetationStreamingState>();
        const size_t expectedMaxProps = static_cast<size_t>((2 * gen.config().propEvictRadiusChunks + 1) *
                                                            (2 * gen.config().propEvictRadiusChunks + 1));
        std::cout << "  [PropStream] finalPropChunk=(" << vs.lastFocusPropChunk.x << ", " << vs.lastFocusPropChunk.y
                  << ") activePropChunks=" << vs.propChunks.size()
                  << " activeProps=" << vs.activeInstanceCount
                  << " activeColliders=" << vs.activeColliderCount
                  << " totalCreated=" << vs.totalPropChunksCreated
                  << " totalEvicted=" << vs.totalPropChunksEvicted << "\n";
        F1_CHECK(vs.totalPropChunksCreated > 60, "Long traversal must dynamically create open-world prop chunks");
        F1_CHECK(vs.totalPropChunksEvicted > 20, "Long traversal must evict distant prop chunks");
        F1_CHECK(vs.propChunks.size() <= expectedMaxProps,
                 "Active prop chunk count must remain bounded by eviction radius");
        F1_CHECK(vs.activeInstanceCount > 1500,
                 "Open world must stream dense multi-biome trees, plants, and stones");
        F1_CHECK(vs.activeColliderCount > 30,
                 "Inner collider ring must stream active Jolt trunk/boulder colliders");

        std::cout << "[PASS] Fantasy World Phase 1-5 headless soak verification succeeded!\n";
        return 0;
    }

} // namespace

int main(int argc, char** argv) {
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--headless") == 0) {
            return runHeadlessPhase1Test();
        }
    }

    Lu::App("LuEngine Fantasy Open World — Phase 5 (Full AAA Open World: Terrain + Grass + Forests + Colliders + Sky)", false, 1600, 1000)
        .registerSkeletonPipe(Lu::GraphicsPipelineConfig{
            .name = "SkeletonPipe::Simple",
            .capacity = 4096,
            .vertexShader = "shader/skeleton_basic.vert.spv",
            .fragmentShader = "shader/skeleton_pbr.frag.spv"
        })
        .loadSkeletonModel(kModel, kModelFile, "Skeleton::", "SkeletonPipe::Simple", 30.0f)
        .importModule<FantasyWorldPhase1Module>()
        .run();

    return 0;
}
