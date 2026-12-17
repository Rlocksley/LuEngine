#include "App.hpp"
#include "Shape.hpp"
#include "ShadowPackage.hpp"
#include "component/Transform.hpp"
#include "component/TransformGpu.hpp"
#include "component/Static.hpp"
#include "component/Mesh.hpp"
#include "component/Material.hpp"
#include "component/Light.hpp"
#include "component/InputState.hpp"
#include "FlyingCamera.hpp"

#include <cmath>
#include <iomanip>
#include <iostream>
#include <string>
#include <vector>

namespace Shadow2Sec4Demo {

struct PointLightAnim {
    glm::vec3 basePos{0.0f};
    float orbitRadius{0.0f};
    float bobAmp{0.6f};
    float speed{1.0f};
    float phase{0.0f};
};

struct SpinningCube {
    float speed{1.0f};
    float phase{0.0f};
};

struct ControlState {
    uint32_t lightPresetCount{16u}; // 1, 16, 64, 256
    uint32_t debugMode{0u};
    uint32_t pcfModeIdx{0u};        // 0->16, 1->8, 2->4, 3->1
    bool paused{false};
    float animTime{0.0f};
    float statsTimer{0.0f};
    std::vector<flecs::entity> spawnedLightRoots;
};

static glm::vec3 paletteColor(uint32_t idx) {
    const glm::vec3 kColors[8] = {
        {1.00f, 0.62f, 0.24f}, // Warm Torch
        {0.28f, 0.78f, 1.00f}, // Arcane Cyan
        {0.96f, 0.34f, 0.45f}, // Ruby Red
        {0.36f, 0.95f, 0.52f}, // Emerald
        {0.95f, 0.85f, 0.32f}, // Gold
        {0.78f, 0.42f, 1.00f}, // Violet
        {1.00f, 0.50f, 0.75f}, // Rose
        {0.55f, 0.90f, 0.92f}  // Ice
    };
    return kColors[idx % 8u];
}

static void respawnPointLights(flecs::world world, ControlState& ctrl, uint32_t targetCount) {
    for (auto& root : ctrl.spawnedLightRoots) {
        if (root.is_valid()) {
            root.destruct();
        }
    }
    ctrl.spawnedLightRoots.clear();
    ctrl.lightPresetCount = targetCount;

    const auto sphereMesh = world.lookup("Mesh::Sphere");
    const auto pbrPipe = world.lookup("MeshPipe::PBR");

    if (targetCount == 1u) {
        // 1 Hero Point Light orbiting center to inspect all 6 cubemap faces seamlessly.
        const glm::vec3 col(1.0f, 0.82f, 0.55f);
        auto root = world.entity()
            .set<Lu::Component::Transform>({glm::vec3(0.0f, 3.2f, 0.0f), 0.0f, glm::vec3(0.0f, 1.0f, 0.0f), glm::vec3(0.35f)})
            .add<Lu::Component::TransformGpu>()
            .set<PointLightAnim>({
                .basePos = glm::vec3(0.0f, 3.2f, 0.0f),
                .orbitRadius = 3.2f,
                .bobAmp = 0.8f,
                .speed = 0.65f,
                .phase = 0.0f
            });

        world.entity()
            .set(flecs::Parent{root})
            .set(Lu::Component::Mesh{.mesh = sphereMesh, .pipeline = pbrPipe, .castShadows = false})
            .set(Lu::Component::Material{
                .albedo = glm::vec4(col, 1.0f),
                .emission = glm::vec4(col * 5.0f, 1.0f),
                .roughness = 0.1f,
                .metallic = 0.0f
            });

        world.entity()
            .set(flecs::Parent{root})
            .set(Lu::Component::Light{
                .type = Lu::LightType::Point,
                .color = col,
                .intensity = 32.0f,
                .radius = 28.0f,
                .castShadows = true
            })
            .set(Lu::Component::ShadowSettings{
                .sourceRadius = 0.04f,
                .normalBias = 1.0f,
                .depthBias = 0.0004f,
                .maxShadowDistance = 150.0f,
                .staticCacheEnabled = false
            });

        ctrl.spawnedLightRoots.push_back(root);
        std::cout << "[Shadow2 Sec4] Active preset: 1 Hero Point Light (6-face seam check)\n";
        return;
    }

    const uint32_t side = (targetCount == 16u) ? 4u : ((targetCount == 64u) ? 8u : 16u);
    const float span = (targetCount == 16u) ? 36.0f : ((targetCount == 64u) ? 68.0f : 96.0f);
    const float step = span / static_cast<float>(side - 1u);
    const float halfSpan = span * 0.5f;
    const float lightRange = (targetCount <= 16u) ? 18.0f : ((targetCount <= 64u) ? 14.0f : 11.5f);
    const float lightIntensity = (targetCount <= 16u) ? 18.0f : ((targetCount <= 64u) ? 13.0f : 10.0f);

    ctrl.spawnedLightRoots.reserve(targetCount);
    uint32_t idx = 0u;
    for (uint32_t gz = 0u; gz < side; ++gz) {
        for (uint32_t gx = 0u; gx < side; ++gx) {
            const float x = -halfSpan + static_cast<float>(gx) * step;
            const float z = -halfSpan + static_cast<float>(gz) * step;
            const float y = 2.8f + static_cast<float>((gx + gz) % 3u) * 0.9f;
            const glm::vec3 col = paletteColor(idx);

            auto root = world.entity()
                .set<Lu::Component::Transform>({glm::vec3(x, y, z), 0.0f, glm::vec3(0.0f, 1.0f, 0.0f), glm::vec3(0.24f)})
                .add<Lu::Component::TransformGpu>()
                .set<PointLightAnim>({
                    .basePos = glm::vec3(x, y, z),
                    .orbitRadius = 0.75f,
                    .bobAmp = 0.45f,
                    .speed = 0.8f + 0.12f * static_cast<float>(idx % 5u),
                    .phase = static_cast<float>(idx) * 0.618f
                });

            world.entity()
                .set(flecs::Parent{root})
                .set(Lu::Component::Mesh{.mesh = sphereMesh, .pipeline = pbrPipe, .castShadows = false})
                .set(Lu::Component::Material{
                    .albedo = glm::vec4(col, 1.0f),
                    .emission = glm::vec4(col * 4.0f, 1.0f),
                    .roughness = 0.1f,
                    .metallic = 0.0f
                });

            world.entity()
                .set(flecs::Parent{root})
                .set(Lu::Component::Light{
                    .type = Lu::LightType::Point,
                    .color = col,
                    .intensity = lightIntensity,
                    .radius = lightRange,
                    .castShadows = true
                })
                .set(Lu::Component::ShadowSettings{
                    .sourceRadius = 0.03f,
                    .normalBias = 1.0f,
                    .depthBias = 0.0004f,
                    .maxShadowDistance = 130.0f,
                    .staticCacheEnabled = false
                });

            ctrl.spawnedLightRoots.push_back(root);
            ++idx;
        }
    }

    std::cout << "[Shadow2 Sec4] Active preset: " << targetCount << " Shadow-Casting Point Lights\n";
}

struct PointLightShadowModule {
    explicit PointLightShadowModule(flecs::world& world) {
        world.import<Lu::Module::FlyingCamera>();

        auto ctrlEnt = world.entity("ShadowControl").set(ControlState{});

        // Camera overlooking the colonnade grid.
        world.entity("Flying Camera")
            .set(Lu::Component::FlyingCamera{
                .position = glm::vec3(0.0f, 16.0f, 34.0f),
                .angle = Lu::Component::FlyingCamera::lookAt(
                    glm::vec3(0.0f, 16.0f, 34.0f),
                    glm::vec3(0.0f, 1.5f, 0.0f)),
                .speed = 20.0f,
                .rotationSpeed = 0.004f,
                .fov = glm::radians(60.0f),
                .nearClip = 0.1f,
                .farClip = 350.0f
            })
            .add<Lu::Component::Transform>();

        const auto cubeMesh = world.lookup("Mesh::Cube");
        const auto cylMesh = world.lookup("Mesh::Cylinder");
        const auto pbrPipe = world.lookup("MeshPipe::PBR");

        auto spawnStaticBox = [&](const std::string& name, glm::vec3 pos, glm::vec3 scale,
                                  glm::vec4 albedo, float roughness = 0.78f, float metallic = 0.06f) {
            auto t = world.entity(name.c_str())
                .add<Lu::Component::Static>()
                .set<Lu::Component::Transform>({pos, 0.0f, glm::vec3(0.0f, 1.0f, 0.0f), scale})
                .add<Lu::Component::TransformGpu>();

            world.entity()
                .set(flecs::Parent{t})
                .set(Lu::Component::Mesh{.mesh = cubeMesh, .pipeline = pbrPipe, .castShadows = true})
                .set(Lu::Component::Material{
                    .albedo = albedo,
                    .ambient = glm::vec4(0.012f, 0.014f, 0.022f, 1.0f),
                    .roughness = roughness,
                    .metallic = metallic
                });
        };

        // 1. Large colonnade floor & perimeter walls
        spawnStaticBox("ArenaFloor", glm::vec3(0.0f, -0.5f, 0.0f), glm::vec3(130.0f, 1.0f, 130.0f),
                       glm::vec4(0.46f, 0.48f, 0.52f, 1.0f), 0.82f, 0.04f);
        spawnStaticBox("NorthWall", glm::vec3(0.0f, 5.0f, -62.0f), glm::vec3(126.0f, 10.0f, 1.5f),
                       glm::vec4(0.38f, 0.40f, 0.44f, 1.0f), 0.85f, 0.0f);
        spawnStaticBox("SouthWall", glm::vec3(0.0f, 5.0f,  62.0f), glm::vec3(126.0f, 10.0f, 1.5f),
                       glm::vec4(0.38f, 0.40f, 0.44f, 1.0f), 0.85f, 0.0f);
        spawnStaticBox("WestWall",  glm::vec3(-62.0f, 5.0f, 0.0f), glm::vec3(1.5f, 10.0f, 126.0f),
                       glm::vec4(0.38f, 0.40f, 0.44f, 1.0f), 0.85f, 0.0f);
        spawnStaticBox("EastWall",  glm::vec3( 62.0f, 5.0f, 0.0f), glm::vec3(1.5f, 10.0f, 126.0f),
                       glm::vec4(0.38f, 0.40f, 0.44f, 1.0f), 0.85f, 0.0f);

        // 2. 9x9 grid of stone pillars so every point light casts rich 360-degree radial shadows
        for (int rz = -4; rz <= 4; ++rz) {
            for (int rx = -4; rx <= 4; ++rx) {
                if (rx == 0 && rz == 0) continue; // Keep center open for Hero Point Light
                const float x = static_cast<float>(rx) * 12.0f;
                const float z = static_cast<float>(rz) * 12.0f;
                auto p = world.entity(("Pillar_" + std::to_string(rx) + "_" + std::to_string(rz)).c_str())
                    .add<Lu::Component::Static>()
                    .set<Lu::Component::Transform>({glm::vec3(x, 3.5f, z), 0.0f, glm::vec3(0.0f, 1.0f, 0.0f), glm::vec3(1.3f, 7.0f, 1.3f)})
                    .add<Lu::Component::TransformGpu>();

                world.entity()
                    .set(flecs::Parent{p})
                    .set(Lu::Component::Mesh{.mesh = cylMesh, .pipeline = pbrPipe, .castShadows = true})
                    .set(Lu::Component::Material{
                        .albedo = glm::vec4(0.68f, 0.66f, 0.62f, 1.0f),
                        .ambient = glm::vec4(0.012f, 0.014f, 0.022f, 1.0f),
                        .roughness = 0.7f,
                        .metallic = 0.08f
                    });
            }
        }

        // 3. Central ring of 6 pillars around origin (ideal for verifying all 6 cubemap faces seamlessly in preset [1])
        for (int i = 0; i < 6; ++i) {
            const float a = static_cast<float>(i) * (6.2831853f / 6.0f);
            const float x = std::cos(a) * 6.0f;
            const float z = std::sin(a) * 6.0f;
            spawnStaticBox("CenterBlock_" + std::to_string(i),
                           glm::vec3(x, 1.8f, z), glm::vec3(1.1f, 3.6f, 1.1f),
                           glm::vec4(0.72f, 0.64f, 0.52f, 1.0f), 0.65f, 0.1f);
        }

        // 4. Floating rotating cubes across the arena
        for (int i = 0; i < 16; ++i) {
            const float a = static_cast<float>(i) * (6.2831853f / 16.0f);
            const float r = 16.0f + static_cast<float>(i % 3) * 12.0f;
            auto cube = world.entity(("SpinCube_" + std::to_string(i)).c_str())
                .set<Lu::Component::Transform>({glm::vec3(std::cos(a) * r, 2.2f, std::sin(a) * r), 0.0f, glm::vec3(0.0f, 1.0f, 0.0f), glm::vec3(1.4f)})
                .add<Lu::Component::TransformGpu>()
                .set<SpinningCube>({.speed = 0.9f + 0.15f * static_cast<float>(i % 4), .phase = a});

            world.entity()
                .set(flecs::Parent{cube})
                .set(Lu::Component::Mesh{.mesh = cubeMesh, .pipeline = pbrPipe, .castShadows = true})
                .set(Lu::Component::Material{
                    .albedo = glm::vec4(0.75f, 0.78f, 0.84f, 1.0f),
                    .ambient = glm::vec4(0.012f, 0.014f, 0.022f, 1.0f),
                    .roughness = 0.42f,
                    .metallic = 0.35f
                });
        }

        // Start with 16 shadow-casting point lights (switchable live to 1, 16, 64, 256!)
        respawnPointLights(world, ctrlEnt.get_mut<ControlState>(), 16u);

        // Systems
        world.system<ControlState>("PointLightClockAndStatsSystem")
            .each([](flecs::iter& it, size_t, ControlState& ctrl) {
                if (!ctrl.paused) {
                    ctrl.animTime += it.delta_time();
                }
                ctrl.statsTimer += it.delta_time();
                if (ctrl.statsTimer >= 1.5f) {
                    ctrl.statsTimer = 0.0f;
                    const auto st = Lu::Core::GetLatestShadowStats();
                    std::cout << "[Shadow2 Sec4] Preset=" << ctrl.lightPresetCount
                              << " | ActiveLights=" << st.activeShadowLights
                              << " | RenderedViews=" << st.renderedViewsThisFrame
                              << " | Atlas=" << std::fixed << std::setprecision(1) << st.atlasUtilizationPct << "%"
                              << " | Scale=" << std::setprecision(2) << st.iterativeScaleFactor << "\n";
                }
            });

        world.system<Lu::Component::Transform, const PointLightAnim>("PointLightAnimSystem")
            .each([](flecs::iter& it, size_t, Lu::Component::Transform& t, const PointLightAnim& a) {
                const auto ctrlEnt = it.world().lookup("ShadowControl");
                const float tm = ctrlEnt.is_valid() ? ctrlEnt.get<ControlState>().animTime : 0.0f;
                const float ang = a.phase + tm * a.speed;
                t.position = a.basePos + glm::vec3(
                    std::cos(ang) * a.orbitRadius,
                    std::sin(tm * a.speed * 1.4f + a.phase) * a.bobAmp,
                    std::sin(ang) * a.orbitRadius);
            });

        world.system<Lu::Component::Transform, const SpinningCube>("SpinningCubeSystem")
            .each([](flecs::iter& it, size_t, Lu::Component::Transform& t, const SpinningCube& s) {
                const auto ctrlEnt = it.world().lookup("ShadowControl");
                const float tm = ctrlEnt.is_valid() ? ctrlEnt.get<ControlState>().animTime : 0.0f;
                t.rotation = glm::angleAxis(tm * s.speed + s.phase, glm::normalize(glm::vec3(0.4f, 1.0f, 0.3f)));
            });

        // Hotkeys
        world.system<ControlState, const Lu::Component::InputState>("Shadow2Sec4HotkeySystem")
            .immediate()
            .each([](flecs::iter& it, size_t, ControlState& ctrl, const Lu::Component::InputState& input) {
                if (input.wasKeyPressedThisFrame(Lu::KeyCode::key1)) {
                    respawnPointLights(it.world(), ctrl, 1u);
                }
                if (input.wasKeyPressedThisFrame(Lu::KeyCode::key2)) {
                    respawnPointLights(it.world(), ctrl, 16u);
                }
                if (input.wasKeyPressedThisFrame(Lu::KeyCode::key3)) {
                    respawnPointLights(it.world(), ctrl, 64u);
                }
                if (input.wasKeyPressedThisFrame(Lu::KeyCode::key4)) {
                    respawnPointLights(it.world(), ctrl, 256u);
                }
                if (input.wasKeyPressedThisFrame(Lu::KeyCode::keyP)) {
                    ctrl.paused = !ctrl.paused;
                    std::cout << "[Shadow2 Sec4] Animation: " << (ctrl.paused ? "PAUSED" : "RUNNING") << "\n";
                }
                if (input.wasKeyPressedThisFrame(Lu::KeyCode::keyQ)) {
                    const uint32_t kTaps[4] = {16u, 8u, 4u, 1u};
                    ctrl.pcfModeIdx = (ctrl.pcfModeIdx + 1u) % 4u;
                    Lu::Core::SetShadowPcfTapOverride(kTaps[ctrl.pcfModeIdx]);
                    std::cout << "[Shadow2 Sec4] Vogel PCF: " << kTaps[ctrl.pcfModeIdx] << " taps\n";
                }
                if (input.wasKeyPressedThisFrame(Lu::KeyCode::keyD)) {
                    ctrl.debugMode = (ctrl.debugMode + 1u) % 2u;
                    Lu::Core::SetShadowDebugMode(ctrl.debugMode);
                    std::cout << "[Shadow2 Sec4] Atlas PiP: " << (ctrl.debugMode ? "ON" : "OFF") << "\n";
                }
            });

        std::cout << "\n=== LuEngine ShadowStrategy2 — Section 4 (Point Lights: 1 -> 256) ===\n"
                  << "  WASD + Mouse : Fly camera\n"
                  << "  [1] [2] [3] [4] : Switch 1 / 16 / 64 / 256 shadow-casting point lights\n"
                  << "  [Q]          : Cycle Vogel PCF taps (16 -> 8 -> 4 -> 1)\n"
                  << "  [P]          : Pause / resume animation\n"
                  << "  [D]          : Toggle Shadow Atlas PiP (6x1 horizontal strips)\n\n";
    }
};

} // namespace Shadow2Sec4Demo

int main() {
    Lu::App("LuEngine ShadowStrategy2 — Section 4: Point Lights (Up to 256)", false)
        .registerMeshPipe(Lu::GraphicsPipelineConfig{
            .name = "MeshPipe::PBR",
            .capacity = 100000,
            .vertexShader = "shader/mesh_basic.vert.spv",
            .fragmentShader = "shader/mesh_pbr.frag.spv"
        })
        .registerShape("Mesh::Cube", Lu::Shape::Cube{.halfSize = glm::vec3(0.5f)})
        .registerShape("Mesh::Sphere", Lu::Shape::Sphere{.radius = 0.6f, .latitudes = 20, .longitudes = 24})
        .registerShape("Mesh::Cylinder", Lu::Shape::Cylinder{.radius = 0.5f, .halfHeight = 0.5f, .segments = 20})
        .importModule<Shadow2Sec4Demo::PointLightShadowModule>()
        .run();
}
