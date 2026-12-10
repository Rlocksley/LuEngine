#include "App.hpp"
#include "ResourceHelpers.hpp"
#include "Shape.hpp"
#include "FlyingCamera.hpp"
#include "component/MultiMesh.hpp"
#include "component/Transform.hpp"
#include "component/TransformGpu.hpp"
#include <cmath>

// Phase 2 demo: Graphics-only CpuDynamic MultiMesh (no compute pipeline)
// streaming dirty sub-ranges via MultiMeshCpuBuffer -> TripleBuffer -> partial vkCmdCopyBuffer.
// Registers its own MultiMesh pipeline and geometry inside the module via EcsRequests
// (Lu::Assets::register*), so the module works identically in both Game World and Loading World.
struct CpuDynamicWaveModule {
    static constexpr int GRID = 32;
    static constexpr uint32_t COUNT = GRID * GRID;

    struct WaveClock {
        float time{0.0f};
    };

    explicit CpuDynamicWaveModule(flecs::world& world) {
        world.import<Lu::Module::FlyingCamera>();
        world.set<WaveClock>({});

        // Register GPU pipeline & geometry on this world's channel via EcsRequests
        // (works in both Game World and LoadingScreen World).
        const flecs::entity multiMeshPipe = Lu::Assets::registerMultiMeshPipe(world, Lu::GraphicsPipelineConfig{
            .name = "MultiMeshPipe::Basic",
            .capacity = Lu::Core::MAX_MULTI_MESH_INSTANCES,
            .vertexShader = "shader/multi_mesh_basic.vert.spv",
            .fragmentShader = "shader/multi_mesh_basic.frag.spv"
        });

        const flecs::entity waveCubeMesh = Lu::Assets::registerShape(
            world,
            "Mesh::WaveCube",
            Lu::Shape::Cube{
                .halfSize = glm::vec3(0.5f),
                .offset = glm::vec3(0.0f),
                .color = glm::vec4(1.0f)
            });

        world.entity("Camera")
            .set(Lu::Component::FlyingCamera{
                .position = glm::vec3(0.0f, 14.0f, 26.0f),
                .angle = Lu::Component::FlyingCamera::lookAt(
                    glm::vec3(0.0f, 14.0f, 26.0f), glm::vec3(0.0f, 0.0f, 0.0f)),
                .speed = 10.0f,
                .rotationSpeed = 0.005f,
                .fov = glm::radians(60.0f),
                .nearClip = 0.1f,
                .farClip = 300.0f
            })
            .add<Lu::Component::Transform>();

        const auto parent = world.entity("WaveParent")
            .set(Lu::Component::Transform{})
            .add<Lu::Component::TransformGpu>();

        // Build initial GPU-ready instances once in MultiMeshCpuBuffer (0 duplicate vectors).
        std::vector<Lu::Core::MultiMeshMeshInstance> initial;
        initial.resize(COUNT);
        for (int z = 0; z < GRID; ++z) {
            for (int x = 0; x < GRID; ++x) {
                const uint32_t idx = static_cast<uint32_t>(z * GRID + x);
                const float fx = (static_cast<float>(x) - (GRID - 1) * 0.5f) * 0.85f;
                const float fz = (static_cast<float>(z) - (GRID - 1) * 0.5f) * 0.85f;

                Lu::Component::Transform t{};
                t.position = glm::vec3(fx, 0.0f, fz);
                t.scale = glm::vec3(0.35f, 0.5f, 0.35f);
                initial[idx].transform = Lu::Core::Transform(t);
                initial[idx].material.albedo = glm::vec4(0.2f, 0.7f, 1.0f, 1.0f);
                initial[idx].material.ambient = glm::vec4(0.06f, 0.18f, 0.25f, 1.0f);
            }
        }

        world.entity("CpuDynamicWave")
            .child_of(parent)
            .set(Lu::Component::MultiMeshCpuBuffer{std::move(initial)})
            .set(Lu::Component::MultiMesh{
                waveCubeMesh,
                multiMeshPipe,
                std::vector<Lu::Component::MultiMeshInstance>{},
                glm::vec4(0.0f, 0.0f, 0.0f, 25.0f),
                Lu::Component::MultiMeshMode::CpuDynamic
            });

        // Animate all instances in-place on CPU and mark dirty range for partial DMA.
        world.system<Lu::Component::MultiMeshCpuBuffer>("CpuDynamicWave::Update")
            .kind(flecs::OnUpdate)
            .each([](flecs::iter& it, size_t, Lu::Component::MultiMeshCpuBuffer& buf) {
                auto& clock = it.world().get_mut<WaveClock>();
                clock.time += it.delta_time();
                const float t = clock.time;

                auto* instances = buf.data();
                for (int z = 0; z < GRID; ++z) {
                    for (int x = 0; x < GRID; ++x) {
                        const uint32_t idx = static_cast<uint32_t>(z * GRID + x);
                        const float fx = (static_cast<float>(x) - (GRID - 1) * 0.5f) * 0.85f;
                        const float fz = (static_cast<float>(z) - (GRID - 1) * 0.5f) * 0.85f;
                        const float dist = std::sqrt(fx * fx + fz * fz);
                        const float wave = std::sin(dist * 0.65f - t * 3.0f);
                        const float h = 0.6f + 0.5f * wave;

                        instances[idx].transform.position = glm::vec4(fx, h, fz, 1.0f);
                        instances[idx].transform.model[3] = glm::vec4(fx, h, fz, 1.0f);
                        instances[idx].material.albedo = glm::vec4(
                            0.15f + 0.35f * (0.5f + 0.5f * wave),
                            0.55f + 0.45f * (0.5f + 0.5f * wave),
                            1.0f,
                            1.0f);
                    }
                }
                buf.markAllDirty();
            });
    }
};

int main() {
    Lu::App("LuEngine MultiMesh Phase 2 - CpuDynamic Streaming", false, 1600, 1000)
        .importModule<CpuDynamicWaveModule>()
        .run();
}
