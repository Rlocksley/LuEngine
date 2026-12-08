// Phase 3 Visual Demo: Multi-level Arena NavMesh Baking + NavDebugModule 3D Wireframe
#include "App.hpp"
#include "Shape.hpp"
#include "FlyingCamera.hpp"
#include "NavDebugModule.hpp"

#include <iostream>

namespace {

Lu::Component::Transform makeTransform(
    const glm::vec3& pos,
    const glm::vec3& eulerRad = glm::vec3(0.0f),
    const glm::vec3& scale = glm::vec3(1.0f)) {
    return Lu::Component::Transform(pos, eulerRad, scale);
}

struct NavBakeDemoModule {
    explicit NavBakeDemoModule(flecs::world& world) {
        world.import<Lu::Module::FlyingCamera>();

        const auto cubeMesh = world.lookup("Mesh::Cube");
        const auto pipe     = world.lookup("MeshPipe::Simple");

        // Camera overlooking the arena (WASD + right-click drag)
        const glm::vec3 camPos{0.0f, 14.0f, -20.0f};
        world.entity("Camera")
            .set<Lu::Component::Transform>(makeTransform(camPos))
            .add<Lu::Component::InputState>()
            .set<Lu::Component::FlyingCamera>({
                .position      = camPos,
                .angle         = Lu::Component::FlyingCamera::lookAt(camPos, {0.0f, 0.5f, 0.0f}),
                .speed         = 14.0f,
                .rotationSpeed = 0.004f,
                .fov           = glm::radians(60.0f),
                .nearClip      = 0.1f,
                .farClip       = 300.0f,
                .direction     = glm::normalize(glm::vec3(0.0f, 0.5f, 0.0f) - camPos),
            });

        // Directional sun light
        auto sunParent = world.entity("SunParent")
            .set<Lu::Component::Transform>(makeTransform({0.0f, 20.0f, 0.0f}, {-0.8f, 0.4f, 0.0f}))
            .add<Lu::Component::TransformGpu>();
        world.entity("Sun")
            .child_of(sunParent)
            .set<Lu::Component::Light>({
                .type      = Lu::LightType::Directional,
                .color     = glm::vec3(1.0f, 0.96f, 0.90f),
                .intensity = 2.2f,
            });

        // Tiled NavMesh for the arena
        auto nav = world.entity("ArenaNav").set<Lu::Component::NavMesh>({
            .agentRadius     = 0.35f,
            .agentHeight     = 1.80f,
            .maxSlopeDegrees = 45.0f,
            .maxClimb        = 0.40f,
            .cellSize        = 0.25f,
            .cellHeight      = 0.15f,
            .tileSize        = 32,
        });

        auto spawnBox = [&](const char* name, const glm::vec3& pos, const glm::vec3& size,
                            const glm::vec3& eulerRad, const glm::vec4& color, Lu::NavArea area) {
            auto parent = world.entity((std::string(name) + "_Parent").c_str())
                .set<Lu::Component::Transform>(makeTransform(pos, eulerRad, size))
                .add<Lu::Component::TransformGpu>();

            Lu::Component::Material mat{};
            mat.albedo = color;
            mat.ambient = glm::vec4(glm::vec3(color) * 0.25f, 1.0f);
            mat.roughness = 0.8f;

            world.entity(name)
                .child_of(parent)
                .set<Lu::Component::Mesh>({cubeMesh, pipe})
                .set<Lu::Component::Material>(mat)
                .set<Lu::Component::NavSurface>({.area = area})
                .add<Lu::Component::NavMemberOf>(nav);
        };

        // Main floor
        spawnBox("Floor",     {0.0f, -0.5f, 0.0f},  {24.0f, 1.0f, 24.0f}, {0.0f, 0.0f, 0.0f}, {0.32f, 0.35f, 0.38f, 1.0f}, Lu::NavArea::Walkable);
        // Paved road strip
        spawnBox("Road",      {-6.0f, -0.45f, 0.0f}, {3.5f, 1.0f, 20.0f}, {0.0f, 0.0f, 0.0f}, {0.55f, 0.48f, 0.32f, 1.0f}, Lu::NavArea::Road);
        // Obstacle pillars
        spawnBox("PillarA",   {0.0f,  1.5f, -2.0f}, {2.5f, 3.0f, 2.5f},   {0.0f, 0.0f, 0.0f}, {0.62f, 0.28f, 0.24f, 1.0f}, Lu::NavArea::Walkable);
        spawnBox("PillarB",   {4.5f,  1.5f, -5.0f}, {2.0f, 3.0f, 6.0f},   {0.0f, 0.0f, 0.0f}, {0.62f, 0.28f, 0.24f, 1.0f}, Lu::NavArea::Walkable);
        // Elevated platform + ramp
        spawnBox("UpperDeck", {5.5f,  0.75f, 7.0f}, {7.0f, 1.5f, 6.0f},   {0.0f, 0.0f, 0.0f}, {0.36f, 0.42f, 0.48f, 1.0f}, Lu::NavArea::Walkable);
        spawnBox("Ramp",      {5.5f,  0.55f, 2.3f}, {3.5f, 0.4f, 4.8f},   {-0.38f, 0.0f, 0.0f}, {0.44f, 0.48f, 0.52f, 1.0f}, Lu::NavArea::Walkable);
    }
};

} // namespace

int main() {
    Lu::App("LuEngine — Phase 3 NavMesh Baking & NavDebugModule", false, 1280, 720)
        .registerMeshPipe(Lu::GraphicsPipelineConfig{
            .name           = "MeshPipe::Simple",
            .capacity       = 4096,
            .vertexShader   = "shader/mesh_basic.vert.spv",
            .fragmentShader = "shader/mesh_pbr.frag.spv",
            .cullMode       = VK_CULL_MODE_NONE,
        })
        .registerShape("Mesh::Cube", Lu::Shape::Cube{.halfSize = glm::vec3(0.5f)}, /*keepForNav=*/true)
        .importModule<Lu::Module::NavDebugModule>()
        .importModule<NavBakeDemoModule>()
        .run();

    return 0;
}
