// ============================================================================
//  Phase 7 Big Interactive Showcase: Open-World NavFocus Streaming & .lunav Cache
//
//  96m x 96m rolling-hills valley (4x4 TerrainChunks + scattered stone ruins):
//    - NavStreaming asynchronously bakes tiles around the NavFocus beacon and
//      unloads distant tiles with hysteresis — watch the green/cyan NavMesh
//      wireframe stream in ahead of you in real time!
//    - 12 Cyan Companion Explorers follow the moving NavFocus beacon across
//      freshly streamed tiles and around ruins.
//    - Press [C] to save the active NavMesh to cache/openworld.lunav and [L]
//      to benchmark instant binary reload!
//
//  Controls:
//    WASD + Right-Click Drag : Fly camera
//    I / J / K / L           : Move the Green NavFocus Beacon across the valley
//    F                       : Toggle NavFocus between Beacon and Camera
//    SPACE                   : Start / Freeze the 12-agent companion squad
//    C                       : Save active NavMesh to cache/openworld.lunav
//    V                       : Benchmark instant load from cache/openworld.lunav
// ============================================================================
#include "App.hpp"
#include "Shape.hpp"
#include "FlyingCamera.hpp"
#include "NavDebugModule.hpp"

#include <chrono>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

namespace {

constexpr float kWorldHalfSize = 96.0f; // 192m x 192m valley (8x8 TerrainChunks)
constexpr int   kChunkGrid     = 8;
constexpr uint32_t kChunkSamples = 17;  // 16 cells * 1.5m = 24m per chunk
constexpr float kChunkCellSize = 1.5f;

float valleyHeight(float x, float z) {
    return 1.6f * std::sin(x * 0.07f) * std::cos(z * 0.07f)
         + 0.7f * std::sin((x - z) * 0.05f);
}

glm::vec3 valleyNormal(float x, float z) {
    constexpr float e = 0.25f;
    const float hL = valleyHeight(x - e, z);
    const float hR = valleyHeight(x + e, z);
    const float hD = valleyHeight(x, z - e);
    const float hU = valleyHeight(x, z + e);
    return glm::normalize(glm::vec3(hL - hR, 2.0f * e, hD - hU));
}

// Generates a LuEngine VK_FRONT_FACE_CLOCKWISE mesh for the entire 192x192m rolling terrain.
void buildValleyVisualMesh(std::vector<Lu::Vertex::Mesh>& verts, std::vector<uint32_t>& indices) {
    constexpr uint32_t N = 129; // 128 cells * 1.5m = 192m
    constexpr float step = 1.5f;
    verts.reserve(N * N);
    for (uint32_t z = 0; z < N; ++z) {
        for (uint32_t x = 0; x < N; ++x) {
            const float wx = -kWorldHalfSize + x * step;
            const float wz = -kWorldHalfSize + z * step;
            const float wy = valleyHeight(wx, wz);
            const glm::vec3 n = valleyNormal(wx, wz);
            // Subtle elevation tint (grassy lowlands -> rocky ridges)
            const float t = std::clamp((wy + 2.0f) / 4.5f, 0.0f, 1.0f);
            const glm::vec4 col = glm::mix(glm::vec4(0.22f, 0.34f, 0.22f, 1.0f),
                                           glm::vec4(0.42f, 0.40f, 0.34f, 1.0f), t);
            verts.push_back({{wx, wy, wz}, n, col, {static_cast<float>(x) / 8.0f, static_cast<float>(z) / 8.0f}});
        }
    }
    indices.reserve((N - 1) * (N - 1) * 6);
    // LuEngine uses VK_FRONT_FACE_CLOCKWISE (opposite of CCW (p00,p01,p10))
    for (uint32_t z = 0; z + 1 < N; ++z) {
        for (uint32_t x = 0; x + 1 < N; ++x) {
            const uint32_t p00 = z * N + x;
            const uint32_t p10 = z * N + (x + 1);
            const uint32_t p01 = (z + 1) * N + x;
            const uint32_t p11 = (z + 1) * N + (x + 1);
            indices.push_back(p00); indices.push_back(p10); indices.push_back(p01);
            indices.push_back(p10); indices.push_back(p11); indices.push_back(p01);
        }
    }
}

Lu::Component::Transform makeTransform(
    const glm::vec3& pos,
    const glm::vec3& eulerRad = glm::vec3(0.0f),
    const glm::vec3& scale = glm::vec3(1.0f)) {
    return Lu::Component::Transform(pos, eulerRad, scale);
}

struct CompanionTag {};

struct OpenWorldStreamingModule {
    explicit OpenWorldStreamingModule(flecs::world& world) {
        world.import<Lu::Module::FlyingCamera>();
        world.component<CompanionTag>();

        const auto valleyMesh = world.lookup("Mesh::Valley");
        const auto cubeMesh   = world.lookup("Mesh::Cube");
        const auto pipe       = world.lookup("MeshPipe::Simple");

        const glm::vec3 startPos{-24.0f, valleyHeight(-24.0f, -24.0f), -24.0f};
        const glm::vec3 camPos{startPos.x, startPos.y + 24.0f, startPos.z - 26.0f};
        auto camera = world.entity("Camera")
            .set<Lu::Component::Transform>(makeTransform(camPos))
            .add<Lu::Component::InputState>()
            .set<Lu::Component::FlyingCamera>({
                .position      = camPos,
                .angle         = Lu::Component::FlyingCamera::lookAt(camPos, startPos),
                .speed         = 22.0f,
                .rotationSpeed = 0.004f,
                .fov           = glm::radians(60.0f),
                .nearClip      = 0.1f,
                .farClip       = 450.0f,
                .direction     = glm::normalize(startPos - camPos),
            });

        auto sunParent = world.entity("SunParent")
            .set<Lu::Component::Transform>(makeTransform({0.0f, 45.0f, 0.0f}, {-0.85f, 0.45f, 0.0f}))
            .add<Lu::Component::TransformGpu>();
        world.entity("Sun")
            .child_of(sunParent)
            .set<Lu::Component::Light>({
                .type      = Lu::LightType::Directional,
                .color     = glm::vec3(1.0f, 0.96f, 0.90f),
                .intensity = 2.3f,
            });

        // Visual 96x96m rolling hills terrain (NavMesh reads the 16 TerrainChunks below!)
        auto terrainParent = world.entity("ValleyVisualParent")
            .set<Lu::Component::Transform>(makeTransform({0.0f, 0.0f, 0.0f}))
            .add<Lu::Component::TransformGpu>();
        Lu::Component::Material terrainMat{};
        terrainMat.albedo = {1.0f, 1.0f, 1.0f, 1.0f};
        terrainMat.ambient = {0.25f, 0.28f, 0.25f, 1.0f};
        terrainMat.roughness = 0.9f;
        world.entity("ValleyVisual")
            .child_of(terrainParent)
            .set<Lu::Component::Mesh>({valleyMesh, pipe})
            .set<Lu::Component::Material>(terrainMat);

        // Open-World Streaming NavMesh (tileSize = 32 -> 9.6m tiles across 192x192m)
        auto nav = world.entity("OpenWorldNav")
            .set<Lu::Component::NavMesh>({
                .agentRadius     = 0.35f,
                .agentHeight     = 1.80f,
                .maxSlopeDegrees = 45.0f,
                .maxClimb        = 0.50f,
                .cellSize        = 0.30f,
                .cellHeight      = 0.15f,
                .tileSize        = 32,
                .maxAgents       = 64,
            })
            .set<Lu::Component::NavStreaming>({
                .activateRadius   = 34.0f,
                .deactivateRadius = 48.0f,
                .updateInterval   = 0.10f,
                .maxTilesPerFrame = 6,
            });

        // 8x8 grid of TerrainChunks (192x192m) feeding Recast streaming directly from RAM heightfields
        for (int cz = 0; cz < kChunkGrid; ++cz) {
            for (int cx = 0; cx < kChunkGrid; ++cx) {
                Lu::Component::TerrainChunk tc{};
                tc.coord = {cx, cz};
                tc.origin = {-kWorldHalfSize + cx * 24.0f, 0.0f, -kWorldHalfSize + cz * 24.0f};
                tc.sampleCount = kChunkSamples;
                tc.cellSize = kChunkCellSize;
                tc.heightScale = 1.0f;
                tc.heights.resize(kChunkSamples * kChunkSamples);
                for (uint32_t z = 0; z < kChunkSamples; ++z) {
                    for (uint32_t x = 0; x < kChunkSamples; ++x) {
                        const float wx = tc.origin.x + x * kChunkCellSize;
                        const float wz = tc.origin.z + z * kChunkCellSize;
                        tc.heights[z * kChunkSamples + x] = valleyHeight(wx, wz);
                    }
                }
                world.entity()
                    .set<Lu::Component::TerrainChunk>(std::move(tc))
                    .set<Lu::Component::NavSurface>({.area = Lu::NavArea::Walkable})
                    .add<Lu::Component::NavMemberOf>(nav);
            }
        }

        // Scatter stone ruin pillars across the 192x192m valley (baked into streamed tiles!)
        for (int rz = -6; rz <= 6; ++rz) {
            for (int rx = -6; rx <= 6; ++rx) {
                if ((rx + rz) % 2 != 0) continue;
                const float wx = rx * 12.0f + 3.0f;
                const float wz = rz * 12.0f - 2.0f;
                const float wy = valleyHeight(wx, wz);
                const glm::vec3 size{2.4f, 4.0f, 2.4f};
                auto p = world.entity()
                    .set<Lu::Component::Transform>(makeTransform({wx, wy + 1.5f, wz}, {0.0f, 0.0f, 0.0f}, size))
                    .add<Lu::Component::TransformGpu>();
                Lu::Component::Material mat{};
                mat.albedo = {0.52f, 0.48f, 0.44f, 1.0f};
                mat.ambient = {0.15f, 0.14f, 0.13f, 1.0f};
                world.entity()
                    .child_of(p)
                    .set<Lu::Component::Mesh>({cubeMesh, pipe})
                    .set<Lu::Component::Material>(mat)
                    .set<Lu::Component::NavSurface>({.area = Lu::NavArea::Walkable})
                    .add<Lu::Component::NavMemberOf>(nav);
            }
        }

        // Interactive Green NavFocus Beacon (steerable with I/J/K/L)
        auto beacon = world.entity("FocusBeacon")
            .set<Lu::Component::Transform>(makeTransform(startPos))
            .add<Lu::Component::TransformGpu>()
            .set<Lu::Component::MeshTransform>(makeTransform({0.0f, 1.5f, 0.0f}, {0.0f, 0.0f, 0.0f}, {0.8f, 3.0f, 0.8f}))
            .add<Lu::Component::NavFocus>();
        {
            Lu::Component::Material bm{};
            bm.albedo = {0.15f, 0.96f, 0.38f, 1.0f};
            bm.ambient = {0.08f, 0.35f, 0.12f, 1.0f};
            bm.emission = {0.05f, 0.30f, 0.10f, 0.0f};
            world.entity("FocusBeaconVis").child_of(beacon)
                .set<Lu::Component::Mesh>({cubeMesh, pipe})
                .set<Lu::Component::Material>(bm);
        }

        // 12 Cyan Companion Explorers following the NavFocus Beacon across streamed tiles
        for (int i = 0; i < 12; ++i) {
            const float angle = 6.2831853f * static_cast<float>(i) / 12.0f;
            const float x = startPos.x + std::cos(angle) * 5.0f;
            const float z = startPos.z + std::sin(angle) * 5.0f;
            const float y = valleyHeight(x, z);
            auto c = world.entity(("Companion_" + std::to_string(i)).c_str())
                .set<Lu::Component::Transform>(makeTransform({x, y, z}))
                .add<Lu::Component::TransformGpu>()
                .set<Lu::Component::MeshTransform>(makeTransform({0.0f, 0.8f, 0.0f}, {0.0f, 0.0f, 0.0f}, {0.65f, 1.6f, 0.65f}))
                .set<Lu::Component::NavAgent>({.radius = 0.35f, .maxSpeed = 6.5f, .stoppingDistance = 1.8f, .avoidanceQuality = 3})
                .add<CompanionTag>()
                .add<Lu::Component::NavMemberOf>(nav);
            Lu::Component::Material cm{};
            cm.albedo = {0.15f, 0.88f, 0.96f, 1.0f};
            cm.ambient = {0.08f, 0.28f, 0.32f, 1.0f};
            world.entity().child_of(c)
                .set<Lu::Component::Mesh>({cubeMesh, pipe})
                .set<Lu::Component::Material>(cm);
        }

        struct StreamDemoState {
            bool running{false};
            bool cameraFocus{false};
            bool spaceWasDown{false};
            bool fWasDown{false};
            bool cWasDown{false};
            bool vWasDown{false};
            glm::vec3 beaconPos{};
        };
        auto st = std::make_shared<StreamDemoState>();
        st->beaconPos = startPos;
        auto companionQuery = world.query<const CompanionTag>();

        std::cout << "=== LuEngine Phase 7 Open-World NavFocus Streaming & .lunav Cache ===\n"
                  << "  [I/J/K/L]    Move Green NavFocus Beacon across the 96x96m valley\n"
                  << "  [F]          Toggle NavFocus between Green Beacon and FlyingCamera\n"
                  << "  [SPACE]      Start / Freeze 12-agent companion squad\n"
                  << "  [C]          Save streamed NavMesh snapshot to cache/openworld.lunav\n"
                  << "  [V]          Benchmark instant binary load from cache/openworld.lunav\n"
                  << "  [WASD + RMB] Fly camera\n" << std::flush;

        world.system<const Lu::Component::InputState>("StreamingDemoControls")
            .kind(flecs::OnUpdate)
            .each([st, beacon, camera, nav, companionQuery](
                flecs::iter& it, size_t, const Lu::Component::InputState& input) {
                const float dt = std::min(it.delta_time(), 0.1f);

                // Move Green Beacon with I/J/K/L
                glm::vec3 move(0.0f);
                if (input.isKeyDown(Lu::KeyCode::keyI)) move.z += 1.0f;
                if (input.isKeyDown(Lu::KeyCode::keyK)) move.z -= 1.0f;
                if (input.isKeyDown(Lu::KeyCode::keyJ)) move.x -= 1.0f;
                if (input.isKeyDown(Lu::KeyCode::keyL)) move.x += 1.0f;
                if (glm::length(move) > 0.1f) {
                    st->beaconPos += glm::normalize(move) * (12.0f * dt);
                    st->beaconPos.x = std::clamp(st->beaconPos.x, -kWorldHalfSize + 4.0f, kWorldHalfSize - 4.0f);
                    st->beaconPos.z = std::clamp(st->beaconPos.z, -kWorldHalfSize + 4.0f, kWorldHalfSize - 4.0f);
                    st->beaconPos.y = valleyHeight(st->beaconPos.x, st->beaconPos.z);
                    beacon.set<Lu::Component::Transform>(makeTransform(st->beaconPos));
                }

                // [SPACE] Start / Freeze companions
                const bool spaceDown = input.isKeyDown(Lu::KeyCode::keySpace);
                if (spaceDown && !st->spaceWasDown) {
                    st->running = !st->running;
                    companionQuery.each([&](flecs::entity c, const CompanionTag&) {
                        if (st->running) {
                            c.set<Lu::Component::NavTarget>(Lu::Component::NavTarget::toEntity(beacon, 2.6f, 6.5f));
                        } else {
                            c.remove<Lu::Component::NavTarget>();
                        }
                    });
                    std::cout << (st->running ? "[StreamingDemo] Companions FOLLOWING beacon\n"
                                              : "[StreamingDemo] Companions FROZEN\n") << std::flush;
                }
                st->spaceWasDown = spaceDown;

                // [F] Toggle NavFocus between Beacon and Camera
                const bool fDown = input.isKeyDown(Lu::KeyCode::keyF);
                if (fDown && !st->fWasDown) {
                    st->cameraFocus = !st->cameraFocus;
                    if (st->cameraFocus) {
                        beacon.remove<Lu::Component::NavFocus>();
                        camera.add<Lu::Component::NavFocus>();
                        std::cout << "[StreamingDemo] NavFocus -> FlyingCamera\n" << std::flush;
                    } else {
                        camera.remove<Lu::Component::NavFocus>();
                        beacon.add<Lu::Component::NavFocus>();
                        std::cout << "[StreamingDemo] NavFocus -> Green Beacon\n" << std::flush;
                    }
                }
                st->fWasDown = fDown;

                // [C] Save active NavMesh to cache/openworld.lunav
                const bool cDown = input.isKeyDown(Lu::KeyCode::keyC);
                if (cDown && !st->cWasDown) {
                    if (const auto* ns = nav.try_get<Lu::Component::NavMeshState>(); ns && ns->runtime && ns->runtime->valid()) {
                        const auto t0 = std::chrono::steady_clock::now();
                        const bool ok = Lu::Navigation::NavBuilder::saveBinary("cache/openworld.lunav", *ns->runtime, 0);
                        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
                        if (ok) {
                            const auto bytes = std::filesystem::file_size("cache/openworld.lunav");
                            std::cout << "[Cache] Saved cache/openworld.lunav (" << (bytes / 1024.0) << " KB, "
                                      << ns->runtime->tileCount << " tiles / " << ns->runtime->polyCount
                                      << " polys) in " << ms << " ms\n" << std::flush;
                        }
                    }
                }
                st->cWasDown = cDown;

                // [V] Benchmark instant binary load from cache/openworld.lunav
                const bool vDown = input.isKeyDown(Lu::KeyCode::keyV);
                if (vDown && !st->vWasDown) {
                    if (const auto* cfg = nav.try_get<Lu::Component::NavMesh>()) {
                        const auto t0 = std::chrono::steady_clock::now();
                        auto loaded = Lu::Navigation::NavBuilder::loadBinary("cache/openworld.lunav", *cfg, 0);
                        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
                        if (loaded.valid()) {
                            std::cout << "[Cache] Loaded cache/openworld.lunav (" << loaded.tileCount
                                      << " tiles / " << loaded.polyCount << " polys) in " << ms << " ms!\n" << std::flush;
                        } else {
                            std::cout << "[Cache] Press [C] first to save cache/openworld.lunav.\n" << std::flush;
                        }
                    }
                }
                st->vWasDown = vDown;
            });
    }
};

} // namespace

int main() {
    Lu::GetNavDebugConfig().capacity = 65536;

    std::vector<Lu::Vertex::Mesh> valleyVerts;
    std::vector<uint32_t> valleyIndices;
    buildValleyVisualMesh(valleyVerts, valleyIndices);

    Lu::App("LuEngine — Phase 7 Open-World NavFocus Streaming (I/J/K/L=Beacon, F=CamFocus, SPACE=Squad, C/V=Cache)", false, 1360, 780)
        .registerMeshPipe(Lu::GraphicsPipelineConfig{
            .name           = "MeshPipe::Simple",
            .capacity       = 4096,
            .vertexShader   = "shader/mesh_basic.vert.spv",
            .fragmentShader = "shader/mesh_pbr.frag.spv",
            .cullMode       = VK_CULL_MODE_NONE,
        })
        .registerMesh("Mesh::Valley", valleyVerts, valleyIndices, /*keepForNav=*/false)
        .registerShape("Mesh::Cube", Lu::Shape::Cube{.halfSize = glm::vec3(0.5f)}, /*keepForNav=*/true)
        .importModule<Lu::Module::NavDebugModule>()
        .importModule<OpenWorldStreamingModule>()
        .run();

    return 0;
}
