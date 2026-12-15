#include "App.hpp"
#include "Shape.hpp"
#include "LodBuilder.hpp"
#include "ResourceHelpers.hpp"
#include "FlyingCamera.hpp"
#include "component/Transform.hpp"
#include "component/TransformGpu.hpp"
#include "component/Static.hpp"
#include "component/Mesh.hpp"
#include "component/Material.hpp"
#include "component/Light.hpp"
#include "component/InputState.hpp"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <string>
#include <vector>

namespace LodCrossFadeDemo {

// High-poly sculpted torus (~24,576 tris) so LOD0->LOD1->LOD2->LOD3 cross-fade is easy to inspect.
struct SculptedTorus {
    std::vector<Lu::Vertex::Mesh> vertices;
    std::vector<uint32_t> indices;

    static SculptedTorus create(uint32_t majorSegs = 128, uint32_t minorSegs = 96,
                                float majorR = 1.5f, float minorR = 0.55f) {
        SculptedTorus mesh{};
        mesh.vertices.reserve(static_cast<size_t>(majorSegs + 1) * (minorSegs + 1));
        mesh.indices.reserve(static_cast<size_t>(majorSegs) * minorSegs * 6);

        constexpr float kTwoPi = 6.28318530718f;
        for (uint32_t i = 0; i <= majorSegs; ++i) {
            const float u = static_cast<float>(i) / static_cast<float>(majorSegs);
            const float phi = u * kTwoPi;
            const float cosP = std::cos(phi);
            const float sinP = std::sin(phi);

            for (uint32_t j = 0; j <= minorSegs; ++j) {
                const float v = static_cast<float>(j) / static_cast<float>(minorSegs);
                const float theta = v * kTwoPi;
                const float cosT = std::cos(theta);
                const float sinT = std::sin(theta);

                const float ridge = 1.0f + 0.16f * std::sin(phi * 7.0f + theta * 3.0f)
                                         + 0.07f * std::cos(phi * 13.0f - theta * 5.0f);
                const float r = minorR * ridge;
                const float ringR = majorR + r * cosT;

                glm::vec3 pos(ringR * cosP, r * sinT, ringR * sinP);
                glm::vec3 center(majorR * cosP, 0.0f, majorR * sinP);

                Lu::Vertex::Mesh vert{};
                vert.position = pos;
                vert.normal = glm::normalize(pos - center);
                vert.color = glm::vec4(1.0f);
                vert.texCoord = glm::vec2(u * 4.0f, v * 2.0f);
                mesh.vertices.push_back(vert);
            }
        }

        const uint32_t stride = minorSegs + 1;
        for (uint32_t i = 0; i < majorSegs; ++i) {
            for (uint32_t j = 0; j < minorSegs; ++j) {
                const uint32_t a = i * stride + j;
                const uint32_t b = (i + 1) * stride + j;
                const uint32_t c = (i + 1) * stride + (j + 1);
                const uint32_t d = i * stride + (j + 1);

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

struct CrossFadeControlState {
    Lu::Core::LodConfig config{Lu::Core::LodConfig::FromPreset(Lu::Core::LodQualityPreset::High)};
    bool autoDolly{true};
    bool slowMoFade{false};
    float dollyTime{0.0f};
};

struct OscillatingProp {
    float x{0.0f};
    float y{2.5f};
    float baseZ{-18.0f};
    float ampZ{16.0f};
    float phase{0.0f};
};

struct LodPhase7CrossFadeModule {
    explicit LodPhase7CrossFadeModule(flecs::world& world) {
        world.import<Lu::Module::FlyingCamera>();

        CrossFadeControlState initState{};
        initState.config.enableCrossFade = true;
        initState.config.crossFadeDuration = 0.65f;
        initState.config.debugColorizeLods = true; // Shows complementary Bayer dissolve clearly
        initState.config.pixelErrorThreshold = 2.5f; // Closer LOD thresholds so transitions happen right in front of you
        world.set<CrossFadeControlState>(initState);
        Lu::Assets::updateLodConfig(world, initState.config);

        const SculptedTorus torusData = SculptedTorus::create(128, 96);
        const auto torusMesh = Lu::Assets::registerMeshGeometry(
            world, "Mesh::CrossFadeTorus", torusData.vertices, torusData.indices);

        std::cout << "\n=== LuEngine Tier 1 LOD (Phase 7: Screen-Door Dithered Cross-Fade) Visual Demo ===\n"
                  << "Sculpted tori smoothly glide across LOD0<->LOD1<->LOD2<->LOD3 boundaries.\n"
                  << "Controls (WASD + Mouse to fly):\n"
                  << "  [C] Toggle Screen-Door Cross-Fade vs. Instant+Hysteresis\n"
                  << "  [S] Toggle Fast Fade (0.25s) vs. Slow-Motion Bayer Inspection (2.0s)\n"
                  << "  [2] Toggle LOD Debug Colors (Green=0, Yellow=1, Orange=2, Red=3) vs. Pure PBR\n"
                  << "  [Space] Pause / Resume automatic oscillation\n"
                  << "  [3]/[4] Decrease / Increase pixelErrorThreshold\n\n";

        world.entity("Flying Camera")
            .set(Lu::Component::FlyingCamera{
                .position = glm::vec3(0.0f, 4.2f, 10.0f),
                .angle = Lu::Component::FlyingCamera::lookAt(
                    glm::vec3(0.0f, 4.2f, 10.0f),
                    glm::vec3(0.0f, 2.2f, -20.0f)),
                .speed = 18.0f,
                .rotationSpeed = 0.004f,
                .fov = glm::radians(60.0f),
                .nearClip = 0.1f,
                .farClip = 350.0f
            })
            .add<Lu::Component::Transform>();

        const auto cubeMesh = world.lookup("Mesh::Cube");
        const auto pbrPipe = world.lookup("MeshPipe::PBR");

        // Static floor
        {
            auto ground = world.entity("CrossFadeFloor")
                .add<Lu::Component::Static>()
                .set<Lu::Component::Transform>({
                    glm::vec3(0.0f, -0.5f, -40.0f),
                    0.0f,
                    glm::vec3(0.0f, 1.0f, 0.0f),
                    glm::vec3(80.0f, 1.0f, 140.0f)
                })
                .add<Lu::Component::TransformGpu>();

            world.entity()
                .set(flecs::Parent{ground})
                .set(Lu::Component::Mesh{.mesh = cubeMesh, .pipeline = pbrPipe, .castShadows = true})
                .set(Lu::Component::Material{
                    .albedo = glm::vec4(0.32f, 0.34f, 0.38f, 1.0f),
                    .ambient = glm::vec4(0.06f, 0.07f, 0.09f, 1.0f),
                    .roughness = 0.85f,
                    .metallic = 0.0f
                });
        }

        // 5 columns of smoothly oscillating tori gliding across LOD0/1/2/3 boundaries
        for (int col = -2; col <= 2; ++col) {
            const float x = static_cast<float>(col) * 5.8f;
            const float phase = static_cast<float>(col + 2) * 0.65f;

            auto ent = world.entity(("CrossFadeTorus_" + std::to_string(col)).c_str())
                .set<Lu::Component::Transform>({
                    glm::vec3(x, 2.5f, -15.0f),
                    0.0f,
                    glm::vec3(0.0f, 1.0f, 0.0f),
                    glm::vec3(1.0f)
                })
                .add<Lu::Component::TransformGpu>()
                .set<OscillatingProp>({
                    .x = x,
                    .y = 2.5f,
                    .baseZ = -22.0f,
                    .ampZ = 19.0f,
                    .phase = phase
                });

            world.entity()
                .set(flecs::Parent{ent})
                .set(Lu::Component::Mesh{.mesh = torusMesh, .pipeline = pbrPipe, .castShadows = true})
                .set(Lu::Component::Material{
                    .albedo = glm::vec4(0.84f, 0.72f, 0.54f, 1.0f),
                    .ambient = glm::vec4(0.07f, 0.08f, 0.10f, 1.0f),
                    .roughness = 0.35f,
                    .metallic = 0.40f
                });
        }

        // Directional Sun Light
        {
            const glm::vec3 sunDir = glm::normalize(glm::vec3(-0.45f, -0.82f, -0.35f));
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
                    .color = glm::vec3(1.0f, 0.96f, 0.90f),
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

        // Smooth prop motion across LOD boundaries
        world.system<Lu::Component::Transform, const OscillatingProp>("OscillatingPropSystem")
            .each([](flecs::iter& it, size_t, Lu::Component::Transform& t, const OscillatingProp& p) {
                const auto* ctrl = it.world().try_get<CrossFadeControlState>();
                if (!ctrl) return;
                const float tm = ctrl->dollyTime;
                const float z = p.baseZ + std::sin(tm * 0.65f + p.phase) * p.ampZ;
                t.position = glm::vec3(p.x, p.y, z);
                t.rotation = glm::angleAxis(tm * 0.45f + p.phase, glm::vec3(0.0f, 1.0f, 0.0f));
            });

        // Hotkey & clock controller
        world.system<CrossFadeControlState, const Lu::Component::InputState>("CrossFadeHotkeySystem")
            .each([](flecs::iter& it, size_t, CrossFadeControlState& state, const Lu::Component::InputState& input) {
                if (state.autoDolly) {
                    state.dollyTime += it.delta_time();
                }

                bool changed = false;
                auto& cfg = state.config;

                if (input.wasKeyPressedThisFrame(Lu::KeyCode::keyC)) {
                    cfg.enableCrossFade = !cfg.enableCrossFade;
                    changed = true;
                }
                if (input.wasKeyPressedThisFrame(Lu::KeyCode::keyS)) {
                    state.slowMoFade = !state.slowMoFade;
                    cfg.crossFadeDuration = state.slowMoFade ? 2.0f : 0.25f;
                    changed = true;
                }
                if (input.wasKeyPressedThisFrame(Lu::KeyCode::key2)) {
                    cfg.debugColorizeLods = !cfg.debugColorizeLods;
                    changed = true;
                }
                if (input.wasKeyPressedThisFrame(Lu::KeyCode::keySpace)) {
                    state.autoDolly = !state.autoDolly;
                    std::cout << "[CrossFade] Motion: " << (state.autoDolly ? "RUNNING" : "PAUSED") << "\n";
                }
                if (input.wasKeyPressedThisFrame(Lu::KeyCode::key3)) {
                    cfg.pixelErrorThreshold = std::max(0.25f, cfg.pixelErrorThreshold * 0.75f);
                    changed = true;
                }
                if (input.wasKeyPressedThisFrame(Lu::KeyCode::key4)) {
                    cfg.pixelErrorThreshold = std::min(12.0f, cfg.pixelErrorThreshold * 1.333f);
                    changed = true;
                }

                if (changed) {
                    auto w = it.world();
                    Lu::Assets::updateLodConfig(w, cfg);
                    std::cout << "[CrossFade] enableCrossFade=" << (cfg.enableCrossFade ? "ON" : "OFF")
                              << " duration=" << cfg.crossFadeDuration << "s"
                              << " debugColor=" << (cfg.debugColorizeLods ? "ON" : "OFF")
                              << " pxErr=" << cfg.pixelErrorThreshold << "\n";
                }
            });
    }
};

} // namespace LodCrossFadeDemo

int main() {
    Lu::App("LuEngine Tier 1 LOD — Phase 7 (Screen-Door Cross-Fade Visual Demo)", false)
        .registerMeshPipe(Lu::GraphicsPipelineConfig{
            .name = "MeshPipe::PBR",
            .capacity = 100000,
            .vertexShader = "shader/mesh_basic.vert.spv",
            .fragmentShader = "shader/mesh_pbr.frag.spv"
        })
        .registerShape("Mesh::Cube", Lu::Shape::Cube{.halfSize = glm::vec3(0.5f)})
        .importModule<LodCrossFadeDemo::LodPhase7CrossFadeModule>()
        .run();
}
