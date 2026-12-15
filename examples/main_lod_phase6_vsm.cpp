#include "App.hpp"
#include "Shape.hpp"
#include "LodBuilder.hpp"
#include "ResourceHelpers.hpp"
#include "VirtualShadowPackage.hpp"
#include "FlyingCamera.hpp"
#include "component/AnimationStateMachine.hpp"
#include "component/Transform.hpp"
#include "component/TransformGpu.hpp"
#include "component/Static.hpp"
#include "component/Mesh.hpp"
#include "component/MultiMesh.hpp"
#include "component/Material.hpp"
#include "component/Light.hpp"
#include "component/Skeleton.hpp"
#include "component/InputState.hpp"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <string>
#include <vector>

namespace LodVsmDemo {

constexpr const char* kModel = "Adventurer";
constexpr const char* kModelFile = "asset\\adventurer\\Adventurer.gltf";

struct SculptedSpireMesh {
    std::vector<Lu::Vertex::Mesh> vertices;
    std::vector<uint32_t> indices;

    static SculptedSpireMesh create(uint32_t rings = 64, uint32_t segs = 64, float radius = 1.4f, float height = 6.5f) {
        SculptedSpireMesh mesh{};
        mesh.vertices.reserve(static_cast<size_t>(rings + 1) * (segs + 1));
        mesh.indices.reserve(static_cast<size_t>(rings) * segs * 6);

        constexpr float kTwoPi = 6.28318530718f;
        for (uint32_t y = 0; y <= rings; ++y) {
            const float v = static_cast<float>(y) / static_cast<float>(rings);
            const float taper = 1.0f - 0.65f * v;
            const float py = v * height;

            for (uint32_t x = 0; x <= segs; ++x) {
                const float u = static_cast<float>(x) / static_cast<float>(segs);
                const float phi = u * kTwoPi;
                const float flutes = 1.0f + 0.16f * std::sin(phi * 8.0f + v * 6.0f) + 0.08f * std::cos(v * 18.0f);
                const float r = radius * taper * flutes;

                glm::vec3 pos(r * std::cos(phi), py, r * std::sin(phi));
                glm::vec3 nrm = glm::normalize(glm::vec3(std::cos(phi), 0.25f, std::sin(phi)));

                Lu::Vertex::Mesh vert{};
                vert.position = pos;
                vert.normal = nrm;
                vert.color = glm::vec4(1.0f);
                vert.texCoord = glm::vec2(u * 3.0f, v * 4.0f);
                mesh.vertices.push_back(vert);
            }
        }

        const uint32_t stride = segs + 1;
        for (uint32_t y = 0; y < rings; ++y) {
            for (uint32_t x = 0; x < segs; ++x) {
                const uint32_t a = y * stride + x;
                const uint32_t b = (y + 1) * stride + x;
                const uint32_t c = (y + 1) * stride + (x + 1);
                const uint32_t d = y * stride + (x + 1);

                mesh.indices.push_back(a);
                mesh.indices.push_back(c);
                mesh.indices.push_back(b);

                mesh.indices.push_back(a);
                mesh.indices.push_back(d);
                mesh.indices.push_back(c);
            }
        }
        return mesh;
    }
};

struct VsmLodControlState {
    Lu::Core::LodConfig config{Lu::Core::LodConfig::FromPreset(Lu::Core::LodQualityPreset::High)};
    float savedShadowThresh{2.0f};
    uint32_t vsmDebugIdx{0};
};

struct LodPhase6VsmModule {
    explicit LodPhase6VsmModule(flecs::world& world) {
        world.import<Lu::Module::FlyingCamera>();

        VsmLodControlState initState{};
        initState.config.debugColorizeLods = false; // Pure PBR + crisp VSM shadows by default
        initState.config.pixelErrorThreshold = 1.5f;
        initState.config.shadowTexelErrorThreshold = 2.0f;
        world.set<VsmLodControlState>(initState);
        Lu::Assets::updateLodConfig(world, initState.config);

        const SculptedSpireMesh spireData = SculptedSpireMesh::create(64, 64);
        const auto spireMesh = Lu::Assets::registerMeshGeometry(
            world, "Mesh::SculptedSpire", spireData.vertices, spireData.indices);

        std::cout << "\n=== LuEngine Tier 1 LOD (Phase 6: VSM Independent Shadow LODs) Visual Demo ===\n"
                  << "Combines static Meshes, animated Skeletons, and chunked MultiMeshes casting into\n"
                  << "6 Directional VSM Clipmaps + 2 Local SpotLights.\n"
                  << "Controls (WASD + Mouse to fly):\n"
                  << "  [1] Toggle All LODs On/Off (maxLods 4 vs 1)\n"
                  << "  [2] Toggle VSM Shadow LODs ONLY (shadowTexelErrorThreshold 2.0 vs 0.0 [LOD0 shadows])\n"
                  << "  [3] Cycle VSM Debug Overlay (Off -> CacheStatus -> ClipmapHeatmap -> PageGrid)\n"
                  << "  [4] Toggle Camera LOD Debug Colors (Green=0, Yellow=1, Orange=2, Red=3)\n"
                  << "  [5]/[6] Decrease / Increase shadowTexelErrorThreshold\n\n";

        world.entity("Flying Camera")
            .set(Lu::Component::FlyingCamera{
                .position = glm::vec3(0.0f, 14.0f, 26.0f),
                .angle = Lu::Component::FlyingCamera::lookAt(
                    glm::vec3(0.0f, 14.0f, 26.0f),
                    glm::vec3(0.0f, 2.0f, -65.0f)),
                .speed = 28.0f,
                .rotationSpeed = 0.004f,
                .fov = glm::radians(60.0f),
                .nearClip = 0.1f,
                .farClip = 550.0f
            })
            .add<Lu::Component::Transform>();

        const auto cubeMesh = world.lookup("Mesh::Cube");
        const auto pbrPipe = world.lookup("MeshPipe::PBR");
        const auto multiMeshPipe = world.lookup("MultiMeshPipe::Basic");

        // Large static ground receiving all shadows across clipmap levels 0..5
        {
            auto ground = world.entity("VsmArenaGround")
                .add<Lu::Component::Static>()
                .set<Lu::Component::Transform>({
                    glm::vec3(0.0f, -0.5f, -90.0f),
                    0.0f,
                    glm::vec3(0.0f, 1.0f, 0.0f),
                    glm::vec3(300.0f, 1.0f, 300.0f)
                })
                .add<Lu::Component::TransformGpu>();

            world.entity()
                .set(flecs::Parent{ground})
                .set(Lu::Component::Mesh{.mesh = cubeMesh, .pipeline = pbrPipe, .castShadows = true})
                .set(Lu::Component::Material{
                    .albedo = glm::vec4(0.56f, 0.58f, 0.60f, 1.0f),
                    .ambient = glm::vec4(0.06f, 0.07f, 0.09f, 1.0f),
                    .roughness = 0.85f,
                    .metallic = 0.0f
                });
        }

        // 1. Static MeshPackage spires spanning 0m -> 180m (cached in VSM static pages)
        for (int row = 0; row < 10; ++row) {
            const float z = -static_cast<float>(row) * 18.0f;
            for (int side = -1; side <= 1; side += 2) {
                const float x = static_cast<float>(side) * 14.0f;
                auto spire = world.entity(("StaticSpire_" + std::to_string(row) + "_" + std::to_string(side)).c_str())
                    .add<Lu::Component::Static>()
                    .set<Lu::Component::Transform>({
                        glm::vec3(x, 0.0f, z),
                        0.0f,
                        glm::vec3(0.0f, 1.0f, 0.0f),
                        glm::vec3(1.0f)
                    })
                    .add<Lu::Component::TransformGpu>();

                world.entity()
                    .set(flecs::Parent{spire})
                    .set(Lu::Component::Mesh{.mesh = spireMesh, .pipeline = pbrPipe, .castShadows = true})
                    .set(Lu::Component::Material{
                        .albedo = glm::vec4(0.76f, 0.70f, 0.60f, 1.0f),
                        .ambient = glm::vec4(0.06f, 0.07f, 0.09f, 1.0f),
                        .roughness = 0.65f,
                        .metallic = 0.1f
                    });
            }
        }

        // 2. Animated SkeletonPackage characters down the center boulevard (dynamic VSM overlay)
        Lu::AnimationGraphBuilder("VsmCrowdGraph", kModel)
            .clip("Walk", "Walk")
            .clip("Run", "Run")
            .blend1D("Move", "speed", {{"Walk", 0.0f}, {"Run", 1.0f}})
            .start("Move")
            .build();

        const auto probe = Lu::Component::AnimationStateMachine::create("VsmCrowdGraph");
        const Lu::Core::ParamId speedParam = probe.findParam("speed");
        const auto skelPrefab = world.lookup((std::string("Skeleton::") + kModel).c_str());

        for (int row = 0; row < 10; ++row) {
            const float z = -static_cast<float>(row) * 12.0f;
            for (int col = -1; col <= 1; ++col) {
                const float x = static_cast<float>(col) * 4.0f;
                auto anim = Lu::Component::AnimationStateMachine::create("VsmCrowdGraph");
                anim.setParam(speedParam, ((row + col) & 1) ? 1.0f : 0.0f);

                world.entity(("Adventurer_" + std::to_string(row) + "_" + std::to_string(col)).c_str())
                    .is_a(skelPrefab)
                    .set<Lu::Component::Transform>({glm::vec3(x, 0.0f, z), 0.0f, glm::vec3(0.0f, 1.0f, 0.0f), glm::vec3(1.0f)})
                    .set<Lu::Component::MeshTransform>(Lu::Component::MeshTransform(
                        glm::vec3(0.0f), 0.0f, glm::vec3(0.0f, 1.0f, 0.0f), glm::vec3(0.9f)))
                    .set<Lu::Component::AnimationStateMachine>(std::move(anim));
            }
        }

        // 3. Static MultiMeshPackage chunks flanking the boulevard (casting into VSM static pages)
        for (int cz = 0; cz < 8; ++cz) {
            for (int side = -1; side <= 1; side += 2) {
                const float chunkX = static_cast<float>(side) * 34.0f;
                const float chunkZ = -static_cast<float>(cz) * 22.0f;

                std::vector<Lu::Component::MultiMeshInstance> instances;
                instances.reserve(9);
                for (int iz = -1; iz <= 1; ++iz) {
                    for (int ix = -1; ix <= 1; ++ix) {
                        Lu::Component::MultiMeshInstance inst{};
                        inst.transform = Lu::Component::Transform(
                            glm::vec3(static_cast<float>(ix) * 6.0f, 0.0f, static_cast<float>(iz) * 6.0f),
                            static_cast<float>(ix + iz) * 0.5f,
                            glm::vec3(0.0f, 1.0f, 0.0f),
                            glm::vec3(0.7f, 0.85f, 0.7f));
                        inst.material = Lu::Component::Material{
                            .albedo = glm::vec4(0.42f, 0.58f, 0.45f, 1.0f),
                            .ambient = glm::vec4(0.07f, 0.08f, 0.09f, 1.0f),
                            .roughness = 0.72f,
                            .metallic = 0.05f
                        };
                        instances.push_back(inst);
                    }
                }

                auto parent = world.entity(("SpireChunk_" + std::to_string(cz) + "_" + std::to_string(side)).c_str())
                    .add<Lu::Component::Static>()
                    .set<Lu::Component::Transform>({glm::vec3(chunkX, 0.0f, chunkZ), 0.0f, glm::vec3(0.0f, 1.0f, 0.0f), glm::vec3(1.0f)})
                    .add<Lu::Component::TransformGpu>();

                Lu::Component::MultiMesh mm(
                    spireMesh, multiMeshPipe, std::move(instances),
                    glm::vec4(0.0f, 3.0f, 0.0f, 14.0f),
                    Lu::Component::MultiMeshMode::Static,
                    Lu::Component::MultiMeshInstanceFormat::Full256);
                mm.castShadows = true;

                world.entity().set(flecs::Parent{parent}).set<Lu::Component::MultiMesh>(std::move(mm));
            }
        }

        // 4. Directional Sun Light (6 toroidal VSM clipmap levels)
        {
            const glm::vec3 sunDir = glm::normalize(glm::vec3(-0.55f, -0.68f, -0.45f));
            Lu::Component::Transform sunT{};
            sunT.position = glm::vec3(0.0f, 50.0f, 0.0f);
            sunT.rotation = glm::quatLookAtRH(sunDir, glm::vec3(0.0f, 1.0f, 0.0f));

            auto sunEntity = world.entity("SunTransform")
                .add<Lu::Component::Static>()
                .set<Lu::Component::Transform>(sunT)
                .add<Lu::Component::TransformGpu>();

            world.entity("SunLight")
                .set(flecs::Parent{sunEntity})
                .set(Lu::Component::Light{
                    .type = Lu::LightType::Directional,
                    .color = glm::vec3(1.0f, 0.96f, 0.88f),
                    .intensity = 2.6f,
                    .castShadows = true
                })
                .set(Lu::Component::ShadowSettings{
                    .sourceRadius = 0.03f,
                    .normalBias = 1.2f,
                    .depthBias = 0.0004f,
                    .staticCacheEnabled = true
                });
        }

        // 5. Two Shadow-Casting SpotLights illuminating the boulevard
        for (int s = 0; s < 2; ++s) {
            const glm::vec3 spotPos(s == 0 ? 18.0f : -18.0f, 14.0f, s == 0 ? -10.0f : -55.0f);
            const glm::vec3 spotTarget(0.0f, 1.0f, s == 0 ? -25.0f : -75.0f);
            Lu::Component::Transform spotT{};
            spotT.position = spotPos;
            spotT.rotation = glm::quatLookAtRH(glm::normalize(spotTarget - spotPos), glm::vec3(0.0f, 1.0f, 0.0f));

            auto spotEnt = world.entity(("SpotTransform_" + std::to_string(s)).c_str())
                .add<Lu::Component::Static>()
                .set<Lu::Component::Transform>(spotT)
                .add<Lu::Component::TransformGpu>();

            world.entity(("SpotLight_" + std::to_string(s)).c_str())
                .set(flecs::Parent{spotEnt})
                .set(Lu::Component::Light{
                    .type = Lu::LightType::Spot,
                    .color = s == 0 ? glm::vec3(1.0f, 0.68f, 0.32f) : glm::vec3(0.38f, 0.72f, 1.0f),
                    .intensity = 30.0f,
                    .radius = 65.0f,
                    .innerCutoff = glm::radians(22.0f),
                    .outerCutoff = glm::radians(38.0f),
                    .castShadows = true
                })
                .set(Lu::Component::ShadowSettings{
                    .sourceRadius = 0.05f,
                    .normalBias = 1.0f,
                    .depthBias = 0.0005f,
                    .staticCacheEnabled = true
                });
        }

        // Hotkey controller
        world.system<VsmLodControlState, const Lu::Component::InputState>("VsmLodHotkeySystem")
            .each([](flecs::iter& it, size_t, VsmLodControlState& state, const Lu::Component::InputState& input) {
                bool changed = false;
                auto& cfg = state.config;

                if (input.wasKeyPressedThisFrame(Lu::KeyCode::key1)) {
                    cfg.maxLods = (cfg.maxLods > 1u) ? 1u : Lu::Core::MAX_LOD_LEVELS;
                    changed = true;
                }
                if (input.wasKeyPressedThisFrame(Lu::KeyCode::key2)) {
                    if (cfg.shadowTexelErrorThreshold > 0.0f) {
                        state.savedShadowThresh = cfg.shadowTexelErrorThreshold;
                        cfg.shadowTexelErrorThreshold = 0.0f;
                    } else {
                        cfg.shadowTexelErrorThreshold = state.savedShadowThresh;
                    }
                    changed = true;
                }
                if (input.wasKeyPressedThisFrame(Lu::KeyCode::key3)) {
                    state.vsmDebugIdx = (state.vsmDebugIdx + 1u) % 4u;
                    const Lu::Core::VsmDebugMode modes[4] = {
                        Lu::Core::VsmDebugMode::Off,
                        Lu::Core::VsmDebugMode::CacheStatus,
                        Lu::Core::VsmDebugMode::ClipmapHeatmap,
                        Lu::Core::VsmDebugMode::PageGrid
                    };
                    Lu::Core::SetVsmDebugMode(modes[state.vsmDebugIdx]);
                    std::cout << "[VSM] Debug overlay mode = " << state.vsmDebugIdx << "\n";
                }
                if (input.wasKeyPressedThisFrame(Lu::KeyCode::key4)) {
                    cfg.debugColorizeLods = !cfg.debugColorizeLods;
                    changed = true;
                }
                if (input.wasKeyPressedThisFrame(Lu::KeyCode::key5)) {
                    cfg.shadowTexelErrorThreshold = std::max(0.25f, cfg.shadowTexelErrorThreshold * 0.75f);
                    changed = true;
                }
                if (input.wasKeyPressedThisFrame(Lu::KeyCode::key6)) {
                    cfg.shadowTexelErrorThreshold = std::min(10.0f, std::max(0.5f, cfg.shadowTexelErrorThreshold) * 1.333f);
                    changed = true;
                }

                if (changed) {
                    auto w = it.world();
                    Lu::Assets::updateLodConfig(w, cfg);
                    std::cout << "[VSM-LOD] maxLods=" << cfg.maxLods
                              << " shadowTexelErr=" << cfg.shadowTexelErrorThreshold
                              << " camDebugColor=" << (cfg.debugColorizeLods ? "ON" : "OFF") << "\n";
                }
            });
    }
};

} // namespace LodVsmDemo

