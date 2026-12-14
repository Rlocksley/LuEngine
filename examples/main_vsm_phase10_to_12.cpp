// LuEngine Virtual Shadow Mapping — Example #3 (Phases 10-12 Complete AAA Showcase)
//
// Demonstrates ALL 12 Phases of VirtualShadowStrategy.md:
//   - Phases 1-6:  Dual Static/Dynamic 128x128 Physical Page Pool, Tile-Aware Marking, LRU Caching, HZB Culling
//   - Phase 7:     6-Level Toroidal Directional Clipmaps (12m -> 384m)
//   - Phase 8:     SpotLight + 6-Face Virtual Cubemap PointLights (stationary & orbiting)
//   - Phase 9:     Animated SkeletonPackage characters (Adventurer.gltf) casting & receiving live shadows
//   - Phase 10:    MultiMeshPackage instanced static boulders (Full256) + swaying GrassField (Foliage48) casting & receiving shadows
//   - Phase 11:    Contact-hardening SMRT / PCSS soft shadows + WBOIT transparent glass crystals receiving shadows
//   - Phase 12:    Interactive VSM Debug Overlays (Keys 1-5), Filter Mode Toggle (Key F), & Zero-Stall GPU Telemetry
//
// Controls:
//   WASD + Mouse : Fly camera
//   1            : Debug Overlay OFF (normal PBR)
//   2            : Clipmap Level Heatmap
//   3            : Cache Status (Green = Static Cache Hit, Yellow = Dirty Static, Red = Dynamic/Skeleton/Foliage)
//   4            : 128x128 Virtual Page Grid Borders
//   5            : Physical Atlas Inspector (Static + Dynamic PIP)
//   F            : Cycle Shadow Filter (SMRT Contact-Hardening -> 16-tap PCF -> 1-tap Hard)

#include "App.hpp"
#include "Shape.hpp"
#include "FlyingCamera.hpp"
#include "GrassModule.hpp"
#include "VirtualShadowPackage.hpp"
#include "component/AnimationStateMachine.hpp"
#include "component/InputState.hpp"
#include "component/Transform.hpp"
#include "component/TransformGpu.hpp"
#include "component/Static.hpp"
#include "component/Mesh.hpp"
#include "component/MultiMesh.hpp"
#include "component/Material.hpp"
#include "component/Light.hpp"
#include "component/Skeleton.hpp"

#include <cmath>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

