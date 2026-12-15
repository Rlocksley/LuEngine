#include "App.hpp"
#include "Shape.hpp"
#include "LodBuilder.hpp"
#include "ResourceHelpers.hpp"
#include "FlyingCamera.hpp"
#include "component/Transform.hpp"
#include "component/TransformGpu.hpp"
#include "component/Static.hpp"
#include "component/Mesh.hpp"
#include "component/MultiMesh.hpp"
#include "component/Material.hpp"
#include "component/Light.hpp"
#include "component/InputState.hpp"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <string>
#include <vector>

namespace LodMultiMeshDemo {

// Builds a sculpted rocky boulder mesh (~12,288 triangles) for chunked MultiMesh LOD showcase.
struct SculptedBoulderMesh {
    std::vector<Lu::Vertex::Mesh> vertices;
    std::vector<uint32_t> indices;

    static SculptedBoulderMesh create(uint32_t lat = 64, uint32_t lon = 96, float radius = 1.35f) {
        SculptedBoulderMesh mesh{};
        mesh.vertices.reserve(static_cast<size_t>(lat + 1) * (lon + 1));
        mesh.indices.reserve(static_cast<size_t>(lat) * lon * 6);

        constexpr float kPi = 3.14159265359f;
        constexpr float kTwoPi = 6.28318530718f;

        for (uint32_t y = 0; y <= lat; ++y) {
            const float v = static_cast<float>(y) / static_cast<float>(lat);
            const float theta = v * kPi;
            const float sinT = std::sin(theta);
            const float cosT = std::cos(theta);

            for (uint32_t x = 0; x <= lon; ++x) {
                const float u = static_cast<float>(x) / static_cast<float>(lon);
                const float phi = u * kTwoPi;
                const glm::vec3 dir(sinT * std::cos(phi), cosT, sinT * std::sin(phi));

                // Multi-frequency rocky displacement so LOD simplification is clearly meaningful.
                const float disp = 1.0f
                    + 0.16f * std::sin(dir.x * 4.5f + dir.y * 3.2f)
                    + 0.10f * std::cos(dir.z * 6.0f - dir.x * 5.0f)
                    + 0.05f * std::sin((dir.x + dir.y + dir.z) * 11.0f);

                glm::vec3 pos = dir * (radius * disp);
                pos.y *= 1.15f;

                Lu::Vertex::Mesh vert{};
                vert.position = pos;
                vert.normal = glm::normalize(dir);
                vert.color = glm::vec4(1.0f);
                vert.texCoord = glm::vec2(u * 2.0f, v * 2.0f);
                mesh.vertices.push_back(vert);
            }
        }

        const uint32_t stride = lon + 1;
        for (uint32_t y = 0; y < lat; ++y) {
            for (uint32_t x = 0; x < lon; ++x) {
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

struct LodControlState {
    Lu::Core::LodConfig config{Lu::Core::LodConfig::FromPreset(Lu::Core::LodQualityPreset::High)};
};

struct LodPhase5MultiMeshModule {
    explicit LodPhase5MultiMeshModule(flecs::world& world) {
        world.import<Lu::Module::FlyingCamera>();

        // Start with Debug Colorize ON so concentric chunk LOD rings (Green/Yellow/Orange/Red) are obvious.
        LodControlState initialState{};
        initialState.config.debugColorizeLods = true;
        initialState.config.pixelErrorThreshold = 1.5f;
        world.set<LodControlState>(initialState);
        Lu::Assets::updateLodConfig(world, initialState.config);

        const SculptedBoulderMesh boulderData = SculptedBoulderMesh::create(64, 96);
        {
            const auto preview = Lu::Core::LodBuilder::buildMeshLods(boulderData.vertices, boulderData.indices);
            std::cout << "\n=== LuEngine Tier 1 LOD (Phase 5: MultiMeshPackage) Visual Demo ===\n";
            std::cout << "144 spatial MultiMesh chunks x 16 boulders = 2,304 high-poly instances.\n";
            std::cout << "SculptedBoulder generated " << preview.slices.size() << " LOD level(s) (shared VB: "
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
        const auto boulderMesh = Lu::Assets::registerMeshGeometry(
            world, "Mesh::SculptedBoulder", boulderData.vertices, boulderData.indices);

        // Elevated flying camera overlooking the entire 12x12 chunked boulder field
        world.entity("Flying Camera")
            .set(Lu::Component::FlyingCamera{
                .position = glm::vec3(0.0f, 16.0f, 32.0f),
                .angle = Lu::Component::FlyingCamera::lookAt(
                    glm::vec3(0.0f, 16.0f, 32.0f),
                    glm::vec3(0.0f, 1.0f, -90.0f)),
                .speed = 32.0f,
                .rotationSpeed = 0.004f,
                .fov = glm::radians(60.0f),
                .nearClip = 0.1f,
                .farClip = 600.0f
            })
            .add<Lu::Component::Transform>();

        const auto cubeMesh = world.lookup("Mesh::Cube");
        const auto pbrPipe = world.lookup("MeshPipe::PBR");
        const auto multiMeshPipe = world.lookup("MultiMeshPipe::Basic");

        // Large static ground plane
        {
            auto ground = world.entity("FieldGround")
                .add<Lu::Component::Static>()
                .set<Lu::Component::Transform>({
                    glm::vec3(0.0f, -0.5f, -110.0f),
                    0.0f,
                    glm::vec3(0.0f, 1.0f, 0.0f),
                    glm::vec3(320.0f, 1.0f, 320.0f)
                })
                .add<Lu::Component::TransformGpu>();

            world.entity()
                .set(flecs::Parent{ground})
                .set(Lu::Component::Mesh{.mesh = cubeMesh, .pipeline = pbrPipe, .castShadows = true})
                .set(Lu::Component::Material{
                    .albedo = glm::vec4(0.30f, 0.34f, 0.30f, 1.0f),
                    .ambient = glm::vec4(0.06f, 0.07f, 0.08f, 1.0f),
                    .roughness = 0.88f,
                    .metallic = 0.0f
                });
        }

        // 12 x 12 spatial MultiMesh chunks (each 20m x 20m, 4x4 = 16 boulders per chunk)
        constexpr int kGridX = 12;
        constexpr int kGridZ = 12;
        constexpr float kChunkSize = 20.0f;

        for (int cz = 0; cz < kGridZ; ++cz) {
            for (int cx = 0; cx < kGridX; ++cx) {
                const float chunkX = (static_cast<float>(cx) - (static_cast<float>(kGridX) - 1.0f) * 0.5f) * kChunkSize;
                const float chunkZ = -static_cast<float>(cz) * kChunkSize;

                std::vector<Lu::Component::MultiMeshInstance> instances;
                instances.reserve(16);

                for (int iz = 0; iz < 4; ++iz) {
                    for (int ix = 0; ix < 4; ++ix) {
                        const uint32_t seed = static_cast<uint32_t>(cz * 1009 + cx * 97 + iz * 17 + ix * 5);
                        const float jx = (static_cast<float>((seed * 37u) % 100u) / 100.0f - 0.5f) * 2.4f;
                        const float jz = (static_cast<float>((seed * 73u) % 100u) / 100.0f - 0.5f) * 2.4f;
                        const float lx = (static_cast<float>(ix) - 1.5f) * 4.8f + jx;
                        const float lz = (static_cast<float>(iz) - 1.5f) * 4.8f + jz;
                        const float sc = 0.75f + (static_cast<float>((seed * 53u) % 100u) / 100.0f) * 0.55f;
                        const float yaw = static_cast<float>(seed % 360u) * 0.0174533f;

                        Lu::Component::MultiMeshInstance inst{};
                        inst.transform = Lu::Component::Transform(
                            glm::vec3(lx, sc * 1.1f, lz),
                            yaw,
                            glm::vec3(0.0f, 1.0f, 0.0f),
                            glm::vec3(sc));
                        const float tone = 0.52f + 0.18f * (static_cast<float>((seed * 29u) % 100u) / 100.0f);
                        inst.material = Lu::Component::Material{
                            .albedo = glm::vec4(tone, tone * 0.96f, tone * 0.90f, 1.0f),
                            .ambient = glm::vec4(0.08f, 0.09f, 0.10f, 1.0f),
                            .roughness = 0.78f,
                            .metallic = 0.05f
                        };
                        instances.push_back(inst);
                    }
                }

                auto chunkParent = world.entity(("BoulderChunk_" + std::to_string(cx) + "_" + std::to_string(cz)).c_str())
                    .add<Lu::Component::Static>()
                    .set<Lu::Component::Transform>({
                        glm::vec3(chunkX, 0.0f, chunkZ),
                        0.0f,
                        glm::vec3(0.0f, 1.0f, 0.0f),
                        glm::vec3(1.0f)
                    })
                    .add<Lu::Component::TransformGpu>();

                // Tight local bounding sphere covering the 20m x 20m chunk (radius ~15m)
                Lu::Component::MultiMesh mm(
                    boulderMesh,
                    multiMeshPipe,
                    std::move(instances),
                    glm::vec4(0.0f, 1.5f, 0.0f, 15.0f),
                    Lu::Component::MultiMeshMode::Static,
                    Lu::Component::MultiMeshInstanceFormat::Full256);
                mm.castShadows = true;

                world.entity()
                    .set(flecs::Parent{chunkParent})
                    .set<Lu::Component::MultiMesh>(std::move(mm));
            }
        }

        // Directional Sun Light
        {
            const glm::vec3 sunDir = glm::normalize(glm::vec3(-0.45f, -0.78f, -0.42f));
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

        // Live LOD hotkey controller
        world.system<LodControlState, const Lu::Component::InputState>("MultiMeshLodHotkeySystem")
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
                    std::cout << "[MultiMeshLOD] maxLods=" << cfg.maxLods
                              << " debugColor=" << (cfg.debugColorizeLods ? "ON" : "OFF")
                              << " pxErr=" << cfg.pixelErrorThreshold
                              << " hyst=" << (cfg.enableHysteresis ? "ON" : "OFF")
                              << " forced=" << (cfg.forcedLod == 0xFFFFFFFFu ? "AUTO" : std::to_string(cfg.forcedLod))
                              << "\n";
                }
            });
    }
};

} // namespace LodMultiMeshDemo

int main() {
    Lu::App("LuEngine Tier 1 LOD — Phase 5 (MultiMeshPackage Visual Demo)", false)
        .registerMeshPipe(Lu::GraphicsPipelineConfig{
            .name = "MeshPipe::PBR",
            .capacity = 100000,
            .vertexShader = "shader/mesh_basic.vert.spv",
            .fragmentShader = "shader/mesh_pbr.frag.spv"
        })
        .registerMultiMeshPipe(Lu::GraphicsPipelineConfig{
            .name = "MultiMeshPipe::Basic",
            .vertexShader = "shader/multi_mesh_basic.vert.spv",
            .fragmentShader = "shader/multi_mesh_basic.frag.spv"
        })
        .registerShape("Mesh::Cube", Lu::Shape::Cube{.halfSize = glm::vec3(0.5f)})
        .importModule<LodMultiMeshDemo::LodPhase5MultiMeshModule>()
        .run();
}
