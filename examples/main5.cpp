#include "App.hpp"
#include "ResourceHelpers.hpp"
#include "Shape.hpp"
#include "FlyingCamera.hpp"
#include "FireVfxModule.hpp"
#include "component/Material.hpp"
#include "component/Mesh.hpp"
#include "component/Transform.hpp"
#include "component/TransformGpu.hpp"
#include <cmath>
#include <string>

// =============================================================================
// main5 (Phase 7): Constant-FPS Realistic SDF Fire Demo
//
// Uses Lu::Module::FireVfx + Lu::Component::FireEmitter:
//   * Single-proxy 1x-overdraw Volumetric SDF Flame Core (half-res volumetric pass
//     + hardware 3D noise + full-res SceneDepthMap clamping + bilateral upsample)
//   * GPU-simulated 64-byte ParticleInstance Smoke (overdraw-budgeted) & Sparks
//   * Live flickering PointLights illuminating the logs and ground
//
// Fly as close as you want — even straight INTO the flames — with flat, rock-solid FPS!
// Controls: WASD + hold right mouse button (FlyingCamera).
// =============================================================================

struct FireDemoModule {
    static void createLog(flecs::world& world, flecs::entity cubeMesh, flecs::entity meshPipe,
                          const std::string& name, const glm::vec3& origin, float angle, float radius) {
        const glm::vec3 position = origin + glm::vec3(radius * std::cos(angle), 0.30f, radius * std::sin(angle));
        const float yaw = std::atan2(-std::cos(angle), -std::sin(angle));
        const float lean = 0.85f;

        Lu::Component::Transform transform{};
        transform.position = position;
        transform.rotation = glm::angleAxis(yaw, glm::vec3(0, 1, 0)) * glm::angleAxis(-lean, glm::vec3(1, 0, 0));
        transform.scale = glm::vec3(0.16f, 0.16f, 1.25f);

        const auto parent = world.entity(name.c_str())
            .set<Lu::Component::Transform>(transform)
            .add<Lu::Component::TransformGpu>();

        world.entity((name + "_Mesh").c_str())
            .child_of(parent)
            .set(Lu::Component::Mesh{
                .mesh = cubeMesh,
                .pipeline = meshPipe
            })
            .set(Lu::Component::Material{
                .albedo = glm::vec4(0.16f, 0.09f, 0.05f, 1.0f),
                .ambient = glm::vec4(0.015f, 0.01f, 0.008f, 1.0f),
                .emission = glm::vec4(0.24f, 0.045f, 0.006f, 1.0f) // glowing embers on the wood
            });
    }

