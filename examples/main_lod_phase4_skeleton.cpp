#include "App.hpp"
#include "Shape.hpp"
#include "ResourceHelpers.hpp"
#include "FlyingCamera.hpp"
#include "component/AnimationStateMachine.hpp"
#include "component/Transform.hpp"
#include "component/TransformGpu.hpp"
#include "component/Static.hpp"
#include "component/Mesh.hpp"
#include "component/Material.hpp"
#include "component/Light.hpp"
#include "component/Skeleton.hpp"
#include "component/InputState.hpp"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <string>

namespace LodSkeletonDemo {

constexpr const char* kModel = "Adventurer";
constexpr const char* kModelFile = "asset\\adventurer\\Adventurer.gltf";

struct LodControlState {
    Lu::Core::LodConfig config{Lu::Core::LodConfig::FromPreset(Lu::Core::LodQualityPreset::High)};
};

struct MarchingUnit {
    glm::vec3 basePos{0.0f};
    float phase{0.0f};
    float swayAmp{0.8f};
    float swaySpeed{1.0f};
};

struct LodPhase4SkeletonModule {
    explicit LodPhase4SkeletonModule(flecs::world& world) {
        world.import<Lu::Module::FlyingCamera>();

        // Start with Debug Colorize ON so LOD0(Green) -> LOD1(Yellow) -> LOD2(Orange) -> LOD3(Red)
        // bands are immediately visible across the animated crowd; press '2' for pure PBR.
        LodControlState initialState{};
        initialState.config.debugColorizeLods = true;
        initialState.config.pixelErrorThreshold = 1.5f;
        world.set<LodControlState>(initialState);
        Lu::Assets::updateLodConfig(world, initialState.config);

        std::cout << "\n=== LuEngine Tier 1 LOD (Phase 4: SkeletonPackage) Visual Demo ===\n"
                  << "100 animated Adventurer.gltf characters arranged from 0m to 152m.\n"
                  << "Controls (WASD + Mouse to fly):\n"
                  << "  [1] Toggle LOD On/Off (maxLods 4 vs 1)\n"
                  << "  [2] Toggle LOD Debug Colors (Green=0, Yellow=1, Orange=2, Red=3)\n"
                  << "  [3]/[4] Decrease / Increase pixelErrorThreshold\n"
                  << "  [H] Toggle Hysteresis On/Off\n"
                  << "  [5]/[6]/[7]/[8] Force LOD0/1/2/3   |   [0] Auto SSE\n\n";

        // Flying camera overlooking the animated character formation
        world.entity("Flying Camera")
            .set(Lu::Component::FlyingCamera{
                .position = glm::vec3(0.0f, 4.5f, 10.0f),
                .angle = Lu::Component::FlyingCamera::lookAt(
                    glm::vec3(0.0f, 4.5f, 10.0f),
                    glm::vec3(0.0f, 1.5f, -45.0f)),
                .speed = 20.0f,
                .rotationSpeed = 0.004f,
                .fov = glm::radians(60.0f),
                .nearClip = 0.1f,
                .farClip = 400.0f
            })
            .add<Lu::Component::Transform>();

        const auto cubeMesh = world.lookup("Mesh::Cube");
        const auto pbrPipe = world.lookup("MeshPipe::PBR");

        // Ground runway
        {
            auto ground = world.entity("ParadeGround")
                .add<Lu::Component::Static>()
                .set<Lu::Component::Transform>({
                    glm::vec3(0.0f, -0.5f, -80.0f),
                    0.0f,
                    glm::vec3(0.0f, 1.0f, 0.0f),
                    glm::vec3(60.0f, 1.0f, 220.0f)
                })
                .add<Lu::Component::TransformGpu>();

            world.entity()
                .set(flecs::Parent{ground})
                .set(Lu::Component::Mesh{.mesh = cubeMesh, .pipeline = pbrPipe, .castShadows = true})
                .set(Lu::Component::Material{
                    .albedo = glm::vec4(0.36f, 0.38f, 0.42f, 1.0f),
                    .ambient = glm::vec4(0.06f, 0.07f, 0.09f, 1.0f),
                    .roughness = 0.85f,
                    .metallic = 0.0f
                });
        }

        // Build Walk/Run blend graph for the crowd
        Lu::AnimationGraphBuilder("CrowdGraph", kModel)
            .clip("Walk", "Walk")
            .clip("Run", "Run")
            .blend1D("Move", "speed", {{"Walk", 0.0f}, {"Run", 1.0f}})
            .start("Move")
            .build();

        const auto probe = Lu::Component::AnimationStateMachine::create("CrowdGraph");
        const Lu::Core::ParamId speedParam = probe.findParam("speed");
        const auto skelPrefab = world.lookup((std::string("Skeleton::") + kModel).c_str());

        // Spawn 20 rows x 5 columns = 100 animated skinned characters
        for (int row = 0; row < 20; ++row) {
            const float z = -static_cast<float>(row) * 8.0f;
            for (int col = -2; col <= 2; ++col) {
                const float x = static_cast<float>(col) * 4.5f;
                const bool runner = ((row + col) & 1) != 0;
                auto anim = Lu::Component::AnimationStateMachine::create("CrowdGraph");
                anim.setParam(speedParam, runner ? 1.0f : 0.0f);

                const glm::vec3 pos(x, 0.0f, z);
                world.entity(("Adventurer_" + std::to_string(row) + "_" + std::to_string(col)).c_str())
                    .is_a(skelPrefab)
                    .set<Lu::Component::Transform>({pos, 0.0f, glm::vec3(0.0f, 1.0f, 0.0f), glm::vec3(1.0f)})
                    .set<Lu::Component::MeshTransform>(Lu::Component::MeshTransform(
                        glm::vec3(0.0f),
                        0.0f, glm::vec3(0.0f, 1.0f, 0.0f),
                        glm::vec3(0.85f)))
                    .set<Lu::Component::AnimationStateMachine>(std::move(anim))
                    .set<MarchingUnit>({
                        .basePos = pos,
                        .phase = static_cast<float>(row) * 0.45f + static_cast<float>(col) * 0.9f,
                        .swayAmp = 0.75f,
                        .swaySpeed = runner ? 1.3f : 0.7f
                    });
            }
        }

        // Directional Sun Light
        {
            const glm::vec3 sunDir = glm::normalize(glm::vec3(-0.45f, -0.80f, -0.38f));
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
                    .color = glm::vec3(1.0f, 0.96f, 0.88f),
                    .intensity = 2.8f,
                    .castShadows = true
                })
                .set(Lu::Component::ShadowSettings{
                    .sourceRadius = 0.03f,
                    .normalBias = 1.2f,
                    .depthBias = 0.0004f,
                    .staticCacheEnabled = true
                });
        }

