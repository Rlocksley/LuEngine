#include "App.hpp"
#include "ResourceHelpers.hpp"
#include "Shape.hpp"
#include "FlyingCamera.hpp"
#include "GrassModule.hpp"
#include "FireVfxModule.hpp"
#include "component/Light.hpp"
#include "component/Material.hpp"
#include "component/Mesh.hpp"
#include "component/Transform.hpp"
#include "component/TransformGpu.hpp"
#include <cmath>
#include <string>
#include <vector>

// =============================================================================
// Phase 8 Showcase (grass_demo.cpp):
//   * 100,000 realistic V-folded grass blades (5x5 = 25 shuffled Static Foliage48
//     MultiMesh chunks, 4.8 MB VRAM total, zero per-instance compute)
//   * Gently rolling terrain heightfield with a cleared dirt ring around a campfire
//   * Live flickering Volumetric SDF Campfire (Phase 7 FireVfxModule) casting warm
//     tiled point light onto the surrounding swaying grass blades
//   * Interactive GrassTrampler on BOTH the flying camera and an orbiting spirit orb
//     so grass smoothly parts around moving entities!
// =============================================================================

struct GrassDemoModule {
    struct OrbitOrb {
        float angle{0.0f};
        float radius{6.5f};
        float speed{0.65f};
    };

    // Gentle rolling hills with a flat clearing around the central campfire
    static float terrainHeight(float x, float z) {
        const float r = std::sqrt(x * x + z * z);
        const float flatMask = std::clamp((r - 2.4f) / 3.5f, 0.0f, 1.0f);
        const float hill = 0.65f * std::sin(x * 0.14f) * std::cos(z * 0.12f)
                         + 0.35f * std::sin(x * 0.27f + z * 0.21f);
        return hill * flatMask;
    }

    static void buildTerrainMesh(std::vector<Lu::Vertex::Mesh>& verts, std::vector<uint32_t>& indices,
                                 float halfSize, int grid) {
        verts.clear();
        indices.clear();
        verts.reserve(static_cast<size_t>((grid + 1) * (grid + 1)));

        const float step = (halfSize * 2.0f) / static_cast<float>(grid);
        for (int gz = 0; gz <= grid; ++gz) {
            for (int gx = 0; gx <= grid; ++gx) {
                const float x = -halfSize + gx * step;
                const float z = -halfSize + gz * step;
                const float y = terrainHeight(x, z);

                const float eps = 0.15f;
                const float hL = terrainHeight(x - eps, z);
                const float hR = terrainHeight(x + eps, z);
                const float hD = terrainHeight(x, z - eps);
                const float hU = terrainHeight(x, z + eps);
                const glm::vec3 n = glm::normalize(glm::vec3(hL - hR, 2.0f * eps, hD - hU));

                verts.push_back(Lu::Vertex::Mesh{
                    {x, y, z}, n, {1, 1, 1, 1},
                    {static_cast<float>(gx) / static_cast<float>(grid),
                     static_cast<float>(gz) / static_cast<float>(grid)}
                });
            }
        }

        const int stride = grid + 1;
        for (int gz = 0; gz < grid; ++gz) {
            for (int gx = 0; gx < grid; ++gx) {
                const uint32_t i00 = static_cast<uint32_t>(gz * stride + gx);
                const uint32_t i10 = i00 + 1;
                const uint32_t i01 = i00 + static_cast<uint32_t>(stride);
                const uint32_t i11 = i01 + 1;
                // Clockwise winding (VK_FRONT_FACE_CLOCKWISE)
                indices.push_back(i00); indices.push_back(i10); indices.push_back(i01);
                indices.push_back(i10); indices.push_back(i11); indices.push_back(i01);
            }
        }
    }