int main() {
    Lu::App("LuEngine Tier 1 LOD — Phase 6 (VSM Independent Shadow LODs Visual Demo)", false)
        .threads(4)
        .registerMeshPipe(Lu::GraphicsPipelineConfig{
            .name = "MeshPipe::PBR",
            .capacity = 100000,
            .vertexShader = "shader/mesh_basic.vert.spv",
            .fragmentShader = "shader/mesh_pbr.frag.spv"
        })
        .registerSkeletonPipe(Lu::GraphicsPipelineConfig{
            .name = "SkeletonPipe::PBR",
            .capacity = 8192,
            .vertexShader = "shader/skeleton_basic.vert.spv",
            .fragmentShader = "shader/skeleton_pbr.frag.spv"
        })
        .registerMultiMeshPipe(Lu::GraphicsPipelineConfig{
            .name = "MultiMeshPipe::Basic",
            .vertexShader = "shader/multi_mesh_basic.vert.spv",
            .fragmentShader = "shader/multi_mesh_basic.frag.spv"
        })
        .registerShape("Mesh::Cube", Lu::Shape::Cube{.halfSize = glm::vec3(0.5f)})
        .loadSkeletonModel(
            LodVsmDemo::kModel,
            LodVsmDemo::kModelFile,
            "Skeleton::",
            "SkeletonPipe::PBR",
            30.0f)
        .importModule<LodVsmDemo::LodPhase6VsmModule>()
        .run();
}
