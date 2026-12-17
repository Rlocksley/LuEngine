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

namespace Shadow2Sec2Demo {

struct OrbitingCaster {
    glm::vec3 center{0.0f};
    float radius{5.0f};
    float speed{0.8f};
    float phase{0.0f};
    float bobAmp{0.8f};
    float bobSpeed{1.5f};
    float spinSpeed{1.2f};
};

struct SpinningBar {
    float speed{0.85f};
};

struct SunOrbitTag {
    float angle{0.65f};
    float speed{0.25f};
    bool paused{false};
};

struct ControlState {
    uint32_t debugMode{0u};
    uint32_t pcfTaps{16u};
    bool sunPaused{false};
};

struct DirectionalShadowModule {
    explicit DirectionalShadowModule(flecs::world& world) {
        world.import<Lu::Module::FlyingCamera>();

        world.entity("ShadowControl")
            .set(ControlState{});

        // Flying camera overlooking the 250 m monument avenue.
        world.entity("Flying Camera")
            .set(Lu::Component::FlyingCamera{
                .position = glm::vec3(0.0f, 11.0f, 22.0f),
                .angle = Lu::Component::FlyingCamera::lookAt(
                    glm::vec3(0.0f, 11.0f, 22.0f),
                    glm::vec3(0.0f, 2.0f, -20.0f)),
                .speed = 18.0f,
                .rotationSpeed = 0.004f,
                .fov = glm::radians(60.0f),
                .nearClip = 0.1f,
                .farClip = 450.0f
            })
            .add<Lu::Component::Transform>();

        const auto cubeMesh = world.lookup("Mesh::Cube");
        const auto sphereMesh = world.lookup("Mesh::Sphere");
        const auto cylMesh = world.lookup("Mesh::Cylinder");
        const auto pbrPipe = world.lookup("MeshPipe::PBR");

        auto spawnStaticBox = [&](const std::string& name, glm::vec3 pos, glm::vec3 scale,
                                  glm::vec4 albedo, float roughness = 0.7f, float metallic = 0.05f) {
            auto t = world.entity(name.c_str())
                .add<Lu::Component::Static>()
                .set<Lu::Component::Transform>({pos, 0.0f, glm::vec3(0.0f, 1.0f, 0.0f), scale})
                .add<Lu::Component::TransformGpu>();

            world.entity()
                .set(flecs::Parent{t})
                .set(Lu::Component::Mesh{.mesh = cubeMesh, .pipeline = pbrPipe, .castShadows = true})
                .set(Lu::Component::Material{
                    .albedo = albedo,
                    .ambient = glm::vec4(0.06f, 0.07f, 0.09f, 1.0f),
                    .roughness = roughness,
                    .metallic = metallic
                });
        };

        // 1. Large ground plane spanning 500 m x 500 m
        spawnStaticBox("GroundFloor", glm::vec3(0.0f, -0.5f, -100.0f), glm::vec3(500.0f, 1.0f, 500.0f),
                       glm::vec4(0.56f, 0.58f, 0.61f, 1.0f), 0.88f, 0.0f);

        // 2. Monument avenue of arches & pillars stretching from z = 0 m to z = -220 m (tests all 4 CSM cascades)
        for (int row = 0; row < 12; ++row) {
            const float z = -static_cast<float>(row) * 20.0f;
            for (int side : {-1, 1}) {
                const float x = static_cast<float>(side) * 9.5f;
                auto pillar = world.entity(("Pillar_" + std::to_string(row) + "_" + std::to_string(side)).c_str())
                    .add<Lu::Component::Static>()
                    .set<Lu::Component::Transform>({glm::vec3(x, 4.0f, z), 0.0f, glm::vec3(0.0f, 1.0f, 0.0f), glm::vec3(1.4f, 8.0f, 1.4f)})
                    .add<Lu::Component::TransformGpu>();

                world.entity()
                    .set(flecs::Parent{pillar})
                    .set(Lu::Component::Mesh{.mesh = cylMesh, .pipeline = pbrPipe, .castShadows = true})
                    .set(Lu::Component::Material{
                        .albedo = glm::vec4(0.76f, 0.72f, 0.64f, 1.0f),
                        .ambient = glm::vec4(0.06f, 0.07f, 0.09f, 1.0f),
                        .roughness = 0.72f,
                        .metallic = 0.05f
                    });
            }
            // Cross-arch lintel every second row
            if (row % 2 == 0) {
                spawnStaticBox("ArchLintel_" + std::to_string(row),
                               glm::vec3(0.0f, 8.4f, z), glm::vec3(21.5f, 1.0f, 1.8f),
                               glm::vec4(0.68f, 0.64f, 0.56f, 1.0f), 0.78f, 0.05f);
            }
        }

        // Foreground stepped pedestal & contact-shadow test blocks
        spawnStaticBox("PedestalBase", glm::vec3(0.0f, 0.4f, 0.0f), glm::vec3(5.0f, 0.8f, 5.0f),
                       glm::vec4(0.46f, 0.49f, 0.54f, 1.0f), 0.6f, 0.1f);
        spawnStaticBox("Stair1", glm::vec3(0.0f, 0.25f, 5.0f), glm::vec3(4.0f, 0.5f, 1.2f),
                       glm::vec4(0.58f, 0.55f, 0.50f, 1.0f), 0.75f, 0.0f);
        spawnStaticBox("Stair2", glm::vec3(0.0f, 0.55f, 3.8f), glm::vec3(4.0f, 0.5f, 1.2f),
                       glm::vec4(0.58f, 0.55f, 0.50f, 1.0f), 0.75f, 0.0f);

        // 3. Dynamic orbiting spheres & cubes + spinning crossbar
        for (int i = 0; i < 8; ++i) {
            const float phase = static_cast<float>(i) * (6.2831853f / 8.0f);
            const bool isSphere = (i % 2 == 0);
            auto dyn = world.entity(("DynamicCaster_" + std::to_string(i)).c_str())
                .set<Lu::Component::Transform>({glm::vec3(0.0f, 3.5f, 0.0f), 0.0f, glm::vec3(0.0f, 1.0f, 0.0f), glm::vec3(1.25f)})
                .add<Lu::Component::TransformGpu>()
                .set<OrbitingCaster>({
                    .center = glm::vec3(0.0f, 3.5f, -static_cast<float>(i / 4) * 28.0f),
                    .radius = 5.5f + static_cast<float>(i % 2) * 2.5f,
                    .speed = 0.6f + 0.15f * static_cast<float>(i % 3),
                    .phase = phase,
                    .bobAmp = 1.1f,
                    .bobSpeed = 1.3f + 0.2f * static_cast<float>(i),
                    .spinSpeed = 1.2f
                });

            world.entity()
                .set(flecs::Parent{dyn})
                .set(Lu::Component::Mesh{.mesh = isSphere ? sphereMesh : cubeMesh, .pipeline = pbrPipe, .castShadows = true})
                .set(Lu::Component::Material{
                    .albedo = isSphere
                        ? glm::vec4(0.86f, 0.30f, 0.24f, 1.0f)
                        : glm::vec4(0.24f, 0.62f, 0.88f, 1.0f),
                    .ambient = glm::vec4(0.06f, 0.07f, 0.09f, 1.0f),
                    .roughness = 0.35f,
                    .metallic = 0.3f
                });
        }

        {
            auto bar = world.entity("DynamicSpinningBar")
                .set<Lu::Component::Transform>({glm::vec3(0.0f, 5.4f, 0.0f), 0.0f, glm::vec3(0.0f, 1.0f, 0.0f), glm::vec3(8.5f, 0.5f, 0.5f)})
                .add<Lu::Component::TransformGpu>()
                .set<SpinningBar>({.speed = 0.85f});

            world.entity()
                .set(flecs::Parent{bar})
                .set(Lu::Component::Mesh{.mesh = cubeMesh, .pipeline = pbrPipe, .castShadows = true})
                .set(Lu::Component::Material{
                    .albedo = glm::vec4(0.92f, 0.72f, 0.22f, 1.0f),
                    .ambient = glm::vec4(0.06f, 0.07f, 0.09f, 1.0f),
                    .roughness = 0.3f,
                    .metallic = 0.75f
                });
        }

        // 4. Orbiting Shadow-Casting Directional Sun Light (4 CSM cascades)
        {
            const glm::vec3 sunDir = glm::normalize(glm::vec3(-0.55f, -0.75f, -0.35f));
            Lu::Component::Transform sunT{};
            sunT.position = glm::vec3(0.0f, 50.0f, 0.0f);
            sunT.rotation = glm::quatLookAtRH(sunDir, glm::vec3(0.0f, 1.0f, 0.0f));

            auto sunEntity = world.entity("SunTransform")
                .set<Lu::Component::Transform>(sunT)
                .add<Lu::Component::TransformGpu>()
                .set<SunOrbitTag>({});

            world.entity("SunLight")
                .set(flecs::Parent{sunEntity})
                .set(Lu::Component::Light{
                    .type = Lu::LightType::Directional,
                    .color = glm::vec3(1.0f, 0.96f, 0.88f),
                    .intensity = 2.8f,
                    .castShadows = true
                })
                .set(Lu::Component::ShadowSettings{
                    .sourceRadius = 0.04f,
                    .normalBias = 1.0f,
                    .depthBias = 0.0005f,
                    .maxShadowDistance = 280.0f,
                    .staticCacheEnabled = true
                });
        }

        // Animation systems
        world.system<Lu::Component::Transform, const OrbitingCaster>("OrbitingCasterSystem")
            .each([](flecs::iter& it, size_t, Lu::Component::Transform& t, const OrbitingCaster& o) {
                const float elapsed = it.world().get_info()->world_time_total;
                const float angle = o.phase + elapsed * o.speed;
                t.position = o.center + glm::vec3(
                    std::cos(angle) * o.radius,
                    std::sin(elapsed * o.bobSpeed + o.phase) * o.bobAmp,
                    std::sin(angle) * o.radius);
                t.rotation = glm::angleAxis(elapsed * o.spinSpeed + o.phase, glm::normalize(glm::vec3(0.4f, 1.0f, 0.2f)));
            });

        world.system<Lu::Component::Transform, const SpinningBar>("SpinningBarSystem")
            .each([](flecs::iter& it, size_t, Lu::Component::Transform& t, const SpinningBar& b) {
                const float elapsed = it.world().get_info()->world_time_total;
                t.rotation = glm::angleAxis(elapsed * b.speed, glm::vec3(0.0f, 1.0f, 0.0f));
            });

        world.system<Lu::Component::Transform, SunOrbitTag>("SunOrbitSystem")
            .each([](flecs::iter& it, size_t, Lu::Component::Transform& t, SunOrbitTag& s) {
                if (!s.paused) {
                    s.angle += it.delta_time() * s.speed;
                }
                const float elev = 0.45f + 0.35f * (0.5f + 0.5f * std::sin(s.angle * 0.6f));
                const glm::vec3 sunDir = glm::normalize(glm::vec3(
                    std::cos(s.angle) * (1.0f - elev * 0.5f),
                    -elev,
                    std::sin(s.angle) * (1.0f - elev * 0.5f)
                ));
                t.rotation = glm::quatLookAtRH(sunDir, glm::vec3(0.0f, 1.0f, 0.0f));
            });

        // Keyboard controls: [P]=pause sun, [1]/[2]/[3]=4/8/16-tap PCF, [D]=cycle debug mode
        world.system<ControlState, const Lu::Component::InputState>("Shadow2Sec2HotkeySystem")
            .each([](flecs::iter& it, size_t, ControlState& ctrl, const Lu::Component::InputState& input) {
                if (input.wasKeyPressedThisFrame(Lu::KeyCode::keyP)) {
                    ctrl.sunPaused = !ctrl.sunPaused;
                    if (auto sun = it.world().lookup("SunTransform"); sun.is_valid() && sun.has<SunOrbitTag>()) {
                        sun.get_mut<SunOrbitTag>().paused = ctrl.sunPaused;
                    }
                    std::cout << "[Shadow2 Sec2] Sun orbit: " << (ctrl.sunPaused ? "PAUSED" : "RUNNING") << "\n";
                }
                if (input.wasKeyPressedThisFrame(Lu::KeyCode::key1)) {
                    ctrl.pcfTaps = 4u;
                    Lu::Core::SetShadowPcfTapOverride(4u);
                    std::cout << "[Shadow2 Sec2] Vogel PCF: 4 taps\n";
                }
                if (input.wasKeyPressedThisFrame(Lu::KeyCode::key2)) {
                    ctrl.pcfTaps = 8u;
                    Lu::Core::SetShadowPcfTapOverride(8u);
                    std::cout << "[Shadow2 Sec2] Vogel PCF: 8 taps\n";
                }
                if (input.wasKeyPressedThisFrame(Lu::KeyCode::key3)) {
                    ctrl.pcfTaps = 16u;
                    Lu::Core::SetShadowPcfTapOverride(16u);
                    std::cout << "[Shadow2 Sec2] Vogel PCF: 16 taps\n";
                }
                if (input.wasKeyPressedThisFrame(Lu::KeyCode::keyD)) {
                    ctrl.debugMode = (ctrl.debugMode + 1u) % 3u;
                    Lu::Core::SetShadowDebugMode(ctrl.debugMode);
                    const char* names[3] = {"Off", "Atlas PiP", "Cascade Tint"};
                    std::cout << "[Shadow2 Sec2] Debug Mode: " << names[ctrl.debugMode] << "\n";
                }
            });

        std::cout << "\n=== LuEngine ShadowStrategy2 — Section 2 (Directional CSM) ===\n"
                  << "  WASD + Mouse : Fly camera\n"
                  << "  [P]          : Pause / resume sun orbit\n"
                  << "  [1] [2] [3]  : Switch 4 / 8 / 16-tap Vogel-disk PCF\n"
                  << "  [D]          : Cycle Debug Overlay (Off -> Atlas PiP -> Cascade Tint)\n\n";
    }
};

} // namespace Shadow2Sec2Demo

int main() {
    Lu::App("LuEngine ShadowStrategy2 — Section 2: Directional CSM", false)
        .registerMeshPipe(Lu::GraphicsPipelineConfig{
            .name = "MeshPipe::PBR",
            .capacity = 100000,
            .vertexShader = "shader/mesh_basic.vert.spv",
            .fragmentShader = "shader/mesh_pbr.frag.spv"
        })
        .registerShape("Mesh::Cube", Lu::Shape::Cube{.halfSize = glm::vec3(0.5f)})
        .registerShape("Mesh::Sphere", Lu::Shape::Sphere{.radius = 0.6f, .latitudes = 24, .longitudes = 32})
        .registerShape("Mesh::Cylinder", Lu::Shape::Cylinder{.radius = 0.5f, .halfHeight = 0.5f, .segments = 24})
        .importModule<Shadow2Sec2Demo::DirectionalShadowModule>()
        .run();
}