        // Subtle marching sway so characters are actively moving in place
        world.system<Lu::Component::Transform, const MarchingUnit>("MarchingSystem")
            .each([](flecs::iter& it, size_t, Lu::Component::Transform& t, const MarchingUnit& m) {
                const float elapsed = it.world().get_info()->world_time_total;
                const float offset = std::sin(elapsed * m.swaySpeed + m.phase) * m.swayAmp;
                t.position = m.basePos + glm::vec3(0.0f, 0.0f, offset);
            });

        // Live LOD hotkey controller
        world.system<LodControlState, const Lu::Component::InputState>("SkeletonLodHotkeySystem")
            .each([](flecs::iter& it, size_t, LodControlState& state, const Lu::Component::InputState& input) {
                bool changed = false;
                auto& cfg = state.config;

                if (input.wasKeyPressedThisFrame(Lu::KeyCode::key1)) {
                    cfg.maxLods = (cfg.maxLods > 1u) ? 1u : Lu::Core::MAX_LOD_LEVELS;
                    changed = true;
                }
                if (input.wasKeyPressedThisFrame(Lu::KeyCode::key2)) {
                    cfg.debugColorizeLods = !cfg.debugColorizeLods;
                    changed = true;
                }
                if (input.wasKeyPressedThisFrame(Lu::KeyCode::key3)) {
                    cfg.pixelErrorThreshold = std::max(0.25f, cfg.pixelErrorThreshold * 0.75f);
                    changed = true;
                }
                if (input.wasKeyPressedThisFrame(Lu::KeyCode::key4)) {
                    cfg.pixelErrorThreshold = std::min(12.0f, cfg.pixelErrorThreshold * 1.333f);
                    changed = true;
                }
                if (input.wasKeyPressedThisFrame(Lu::KeyCode::keyH)) {
                    cfg.enableHysteresis = !cfg.enableHysteresis;
                    changed = true;
                }
                if (input.wasKeyPressedThisFrame(Lu::KeyCode::key0)) {
                    cfg.forcedLod = 0xFFFFFFFFu;
                    changed = true;
                }
                if (input.wasKeyPressedThisFrame(Lu::KeyCode::key5)) { cfg.forcedLod = 0u; changed = true; }
                if (input.wasKeyPressedThisFrame(Lu::KeyCode::key6)) { cfg.forcedLod = 1u; changed = true; }
                if (input.wasKeyPressedThisFrame(Lu::KeyCode::key7)) { cfg.forcedLod = 2u; changed = true; }
                if (input.wasKeyPressedThisFrame(Lu::KeyCode::key8)) { cfg.forcedLod = 3u; changed = true; }

                if (changed) {
                    auto w = it.world();
                    Lu::Assets::updateLodConfig(w, cfg);
                    std::cout << "[SkeletonLOD] maxLods=" << cfg.maxLods
                              << " debugColor=" << (cfg.debugColorizeLods ? "ON" : "OFF")
                              << " pxErr=" << cfg.pixelErrorThreshold
                              << " hyst=" << (cfg.enableHysteresis ? "ON" : "OFF")
                              << " forced=" << (cfg.forcedLod == 0xFFFFFFFFu ? "AUTO" : std::to_string(cfg.forcedLod))
                              << "\n";
                }
            });
    }
};

} // namespace LodSkeletonDemo

int main() {
    Lu::App("LuEngine Tier 1 LOD — Phase 4 (SkeletonPackage Visual Demo)", false)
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
        .registerShape("Mesh::Cube", Lu::Shape::Cube{.halfSize = glm::vec3(0.5f)})
        .loadSkeletonModel(
            LodSkeletonDemo::kModel,
            LodSkeletonDemo::kModelFile,
            "Skeleton::",
            "SkeletonPipe::PBR",
            30.0f)
        .importModule<LodSkeletonDemo::LodPhase4SkeletonModule>()
        .run();
}
