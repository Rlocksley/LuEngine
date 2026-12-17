#include "App.hpp"
#include "Shape.hpp"
#include "FlyingCamera.hpp"
#include "GrassModule.hpp"
#include "ShadowPackage.hpp"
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
#include <iostream>
#include <string>
#include <vector>

namespace Shadow2Sec5Demo {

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

struct ControlState {
    uint32_t debugMode{0u};
    bool shadowLodEnabled{true};
    bool paused{false};
    float animTime{0.0f};
};

struct FullSceneShadowModule {
    explicit FullSceneShadowModule(flecs::world& world) {
        world.import<Lu::Module::FlyingCamera>();
        world.import<Lu::Module::Grass>();

        world.entity("ShadowControl").set(ControlState{});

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
                .farClip = 550.0f
            })
            .add<Lu::Component::Transform>();

        const auto cubeMesh = world.lookup("Mesh::Cube");
        const auto cylMesh = world.lookup("Mesh::Cylinder");
        const auto sphereMesh = world.lookup("Mesh::Sphere");
        const auto pbrPipe = world.lookup("MeshPipe::PBR");
        const auto oitPipe = world.lookup("MeshPipe::PBR_OIT");
        const auto mmBasicPipe = world.lookup("MultiMeshPipe::Basic");

        auto spawnStaticMesh = [&](const std::string& name, flecs::entity mesh, glm::vec3 pos, glm::vec3 scale,
                                   glm::vec4 albedo, float roughness = 0.72f, float metallic = 0.05f) {
            auto t = world.entity(name.c_str())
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

        // 1. Static Ground & Colonnade Ring + Distant Towers (tests Shadow LODs across cascades)
        spawnStaticMesh("WorldGround", cubeMesh, glm::vec3(0.0f, -0.5f, 0.0f), glm::vec3(260.0f, 1.0f, 260.0f),
                        glm::vec4(0.46f, 0.50f, 0.44f, 1.0f), 0.90f, 0.0f);

        for (int i = 0; i < 8; ++i) {
            const float a = static_cast<float>(i) * (6.2831853f / 8.0f);
            spawnStaticMesh("CenterPillar_" + std::to_string(i), cylMesh,
                            glm::vec3(std::cos(a) * 6.0f, 3.2f, std::sin(a) * 6.0f),
                            glm::vec3(0.95f, 6.4f, 0.95f),
                            glm::vec4(0.78f, 0.74f, 0.66f, 1.0f), 0.70f, 0.05f);
        }

        const float towerDists[3] = {38.0f, 80.0f, 120.0f};
        for (int ring = 0; ring < 3; ++ring) {
            const float d = towerDists[ring];
            const float h = 11.0f + static_cast<float>(ring) * 8.0f;
            const float w = 2.6f + static_cast<float>(ring) * 1.2f;
            for (int k = 0; k < 6; ++k) {
                const float a = static_cast<float>(k) * (6.2831853f / 6.0f) + static_cast<float>(ring) * 0.4f;
                spawnStaticMesh("DistantTower_" + std::to_string(ring) + "_" + std::to_string(k), cubeMesh,
                                glm::vec3(std::cos(a) * d, h * 0.5f, std::sin(a) * d),
                                glm::vec3(w, h, w),
                                glm::vec4(0.60f, 0.58f, 0.54f, 1.0f), 0.80f, 0.05f);
            }
        }

        // 2. WBOIT Transparent Glass Crystals receiving shadows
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
                .set(Lu::Component::Mesh{.mesh = cubeMesh, .pipeline = oitPipe, .castShadows = false})
                .set(Lu::Component::Material{
                    .albedo = glm::vec4(0.35f, 0.82f, 0.95f, 0.45f),
                    .ambient = glm::vec4(0.05f, 0.08f, 0.12f, 1.0f),
                    .roughness = 0.12f,
                    .metallic = 0.1f
                });
        }

        // 3. Instanced MultiMesh Boulders (Full256 casting & receiving shadows)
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

        // 4. Swaying GrassField (Foliage48 MultiMesh using shadow_multimesh_foliage_compact.vert!)
        world.entity("ShadowMeadow")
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

        // 5. Six Animated SkeletonPackage Adventurers patrolling & casting live skinned shadows
        Lu::AnimationGraphBuilder("Sec5PatrolGraph", kModel)
            .clip("Walk", "Walk")
            .clip("Run", "Run")
            .blend1D("Move", "speed", {{"Walk", 0.0f}, {"Run", 1.0f}})
            .start("Move")
            .build();

        const auto probe = Lu::Component::AnimationStateMachine::create("Sec5PatrolGraph");
        const Lu::Core::ParamId speedParam = probe.findParam("speed");
        const auto skelPrefab = world.lookup((std::string("Skeleton::") + kModel).c_str());

