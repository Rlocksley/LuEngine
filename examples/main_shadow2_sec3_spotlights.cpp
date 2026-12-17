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
#include <iostream>
#include <string>

namespace Shadow2Sec3Demo {

struct SweepingSpot {
    glm::vec3 anchorPos{0.0f};
    glm::vec3 targetCenter{0.0f};
    float sweepRadius{8.0f};
    float speed{0.7f};
    float phase{0.0f};
};

struct MovingObstacle {
    glm::vec3 basePos{0.0f};
    glm::vec3 moveAxis{1.0f, 0.0f, 0.0f};
    float amplitude{5.0f};
    float speed{1.0f};
    float phase{0.0f};
};

struct ControlState {
    uint32_t debugMode{0u};
    uint32_t pcfTaps{16u};
    bool paused{false};
    float animTime{0.0f};
};

struct SpotLightShadowModule {
    explicit SpotLightShadowModule(flecs::world& world) {
        world.import<Lu::Module::FlyingCamera>();

        world.entity("ShadowControl").set(ControlState{});

        // Camera overlooking the dark hall with 12 colored spotlights.
        world.entity("Flying Camera")
            .set(Lu::Component::FlyingCamera{
                .position = glm::vec3(0.0f, 13.0f, 26.0f),
                .angle = Lu::Component::FlyingCamera::lookAt(
                    glm::vec3(0.0f, 13.0f, 26.0f),
                    glm::vec3(0.0f, 1.5f, -6.0f)),
                .speed = 16.0f,
                .rotationSpeed = 0.004f,
                .fov = glm::radians(60.0f),
                .nearClip = 0.1f,
                .farClip = 350.0f
            })
            .add<Lu::Component::Transform>();

        const auto cubeMesh = world.lookup("Mesh::Cube");
        const auto sphereMesh = world.lookup("Mesh::Sphere");
        const auto cylMesh = world.lookup("Mesh::Cylinder");
        const auto pbrPipe = world.lookup("MeshPipe::PBR");

        auto spawnStaticBox = [&](const std::string& name, glm::vec3 pos, glm::vec3 scale,
                                  glm::vec4 albedo, float roughness = 0.72f, float metallic = 0.08f) {
            auto t = world.entity(name.c_str())
                .add<Lu::Component::Static>()
                .set<Lu::Component::Transform>({pos, 0.0f, glm::vec3(0.0f, 1.0f, 0.0f), scale})
                .add<Lu::Component::TransformGpu>();

            world.entity()
                .set(flecs::Parent{t})
                .set(Lu::Component::Mesh{.mesh = cubeMesh, .pipeline = pbrPipe, .castShadows = true})
                .set(Lu::Component::Material{
                    .albedo = albedo,
                    .ambient = glm::vec4(0.015f, 0.018f, 0.028f, 1.0f),
                    .roughness = roughness,
                    .metallic = metallic
                });
        };

        // 1. Dark stone hall floor & perimeter walls
        spawnStaticBox("HallFloor", glm::vec3(0.0f, -0.5f, -10.0f), glm::vec3(110.0f, 1.0f, 110.0f),
                       glm::vec4(0.45f, 0.47f, 0.52f, 1.0f), 0.78f, 0.05f);
        spawnStaticBox("BackWall", glm::vec3(0.0f, 6.0f, -38.0f), glm::vec3(64.0f, 12.0f, 1.5f),
                       glm::vec4(0.38f, 0.40f, 0.44f, 1.0f), 0.85f, 0.0f);
        spawnStaticBox("LeftWall", glm::vec3(-32.0f, 6.0f, -8.0f), glm::vec3(1.5f, 12.0f, 60.0f),
                       glm::vec4(0.38f, 0.40f, 0.44f, 1.0f), 0.85f, 0.0f);
        spawnStaticBox("RightWall", glm::vec3(32.0f, 6.0f, -8.0f), glm::vec3(1.5f, 12.0f, 60.0f),
                       glm::vec4(0.38f, 0.40f, 0.44f, 1.0f), 0.85f, 0.0f);

        // 2. Interior columns, crates & low walls to cast crisp overlapping shadows
        for (int row = -2; row <= 2; ++row) {
            for (int col : {-2, -1, 1, 2}) {
                const float x = static_cast<float>(col) * 9.0f;
                const float z = static_cast<float>(row) * 10.0f - 6.0f;
                auto pillar = world.entity(("HallPillar_" + std::to_string(row) + "_" + std::to_string(col)).c_str())
                    .add<Lu::Component::Static>()
                    .set<Lu::Component::Transform>({glm::vec3(x, 3.5f, z), 0.0f, glm::vec3(0.0f, 1.0f, 0.0f), glm::vec3(1.2f, 7.0f, 1.2f)})
                    .add<Lu::Component::TransformGpu>();

                world.entity()
                    .set(flecs::Parent{pillar})
                    .set(Lu::Component::Mesh{.mesh = cylMesh, .pipeline = pbrPipe, .castShadows = true})
                    .set(Lu::Component::Material{
                        .albedo = glm::vec4(0.68f, 0.65f, 0.60f, 1.0f),
                        .ambient = glm::vec4(0.015f, 0.018f, 0.028f, 1.0f),
                        .roughness = 0.68f,
                        .metallic = 0.08f
                    });
            }
        }

        // Central plinth & scattered crates
        spawnStaticBox("CentralPlinth", glm::vec3(0.0f, 0.75f, -6.0f), glm::vec3(5.0f, 1.5f, 5.0f),
                       glm::vec4(0.55f, 0.56f, 0.60f, 1.0f), 0.55f, 0.15f);
        spawnStaticBox("CrateA", glm::vec3(-4.5f, 1.0f, 4.0f), glm::vec3(2.0f, 2.0f, 2.0f),
                       glm::vec4(0.65f, 0.48f, 0.32f, 1.0f), 0.75f, 0.0f);
        spawnStaticBox("CrateB", glm::vec3(5.0f, 1.25f, 2.0f), glm::vec3(1.6f, 2.5f, 1.6f),
                       glm::vec4(0.62f, 0.45f, 0.30f, 1.0f), 0.75f, 0.0f);
        spawnStaticBox("CrateC", glm::vec3(-5.5f, 1.1f, -15.0f), glm::vec3(2.2f, 2.2f, 2.2f),
                       glm::vec4(0.58f, 0.52f, 0.42f, 1.0f), 0.72f, 0.05f);
        spawnStaticBox("CrateD", glm::vec3(6.5f, 1.4f, -17.0f), glm::vec3(1.8f, 2.8f, 1.8f),
                       glm::vec4(0.52f, 0.58f, 0.64f, 1.0f), 0.65f, 0.12f);

        // 3. Dynamic moving obstacles walking through the spotlight cones
        for (int i = 0; i < 8; ++i) {
            const bool isSphere = (i % 2 == 0);
            const float z = -22.0f + static_cast<float>(i) * 4.5f;
            auto obs = world.entity(("Obstacle_" + std::to_string(i)).c_str())
                .set<Lu::Component::Transform>({glm::vec3(0.0f, 2.2f, z), 0.0f, glm::vec3(0.0f, 1.0f, 0.0f), glm::vec3(1.25f)})
                .add<Lu::Component::TransformGpu>()
                .set<MovingObstacle>({
                    .basePos = glm::vec3(0.0f, 2.2f, z),
                    .moveAxis = glm::vec3(1.0f, 0.0f, 0.0f),
                    .amplitude = 6.5f + static_cast<float>(i % 3) * 2.0f,
                    .speed = 0.75f + 0.18f * static_cast<float>(i % 4),
                    .phase = static_cast<float>(i) * 0.9f
                });

            world.entity()
                .set(flecs::Parent{obs})
                .set(Lu::Component::Mesh{.mesh = isSphere ? sphereMesh : cubeMesh, .pipeline = pbrPipe, .castShadows = true})
                .set(Lu::Component::Material{
                    .albedo = isSphere
                        ? glm::vec4(0.86f, 0.84f, 0.80f, 1.0f)
                        : glm::vec4(0.75f, 0.60f, 0.42f, 1.0f),
                    .ambient = glm::vec4(0.015f, 0.018f, 0.028f, 1.0f),
                    .roughness = 0.4f,
                    .metallic = 0.25f
                });
        }

        // 4. Dim Directional Moonlight (shares the same 2D shadow atlas & 16-viewport render pass!)
        {
            const glm::vec3 moonDir = glm::normalize(glm::vec3(-0.35f, -0.88f, -0.32f));
            Lu::Component::Transform moonT{};
            moonT.position = glm::vec3(0.0f, 40.0f, 0.0f);
            moonT.rotation = glm::quatLookAtRH(moonDir, glm::vec3(0.0f, 1.0f, 0.0f));

            auto moonEnt = world.entity("MoonTransform")
                .add<Lu::Component::Static>()
                .set<Lu::Component::Transform>(moonT)
                .add<Lu::Component::TransformGpu>();

            world.entity("MoonLight")
                .set(flecs::Parent{moonEnt})
                .set(Lu::Component::Light{
                    .type = Lu::LightType::Directional,
                    .color = glm::vec3(0.42f, 0.55f, 0.85f),
                    .intensity = 0.35f,
                    .castShadows = true
                })
                .set(Lu::Component::ShadowSettings{
                    .sourceRadius = 0.04f,
                    .normalBias = 1.0f,
                    .depthBias = 0.0005f,
                    .maxShadowDistance = 160.0f,
                    .staticCacheEnabled = true
                });
        }

        // Helper to spawn a visible emissive fixture + shadow-casting SpotLight
        auto spawnSpotLight = [&](const std::string& name, glm::vec3 pos, glm::vec3 target,
                                  glm::vec3 color, float intensity, float range,
                                  float innerDeg, float outerDeg, bool sweeping, float sweepSpeed = 0.0f, float phase = 0.0f) {
            const glm::vec3 dir = glm::normalize(target - pos);
            Lu::Component::Transform t{};
            t.position = pos;
            t.rotation = glm::quatLookAtRH(dir, glm::vec3(0.0f, 1.0f, 0.0f));
            t.scale = glm::vec3(0.45f);

            auto ent = world.entity((name + "_Transform").c_str())
                .set<Lu::Component::Transform>(t)
                .add<Lu::Component::TransformGpu>();

            if (!sweeping) {
                ent.add<Lu::Component::Static>();
            } else {
                ent.set<SweepingSpot>({
                    .anchorPos = pos,
                    .targetCenter = target,
                    .sweepRadius = 9.0f,
                    .speed = sweepSpeed,
                    .phase = phase
                });
            }

            // Small glowing lamp housing (does NOT cast shadows so it never blocks its own cone)
            world.entity()
                .set(flecs::Parent{ent})
                .set(Lu::Component::Mesh{.mesh = sphereMesh, .pipeline = pbrPipe, .castShadows = false})
                .set(Lu::Component::Material{
                    .albedo = glm::vec4(color, 1.0f),
                    .emission = glm::vec4(color * 3.0f, 1.0f),
                    .roughness = 0.2f,
                    .metallic = 0.0f
                });

            world.entity(name.c_str())
                .set(flecs::Parent{ent})
                .set(Lu::Component::Light{
                    .type = Lu::LightType::Spot,
                    .color = color,
                    .intensity = intensity,
                    .radius = range,
                    .innerCutoff = glm::radians(innerDeg),
                    .outerCutoff = glm::radians(outerDeg),
                    .castShadows = true
                })
                .set(Lu::Component::ShadowSettings{
                    .sourceRadius = 0.05f,
                    .normalBias = 1.0f,
                    .depthBias = 0.0004f,
                    .maxShadowDistance = 140.0f,
                    .staticCacheEnabled = !sweeping
                });
        };

        // 5. Six Fixed Architectural SpotLights (varying colors, distances & cone angles)
        spawnSpotLight("Spot_Fixed_WarmLeft",   {-16.0f, 10.5f,  10.0f}, {-6.0f, 0.0f,   2.0f}, {1.00f, 0.65f, 0.28f}, 36.0f, 38.0f, 18.0f, 32.0f, false);
        spawnSpotLight("Spot_Fixed_CyanRight",  { 16.0f, 10.5f,  10.0f}, { 6.0f, 0.0f,   2.0f}, {0.25f, 0.85f, 1.00f}, 34.0f, 38.0f, 18.0f, 34.0f, false);
        spawnSpotLight("Spot_Fixed_GoldCenter", {  0.0f, 13.0f,  -6.0f}, { 0.0f, 0.0f,  -6.0f}, {1.00f, 0.88f, 0.55f}, 42.0f, 30.0f, 22.0f, 40.0f, false);
        spawnSpotLight("Spot_Fixed_EmeraldMid", {-22.0f, 10.0f, -14.0f}, {-8.0f, 0.0f, -14.0f}, {0.25f, 0.95f, 0.45f}, 36.0f, 40.0f, 16.0f, 30.0f, false);
        spawnSpotLight("Spot_Fixed_MagentaMid", { 22.0f, 10.0f, -14.0f}, { 8.0f, 0.0f, -14.0f}, {0.98f, 0.30f, 0.82f}, 36.0f, 40.0f, 16.0f, 30.0f, false);
        spawnSpotLight("Spot_Fixed_IceBack",    {  0.0f, 11.5f, -26.0f}, { 0.0f, 0.0f, -24.0f}, {0.55f, 0.78f, 1.00f}, 40.0f, 36.0f, 24.0f, 46.0f, false);

        // 6. Six Sweeping Dynamic Searchlights
        spawnSpotLight("Spot_Sweep_1", {-14.0f, 11.0f,   4.0f}, { 0.0f, 0.0f,  -2.0f}, {1.00f, 0.38f, 0.22f}, 44.0f, 45.0f, 12.0f, 24.0f, true, 0.65f, 0.0f);
        spawnSpotLight("Spot_Sweep_2", { 14.0f, 11.0f,   4.0f}, { 0.0f, 0.0f,  -2.0f}, {0.30f, 0.72f, 1.00f}, 44.0f, 45.0f, 12.0f, 24.0f, true, 0.55f, 2.1f);
        spawnSpotLight("Spot_Sweep_3", {-14.0f, 11.0f, -12.0f}, { 0.0f, 0.0f, -12.0f}, {0.95f, 0.85f, 0.25f}, 42.0f, 42.0f, 14.0f, 26.0f, true, 0.75f, 4.2f);
        spawnSpotLight("Spot_Sweep_4", { 14.0f, 11.0f, -12.0f}, { 0.0f, 0.0f, -12.0f}, {0.42f, 1.00f, 0.65f}, 42.0f, 42.0f, 14.0f, 26.0f, true, 0.60f, 1.3f);
        spawnSpotLight("Spot_Sweep_5", {-12.0f, 10.5f, -24.0f}, { 0.0f, 0.0f, -22.0f}, {1.00f, 0.45f, 0.75f}, 40.0f, 42.0f, 15.0f, 28.0f, true, 0.70f, 3.4f);
        spawnSpotLight("Spot_Sweep_6", { 12.0f, 10.5f, -24.0f}, { 0.0f, 0.0f, -22.0f}, {0.65f, 0.55f, 1.00f}, 40.0f, 42.0f, 15.0f, 28.0f, true, 0.50f, 5.1f);

        // Advance simulation clock & animate sweeping lights + obstacles
        world.system<ControlState>("AnimClockSystem")
            .each([](flecs::iter& it, size_t, ControlState& ctrl) {
                if (!ctrl.paused) {
                    ctrl.animTime += it.delta_time();
                }
            });

        world.system<Lu::Component::Transform, const SweepingSpot>("SweepingSpotSystem")
            .each([](flecs::iter& it, size_t, Lu::Component::Transform& t, const SweepingSpot& s) {
                const auto ctrlEnt = it.world().lookup("ShadowControl");
                const float tm = ctrlEnt.is_valid() ? ctrlEnt.get<ControlState>().animTime : 0.0f;
                const float a = s.phase + tm * s.speed;
                const glm::vec3 target = s.targetCenter + glm::vec3(
                    std::cos(a) * s.sweepRadius,
                    0.0f,
                    std::sin(a * 0.7f) * (s.sweepRadius * 0.65f));
                const glm::vec3 dir = glm::normalize(target - s.anchorPos);
                t.position = s.anchorPos;
                t.rotation = glm::quatLookAtRH(dir, glm::vec3(0.0f, 1.0f, 0.0f));
            });

        world.system<Lu::Component::Transform, const MovingObstacle>("MovingObstacleSystem")
            .each([](flecs::iter& it, size_t, Lu::Component::Transform& t, const MovingObstacle& o) {
                const auto ctrlEnt = it.world().lookup("ShadowControl");
                const float tm = ctrlEnt.is_valid() ? ctrlEnt.get<ControlState>().animTime : 0.0f;
                const float offset = std::sin(tm * o.speed + o.phase) * o.amplitude;
                t.position = o.basePos + o.moveAxis * offset;
                t.rotation = glm::angleAxis(tm * 1.1f + o.phase, glm::vec3(0.0f, 1.0f, 0.0f));
            });

        // Hotkeys
        world.system<ControlState, const Lu::Component::InputState>("Shadow2Sec3HotkeySystem")
            .each([](flecs::iter&, size_t, ControlState& ctrl, const Lu::Component::InputState& input) {
                if (input.wasKeyPressedThisFrame(Lu::KeyCode::keyP)) {
                    ctrl.paused = !ctrl.paused;
                    std::cout << "[Shadow2 Sec3] Animation: " << (ctrl.paused ? "PAUSED" : "RUNNING") << "\n";
                }
                if (input.wasKeyPressedThisFrame(Lu::KeyCode::key1)) {
                    ctrl.pcfTaps = 4u;
                    Lu::Core::SetShadowPcfTapOverride(4u);
                    std::cout << "[Shadow2 Sec3] Vogel PCF: 4 taps\n";
                }
                if (input.wasKeyPressedThisFrame(Lu::KeyCode::key2)) {
                    ctrl.pcfTaps = 8u;
                    Lu::Core::SetShadowPcfTapOverride(8u);
                    std::cout << "[Shadow2 Sec3] Vogel PCF: 8 taps\n";
                }
                if (input.wasKeyPressedThisFrame(Lu::KeyCode::key3)) {
                    ctrl.pcfTaps = 16u;
                    Lu::Core::SetShadowPcfTapOverride(16u);
                    std::cout << "[Shadow2 Sec3] Vogel PCF: 16 taps\n";
                }
                if (input.wasKeyPressedThisFrame(Lu::KeyCode::keyD)) {
                    ctrl.debugMode = (ctrl.debugMode + 1u) % 3u;
                    Lu::Core::SetShadowDebugMode(ctrl.debugMode);
                    const char* names[3] = {"Off", "Atlas PiP", "Cascade Tint"};
                    std::cout << "[Shadow2 Sec3] Debug Mode: " << names[ctrl.debugMode] << "\n";
                }
            });

        std::cout << "\n=== LuEngine ShadowStrategy2 — Section 3 (Spot Lights) ===\n"
                  << "  WASD + Mouse : Fly camera (watch spotlight rects resize & cull in Atlas PiP!)\n"
                  << "  [P]          : Pause / resume sweeping spotlights & obstacles\n"
                  << "  [1] [2] [3]  : Switch 4 / 8 / 16-tap Vogel-disk PCF\n"
                  << "  [D]          : Cycle Debug Overlay (Off -> Atlas PiP -> Cascade Tint)\n\n";
    }
};

} // namespace Shadow2Sec3Demo

int main() {
    Lu::App("LuEngine ShadowStrategy2 — Section 3: Spot Lights", false)
        .registerMeshPipe(Lu::GraphicsPipelineConfig{
            .name = "MeshPipe::PBR",
            .capacity = 100000,
            .vertexShader = "shader/mesh_basic.vert.spv",
            .fragmentShader = "shader/mesh_pbr.frag.spv"
        })
        .registerShape("Mesh::Cube", Lu::Shape::Cube{.halfSize = glm::vec3(0.5f)})
        .registerShape("Mesh::Sphere", Lu::Shape::Sphere{.radius = 0.6f, .latitudes = 24, .longitudes = 32})
        .registerShape("Mesh::Cylinder", Lu::Shape::Cylinder{.radius = 0.5f, .halfHeight = 0.5f, .segments = 24})
        .importModule<Shadow2Sec3Demo::SpotLightShadowModule>()
        .run();
}