namespace VsmFullShowcase {

constexpr const char* kModel = "AdventurerFull";
constexpr const char* kModelFile = "asset\\adventurer\\Adventurer.gltf";

struct PatrolCharacter {
    glm::vec3 center{0.0f};
    float radius{8.5f};
    float angularSpeed{0.35f};
    float phase{0.0f};
};

struct OrbitingPointLight {
    glm::vec3 center{0.0f};
    float radius{10.0f};
    float height{3.4f};
    float speed{0.48f};
};

struct VsmFullShowcaseModule {
    explicit VsmFullShowcaseModule(flecs::world& world) {
        world.import<Lu::Module::FlyingCamera>();
        world.import<Lu::Module::Grass>();

        printf("\n=== LuEngine VSM Complete Showcase (Phases 1-12) ===\n");
        printf("  WASD + Mouse : Fly Camera\n");
        printf("  1-5          : VSM Debug Overlay (1=Off, 2=Clipmaps, 3=Cache, 4=PageGrid, 5=AtlasPIP)\n");
        printf("  F            : Cycle Filter Mode (SMRT Contact-Hardening -> 16-tap PCF -> 1-tap)\n\n");

        world.entity("Flying Camera")
            .set(Lu::Component::FlyingCamera{
                .position = glm::vec3(0.0f, 10.5f, 22.0f),
                .angle = Lu::Component::FlyingCamera::lookAt(
                    glm::vec3(0.0f, 10.5f, 22.0f),
                    glm::vec3(0.0f, 1.5f, 0.0f)),
                .speed = 18.0f,
                .rotationSpeed = 0.004f,
                .fov = glm::radians(60.0f),
                .nearClip = 0.1f,
                .farClip = 600.0f
            })
            .add<Lu::Component::Transform>();

        const auto cubeMesh = world.lookup("Mesh::Cube");
        const auto cylMesh = world.lookup("Mesh::Cylinder");
        const auto sphereMesh = world.lookup("Mesh::Sphere");
        const auto pbrPipe = world.lookup("MeshPipe::PBR");
        const auto oitPipe = world.lookup("MeshPipe::PBR_OIT");
        const auto mmBasicPipe = world.lookup("MultiMeshPipe::Basic");

        auto spawnStaticMesh = [&](const char* name, flecs::entity mesh, glm::vec3 pos, glm::vec3 scale,
                                   glm::vec4 albedo, float roughness = 0.72f, float metallic = 0.05f) {
            auto t = world.entity(name)
                .add<Lu::Component::Static>()
                .set<Lu::Component::Transform>({pos, 0.0f, glm::vec3(0.0f, 1.0f, 0.0f), scale})
                .add<Lu::Component::TransformGpu>();

            world.entity()
                .set(flecs::Parent{t})
                .set(Lu::Component::Mesh{.mesh = mesh, .pipeline = pbrPipe, .castShadows = true})
                .set(Lu::Component::Material{
                    .albedo = albedo,
                    .ambient = glm::vec4(0.04f, 0.05f, 0.07f, 1.0f),
                    .roughness = roughness,
                    .metallic = metallic
                });
        };

        // 1. Large 260m x 260m Static Ground
        spawnStaticMesh("WorldGround", cubeMesh, glm::vec3(0.0f, -0.5f, 0.0f), glm::vec3(260.0f, 1.0f, 260.0f),
                        glm::vec4(0.46f, 0.50f, 0.44f, 1.0f), 0.90f, 0.0f);

        // 2. Central Colonnade Ring (8 Static Pillars + Archway)
        for (int i = 0; i < 8; ++i) {
            const float a = static_cast<float>(i) * (6.2831853f / 8.0f);
            const float r = 6.0f;
            spawnStaticMesh(("CenterPillar_" + std::to_string(i)).c_str(), cylMesh,
                            glm::vec3(std::cos(a) * r, 3.2f, std::sin(a) * r),
                            glm::vec3(0.95f, 6.4f, 0.95f),
                            glm::vec4(0.78f, 0.74f, 0.66f, 1.0f), 0.70f, 0.05f);
        }

        // Distant Static Towers at 38m, 80m, 120m (Clipmap Levels 2..5)
        const float towerDists[3] = {38.0f, 80.0f, 120.0f};
        for (int ring = 0; ring < 3; ++ring) {
            const float d = towerDists[ring];
            const float h = 11.0f + static_cast<float>(ring) * 8.0f;
            const float w = 2.6f + static_cast<float>(ring) * 1.2f;
            for (int k = 0; k < 6; ++k) {
                const float a = static_cast<float>(k) * (6.2831853f / 6.0f) + static_cast<float>(ring) * 0.4f;
                spawnStaticMesh(("DistantTower_" + std::to_string(ring) + "_" + std::to_string(k)).c_str(), cubeMesh,
                                glm::vec3(std::cos(a) * d, h * 0.5f, std::sin(a) * d),
                                glm::vec3(w, h, w),
                                glm::vec4(0.60f, 0.58f, 0.54f, 1.0f), 0.80f, 0.05f);
            }
        }

        // 3. Phase 11.4: WBOIT Transparent Glass Crystals receiving VSM shadows!
        for (int i = 0; i < 4; ++i) {
            const float a = static_cast<float>(i) * (6.2831853f / 4.0f) + 0.4f;
            auto glassT = world.entity(("GlassCrystal_" + std::to_string(i)).c_str())
                .add<Lu::Component::Static>()
                .set<Lu::Component::Transform>({
                    glm::vec3(std::cos(a) * 3.4f, 1.5f, std::sin(a) * 3.4f),
                    glm::radians(25.0f * static_cast<float>(i)),
                    glm::vec3(0.0f, 1.0f, 0.0f),
                    glm::vec3(0.85f, 3.0f, 0.85f)
                })
                .add<Lu::Component::TransformGpu>();

            world.entity()
                .set(flecs::Parent{glassT})
                .set(Lu::Component::Mesh{.mesh = cubeMesh, .pipeline = oitPipe, .castShadows = true})
                .set(Lu::Component::Material{
                    .albedo = glm::vec4(0.35f, 0.82f, 0.95f, 0.45f),
                    .ambient = glm::vec4(0.05f, 0.08f, 0.12f, 1.0f),
                    .roughness = 0.12f,
                    .metallic = 0.1f
                });
        }

        // 4. Phase 10: Static Instanced MultiMesh Boulders (Full256 -> Static VSM Pool!)
        {
            std::vector<Lu::Component::MultiMeshInstance> boulders;
            boulders.reserve(48);
            for (int i = 0; i < 48; ++i) {
                const float a = static_cast<float>(i) * 2.39996f;
                const float r = 13.5f + static_cast<float>(i % 7) * 2.8f;
                const float sc = 0.75f + 0.55f * static_cast<float>(i % 4);
                Lu::Component::MultiMeshInstance inst{};
                inst.transform = Lu::Component::Transform(
                    glm::vec3(std::cos(a) * r, sc * 0.35f, std::sin(a) * r),
                    a * 0.7f,
                    glm::normalize(glm::vec3(0.2f, 1.0f, 0.15f)),
                    glm::vec3(sc, sc * 0.75f, sc * 0.9f));
                inst.material.albedo = glm::vec4(0.42f + 0.04f * (i % 3), 0.41f, 0.38f, 1.0f);
                inst.material.ambient = glm::vec4(0.04f, 0.05f, 0.06f, 1.0f);
                inst.material.roughness = 0.88f;
                inst.material.metallic = 0.02f;
                boulders.push_back(inst);
            }

            auto boulderParent = world.entity("BoulderFieldParent")
                .add<Lu::Component::Static>()
                .set<Lu::Component::Transform>({})
                .add<Lu::Component::TransformGpu>();

            world.entity("BoulderMultiMesh")
                .set(flecs::Parent{boulderParent})
                .set(Lu::Component::MultiMesh(
                    sphereMesh,
                    mmBasicPipe,
                    std::move(boulders),
                    glm::vec4(0.0f, 1.0f, 0.0f, 36.0f),
                    Lu::Component::MultiMeshMode::Static,
                    Lu::Component::MultiMeshInstanceFormat::Full256));
        }

        // 5. Phase 10: Swaying GrassField (Foliage48 MultiMesh casting & receiving VSM shadows!)
        world.entity("VsmMeadow")
            .set(Lu::Component::Transform{})
            .add<Lu::Component::TransformGpu>()
            .set(Lu::Component::GrassField{
                .size = glm::vec2(32.0f, 32.0f),
                .chunkSize = 8.0f,
                .bladesPerChunk = 1800,
                .thinStartDist = 18.0f,
                .maxDrawDist = 60.0f,
                .minDensity = 0.25f,
                .minChunkBlades = 256,
                .bladeHeightMin = 0.45f,
                .bladeHeightMax = 0.95f,
                .windStrength = 0.55f,
                .windSpeed = 1.6f,
                .heightSampler = [](float, float) { return 0.0f; },
                .exclusionMask = [](float x, float z) { return (x * x + z * z) < (7.2f * 7.2f); },
                .seed = 2026
            });

        // 6. Phase 9: 6 Animated SkeletonPackage Adventurers patrolling & casting live shadows
        Lu::AnimationGraphBuilder("ShowcasePatrolGraph", kModel)
            .clip("Walk", "Walk")
            .clip("Run", "Run")
            .blend1D("Move", "speed", {{"Walk", 0.0f}, {"Run", 1.0f}})
            .start("Move")
            .build();

        const auto probe = Lu::Component::AnimationStateMachine::create("ShowcasePatrolGraph");
        const Lu::Core::ParamId speedParam = probe.findParam("speed");
        const auto skelPrefab = world.lookup((std::string("Skeleton::") + kModel).c_str());

        for (int i = 0; i < 6; ++i) {
            const float phase = static_cast<float>(i) * (6.2831853f / 6.0f);
            const bool runner = (i % 2 == 1);
            auto anim = Lu::Component::AnimationStateMachine::create("ShowcasePatrolGraph");
            anim.setParam(speedParam, runner ? 1.0f : 0.0f);

            world.entity(("Adventurer_" + std::to_string(i)).c_str())
                .is_a(skelPrefab)
                .set<Lu::Component::Transform>({glm::vec3(0.0f), 0.0f, glm::vec3(0.0f, 1.0f, 0.0f), glm::vec3(1.0f)})
                .set<Lu::Component::MeshTransform>(Lu::Component::MeshTransform(
                    glm::vec3(0.0f), 0.0f, glm::vec3(0.0f, 1.0f, 0.0f), glm::vec3(0.75f)))
                .set<Lu::Component::AnimationStateMachine>(std::move(anim))
                .set<PatrolCharacter>({
                    .center = glm::vec3(0.0f),
                    .radius = runner ? 11.5f : 8.5f,
                    .angularSpeed = runner ? 0.42f : 0.24f,
                    .phase = phase
                });
        }

        // 7. Directional Sun (6-level toroidal clipmap + SMRT contact-hardening penumbra)
        {
            const glm::vec3 sunDir = glm::normalize(glm::vec3(-0.55f, -0.68f, -0.48f));
            Lu::Component::Transform sunT{};
            sunT.position = glm::vec3(0.0f, 40.0f, 0.0f);
            sunT.rotation = glm::quatLookAtRH(sunDir, glm::vec3(0.0f, 1.0f, 0.0f));

            auto sunEntity = world.entity("SunTransform")
                .add<Lu::Component::Static>()
                .set<Lu::Component::Transform>(sunT)
                .add<Lu::Component::TransformGpu>();

            world.entity("SunLight")
                .set(flecs::Parent{sunEntity})
                .set(Lu::Component::Light{
                    .type = Lu::LightType::Directional,
                    .color = glm::vec3(1.0f, 0.95f, 0.86f),
                    .intensity = 1.85f,
                    .castShadows = true
                })
                .set(Lu::Component::ShadowSettings{
                    .sourceRadius = 0.05f,
                    .normalBias = 1.2f,
                    .depthBias = 0.0004f,
                    .maxShadowDistance = 380.0f,
                    .staticCacheEnabled = true
                });
        }

        // 8. Stationary Warm 360-degree PointLight (6-face Virtual Cubemap)
        {
            auto torchEntity = world.entity("CenterTorchTransform")
                .add<Lu::Component::Static>()
                .set<Lu::Component::Transform>({glm::vec3(0.0f, 2.5f, 0.0f), 0.0f, glm::vec3(0.0f, 1.0f, 0.0f), glm::vec3(0.35f)})
                .add<Lu::Component::TransformGpu>();

            world.entity("CenterTorchBulb")
                .set(flecs::Parent{torchEntity})
                .set(Lu::Component::Mesh{.mesh = sphereMesh, .pipeline = pbrPipe, .castShadows = false})
                .set(Lu::Component::Material{
                    .albedo = glm::vec4(1.0f, 0.7f, 0.3f, 1.0f),
                    .emission = glm::vec4(3.0f, 1.6f, 0.5f, 1.0f),
                    .roughness = 0.2f
                });

            world.entity("CenterTorchPointLight")
                .set(flecs::Parent{torchEntity})
                .set(Lu::Component::Light{
                    .type = Lu::LightType::Point,
                    .color = glm::vec3(1.0f, 0.58f, 0.22f),
                    .intensity = 22.0f,
                    .radius = 24.0f,
                    .castShadows = true
                })
                .set(Lu::Component::ShadowSettings{
                    .sourceRadius = 0.06f,
                    .normalBias = 1.1f,
                    .depthBias = 0.0005f,
                    .maxShadowDistance = 120.0f,
                    .staticCacheEnabled = true
                });
        }

        // 9. Orbiting Cyan 360-degree PointLight (dynamic light)
        {
            auto orbEntity = world.entity("OrbitingPointLightTransform")
                .set<Lu::Component::Transform>({glm::vec3(10.0f, 3.4f, 0.0f), 0.0f, glm::vec3(0.0f, 1.0f, 0.0f), glm::vec3(0.3f)})
                .add<Lu::Component::TransformGpu>()
                .set<OrbitingPointLight>({.center = glm::vec3(0.0f), .radius = 10.0f, .height = 3.4f, .speed = 0.48f});

            world.entity("OrbitingBulb")
                .set(flecs::Parent{orbEntity})
                .set(Lu::Component::Mesh{.mesh = sphereMesh, .pipeline = pbrPipe, .castShadows = false})
                .set(Lu::Component::Material{
                    .albedo = glm::vec4(0.3f, 0.85f, 1.0f, 1.0f),
                    .emission = glm::vec4(0.6f, 2.2f, 3.0f, 1.0f),
                    .roughness = 0.2f
                });

            world.entity("OrbitingCyanPointLight")
                .set(flecs::Parent{orbEntity})
                .set(Lu::Component::Light{
                    .type = Lu::LightType::Point,
                    .color = glm::vec3(0.28f, 0.78f, 1.0f),
                    .intensity = 16.0f,
                    .radius = 20.0f,
                    .castShadows = true
                })
                .set(Lu::Component::ShadowSettings{
                    .sourceRadius = 0.05f,
                    .normalBias = 1.1f,
                    .depthBias = 0.0005f,
                    .maxShadowDistance = 120.0f,
                    .staticCacheEnabled = false
                });
        }

        // 10. Arena SpotLight
        {
            const glm::vec3 spotPos(-14.0f, 10.0f, 12.0f);
            const glm::vec3 spotDir = glm::normalize(glm::vec3(0.0f, 1.0f, -4.0f) - spotPos);
            Lu::Component::Transform spotT{};
            spotT.position = spotPos;
            spotT.rotation = glm::quatLookAtRH(spotDir, glm::vec3(0.0f, 1.0f, 0.0f));

            auto spotEntity = world.entity("SpotTransform")
                .add<Lu::Component::Static>()
                .set<Lu::Component::Transform>(spotT)
                .add<Lu::Component::TransformGpu>();

            world.entity("ArenaSpotLight")
                .set(flecs::Parent{spotEntity})
                .set(Lu::Component::Light{
                    .type = Lu::LightType::Spot,
                    .color = glm::vec3(1.0f, 0.90f, 0.70f),
                    .intensity = 18.0f,
                    .radius = 40.0f,
                    .innerCutoff = glm::radians(18.0f),
                    .outerCutoff = glm::radians(32.0f),
                    .castShadows = true
                })
                .set(Lu::Component::ShadowSettings{
                    .sourceRadius = 0.06f,
                    .normalBias = 1.0f,
                    .depthBias = 0.0005f,
                    .maxShadowDistance = 140.0f,
                    .staticCacheEnabled = true
                });
        }

        // Animation systems
        world.system<Lu::Component::Transform, const PatrolCharacter>("PatrolCharacterSystem")
            .each([](flecs::iter& it, size_t, Lu::Component::Transform& t, const PatrolCharacter& p) {
                const float elapsed = it.world().get_info()->world_time_total;
                const float angle = p.phase + elapsed * p.angularSpeed;
                t.position = p.center + glm::vec3(std::cos(angle) * p.radius, 0.0f, std::sin(angle) * p.radius);
                const glm::vec3 tangent(-std::sin(angle), 0.0f, std::cos(angle));
                t.rotation = glm::quatLookAtRH(glm::normalize(tangent), glm::vec3(0.0f, 1.0f, 0.0f));
            });

        world.system<Lu::Component::Transform, const OrbitingPointLight>("OrbitingPointLightSystem")
            .each([](flecs::iter& it, size_t, Lu::Component::Transform& t, const OrbitingPointLight& o) {
                const float elapsed = it.world().get_info()->world_time_total;
                const float angle = elapsed * o.speed;
                t.position = o.center + glm::vec3(std::cos(angle) * o.radius, o.height, std::sin(angle) * o.radius);
            });

        // Phase 12: Interactive Debug Overlay (Keys 1-5), Filter Mode Toggle (Key F) & Live Telemetry Print
        auto lastTelemetryTime = std::make_shared<float>(0.0f);
        auto currentFilterMode = std::make_shared<int32_t>(2); // Start in SMRT/PCSS
        world.system<const Lu::Component::InputState>("VsmDebugControlSystem")
            .each([lastTelemetryTime, currentFilterMode](flecs::iter& it, size_t, const Lu::Component::InputState& input) {
                using Lu::KeyCode;
                if (input.wasKeyPressedThisFrame(KeyCode::key1)) {
                    Lu::Core::SetVsmDebugMode(Lu::Core::VsmDebugMode::Off);
                    printf("[VSM] Debug Overlay: OFF\n");
                } else if (input.wasKeyPressedThisFrame(KeyCode::key2)) {
                    Lu::Core::SetVsmDebugMode(Lu::Core::VsmDebugMode::ClipmapHeatmap);
                    printf("[VSM] Debug Overlay: Clipmap Heatmap\n");
                } else if (input.wasKeyPressedThisFrame(KeyCode::key3)) {
                    Lu::Core::SetVsmDebugMode(Lu::Core::VsmDebugMode::CacheStatus);
                    printf("[VSM] Debug Overlay: Cache Status (Green=StaticHit, Yellow=DirtyStatic, Red=Dynamic)\n");
                } else if (input.wasKeyPressedThisFrame(KeyCode::key4)) {
                    Lu::Core::SetVsmDebugMode(Lu::Core::VsmDebugMode::PageGrid);
                    printf("[VSM] Debug Overlay: Virtual Page Grid Borders\n");
                } else if (input.wasKeyPressedThisFrame(KeyCode::key5)) {
                    Lu::Core::SetVsmDebugMode(Lu::Core::VsmDebugMode::AtlasInspector);
                    printf("[VSM] Debug Overlay: Physical Atlas Inspector PIP\n");
                } else if (input.wasKeyPressedThisFrame(KeyCode::keyF)) {
                    *currentFilterMode = (*currentFilterMode + 2) % 3; // 2 (SMRT) -> 1 (PCF) -> 0 (1-tap) -> 2
                    Lu::Core::SetVsmFilterMode(*currentFilterMode);
                    const char* names[3] = {"1-Tap Hard", "16-Tap Rotated PCF", "SMRT / PCSS Contact-Hardening"};
                    printf("[VSM] Shadow Filter Mode: %s\n", names[*currentFilterMode]);
                }

                const float now = it.world().get_info()->world_time_total;
                if (now - *lastTelemetryTime >= 2.0f) {
                    *lastTelemetryTime = now;
                    const auto s = Lu::Core::GetLatestVsmStats();
                    const uint32_t staticUsed = (s.staticPagesCapacity >= s.staticPagesFree)
                        ? (s.staticPagesCapacity - s.staticPagesFree) : 0u;
                    printf("[VSM Stats] Maps=%u | Static=%u/%u (cleared=%u) | Dyn=%u/%u | Draws(static=%u, dyn=%u, skel=%u, mmS=%u, mmD=%u)\n",
                           s.activeVsmCount, staticUsed, s.staticPagesCapacity, s.staticPagesCleared,
                           s.dynamicPagesUsed, s.dynamicPagesCapacity,
                           s.staticDraws, s.dynamicDraws, s.skeletonDraws,
                           s.multiMeshStaticDraws, s.multiMeshDynamicDraws);
                }
            });
    }
};

} // namespace VsmFullShowcase