        for (int i = 0; i < 6; ++i) {
            const float phase = static_cast<float>(i) * (6.2831853f / 6.0f);
            const bool runner = (i % 2 == 1);
            auto anim = Lu::Component::AnimationStateMachine::create("Sec5PatrolGraph");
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

        // 6. Directional Sun + Warm SpotLight + Orbiting PointLight (all sharing 1 unified 2D shadow atlas!)
        {
            const glm::vec3 sunDir = glm::normalize(glm::vec3(-0.55f, -0.68f, -0.48f));
            Lu::Component::Transform sunT{};
            sunT.position = glm::vec3(0.0f, 40.0f, 0.0f);
            sunT.rotation = glm::quatLookAtRH(sunDir, glm::vec3(0.0f, 1.0f, 0.0f));
            auto sunEnt = world.entity("SunTransform")
                .add<Lu::Component::Static>()
                .set<Lu::Component::Transform>(sunT)
                .add<Lu::Component::TransformGpu>();

            world.entity("SunLight")
                .set(flecs::Parent{sunEnt})
                .set(Lu::Component::Light{
                    .type = Lu::LightType::Directional,
                    .color = glm::vec3(1.0f, 0.95f, 0.86f),
                    .intensity = 2.4f,
                    .castShadows = true
                })
                .set(Lu::Component::ShadowSettings{
                    .sourceRadius = 0.04f,
                    .normalBias = 1.0f,
                    .depthBias = 0.0004f,
                    .maxShadowDistance = 240.0f,
                    .staticCacheEnabled = true
                });
        }

        {
            const glm::vec3 spotPos(14.0f, 11.0f, 10.0f);
            const glm::vec3 spotDir = glm::normalize(glm::vec3(0.0f, 1.0f, 0.0f) - spotPos);
            Lu::Component::Transform spotT{};
            spotT.position = spotPos;
            spotT.rotation = glm::quatLookAtRH(spotDir, glm::vec3(0.0f, 1.0f, 0.0f));
            auto spotEnt = world.entity("SpotTransform")
                .add<Lu::Component::Static>()
                .set<Lu::Component::Transform>(spotT)
                .add<Lu::Component::TransformGpu>();

            world.entity("WarmSpotLight")
                .set(flecs::Parent{spotEnt})
                .set(Lu::Component::Light{
                    .type = Lu::LightType::Spot,
                    .color = glm::vec3(1.0f, 0.62f, 0.25f),
                    .intensity = 30.0f,
                    .radius = 42.0f,
                    .innerCutoff = glm::radians(18.0f),
                    .outerCutoff = glm::radians(34.0f),
                    .castShadows = true
                })
                .set(Lu::Component::ShadowSettings{
                    .sourceRadius = 0.05f,
                    .normalBias = 1.0f,
                    .depthBias = 0.0004f,
                    .maxShadowDistance = 140.0f
                });
        }

        {
            auto ptEnt = world.entity("OrbitPointTransform")
                .set<Lu::Component::Transform>({glm::vec3(10.0f, 3.4f, 0.0f), 0.0f, glm::vec3(0.0f, 1.0f, 0.0f), glm::vec3(0.3f)})
                .add<Lu::Component::TransformGpu>()
                .set<OrbitingPointLight>({});

            world.entity()
                .set(flecs::Parent{ptEnt})
                .set(Lu::Component::Mesh{.mesh = sphereMesh, .pipeline = pbrPipe, .castShadows = false})
                .set(Lu::Component::Material{
                    .albedo = glm::vec4(0.35f, 0.78f, 1.0f, 1.0f),
                    .emission = glm::vec4(0.7f, 1.8f, 3.0f, 1.0f),
                    .roughness = 0.1f,
                    .metallic = 0.0f
                });

            world.entity("OrbitPointLight")
                .set(flecs::Parent{ptEnt})
                .set(Lu::Component::Light{
                    .type = Lu::LightType::Point,
                    .color = glm::vec3(0.35f, 0.78f, 1.0f),
                    .intensity = 22.0f,
                    .radius = 24.0f,
                    .castShadows = true
                })
                .set(Lu::Component::ShadowSettings{
                    .sourceRadius = 0.04f,
                    .normalBias = 1.0f,
                    .depthBias = 0.0004f,
                    .maxShadowDistance = 120.0f
                });
        }

        // Animation & Control Systems
        world.system<ControlState>("Sec5ClockSystem")
            .each([](flecs::iter& it, size_t, ControlState& ctrl) {
                if (!ctrl.paused) ctrl.animTime += it.delta_time();
            });

        world.system<Lu::Component::Transform, const PatrolCharacter>("PatrolCharacterSystem")
            .each([](flecs::iter& it, size_t, Lu::Component::Transform& t, const PatrolCharacter& p) {
                const auto ctrlEnt = it.world().lookup("ShadowControl");
                const float tm = ctrlEnt.is_valid() ? ctrlEnt.get<ControlState>().animTime : 0.0f;
                const float a = p.phase + tm * p.angularSpeed;
                const glm::vec3 pos = p.center + glm::vec3(std::cos(a) * p.radius, 0.0f, std::sin(a) * p.radius);
                const glm::vec3 tangent(-std::sin(a), 0.0f, std::cos(a));
                t.position = pos;
                t.rotation = glm::quatLookAtRH(-glm::normalize(tangent), glm::vec3(0.0f, 1.0f, 0.0f));
            });

        world.system<Lu::Component::Transform, const OrbitingPointLight>("OrbitPointLightSystem")
            .each([](flecs::iter& it, size_t, Lu::Component::Transform& t, const OrbitingPointLight& o) {
                const auto ctrlEnt = it.world().lookup("ShadowControl");
                const float tm = ctrlEnt.is_valid() ? ctrlEnt.get<ControlState>().animTime : 0.0f;
                const float a = tm * o.speed;
                t.position = o.center + glm::vec3(std::cos(a) * o.radius, o.height + std::sin(a * 2.0f) * 0.6f, std::sin(a) * o.radius);
            });

        world.system<ControlState, const Lu::Component::InputState>("Shadow2Sec5HotkeySystem")
            .each([](flecs::iter&, size_t, ControlState& ctrl, const Lu::Component::InputState& input) {
                if (input.wasKeyPressedThisFrame(Lu::KeyCode::keyL)) {
                    ctrl.shadowLodEnabled = !ctrl.shadowLodEnabled;
                    Lu::Core::SetShadowLodEnabled(ctrl.shadowLodEnabled);
                    std::cout << "[Shadow2 Sec5] Shadow LODs: " << (ctrl.shadowLodEnabled ? "ON" : "OFF (LOD0 forced)") << "\n";
                }
                if (input.wasKeyPressedThisFrame(Lu::KeyCode::keyP)) {
                    ctrl.paused = !ctrl.paused;
                    std::cout << "[Shadow2 Sec5] Animations: " << (ctrl.paused ? "PAUSED" : "RUNNING") << "\n";
                }
                if (input.wasKeyPressedThisFrame(Lu::KeyCode::key1)) {
                    Lu::Core::SetShadowPcfTapOverride(4u);
                    std::cout << "[Shadow2 Sec5] Vogel PCF: 4 taps\n";
                }
                if (input.wasKeyPressedThisFrame(Lu::KeyCode::key2)) {
                    Lu::Core::SetShadowPcfTapOverride(8u);
                    std::cout << "[Shadow2 Sec5] Vogel PCF: 8 taps\n";
                }
                if (input.wasKeyPressedThisFrame(Lu::KeyCode::key3)) {
                    Lu::Core::SetShadowPcfTapOverride(16u);
                    std::cout << "[Shadow2 Sec5] Vogel PCF: 16 taps\n";
                }
                if (input.wasKeyPressedThisFrame(Lu::KeyCode::keyD)) {
                    ctrl.debugMode = (ctrl.debugMode + 1u) % 3u;
                    Lu::Core::SetShadowDebugMode(ctrl.debugMode);
                    const char* names[3] = {"Off", "Atlas PiP", "Cascade Tint"};
                    std::cout << "[Shadow2 Sec5] Debug Mode: " << names[ctrl.debugMode] << "\n";
                }
            });

        std::cout << "\n=== LuEngine ShadowStrategy2 — Section 5 (Full Geometry & Transparency) ===\n"
                  << "  WASD + Mouse : Fly camera\n"
                  << "  [L]          : Toggle Shadow LODs (ON / OFF)\n"
                  << "  [P]          : Pause / resume character & light animations\n"
                  << "  [1] [2] [3]  : Switch 4 / 8 / 16-tap Vogel-disk PCF\n"
                  << "  [D]          : Cycle Debug Overlay (Off -> Atlas PiP -> Cascade Tint)\n\n";
    }
};

} // namespace Shadow2Sec5Demo

int main() {
    Lu::App("LuEngine ShadowStrategy2 — Section 5: Full Scene (Skeleton + MultiMesh + Grass + OIT)", false)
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
        .loadSkeletonModel(Shadow2Sec5Demo::kModel, Shadow2Sec5Demo::kModelFile, "Skeleton::", "SkeletonPipe::PBR", 30.0f)
        .importModule<Shadow2Sec5Demo::FullSceneShadowModule>()
        .run();
}
