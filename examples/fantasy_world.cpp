#include "App.hpp"
#include "ResourceHelpers.hpp"
#include "Shape.hpp"
#include "CharacterCamera.hpp"
#include "PhysicsModule.hpp"
#include "CharacterCapsule.hpp"
#include "GrassModule.hpp"
#include "FireVfxModule.hpp"
#include "AtmosphereModule.hpp"
#include "WindModule.hpp"
#include "VirtualShadowPackage.hpp"
#include "ProcTex.hpp"
#include "Flora.hpp"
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
#include "component/Static.hpp"
#include "component/Transform.hpp"
#include "component/TransformGpu.hpp"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

// =============================================================================
// LuEngine Open-World Fantasy Landscape v2 (Phases 1-5 AAA Complete):
//   * Playable animated Adventurer (CharacterCapsule + AnimationStateMachine +
//     GrassTrampler + PhysicsFocus) with third-person CharacterCamera
//   * Phase 1 (Lu::ProcTex): 14 procedural PBR texture sets (Albedo sRGB,
//     Scharr Normal UNORM, packed ORMTH) + alpha-cutout botanical cards
//   * Phase 2 (Lu::Flora): Parallel-transport bent/branching trees, curved
//     foliage cards, realistic understory plants & Voronoi-sculpted boulders
//   * Phase 3 (AAA Atmosphere & VSM): Physically based Rayleigh/Mie sky sphere,
//     limb-darkened sun disc, animated cirrus/cumulus clouds, aerial perspective
//     fog, backlit foliage SSS, and Virtual Shadow Maps with Static/Dynamic cache
//   * Phase 4 (Living Flora): Procedural SkeletonMesh hero grove trees & bushes
//     with coupled-oscillator wind BlendSpace1D + Hero BrushImpact recoil, plus
//     GPU-wind MultiMesh open-world forests in 1:1 lockstep with VSM shadows
//   * Phase 5 (AAA Integration): 4-layer biome PBR terrain splat shader with
//     triplanar cliff projection & seamless multi-chunk open-world streaming
//
// Controls:
//   W / A / D   : walk forward / turn left & right      Shift : run
//   Space       : jump                                  Left Click : wave
//   Right Drag  : orbit CharacterCamera                 Scroll : zoom
//   T / Y       : scrub Time-of-Day (Dawn -> Golden Hour -> Noon -> Sunset)
//   C           : toggle automatic Day/Night Sun Cycle
//   G           : cycle Wind Preset (Calm -> Breezy -> Stormy)
//   1 - 5       : VSM Debug Overlays (1=Off, 2=Clipmap, 3=Cache, 4=Grid, 5=Atlas)
//   F           : cycle VSM Shadow Filter (SMRT -> 16-tap PCF -> 1-tap Hard)
//
// Usage:
//   lu_example4.exe            -> Interactive Vulkan 3D AAA Open World
//   lu_example4.exe --hd       -> Bake/load 1024x1024 procedural textures
//   lu_example4.exe --headless -> Automated Phase 1-5 soak & library verification
// =============================================================================

namespace {

    constexpr const char* kModel = "AdventurerFantasy";
    constexpr const char* kModelFile = "asset\\adventurer\\Adventurer.gltf";
    constexpr const char* kUpperBodyRoot = "Torso";
    constexpr float kMeshScale = 0.6f;
    constexpr float kMeshFrontYawDegrees = 180.0f;
    static uint32_t gTexSize = Fantasy::Textures::kDefaultTexSize;

    struct HeroTag {};

