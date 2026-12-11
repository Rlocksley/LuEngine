#include "App.hpp"
#include "ResourceHelpers.hpp"
#include "Shape.hpp"
#include "CharacterCamera.hpp"
#include "PhysicsModule.hpp"
#include "CharacterCapsule.hpp"
#include "GrassModule.hpp"
#include "FireVfxModule.hpp"
#include "component/AnimationStateMachine.hpp"
#include "component/InputState.hpp"
#include "component/Light.hpp"
#include "component/Material.hpp"
#include "component/Mesh.hpp"
#include "component/Skeleton.hpp"
#include "component/Transform.hpp"
#include "component/TransformGpu.hpp"
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

// =============================================================================
// Phase 8 Full Interactive Showcase (grass_demo.cpp):
//   * 100,000 realistic V-folded grass blades (5x5 = 25 shuffled Static Foliage48
//     MultiMesh chunks, 4.8 MB VRAM total)
//   * Visual rolling terrain mesh + matching 2x2 Jolt Physics HeightField TerrainChunks
//   * Playable animated Adventurer (CharacterCapsule + AnimationStateMachine + GrassTrampler)
//     followed by a third-person CharacterCamera — walk/run through the meadow and watch
//     the grass part around the Adventurer just like around the orbiting spirit orb!
//   * Central Volumetric SDF Campfire casting warm flickering light onto the swaying grass
//
// Controls:
//   W / A / D   : walk forward / turn left & right
//   Shift       : run
//   Space       : jump
//   Left Click  : wave
//   Right Drag  : orbit CharacterCamera      Scroll : zoom
// =============================================================================

namespace {
    constexpr const char* kModel = "AdventurerGrass";
    constexpr const char* kModelFile = "asset\\adventurer\\Adventurer.gltf";
    constexpr const char* kUpperBodyRoot = "Torso";
    constexpr float kMeshScale = 0.6f;
    constexpr float kMeshFrontYawDegrees = 180.0f;

    constexpr uint32_t kTerrainSamples = 33; // 32 cells * 0.75m = 24m per chunk (2x2 chunks = 48m x 48m)
    constexpr float kTerrainCellSize = 0.75f;
    constexpr float kTerrainHalfSize = 24.0f;

    struct HeroTag {};
}

struct GrassDemoModule {
    struct OrbitOrb {
        float angle{0.0f};
        float radius{6.5f};
        float speed{0.65f};
    };

    // Gentle rolling hills with a flat clearing around the central campfire
    static float terrainHeight(float x, float z) {
        const float r = std::sqrt(x * x + z * z);
        const float flatMask = std::clamp((r - 2.4f) / 3.5f, 0.0f, 1.0f);
        const float hill = 0.65f * std::sin(x * 0.14f) * std::cos(z * 0.12f)
                         + 0.35f * std::sin(x * 0.27f + z * 0.21f);
        return hill * flatMask;
    }

    static void buildTerrainMesh(std::vector<Lu::Vertex::Mesh>& verts, std::vector<uint32_t>& indices,
                                 float halfSize, int grid) {
        verts.clear();
        indices.clear();
        verts.reserve(static_cast<size_t>((grid + 1) * (grid + 1)));

        const float step = (halfSize * 2.0f) / static_cast<float>(grid);
        for (int gz = 0; gz <= grid; ++gz) {
            for (int gx = 0; gx <= grid; ++gx) {
                const float x = -halfSize + gx * step;
                const float z = -halfSize + gz * step;
                const float y = terrainHeight(x, z);

                const float eps = 0.15f;
                const float hL = terrainHeight(x - eps, z);
                const float hR = terrainHeight(x + eps, z);
                const float hD = terrainHeight(x, z - eps);
                const float hU = terrainHeight(x, z + eps);
                const glm::vec3 n = glm::normalize(glm::vec3(hL - hR, 2.0f * eps, hD - hU));

                verts.push_back(Lu::Vertex::Mesh{
                    {x, y, z}, n, {1, 1, 1, 1},
                    {static_cast<float>(gx) / static_cast<float>(grid),
                     static_cast<float>(gz) / static_cast<float>(grid)}
                });
            }
        }

        const int stride = grid + 1;
        for (int gz = 0; gz < grid; ++gz) {
            for (int gx = 0; gx < grid; ++gx) {
                const uint32_t i00 = static_cast<uint32_t>(gz * stride + gx);
                const uint32_t i10 = i00 + 1;
                const uint32_t i01 = i00 + static_cast<uint32_t>(stride);
                const uint32_t i11 = i01 + 1;
                // Clockwise winding (VK_FRONT_FACE_CLOCKWISE)
                indices.push_back(i00); indices.push_back(i10); indices.push_back(i01);
                indices.push_back(i10); indices.push_back(i11); indices.push_back(i01);
            }
        }
    }

