#include "App.hpp"
#include "Shape.hpp"
#include "FlyingCamera.hpp"
#include "component/MultiMesh.hpp"
#include "component/Transform.hpp"
#include "component/TransformGpu.hpp"

// Phase 1 smoke demo: graphics-only Static MultiMesh (no compute pipeline registered)
// verifying optional computePipeId, single-buffer Static allocation, and per-instance Material copy.
struct StaticMultiMeshModule {
    explicit StaticMultiMeshModule(flecs::world& world) {
        world.import<Lu::Module::FlyingCamera>();

        world.entity("Camera")
            .set(Lu::Component::FlyingCamera{
                .position = glm::vec3(0.0f, 8.0f, 18.0f),
                .angle = Lu::Component::FlyingCamera::lookAt(
                    glm::vec3(0.0f, 8.0f, 18.0f), glm::vec3(0.0f, 0.0f, 0.0f)),
                .speed = 8.0f,
                .rotationSpeed = 0.005f,
                .fov = glm::radians(60.0f),
                .nearClip = 0.1f,
                .farClip = 300.0f
            })
            .add<Lu::Component::Transform>();

        const auto parent = world.entity("StaticFieldParent")
            .set(Lu::Component::Transform{})
            .add<Lu::Component::TransformGpu>();

        constexpr int grid = 20;
        std::vector<Lu::Component::MultiMeshInstance> instances;
        instances.reserve(grid * grid);
        for (int z = 0; z < grid; ++z) {
            for (int x = 0; x < grid; ++x) {
                const float fx = (static_cast<float>(x) - (grid - 1) * 0.5f) * 1.1f;
                const float fz = (static_cast<float>(z) - (grid - 1) * 0.5f) * 1.1f;
                const float h = 0.5f + 0.5f * std::sin(fx * 0.4f) * std::cos(fz * 0.4f);

                Lu::Component::MultiMeshInstance inst{};
                inst.transform.position = glm::vec3(fx, h * 0.5f, fz);
                inst.transform.scale = glm::vec3(0.45f, h, 0.45f);
                inst.material.albedo = glm::vec4(
                    static_cast<float>(x) / static_cast<float>(grid - 1),
                    0.35f + 0.65f * h,
                    static_cast<float>(z) / static_cast<float>(grid - 1),
                    1.0f);
                inst.material.ambient = inst.material.albedo * 0.25f;
                instances.push_back(std::move(inst));
            }
        }

        // Static graphics-only MultiMesh: no compute pipeline passed or registered!
        world.entity("StaticCubeField")
            .child_of(parent)
            .set(Lu::Component::MultiMesh{
                world.lookup("Mesh::StaticCube"),
                world.lookup("MultiMeshPipe::Basic"),
                std::move(instances),
                glm::vec4(0.0f, 0.5f, 0.0f, 20.0f),
                Lu::Component::MultiMeshMode::Static
            });
    }
};

int main() {
    Lu::App("LuEngine MultiMesh Phase 1 - Static (No Compute)", false, 1600, 1000)
        .registerMultiMeshPipe(Lu::GraphicsPipelineConfig{
            .name = "MultiMeshPipe::Basic",
            .capacity = Lu::Core::MAX_MULTI_MESH_INSTANCES,
            .vertexShader = "shader/multi_mesh_basic.vert.spv",
            .fragmentShader = "shader/multi_mesh_basic.frag.spv"
        })
        .registerShape(
            "Mesh::StaticCube",
            Lu::Shape::Cube{
                .halfSize = glm::vec3(0.5f),
                .offset = glm::vec3(0.0f),
                .color = glm::vec4(1.0f)
            })
        .importModule<StaticMultiMeshModule>()
        .run();
}