    explicit FireDemoModule(flecs::world& world) {
        world.import<Lu::Module::FlyingCamera>();
        world.import<Lu::Module::FireVfx>();

        // Register opaque scene pipeline & cube mesh inside the module via EcsRequests.
        const flecs::entity meshPipe = Lu::Assets::registerMeshPipe(world, Lu::GraphicsPipelineConfig{
            .name = "MeshPipe::Basic",
            .capacity = 64,
            .vertexShader = "shader/mesh_basic.vert.spv",
            .fragmentShader = "shader/mesh_basic.frag.spv"
        });

        const flecs::entity cubeMesh = Lu::Assets::registerShape(
            world, "Mesh::Cube",
            Lu::Shape::Cube{.halfSize = glm::vec3(0.5f), .offset = glm::vec3(0.0f), .color = glm::vec4(1.0f)});

        world.entity("Camera")
            .set(Lu::Component::FlyingCamera{
                .position = glm::vec3(0.0f, 1.7f, 5.2f),
                .angle = Lu::Component::FlyingCamera::lookAt(
                    glm::vec3(0.0f, 1.7f, 5.2f), glm::vec3(0.0f, 1.0f, 0.0f)),
                .speed = 4.5f,
                .rotationSpeed = 0.005f,
                .fov = glm::radians(65.0f),
                .nearClip = 0.05f,
                .farClip = 200.0f
            })
            .add<Lu::Component::Transform>();

        // ---- Ground ---------------------------------------------------------
        {
            Lu::Component::Transform t{};
            t.position = glm::vec3(0.0f, -0.05f, 0.0f);
            t.scale = glm::vec3(36.0f, 0.1f, 36.0f);
            const auto ground = world.entity("Ground")
                .set<Lu::Component::Transform>(t)
                .add<Lu::Component::TransformGpu>();
            world.entity("GroundMesh")
                .child_of(ground)
                .set(Lu::Component::Mesh{.mesh = cubeMesh, .pipeline = meshPipe})
                .set(Lu::Component::Material{
                    .albedo = glm::vec4(0.10f, 0.09f, 0.075f, 1.0f),
                    .ambient = glm::vec4(0.008f, 0.008f, 0.010f, 1.0f)
                });
        }

        // ---- Main Campfire (center) -----------------------------------------
        constexpr int logCount = 6;
        for (int i = 0; i < logCount; ++i) {
            createLog(world, cubeMesh, meshPipe, "Log_" + std::to_string(i),
                      glm::vec3(0.0f), 6.2831853f * static_cast<float>(i) / logCount + 0.3f, 0.55f);
        }

        world.entity("Campfire")
            .set<Lu::Component::Transform>({})
            .add<Lu::Component::TransformGpu>()
            .set(Lu::Component::FireEmitter{
                .preset = Lu::FirePreset::Campfire,
                .scale = 1.0f,
                .intensity = 1.25f,
                .smokeCount = 72,
                .sparkCount = 64,
                .enablePointLight = true,
                .seed = 0.1f
            });

        // ---- Secondary Torch (left) -----------------------------------------
        {
            Lu::Component::Transform postT{};
            postT.position = glm::vec3(-3.2f, 0.75f, -0.8f);
            postT.scale = glm::vec3(0.14f, 1.5f, 0.14f);
            const auto post = world.entity("TorchPost")
                .set(postT)
                .add<Lu::Component::TransformGpu>();
            world.entity("TorchPostMesh")
                .child_of(post)
                .set(Lu::Component::Mesh{.mesh = cubeMesh, .pipeline = meshPipe})
                .set(Lu::Component::Material{
                    .albedo = glm::vec4(0.14f, 0.09f, 0.05f, 1.0f),
                    .ambient = glm::vec4(0.01f, 0.008f, 0.006f, 1.0f)
                });

            Lu::Component::Transform torchT{};
            torchT.position = glm::vec3(-3.2f, 1.48f, -0.8f);
            world.entity("TorchFire")
                .set(torchT)
                .add<Lu::Component::TransformGpu>()
                .set(Lu::Component::FireEmitter{
                    .preset = Lu::FirePreset::Torch,
                    .scale = 1.0f,
                    .intensity = 1.2f,
                    .smokeCount = 32,
                    .sparkCount = 28,
                    .enablePointLight = true,
                    .seed = 3.7f
                });
        }

        // ---- Magic Blue Brazier (right) -------------------------------------
        {
            Lu::Component::Transform pedT{};
            pedT.position = glm::vec3(3.2f, 0.35f, -0.8f);
            pedT.scale = glm::vec3(0.75f, 0.7f, 0.75f);
            const auto ped = world.entity("BrazierBase")
                .set(pedT)
                .add<Lu::Component::TransformGpu>();
            world.entity("BrazierBaseMesh")
                .child_of(ped)
                .set(Lu::Component::Mesh{.mesh = cubeMesh, .pipeline = meshPipe})
                .set(Lu::Component::Material{
                    .albedo = glm::vec4(0.14f, 0.15f, 0.18f, 1.0f),
                    .ambient = glm::vec4(0.01f, 0.012f, 0.018f, 1.0f)
                });

            Lu::Component::Transform magicT{};
            magicT.position = glm::vec3(3.2f, 0.70f, -0.8f);
            world.entity("MagicBrazierFire")
                .set(magicT)
                .add<Lu::Component::TransformGpu>()
                .set(Lu::Component::FireEmitter{
                    .preset = Lu::FirePreset::MagicBlue,
                    .scale = 0.9f,
                    .intensity = 1.3f,
                    .smokeCount = 40,
                    .sparkCount = 40,
                    .enablePointLight = true,
                    .seed = 8.4f
                });
        }
    }
};

int main() {
    Lu::App("LuEngine Phase 7 - Constant-FPS Volumetric SDF Fire", false, 1600, 1000)
        .importModule<FireDemoModule>()
        .run();
}