    static void createLog(flecs::world& world, flecs::entity cubeMesh, flecs::entity meshPipe,
                          const std::string& name, float angle, float radius) {
        const glm::vec3 position(radius * std::cos(angle), 0.28f, radius * std::sin(angle));
        const float yaw = std::atan2(-std::cos(angle), -std::sin(angle));
        Lu::Component::Transform t{};
        t.position = position;
        t.rotation = glm::angleAxis(yaw, glm::vec3(0, 1, 0)) * glm::angleAxis(-0.85f, glm::vec3(1, 0, 0));
        t.scale = glm::vec3(0.15f, 0.15f, 1.2f);

        const auto logEnt = world.entity(name.c_str())
            .set(t)
            .add<Lu::Component::TransformGpu>();
        world.entity((name + "_Mesh").c_str())
            .child_of(logEnt)
            .set(Lu::Component::Mesh{.mesh = cubeMesh, .pipeline = meshPipe})
            .set(Lu::Component::Material{
                .albedo = glm::vec4(0.15f, 0.08f, 0.045f, 1.0f),
                .ambient = glm::vec4(0.02f, 0.014f, 0.01f, 1.0f),
                .emission = glm::vec4(0.22f, 0.045f, 0.006f, 1.0f)
            });
    }

    explicit GrassDemoModule(flecs::world& world) {
        world.import<Lu::Module::FlyingCamera>();
        world.import<Lu::Module::Grass>();
        world.import<Lu::Module::FireVfx>();

        const flecs::entity meshPipe = Lu::Assets::registerMeshPipe(world, Lu::GraphicsPipelineConfig{
            .name = "MeshPipe::MeadowBasic",
            .capacity = 64,
            .vertexShader = "shader/mesh_basic.vert.spv",
            .fragmentShader = "shader/mesh_basic.frag.spv"
        });

        const flecs::entity cubeMesh = Lu::Assets::registerShape(
            world, "Mesh::MeadowCube",
            Lu::Shape::Cube{.halfSize = glm::vec3(0.5f), .offset = glm::vec3(0.0f), .color = glm::vec4(1.0f)});

        const flecs::entity sphereMesh = Lu::Assets::registerShape(
            world, "Mesh::TramplerOrb",
            Lu::Shape::Sphere{.radius = 0.42f, .latitudes = 16, .longitudes = 24, .offset = glm::vec3(0.0f), .color = glm::vec4(1.0f)});

        std::vector<Lu::Vertex::Mesh> terrainVerts;
        std::vector<uint32_t> terrainIndices;
        buildTerrainMesh(terrainVerts, terrainIndices, 22.0f, 48);
        const flecs::entity terrainMesh = Lu::Assets::registerMeshGeometry(
            world, "Mesh::RollingTerrain", terrainVerts, terrainIndices);

        // Flying camera also acts as a GrassTrampler — fly low over the meadow to part the grass!
        world.entity("Camera")
            .set(Lu::Component::FlyingCamera{
                .position = glm::vec3(0.0f, 3.0f, 11.5f),
                .angle = Lu::Component::FlyingCamera::lookAt(
                    glm::vec3(0.0f, 3.0f, 11.5f), glm::vec3(0.0f, 0.6f, 0.0f)),
                .speed = 7.5f,
                .rotationSpeed = 0.005f,
                .fov = glm::radians(60.0f),
                .nearClip = 0.08f,
                .farClip = 300.0f
            })
            .add<Lu::Component::Transform>()
            .set(Lu::Component::GrassTrampler{.radius = 1.6f, .strength = 1.25f});

        // Warm late-afternoon directional sunlight (illuminates terrain + 100k grass blades via tiled lighting)
        {
            Lu::Component::Transform sunT{};
            sunT.rotation = glm::quatLookAt(glm::normalize(glm::vec3(-0.55f, -0.68f, -0.42f)), glm::vec3(0, 1, 0));
            world.entity("SunLight")
                .set(sunT)
                .add<Lu::Component::TransformGpu>()
                .set(Lu::Component::Light{
                    .type = Lu::LightType::Directional,
                    .color = glm::vec3(0.95f, 0.86f, 0.72f),
                    .intensity = 0.75f
                });
        }

        // Rolling earthy terrain mesh
        {
            const auto terrain = world.entity("Terrain")
                .set(Lu::Component::Transform{})
                .add<Lu::Component::TransformGpu>();
            world.entity("TerrainMesh")
                .child_of(terrain)
                .set(Lu::Component::Mesh{.mesh = terrainMesh, .pipeline = meshPipe})
                .set(Lu::Component::Material{
                    .albedo = glm::vec4(0.11f, 0.09f, 0.055f, 1.0f),
                    .ambient = glm::vec4(0.035f, 0.032f, 0.020f, 1.0f)
                });
        }

        // 100,000 realistic grass blades (5x5 = 25 shuffled chunks x 4,000 blades)
        // with a cleared 2.1m radius ring around the central campfire!
        world.entity("Meadow")
            .set(Lu::Component::Transform{})
            .add<Lu::Component::TransformGpu>()
            .set(Lu::Component::GrassField{
                .size = glm::vec2(40.0f, 40.0f),
                .chunkSize = 8.0f,
                .bladesPerChunk = 4000,
                .thinStartDist = 14.0f,
                .maxDrawDist = 55.0f,
                .minDensity = 0.20f,
                .minChunkBlades = 256,
                .bladeHeightMin = 0.50f,
                .bladeHeightMax = 1.10f,
                .windStrength = 0.55f,
                .windSpeed = 1.65f,
                .heightSampler = [](float x, float z) { return terrainHeight(x, z); },
                .exclusionMask = [](float x, float z) { return (x * x + z * z) < (2.1f * 2.1f); },
                .seed = 1337
            });

        // Central campfire in the clearing (casts dynamic warm flickering light onto the surrounding grass!)
        for (int i = 0; i < 6; ++i) {
            createLog(world, cubeMesh, meshPipe, "CampLog_" + std::to_string(i),
                      6.2831853f * static_cast<float>(i) / 6.0f + 0.25f, 0.52f);
        }
        world.entity("MeadowCampfire")
            .set(Lu::Component::Transform{})
            .add<Lu::Component::TransformGpu>()
            .set(Lu::Component::FireEmitter{
                .preset = Lu::FirePreset::Campfire,
                .scale = 1.0f,
                .intensity = 1.25f,
                .smokeCount = 64,
                .sparkCount = 56,
                .enablePointLight = true,
                .seed = 0.5f
            });

        // Glowing orbiting orb that visibly parts the grass as it moves through the meadow!
        {
            Lu::Component::Transform orbT{};
            orbT.position = glm::vec3(6.5f, 0.55f, 0.0f);
            const auto orb = world.entity("SpiritTrampler")
                .set(orbT)
                .add<Lu::Component::TransformGpu>()
                .set(Lu::Component::GrassTrampler{.radius = 1.9f, .strength = 1.35f})
                .set(OrbitOrb{})
                .set(Lu::Component::Light{
                    .type = Lu::LightType::Point,
                    .color = glm::vec3(0.45f, 0.85f, 1.0f),
                    .intensity = 3.2f,
                    .radius = 9.0f
                });
            world.entity("SpiritTramplerMesh")
                .child_of(orb)
                .set(Lu::Component::Mesh{.mesh = sphereMesh, .pipeline = meshPipe})
                .set(Lu::Component::Material{
                    .albedo = glm::vec4(0.5f, 0.9f, 1.0f, 1.0f),
                    .ambient = glm::vec4(0.2f, 0.5f, 0.6f, 1.0f),
                    .emission = glm::vec4(0.55f, 1.15f, 1.45f, 1.0f)
                });
        }

        world.system<Lu::Component::Transform, OrbitOrb>("GrassDemo::OrbitTrampler")
            .kind(flecs::OnUpdate)
            .each([](flecs::iter& it, size_t i, Lu::Component::Transform& tr, OrbitOrb& orb) {
                orb.angle += it.delta_time() * orb.speed;
                const float x = std::cos(orb.angle) * orb.radius;
                const float z = std::sin(orb.angle) * orb.radius;
                const float y = terrainHeight(x, z) + 0.52f;
                tr.position = glm::vec3(x, y, z);
                it.entity(i).modified<Lu::Component::Transform>();
            });
    }
};

int main() {
    Lu::App("LuEngine Phase 8 - 100k Realistic Grass + Trampling + Volumetric Fire", false, 1600, 1000)
        .importModule<GrassDemoModule>()
        .run();
}
