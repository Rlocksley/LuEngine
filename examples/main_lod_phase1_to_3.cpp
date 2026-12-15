#include "App.hpp"
#include "Shape.hpp"
#include "LodBuilder.hpp"
#include "ResourceHelpers.hpp"
#include "component/Transform.hpp"
#include "component/TransformGpu.hpp"
#include "component/Static.hpp"
#include "component/Mesh.hpp"
#include "component/Material.hpp"
#include "component/Light.hpp"
#include "component/InputState.hpp"
#include "FlyingCamera.hpp"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <string>
#include <vector>

namespace LodDemo {

// Builds a detailed procedural displaced-torus mesh (~24k triangles) to showcase meshoptimizer LOD0..LOD3.
struct DetailedTorusMesh {
    std::vector<Lu::Vertex::Mesh> vertices;
    std::vector<uint32_t> indices;

    static DetailedTorusMesh create(uint32_t majorSegs = 128, uint32_t minorSegs = 96,
                                    float majorR = 1.4f, float minorR = 0.52f) {
        DetailedTorusMesh mesh{};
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

                // Subtle sculpted ridges so silhouette & surface simplification are visually clear.
                const float ridge = 1.0f + 0.14f * std::sin(phi * 6.0f + theta * 3.0f)
                                         + 0.06f * std::cos(phi * 12.0f - theta * 5.0f);
                const float r = minorR * ridge;
                const float ringR = majorR + r * cosT;

                glm::vec3 pos(ringR * cosP, r * sinT, ringR * sinP);
                glm::vec3 center(majorR * cosP, 0.0f, majorR * sinP);
                glm::vec3 nrm = glm::normalize(pos - center);

                Lu::Vertex::Mesh vert{};
                vert.position = pos;
                vert.normal = nrm;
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

struct LodControlState {
    Lu::Core::LodConfig config{Lu::Core::LodConfig::FromPreset(Lu::Core::LodQualityPreset::High)};
};

struct LodPhase1To3Module {
    explicit LodPhase1To3Module(flecs::world& world) {
        world.import<Lu::Module::FlyingCamera>();

        // Start with Debug Colorize ON so LOD0(Green) -> LOD1(Yellow) -> LOD2(Orange) -> LOD3(Red)
        // bands are immediately visible down the gallery; press '2' to toggle pure PBR shading.
        LodControlState initialState{};
        initialState.config.debugColorizeLods = true;
        initialState.config.pixelErrorThreshold = 1.5f;
        world.set<LodControlState>(initialState);
        Lu::Assets::updateLodConfig(world, initialState.config);

        // Register custom high-poly sculpted torus (~24,576 tris) and print generated LOD stats.
        const DetailedTorusMesh torusData = DetailedTorusMesh::create(128, 96);
        {
            const auto preview = Lu::Core::LodBuilder::buildMeshLods(torusData.vertices, torusData.indices);
            std::cout << "\n=== LuEngine Tier 1 LOD (Phases 1-3) Visual Demo ===\n";
            std::cout << "SculptedTorus generated " << preview.slices.size() << " LOD level(s) (shared VB: "
                      << preview.vertices.size() << " verts):\n";
            for (size_t i = 0; i < preview.slices.size(); ++i) {
                const auto& s = preview.slices[i];
                std::cout << "  LOD" << i << ": " << (s.indexCount / 3u) << " tris, objectError=" << s.error << "\n";
            }
            std::cout << "Controls (WASD + Mouse to fly):\n"
                      << "  [1] Toggle LOD On/Off (maxLods 4 vs 1)\n"
                      << "  [2] Toggle LOD Debug Colors (Green=0, Yellow=1, Orange=2, Red=3)\n"
                      << "  [3]/[4] Decrease / Increase pixelErrorThreshold\n"
                      << "  [H] Toggle Hysteresis On/Off\n"
                      << "  [5]/[6]/[7]/[8] Force LOD0/1/2/3   |   [0] Auto SSE\n\n";
        }
        const auto torusMesh = Lu::Assets::registerMeshGeometry(
            world, "Mesh::SculptedTorus", torusData.vertices, torusData.indices);

        // Flying camera looking straight down the depth gallery
        world.entity("Flying Camera")
            .set(Lu::Component::FlyingCamera{
                .position = glm::vec3(0.0f, 5.5f, 12.0f),
                .angle = Lu::Component::FlyingCamera::lookAt(
                    glm::vec3(0.0f, 5.5f, 12.0f),
                    glm::vec3(0.0f, 2.0f, -60.0f)),
                .speed = 24.0f,
                .rotationSpeed = 0.004f,
                .fov = glm::radians(60.0f),
                .nearClip = 0.1f,
                .farClip = 450.0f
            })
            .add<Lu::Component::Transform>();

        const auto cubeMesh = world.lookup("Mesh::Cube");
        const auto hiSphereMesh = world.lookup("Mesh::HiSphere");
        const auto pbrPipe = world.lookup("MeshPipe::PBR");

        // Ground runway (cube has 12 tris -> stays single-LOD automatically)
        {
            auto ground = world.entity("GalleryFloor")
                .add<Lu::Component::Static>()
                .set<Lu::Component::Transform>({
                    glm::vec3(0.0f, -0.5f, -110.0f),
                    0.0f,
                    glm::vec3(0.0f, 1.0f, 0.0f),
                    glm::vec3(70.0f, 1.0f, 280.0f)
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

        // Depth gallery: 24 rows from z = 0 m to z = -230 m, 5 columns wide (120 high-poly meshes)
        for (int row = 0; row < 24; ++row) {
            const float z = -static_cast<float>(row) * 10.0f;
            for (int col = -2; col <= 2; ++col) {
                const float x = static_cast<float>(col) * 8.5f;
                const bool useTorus = ((row + col) & 1) == 0;

                auto ent = world.entity(("LodItem_" + std::to_string(row) + "_" + std::to_string(col)).c_str())
                    .add<Lu::Component::Static>()
                    .set<Lu::Component::Transform>({
                        glm::vec3(x, 2.3f, z),
                        0.35f * static_cast<float>(col),
                        glm::vec3(0.0f, 1.0f, 0.0f),
                        glm::vec3(1.0f)
                    })
                    .add<Lu::Component::TransformGpu>();

                world.entity()
                    .set(flecs::Parent{ent})
                    .set(Lu::Component::Mesh{
                        .mesh = useTorus ? torusMesh : hiSphereMesh,
                        .pipeline = pbrPipe,
                        .castShadows = true
                    })
                    .set(Lu::Component::Material{
                        .albedo = useTorus
                            ? glm::vec4(0.82f, 0.72f, 0.56f, 1.0f)
                            : glm::vec4(0.58f, 0.74f, 0.88f, 1.0f),
                        .ambient = glm::vec4(0.07f, 0.08f, 0.10f, 1.0f),
                        .roughness = useTorus ? 0.38f : 0.28f,
                        .metallic = useTorus ? 0.45f : 0.25f
                    });
            }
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

        // Live LOD hotkey controller
        world.system<LodControlState, const Lu::Component::InputState>("LodHotkeySystem")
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
                    std::cout << "[LOD] maxLods=" << cfg.maxLods
                              << " debugColor=" << (cfg.debugColorizeLods ? "ON" : "OFF")
                              << " pxErr=" << cfg.pixelErrorThreshold
                              << " hyst=" << (cfg.enableHysteresis ? "ON" : "OFF")
                              << " forced=" << (cfg.forcedLod == 0xFFFFFFFFu ? "AUTO" : std::to_string(cfg.forcedLod))
                              << "\n";
                }
            });
    }
};

} // namespace LodDemo

int main() {
    Lu::App("LuEngine Tier 1 LOD — Phases 1-3 Visual Demo", false)
        .registerMeshPipe(Lu::GraphicsPipelineConfig{
            .name = "MeshPipe::PBR",
            .capacity = 100000,
            .vertexShader = "shader/mesh_basic.vert.spv",
            .fragmentShader = "shader/mesh_pbr.frag.spv"
        })
        .registerShape("Mesh::Cube", Lu::Shape::Cube{.halfSize = glm::vec3(0.5f)})
        .registerShape("Mesh::HiSphere", Lu::Shape::Sphere{.radius = 1.45f, .latitudes = 64, .longitudes = 96})
        .importModule<LodDemo::LodPhase1To3Module>()
        .run();
}