int main() {
    Lu::App("LuEngine Virtual Shadow Mapping — Phases 10-12 Complete AAA Showcase", false)
        .threads(4)
        .registerMeshPipe(Lu::GraphicsPipelineConfig{
            .name = "MeshPipe::PBR",
            .capacity = 100000,
            .vertexShader = "shader/mesh_basic.vert.spv",
            .fragmentShader = "shader/mesh_pbr.frag.spv"
        })
        .registerTransparentMeshPipe(Lu::TransparentGraphicsPipelineConfig{
            .name = "MeshPipe::PBR_OIT",
            .capacity = 16384,
            .vertexShader = "shader/mesh_basic.vert.spv",
            .fragmentShader = "shader/mesh_pbr_oit.frag.spv"
        })
        .registerSkeletonPipe(Lu::GraphicsPipelineConfig{
            .name = "SkeletonPipe::PBR",
            .capacity = 8192,
            .vertexShader = "shader/skeleton_basic.vert.spv",
            .fragmentShader = "shader/skeleton_pbr.frag.spv"
        })
        .registerMultiMeshPipe(Lu::GraphicsPipelineConfig{
            .name = "MultiMeshPipe::Basic",
            .capacity = 1024,
            .vertexShader = "shader/multi_mesh_basic.vert.spv",
            .fragmentShader = "shader/multi_mesh_basic.frag.spv"
        })
        .registerShape("Mesh::Cube", Lu::Shape::Cube{.halfSize = glm::vec3(0.5f)})
        .registerShape("Mesh::Sphere", Lu::Shape::Sphere{.radius = 0.5f, .latitudes = 18, .longitudes = 24})
        .registerShape("Mesh::Cylinder", Lu::Shape::Cylinder{.radius = 0.5f, .halfHeight = 0.5f, .segments = 24})
        .loadSkeletonModel(VsmFullShowcase::kModel, VsmFullShowcase::kModelFile, "Skeleton::", "SkeletonPipe::PBR", 30.0f)
        .importModule<VsmFullShowcase::VsmFullShowcaseModule>()
        .run();
}