    static void createLog(flecs::world& world, flecs::entity cubeMesh, flecs::entity meshPipe,
                          const std::string& name, float angle, float radius) {
        const glm::vec3 position(radius * std::cos(angle), 0.28f, radius * std::sin(angle));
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
                .albedo = glm::vec4(0.15f, 0.08f, 0.045f, 1.0f),
                .ambient = glm::vec4(0.02f, 0.014f, 0.01f, 1.0f),
                .emission = glm::vec4(0.22f, 0.045f, 0.006f, 1.0f)
            });
    }

    explicit GrassDemoModule(flecs::world& world) {
        world.import<Lu::Module::CharacterCamera>();
        world.import<Lu::Module::CharacterCapsuleModule>();
        world.import<Lu::Module::Grass>();
        world.import<Lu::Module::FireVfx>();

        const flecs::entity meshPipe = Lu::Assets::registerMeshPipe(world, Lu::GraphicsPipelineConfig{
            .name = "MeshPipe::MeadowBasic",
            .capacity = 64,
            .vertexShader = "shader/mesh_basic.vert.spv",
            .fragmentShader = "shader/mesh_basic.frag.spv"
        });

        const flecs::entity cubeMesh = Lu::Assets::registerShape(
            world, "Mesh::MeadowCube",
            Lu::Shape::Cube{.halfSize = glm::vec3(0.5f), .offset = glm::vec3(0.0f), .color = glm::vec4(1.0f)});

        const flecs::entity sphereMesh = Lu::Assets::registerShape(
            world, "Mesh::TramplerOrb",
            Lu::Shape::Sphere{.radius = 0.42f, .latitudes = 16, .longitudes = 24, .offset = glm::vec3(0.0f), .color = glm::vec4(1.0f)});

        std::vector<Lu::Vertex::Mesh> terrainVerts;
        std::vector<uint32_t> terrainIndices;
        buildTerrainMesh(terrainVerts, terrainIndices, kTerrainHalfSize, 64);
        const flecs::entity terrainMesh = Lu::Assets::registerMeshGeometry(
            world, "Mesh::RollingTerrain", terrainVerts, terrainIndices);

        // ---- Physics HeightField (2x2 TerrainChunks covering [-24, 24]^2) ----
        const float chunkWorldSize = static_cast<float>(kTerrainSamples - 1) * kTerrainCellSize;
        for (int cz = -1; cz <= 0; ++cz) {
            for (int cx = -1; cx <= 0; ++cx) {
                std::vector<float> heights(kTerrainSamples * kTerrainSamples);
                const float originX = static_cast<float>(cx) * chunkWorldSize;
                const float originZ = static_cast<float>(cz) * chunkWorldSize;
                for (uint32_t z = 0; z < kTerrainSamples; ++z) {
                    for (uint32_t x = 0; x < kTerrainSamples; ++x) {
                        const float wx = originX + static_cast<float>(x) * kTerrainCellSize;
                        const float wz = originZ + static_cast<float>(z) * kTerrainCellSize;
                        heights[z * kTerrainSamples + x] = terrainHeight(wx, wz);
                    }
                }
                Lu::Module::spawnTerrainChunk(
                    world, glm::ivec2(cx, cz), std::move(heights),
                    kTerrainSamples, kTerrainCellSize, 1.0f, 0.0f, /*startActive=*/true);
            }
        }

        // ---- Visual Rolling Ground Mesh --------------------------------------
        {
            const auto terrain = world.entity("Terrain")
                .set(Lu::Component::Transform{})
                .add<Lu::Component::TransformGpu>();
            world.entity("TerrainMesh")
                .child_of(terrain)
                .set(Lu::Component::Mesh{.mesh = terrainMesh, .pipeline = meshPipe})
                .set(Lu::Component::Material{
                    .albedo = glm::vec4(0.11f, 0.09f, 0.055f, 1.0f),
                    .ambient = glm::vec4(0.035f, 0.032f, 0.020f, 1.0f)
                });
        }

        // ---- Adventurer Animation Graph & Playable Character -----------------
        auto& library = Lu::Core::GetAnimationLibrary(world);
        library.createMaskFromNode("AdventurerGrass::UpperBody", kModel, kUpperBodyRoot);

        Lu::AnimationGraphBuilder("AdventurerGrassGraph", kModel)
            .clip("Idle", "Idle")
            .clip("Walk", "Walk")
            .clip("Run",  "Run")
            .blend1D("Locomotion", "speed", {{"Idle", 0.0f}, {"Walk", 0.5f}, {"Run", 1.0f}})
            .clip("Wave", "Wave", /*looping=*/false)
            .layer("Interaction", "Wave", "Locomotion", "AdventurerGrass::UpperBody",
                   0.1f, 0.15f, "Locomotion")
            .start("Locomotion")
            .build();

        const glm::vec3 heroSpawn(0.0f, terrainHeight(0.0f, 4.5f) + 0.15f, 4.5f);
        const flecs::entity hero = world.entity("AdventurerHero")
            .is_a(world.lookup((std::string("Skeleton::") + kModel).c_str()))
            .add<HeroTag>()
            .set<Lu::Component::Transform>({heroSpawn, 0.0f, glm::vec3(0, 1, 0), glm::vec3(1.0f)})
            .set<Lu::Component::MeshTransform>(Lu::Component::MeshTransform(
                glm::vec3(0.0f), glm::radians(kMeshFrontYawDegrees),
                glm::vec3(0, 1, 0), glm::vec3(kMeshScale)))
            .set<Lu::Component::AnimationStateMachine>(Lu::Component::AnimationStateMachine::create("AdventurerGrassGraph"))
            .set<Lu::Component::CharacterCapsule>({
                .radius = 0.35f,
                .halfHeight = 0.55f,
                .maxWalkSpeed = 3.2f,
                .maxRunSpeed = 6.2f
            })
            .set<Lu::Component::GrassTrampler>({.radius = 1.45f, .strength = 1.35f})
            .add<Lu::Component::PhysicsFocus>();

        // ---- Third-Person CharacterCamera following the Adventurer -----------
        world.entity("HeroCamera")
            .set(Lu::Component::CharacterCamera{
                .target = hero,
                .yaw = 0.0f,
                .pitch = 0.28f,
                .distance = 6.2f,
                .minDistance = 2.2f,
                .maxDistance = 18.0f,
                .fov = glm::radians(60.0f),
                .nearClip = 0.08f,
                .farClip = 300.0f,
                .targetOffset = glm::vec3(0.0f, 1.35f, 0.0f)
            })
            .add<Lu::Component::Transform>();

        // ---- Adventurer Controller System (WASD + Shift + Space + LeftClick) -
        const auto probe = Lu::Component::AnimationStateMachine::create("AdventurerGrassGraph");
        const Lu::Core::ParamId speedParam = probe.findParam("speed");
        const Lu::Core::StateId waveState = probe.findState("Interaction");

        flecs::entity prePhysics = world.lookup("PrePhysics");
        world.system<Lu::Component::CharacterCapsule, Lu::Component::AnimationStateMachine, const Lu::Component::InputState>("HeroController")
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

        // ---- Warm Directional Sunlight ---------------------------------------
        {
            Lu::Component::Transform sunT{};
            sunT.rotation = glm::quatLookAt(glm::normalize(glm::vec3(-0.55f, -0.68f, -0.42f)), glm::vec3(0, 1, 0));
            world.entity("SunLight")
                .set(sunT)
                .add<Lu::Component::TransformGpu>()
                .set(Lu::Component::Light{
                    .type = Lu::LightType::Directional,
                    .color = glm::vec3(0.95f, 0.86f, 0.72f),
                    .intensity = 0.75f
                });
        }

        // ---- 100,000 Realistic Grass Blades (5x5 Shuffled Static Chunks) -----
        world.entity("Meadow")
            .set(Lu::Component::Transform{})
            .add<Lu::Component::TransformGpu>()
            .set(Lu::Component::GrassField{
                .size = glm::vec2(40.0f, 40.0f),
                .chunkSize = 8.0f,
                .bladesPerChunk = 4000,
                .thinStartDist = 14.0f,
                .maxDrawDist = 55.0f,
                .minDensity = 0.20f,
                .minChunkBlades = 256,
                .bladeHeightMin = 0.50f,
                .bladeHeightMax = 1.10f,
                .windStrength = 0.55f,
                .windSpeed = 1.65f,
                .heightSampler = [](float x, float z) { return terrainHeight(x, z); },
                .exclusionMask = [](float x, float z) { return (x * x + z * z) < (2.1f * 2.1f); },
                .seed = 1337
            });

        // ---- Central Campfire in the Clearing --------------------------------
        for (int i = 0; i < 6; ++i) {
            createLog(world, cubeMesh, meshPipe, "CampLog_" + std::to_string(i),
                      6.2831853f * static_cast<float>(i) / 6.0f + 0.25f, 0.52f);
        }
        world.entity("MeadowCampfire")
            .set(Lu::Component::Transform{})
            .add<Lu::Component::TransformGpu>()
            .set(Lu::Component::FireEmitter{
                .preset = Lu::FirePreset::Campfire,
                .scale = 1.0f,
                .intensity = 1.25f,
                .smokeCount = 64,
                .sparkCount = 56,
                .enablePointLight = true,
                .seed = 0.5f
            });

        // ---- Glowing Orbiting Spirit Orb (also tramples the grass) -----------
        {
            Lu::Component::Transform orbT{};
            orbT.position = glm::vec3(6.5f, 0.55f, 0.0f);
            const auto orb = world.entity("SpiritTrampler")
                .set(orbT)
                .add<Lu::Component::TransformGpu>()
                .set(Lu::Component::GrassTrampler{.radius = 1.9f, .strength = 1.35f})
                .set(OrbitOrb{})
                .set(Lu::Component::Light{
                    .type = Lu::LightType::Point,
                    .color = glm::vec3(0.45f, 0.85f, 1.0f),
                    .intensity = 3.2f,
                    .radius = 9.0f
                });
            world.entity("SpiritTramplerMesh")
                .child_of(orb)
                .set(Lu::Component::Mesh{.mesh = sphereMesh, .pipeline = meshPipe})
                .set(Lu::Component::Material{
                    .albedo = glm::vec4(0.5f, 0.9f, 1.0f, 1.0f),
                    .ambient = glm::vec4(0.2f, 0.5f, 0.6f, 1.0f),
                    .emission = glm::vec4(0.55f, 1.15f, 1.45f, 1.0f)
                });
        }

        world.system<Lu::Component::Transform, OrbitOrb>("GrassDemo::OrbitTrampler")
            .kind(flecs::OnUpdate)
            .each([](flecs::iter& it, size_t i, Lu::Component::Transform& tr, OrbitOrb& orb) {
                orb.angle += it.delta_time() * orb.speed;
                const float x = std::cos(orb.angle) * orb.radius;
                const float z = std::sin(orb.angle) * orb.radius;
                const float y = terrainHeight(x, z) + 0.52f;
                tr.position = glm::vec3(x, y, z);
                it.entity(i).modified<Lu::Component::Transform>();
            });
    }
};

int main() {
    Lu::App("LuEngine Phase 8 - Adventurer + HeightField + 100k Grass + Volumetric Fire", false, 1600, 1000)
        .registerSkeletonPipe(Lu::GraphicsPipelineConfig{
            .name = "SkeletonPipe::Simple",
            .capacity = 4096,
            .vertexShader = "shader/skeleton_basic.vert.spv",
            .fragmentShader = "shader/skeleton_pbr.frag.spv"
        })
        .loadSkeletonModel(kModel, kModelFile, "Skeleton::", "SkeletonPipe::Simple", 30.0f)
        .importModule<GrassDemoModule>()
        .run();
}