    void createCampfireLog(flecs::world& world, flecs::entity cubeMesh, flecs::entity meshPipe,
                           const std::string& name, float angle, float radius, float baseY) {
        const glm::vec3 position(radius * std::cos(angle), baseY + 0.28f, radius * std::sin(angle));
        const float yaw = std::atan2(-std::cos(angle), -std::sin(angle));
        Lu::Component::Transform t{};
        t.position = position;
        t.rotation = glm::angleAxis(yaw, glm::vec3(0, 1, 0)) * glm::angleAxis(-0.85f, glm::vec3(1, 0, 0));
        t.scale = glm::vec3(0.15f, 0.15f, 1.2f);

        const auto logEnt = world.entity(name.c_str())
            .add<Lu::Component::Static>()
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

    struct FantasyWorldAAAModule {
        explicit FantasyWorldAAAModule(flecs::world& world) {
            Lu::Assets::ScopedRootScope rootScope(world);

            world.import<Lu::Module::CharacterCamera>();
            world.import<Lu::Module::CharacterCapsuleModule>();
            world.import<Lu::Module::Atmosphere>();
            world.import<Lu::Module::Grass>();
            world.import<Lu::Module::Wind>();
            world.import<Lu::Module::FireVfx>();
            world.import<Fantasy::TerrainStreamingModule>();
            world.import<Fantasy::GrassStreamingModule>();
            world.import<Fantasy::VegetationStreamingModule>();

            printf("\n=== LuEngine Fantasy Open World v2 (AAA Phases 1-5 Complete) ===\n");
            printf("  W/A/D + Shift + Space : Move / Sprint / Jump     Left Click : Wave\n");
            printf("  Right Drag + Scroll   : Orbit & Zoom Camera\n");
            printf("  T / Y / C             : Scrub Time-of-Day / Toggle Auto Day-Night Cycle\n");
            printf("  G                     : Cycle Wind (Calm -> Breezy -> Stormy)\n");
            printf("  1-5 / F               : VSM Debug Overlays / Shadow Filter Mode\n\n");

            // ---- AAA Pipelines (Atmo PBR + Alpha Foliage + Skeletal Flora) ----
            const flecs::entity propPipe = Lu::Assets::registerMeshPipe(world, Lu::GraphicsPipelineConfig{
                .name = "MeshPipe::FantasyPropAtmo",
                .capacity = 512,
                .vertexShader = "shader/mesh_basic.vert.spv",
                .fragmentShader = "shader/mesh_pbr_atmo.frag.spv"
            });

            const flecs::entity propFoliagePipe = Lu::Assets::registerMeshPipe(world, Lu::GraphicsPipelineConfig{
                .name = "MeshPipe::FantasyPropFoliageAtmo",
                .capacity = 512,
                .vertexShader = "shader/mesh_basic.vert.spv",
                .fragmentShader = "shader/mesh_pbr_atmo.frag.spv",
                .cullMode = VK_CULL_MODE_NONE,
                .vsmCullMode = VK_CULL_MODE_NONE
            });

            const flecs::entity skelWoodPipe = world.lookup("SkeletonPipe::Simple");
            const flecs::entity skelFoliagePipe = Lu::Assets::registerSkeletonPipe(world, Lu::GraphicsPipelineConfig{
                .name = "SkeletonPipe::FantasyFloraFoliage",
                .capacity = 2048,
                .vertexShader = "shader/skeleton_basic.vert.spv",
                .fragmentShader = "shader/skeleton_pbr_atmo.frag.spv",
                .cullMode = VK_CULL_MODE_NONE,
                .vsmCullMode = VK_CULL_MODE_NONE
            });

            const flecs::entity cubeMesh = Lu::Assets::registerShape(
                world, "Mesh::FantasyCampLogCube",
                Lu::Shape::Cube{.halfSize = glm::vec3(0.5f), .offset = glm::vec3(0.0f), .color = glm::vec4(1.0f)});

            // ---- Phase 1 & 2: Register Lu::ProcTex Palette & Lu::Flora Catalog ----
            const auto shapes = Fantasy::Shapes::registerAllFantasyShapes(world);
            world.set<Fantasy::Shapes::ShapeCatalog>(shapes);

            const auto palette = Fantasy::Textures::registerFantasyMaterialPalette(world, gTexSize);
            world.set<Fantasy::Textures::MaterialPalette>(palette);
            world.get_mut<Fantasy::TerrainStreamingState>().terrainMaterial = palette.terrain;

            // ---- Prewarm initial physics, 4-biome terrain, grass & GPU-wind open-world forests ----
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

            // ---- Keep Physically Based Sky Sphere centered on the Adventurer ----
            auto heroSkyQuery = world.query<const Lu::Component::Transform, const HeroTag>();
            world.system<Lu::Component::Transform>("FantasySkySphereFollowHero")
                .with<Lu::Component::AtmosphereSkyDomeTag>()
                .kind(flecs::OnUpdate)
                .each([heroSkyQuery](flecs::iter& it, size_t i, Lu::Component::Transform& skyT) {
                    heroSkyQuery.each([&](const Lu::Component::Transform& heroT, const HeroTag&) {
                        skyT.position = heroT.position;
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
                .set<Lu::Component::GrassTrampler>({.radius = 1.55f, .strength = 1.35f})
                .add<Lu::Component::PhysicsFocus>();

            // ---- Third-Person CharacterCamera ----
            world.entity("HeroCamera")
                .set(Lu::Component::CharacterCamera{
                    .target = hero,
                    .yaw = 0.0f,
                    .pitch = 0.26f,
                    .distance = 6.8f,
                    .minDistance = 2.2f,
                    .maxDistance = 26.0f,
                    .fov = glm::radians(60.0f),
                    .nearClip = 0.1f,
                    .farClip = 520.0f,
                    .targetOffset = glm::vec3(0.0f, 1.35f, 0.0f)
                })
                .add<Lu::Component::Transform>();

            // ---- Adventurer Controller System + Interactive Atmosphere/Wind/VSM Hotkeys ----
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

            auto filterMode = std::make_shared<uint32_t>(2u);
            world.system<const Lu::Component::InputState>("FantasyWorldHotkeys")
                .kind(flecs::OnUpdate)
                .each([filterMode](flecs::iter& it, size_t, const Lu::Component::InputState& input) {
                    using Lu::KeyCode;
                    auto& atmo = it.world().get_mut<Lu::Component::AtmosphereState>();
                    const float dt = it.delta_time();

                    if (input.isKeyDown(KeyCode::keyT)) {
                        atmo.timeOfDayHours = std::fmod(atmo.timeOfDayHours - 3.5f * dt + 24.0f, 24.0f);
                    }
                    if (input.isKeyDown(KeyCode::keyY)) {
                        atmo.timeOfDayHours = std::fmod(atmo.timeOfDayHours + 3.5f * dt, 24.0f);
                    }
                    if (input.wasKeyPressedThisFrame(KeyCode::keyC)) {
                        atmo.autoCycle = !atmo.autoCycle;
                        printf("[Atmosphere] Auto Day/Night Cycle: %s (Time=%.2fh)\n",
                               atmo.autoCycle ? "ON" : "OFF", atmo.timeOfDayHours);
                    }
                    if (input.wasKeyPressedThisFrame(KeyCode::keyG)) {
                        auto& ws = it.world().get_mut<Lu::Component::WindState>();
                        ws.cyclePreset();
                        printf("[Wind] Preset: %s (strength=%.2f, speed=%.2f)\n",
                               ws.presetName(), ws.strength, ws.speed);
                    }
                    if (input.wasKeyPressedThisFrame(KeyCode::key1)) Lu::Core::SetVsmDebugMode(Lu::Core::VsmDebugMode::Off);
                    if (input.wasKeyPressedThisFrame(KeyCode::key2)) Lu::Core::SetVsmDebugMode(Lu::Core::VsmDebugMode::ClipmapHeatmap);
                    if (input.wasKeyPressedThisFrame(KeyCode::key3)) Lu::Core::SetVsmDebugMode(Lu::Core::VsmDebugMode::CacheStatus);
                    if (input.wasKeyPressedThisFrame(KeyCode::key4)) Lu::Core::SetVsmDebugMode(Lu::Core::VsmDebugMode::PageGrid);
                    if (input.wasKeyPressedThisFrame(KeyCode::key5)) Lu::Core::SetVsmDebugMode(Lu::Core::VsmDebugMode::AtlasInspector);
                    if (input.wasKeyPressedThisFrame(KeyCode::keyF)) {
                        *filterMode = (*filterMode + 2u) % 3u;
                        Lu::Core::SetVsmFilterMode(*filterMode);
                        const char* names[3] = {"1-Tap Hard", "16-Tap PCF", "SMRT Contact-Hardening"};
                        printf("[VSM] Filter Mode: %s\n", names[*filterMode]);
                    }
                });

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

            // ---- Phase 4 & 5: Procedural SkeletonMesh Hero Grove Framing the Spawn Clearing ----
            const auto skelOakPrefab = Lu::Flora::SkeletonBuilder::registerProceduralFloraSkeleton(
                world, Lu::Flora::SkeletonBuilder::buildFloraSkeleton("FantasyHeroOak", shapes.heroOakBuild, 4, 32),
                palette.oakBarkMat, palette.oakLeafMat, skelWoodPipe, skelFoliagePipe, "FantasyOakWindGraph");
            const auto skelPinePrefab = Lu::Flora::SkeletonBuilder::registerProceduralFloraSkeleton(
                world, Lu::Flora::SkeletonBuilder::buildFloraSkeleton("FantasyHeroPine", shapes.heroPineBuild, 4, 38),
                palette.pineBarkMat, palette.pineLeafMat, skelWoodPipe, skelFoliagePipe, "FantasyPineWindGraph");
            const auto skelBirchPrefab = Lu::Flora::SkeletonBuilder::registerProceduralFloraSkeleton(
                world, Lu::Flora::SkeletonBuilder::buildFloraSkeleton("FantasyHeroBirch", shapes.heroBirchBuild, 4, 28),
                palette.birchBarkMat, palette.birchLeafMat, skelWoodPipe, skelFoliagePipe, "FantasyBirchWindGraph");
            const auto skelWillowPrefab = Lu::Flora::SkeletonBuilder::registerProceduralFloraSkeleton(
                world, Lu::Flora::SkeletonBuilder::buildFloraSkeleton("FantasyHeroWillow", shapes.heroWillowBuild, 4, 28),
                palette.oakBarkMat, palette.birchLeafMat, skelWoodPipe, skelFoliagePipe, "FantasyWillowWindGraph");
            const auto skelBushPrefab = Lu::Flora::SkeletonBuilder::registerProceduralFloraSkeleton(
                world, Lu::Flora::SkeletonBuilder::buildFloraSkeleton("FantasyHeroBush", shapes.heroBushBuild, 2, 20),
                palette.oakBarkMat, palette.bushMat, skelWoodPipe, skelFoliagePipe, "FantasyBushWindGraph");

            auto spawnSkelGrove = [&](const char* name, flecs::entity prefab, const std::string& graphName,
                                      float x, float z, float yaw, float scale, float brushR) {
                const float y = gen.sampleHeight(x, z);
                Lu::Component::Transform t{};
                t.position = glm::vec3(x, y, z);
                t.rotation = glm::angleAxis(yaw, glm::vec3(0, 1, 0));
                t.scale = glm::vec3(scale);
                auto sm = Lu::Component::AnimationStateMachine::create(graphName);
                const auto windParam = sm.findParam("windIntensity");
                const auto brushSt   = sm.findState("BrushImpact");
                world.entity(name)
                    .is_a(prefab)
                    .set(t)
                    .set(sm)
                    .set(Lu::Component::WindSkeletonTreeTag{
                        .windIntensityParam = windParam,
                        .brushImpactState = brushSt,
                        .brushRadius = brushR
                    });
            };

            auto spawnStaticProp = [&](const char* name, flecs::entity mesh, flecs::entity pipe,
                                       float x, float z, float yaw, float scale,
                                       const Lu::Component::Material& mat, float yBias = 0.0f) {
                const float y = gen.sampleHeight(x, z) + yBias;
                Lu::Component::Transform t{};
                t.position = glm::vec3(x, y, z);
                t.rotation = glm::angleAxis(yaw, glm::vec3(0, 1, 0));
                t.scale = glm::vec3(scale);
                const auto p = world.entity(name)
                    .add<Lu::Component::Static>()
                    .set(t)
                    .add<Lu::Component::TransformGpu>();
                world.entity((std::string(name) + "_Mesh").c_str())
                    .child_of(p)
                    .set(Lu::Component::Mesh{.mesh = mesh, .pipeline = pipe})
                    .set(mat);
            };

            // Procedural swaying SkeletonMesh hero trees & interactive bushes around clearing
            spawnSkelGrove("GrovePineA",   skelPinePrefab,   "FantasyPineWindGraph",   -10.5f, -7.5f, 0.4f, 1.05f, 2.2f);
            spawnSkelGrove("GroveOakA",    skelOakPrefab,    "FantasyOakWindGraph",     11.0f, -6.5f, 0.9f, 1.00f, 2.2f);
            spawnSkelGrove("GroveBirchA",  skelBirchPrefab,  "FantasyBirchWindGraph",    9.2f,  6.2f, 2.3f, 1.00f, 1.8f);
            spawnSkelGrove("GroveWillowA", skelWillowPrefab, "FantasyWillowWindGraph", -10.8f,  6.8f, 1.2f, 0.95f, 2.4f);
            spawnSkelGrove("GroveBushA",   skelBushPrefab,   "FantasyBushWindGraph",    -8.2f, -5.2f, 0.3f, 1.00f, 1.4f);
            spawnSkelGrove("GroveBushB",   skelBushPrefab,   "FantasyBushWindGraph",     8.6f, -4.4f, 2.1f, 0.92f, 1.4f);

            // Static sculpted rocks, fallen log, mushrooms, ferns, wildflowers & runic monolith
            spawnStaticProp("GroveFallenLog",     shapes.fallenLog,         propPipe,        -6.8f,  4.2f, 0.65f, 1.0f, palette.oakBarkMat);
            spawnStaticProp("GroveMushroomRed",   shapes.mushroomRed,       propPipe,        -5.6f,  3.7f, 0.20f, 1.2f, palette.mushroomMat);
            spawnStaticProp("GroveMushroomAmb",   shapes.mushroomAmber,     propPipe,        -7.6f,  4.9f, 1.40f, 1.1f, palette.mushroomMat);
            spawnStaticProp("GroveFernA",         shapes.fernRosette,       propFoliagePipe, -8.4f, -3.4f, 0.80f, 1.1f, palette.fernMat);
            spawnStaticProp("GroveFernB",         shapes.fernRosette,       propFoliagePipe,  7.5f, -5.8f, 2.40f, 1.1f, palette.fernMat);
            spawnStaticProp("GroveFlowerGold",    shapes.wildflowerGold,    propPipe,         4.8f,  2.8f, 0.50f, 1.2f, palette.wildflowerMat);
            spawnStaticProp("GroveFlowerLav",     shapes.wildflowerLavender,propPipe,         5.6f,  1.2f, 1.70f, 1.2f, palette.wildflowerMat);
            spawnStaticProp("GroveFlowerCrim",    shapes.wildflowerCrimson, propPipe,        -4.6f, -3.2f, 2.50f, 1.2f, palette.wildflowerMat);
            spawnStaticProp("GroveBoulderA",      shapes.boulderA,          propPipe,         6.5f, -8.8f, 0.70f, 1.1f, palette.stoneMat, -0.10f);
            spawnStaticProp("GroveBoulderB",      shapes.boulderB,          propPipe,        -7.2f, -9.4f, 2.20f, 0.9f, palette.stoneMat, -0.12f);
            spawnStaticProp("GrovePebbles",       shapes.pebbleCluster,     propPipe,         5.2f, -7.2f, 0.40f, 1.2f, palette.stoneMat);
            spawnStaticProp("GroveStandingStone", shapes.standingStone,     propPipe,         0.0f,-11.5f, 0.15f, 1.0f, palette.standingStoneMat);

            // ---- Periodic Open-World Streaming + Atmosphere + Wind + VSM Telemetry ----
            auto logTimer = std::make_shared<float>(0.0f);
            world.system<const Lu::Component::Transform>("FantasyWorldTelemetry")
                .with<HeroTag>()
                .kind(flecs::OnUpdate)
                .each([logTimer](flecs::iter& it, size_t, const Lu::Component::Transform& tr) {
                    *logTimer += it.delta_time();
                    if (*logTimer < 3.0f) return;
                    *logTimer = 0.0f;

                    const auto& st   = it.world().get<Fantasy::TerrainStreamingState>();
                    const auto& gs   = it.world().get<Fantasy::GrassStreamingState>();
                    const auto& vs   = it.world().get<Fantasy::VegetationStreamingState>();
                    const auto& atmo = it.world().get<Lu::Component::AtmosphereState>();
                    const auto& ws   = it.world().get<Lu::Component::WindState>();
                    const auto biome = st.generator.sampleBiome(tr.position.x, tr.position.z);
                    const auto vsm   = Lu::Core::GetLatestVsmStats();
                    const float distFromFire = std::hypot(tr.position.x, tr.position.z);
                    std::cout << "[FantasyWorldV2] pos=(" << tr.position.x << ", " << tr.position.y << ", " << tr.position.z
                              << ") distFire=" << distFromFire << "m"
                              << " biome=" << Fantasy::biomeName(biome.dominant)
                              << " tod=" << atmo.timeOfDayHours << "h wind=" << ws.presetName()
                              << " chunks[V:" << st.visualChunks.size()
                              << " P:" << st.physicsChunks.size()
                              << " G:" << gs.grassChunks.size()
                              << " Prop:" << vs.propChunks.size()
                              << "] blades=" << gs.activeBladeCount
                              << " props=" << vs.activeInstanceCount
                              << " fires=" << (1u + vs.activeCampfireCount) << "\n";
                    std::cout << "[VSM Telemetry] activeMaps=" << vsm.activeVsmCount
                              << " staticFree=" << vsm.staticPagesFree << "/" << vsm.staticPagesCapacity
                              << " staticCleared=" << vsm.staticPagesCleared
                              << " dynUsed=" << vsm.dynamicPagesUsed << "/" << vsm.dynamicPagesCapacity
                              << " draws[S:" << vsm.staticDraws
                              << " D:" << vsm.dynamicDraws
                              << " Skel:" << vsm.skeletonDraws
                              << " MmS:" << vsm.multiMeshStaticDraws
                              << " MmD:" << vsm.multiMeshDynamicDraws << "]";
                    if (vsm.staticPagesCapacity > 0u && vsm.staticPagesFree == 0u) {
                        std::cout << " [WARN: STATIC_POOL_EXHAUSTED]";
                    }
                    if (vsm.dynamicPagesCapacity > 0u && vsm.dynamicPagesUsed >= vsm.dynamicPagesCapacity) {
                        std::cout << " [WARN: DYNAMIC_POOL_EXHAUSTED]";
                    }
                    if (vsm.multiMeshStaticDraws >= Lu::Core::VSM_MAX_MULTIMESH_DRAWS_PER_SLOT ||
                        vsm.multiMeshDynamicDraws >= Lu::Core::VSM_MAX_MULTIMESH_DRAWS_PER_SLOT) {
                        std::cout << " [WARN: MM_DRAW_SLOT_NEAR_CAP]";
                    }
                    std::cout << "\n";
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

    int runHeadlessAAAWorldSoakTest() {
        std::cout << std::unitbuf;
        std::cout << "=== LuEngine Fantasy World v2 (Phases 1-5 AAA) Headless Soak Verification ===\n";

        flecs::world world;
        world.import<Lu::Module::PhysicsModule>();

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

        // 1. Validate Jolt HeightField seam continuity across adjacent chunks
        {
            const auto& st = world.get<Fantasy::TerrainStreamingState>();
            const auto k00 = Fantasy::TerrainGenerator::chunkKey({0, 0});
            const auto k10 = Fantasy::TerrainGenerator::chunkKey({1, 0});
            const auto k01 = Fantasy::TerrainGenerator::chunkKey({0, 1});
            const auto k11 = Fantasy::TerrainGenerator::chunkKey({1, 1});
            F1_CHECK(st.physicsChunks.count(k00) && st.physicsChunks.count(k10) &&
                     st.physicsChunks.count(k01) && st.physicsChunks.count(k11),
                     "Prewarmed physics grid missing core chunks");

            const auto& tc00 = st.physicsChunks.at(k00).chunkEntity.get<Lu::Component::TerrainChunk>();
            const auto& tc10 = st.physicsChunks.at(k10).chunkEntity.get<Lu::Component::TerrainChunk>();
            const auto& tc01 = st.physicsChunks.at(k01).chunkEntity.get<Lu::Component::TerrainChunk>();
            const auto& tc11 = st.physicsChunks.at(k11).chunkEntity.get<Lu::Component::TerrainChunk>();

            F1_CHECK(tc00.isValidForJolt(), "TerrainChunk (0,0) invalid for Jolt");
            F1_CHECK(tc00.validateSeamWith(tc10), "Seam (0,0)-(1,0) mismatch");
            F1_CHECK(tc00.validateSeamWith(tc01), "Seam (0,0)-(0,1) mismatch");
            F1_CHECK(tc10.validateSeamWith(tc11), "Seam (1,0)-(1,1) mismatch");
            F1_CHECK(tc01.validateSeamWith(tc11), "Seam (0,1)-(1,1) mismatch");
        }

        // 2. Verify 4-layer biome splat weights encoded on visual terrain chunk vertices
        {
            std::vector<Lu::Vertex::Mesh> tv;
            std::vector<uint32_t> ti;
            gen.buildVisualChunkMesh({0, 0}, tv, ti);
            F1_CHECK(!tv.empty() && !ti.empty(), "Visual terrain chunk empty");
            for (const auto& v : tv) {
                const float wSum = v.color.r + v.color.g + v.color.b + v.color.a;
                F1_CHECK(std::abs(wSum - 1.0f) < 1e-3f, "Terrain biome splat weights must sum to 1.0");
            }
            std::cout << "  [TerrainSplat] Visual chunk splat weights verified (" << tv.size() << " verts)\n";
        }

        // 3. Traverse 520 meters across 16+ chunks and verify zero leaks across terrain, grass & props
        for (int step = 0; step < 260; ++step) {
            const float wx = static_cast<float>(step) * 2.0f;
            const float wz = static_cast<float>(step) * 2.0f * 0.65f;
            const float wy = gen.sampleHeight(wx, wz) + 1.0f;
            focus.set<Lu::Component::Transform>({{wx, wy, wz}, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}});
            world.progress(1.0f / 60.0f);
        }
        for (int i = 0; i < 20; ++i) world.progress(1.0f / 60.0f);

        const auto& st = world.get<Fantasy::TerrainStreamingState>();
        const auto& gs = world.get<Fantasy::GrassStreamingState>();
        const auto& vs = world.get<Fantasy::VegetationStreamingState>();
        const size_t maxPhys = static_cast<size_t>((2 * gen.config().physicsEvictRadiusChunks + 1) * (2 * gen.config().physicsEvictRadiusChunks + 1));
        const size_t maxGrass = static_cast<size_t>((2 * gen.config().grassEvictRadiusChunks + 1) * (2 * gen.config().grassEvictRadiusChunks + 1));
        const size_t maxProps = static_cast<size_t>((2 * gen.config().propEvictRadiusChunks + 1) * (2 * gen.config().propEvictRadiusChunks + 1));

        F1_CHECK(st.physicsChunks.size() <= maxPhys && st.totalPhysicsEvicted > 50, "Physics chunk streaming bounds violated");
        F1_CHECK(gs.grassChunks.size() <= maxGrass && gs.activeBladeCount > 50000, "Grass chunk streaming bounds violated");
        F1_CHECK(vs.propChunks.size() <= maxProps && vs.activeInstanceCount > 1500 && vs.activeColliderCount > 30,
                 "Prop & collider streaming bounds violated");
        std::cout << "  [Streaming] 520m soak passed: phys=" << st.physicsChunks.size()
                  << " grass=" << gs.grassChunks.size() << " props=" << vs.activeInstanceCount
                  << " colliders=" << vs.activeColliderCount << "\n";

        // 4. Verify Phase 1 Lu::ProcTex + Phase 2 Lu::Flora + Phase 4 FloraSkeletonBuilder end-to-end
        F1_CHECK(Fantasy::Textures::ensureGeneratedTexturesOnDisk(256u), "ProcTex disk bake failed");
        const auto oakBuild = Lu::Flora::Species::buildOakTree(202u, Lu::Flora::LodLevel::LOD0);
        const auto oakSkel  = Lu::Flora::SkeletonBuilder::buildFloraSkeleton("SoakOak", oakBuild, 4, 32);
        F1_CHECK(oakSkel.asset.nodeCount() >= 4u && !oakSkel.woodVertices.empty() && !oakSkel.foliageVertices.empty(),
                 "Procedural SkeletonMesh build invalid");
        const auto clip = Lu::Flora::SkeletonBuilder::synthesizeWindClip(
            oakSkel, 0u, Lu::Flora::SkeletonBuilder::defaultWindClipPresets()[0]);
        F1_CHECK(clip.frameCount >= 30u, "Procedural wind AnimationClip invalid");
        std::cout << "  [Libraries] Lu::ProcTex + Lu::Flora + FloraSkeletonBuilder verified!\n";

        std::cout << "[PASS] Fantasy World v2 (Phases 1-5 AAA) headless soak verification succeeded!\n";
        return 0;
    }

} // namespace

int main(int argc, char** argv) {
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--headless") == 0) {
            return runHeadlessAAAWorldSoakTest();
        }
        if (std::strcmp(argv[i], "--hd") == 0) {
            gTexSize = 1024u;
        }
    }

    Lu::App("LuEngine Fantasy Open World v2 — AAA (ProcTex + Flora + Atmosphere + VSM + Living Wind)", false, 1600, 1000)
        .threads(4)
        .registerSkeletonPipe(Lu::GraphicsPipelineConfig{
            .name = "SkeletonPipe::Simple",
            .capacity = 4096,
            .vertexShader = "shader/skeleton_basic.vert.spv",
            .fragmentShader = "shader/skeleton_pbr_atmo.frag.spv"
        })
        .loadSkeletonModel(kModel, kModelFile, "Skeleton::", "SkeletonPipe::Simple", 30.0f)
        .importModule<FantasyWorldAAAModule>()
        .run();

    return 0;
}
