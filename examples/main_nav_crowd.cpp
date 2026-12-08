// Phase 5 Visual Demo: 40-Agent DetourCrowd RVO Avoidance Crossing a Fortress Doorway
#include "App.hpp"
#include "Shape.hpp"
#include "FlyingCamera.hpp"
#include "NavDebugModule.hpp"

#include <iostream>
#include <memory>
#include <string>

namespace {

Lu::Component::Transform makeTransform(
    const glm::vec3& pos,
    const glm::vec3& eulerRad = glm::vec3(0.0f),
    const glm::vec3& scale = glm::vec3(1.0f)) {
    return Lu::Component::Transform(pos, eulerRad, scale);
}

struct CrowdSquadTag {
    glm::vec3 pointA{0.0f};
    glm::vec3 pointB{0.0f};
    bool headingToB{true};
};

struct NavCrowdDemoModule {
    explicit NavCrowdDemoModule(flecs::world& world) {
        world.import<Lu::Module::FlyingCamera>();
        world.component<CrowdSquadTag>();

        const auto cubeMesh = world.lookup("Mesh::Cube");
        const auto pipe     = world.lookup("MeshPipe::Simple");

        const glm::vec3 camPos{0.0f, 22.0f, -22.0f};
        world.entity("Camera")
            .set<Lu::Component::Transform>(makeTransform(camPos))
            .add<Lu::Component::InputState>()
            .set<Lu::Component::FlyingCamera>({
                .position      = camPos,
                .angle         = Lu::Component::FlyingCamera::lookAt(camPos, {0.0f, 0.0f, 0.0f}),
                .speed         = 16.0f,
                .rotationSpeed = 0.004f,
                .fov           = glm::radians(60.0f),
                .nearClip      = 0.1f,
                .farClip       = 300.0f,
                .direction     = glm::normalize(glm::vec3(0.0f, 0.0f, 0.0f) - camPos),
            });

        auto sunParent = world.entity("SunParent")
            .set<Lu::Component::Transform>(makeTransform({0.0f, 25.0f, 0.0f}, {-0.8f, 0.4f, 0.0f}))
            .add<Lu::Component::TransformGpu>();
        world.entity("Sun")
            .child_of(sunParent)
            .set<Lu::Component::Light>({
                .type      = Lu::LightType::Directional,
                .color     = glm::vec3(1.0f, 0.96f, 0.90f),
                .intensity = 2.2f,
            });

        auto nav = world.entity("CrowdNav").set<Lu::Component::NavMesh>({
            .agentRadius = 0.35f,
            .agentHeight = 1.80f,
            .cellSize    = 0.25f,
            .cellHeight  = 0.15f,
            .tileSize    = 32,
            .maxAgents   = 128,
        });

        auto spawnBox = [&](const char* name, const glm::vec3& pos, const glm::vec3& size,
                            const glm::vec4& color) {
            auto parent = world.entity((std::string(name) + "_Parent").c_str())
                .set<Lu::Component::Transform>(makeTransform(pos, {0.0f, 0.0f, 0.0f}, size))
                .add<Lu::Component::TransformGpu>();
            Lu::Component::Material mat{};
            mat.albedo = color;
            mat.ambient = glm::vec4(glm::vec3(color) * 0.25f, 1.0f);
            mat.roughness = 0.8f;

            world.entity(name)
                .child_of(parent)
                .set<Lu::Component::Mesh>({cubeMesh, pipe})
                .set<Lu::Component::Material>(mat)
                .set<Lu::Component::NavSurface>({.area = Lu::NavArea::Walkable})
                .add<Lu::Component::NavMemberOf>(nav);
        };

        // 32x20 arena with a central fortress wall & 4.5m doorway
        spawnBox("Floor", {0.0f, -0.5f, 0.0f},   {32.0f, 1.0f, 20.0f}, {0.28f, 0.32f, 0.36f, 1.0f});
        spawnBox("WallN", {0.0f,  1.5f,  6.125f}, {1.2f,  3.0f, 7.75f}, {0.65f, 0.26f, 0.22f, 1.0f});
        spawnBox("WallS", {0.0f,  1.5f, -6.125f}, {1.2f,  3.0f, 7.75f}, {0.65f, 0.26f, 0.22f, 1.0f});

        auto spawnUnit = [&](const std::string& name, const glm::vec3& a, const glm::vec3& b, const glm::vec4& color) {
            // Spawn frozen (no NavTarget until Space is pressed)
            auto u = world.entity(name.c_str())
                .set<Lu::Component::Transform>(makeTransform(a))
                .add<Lu::Component::TransformGpu>()
                .set<Lu::Component::MeshTransform>(makeTransform({0.0f, 0.75f, 0.0f}, {0.0f, 0.0f, 0.0f}, {0.6f, 1.5f, 0.6f}))
                .set<Lu::Component::NavAgent>({.radius = 0.35f, .maxSpeed = 4.2f, .stoppingDistance = 0.8f, .avoidanceQuality = 3})
                .set<CrowdSquadTag>({a, b, true})
                .add<Lu::Component::NavMemberOf>(nav);

            Lu::Component::Material mat{};
            mat.albedo = color;
            mat.ambient = glm::vec4(glm::vec3(color) * 0.3f, 1.0f);
            world.entity((name + "_Vis").c_str())
                .child_of(u)
                .set<Lu::Component::Mesh>({cubeMesh, pipe})
                .set<Lu::Component::Material>(mat);
        };

        // 20 Cyan units (left -> right) vs. 20 Orange units (right -> left)
        for (int i = 0; i < 20; ++i) {
            const float row = static_cast<float>(i / 5);
            const float col = static_cast<float>(i % 5) - 2.0f;
            const float z   = col * 1.5f;
            const glm::vec3 leftPos{-11.0f - row * 1.3f, 0.0f, z};
            const glm::vec3 rightPos{11.0f + row * 1.3f, 0.0f, z};
            spawnUnit("Cyan_" + std::to_string(i),   leftPos,  rightPos, {0.15f, 0.85f, 0.95f, 1.0f});
            spawnUnit("Orange_" + std::to_string(i), rightPos, leftPos,  {1.00f, 0.55f, 0.15f, 1.0f});
        }

        struct CrowdControlState {
            bool running{false};
            bool spaceWasDown{false};
        };
        auto ctrl = std::make_shared<CrowdControlState>();
        auto squadQuery = world.query<const CrowdSquadTag>();

        // Press Space to start / freeze / resume all 40 crowd agents
        world.system<const Lu::Component::InputState>("CrowdSpaceToggle")
            .kind(flecs::OnUpdate)
            .each([ctrl, squadQuery](flecs::entity, const Lu::Component::InputState& input) {
                const bool spaceDown = input.isKeyDown(Lu::KeyCode::keySpace);
                if (spaceDown && !ctrl->spaceWasDown) {
                    ctrl->running = !ctrl->running;
                    squadQuery.each([&](flecs::entity unit, const CrowdSquadTag& squad) {
                        if (ctrl->running) {
                            const glm::vec3 next = squad.headingToB ? squad.pointB : squad.pointA;
                            unit.set<Lu::Component::NavTarget>(Lu::Component::NavTarget::toPoint(next, 0.0f, 0.8f));
                        } else {
                            unit.remove<Lu::Component::NavTarget>();
                        }
                    });
                    std::cout << (ctrl->running ? "[CrowdDemo] STARTED (press Space to freeze)\n"
                                                : "[CrowdDemo] FROZEN (press Space to resume)\n")
                              << std::flush;
                }
                ctrl->spaceWasDown = spaceDown;
            });

        // Continuously bounce each unit back across the doorway when it arrives (while running)
        world.observer<CrowdSquadTag>("CrowdBounceOnArrive")
            .event(flecs::OnAdd)
            .with<Lu::Component::NavArrived>()
            .each([ctrl](flecs::entity e, CrowdSquadTag& squad) {
                if (!ctrl->running) return;
                squad.headingToB = !squad.headingToB;
                const glm::vec3 next = squad.headingToB ? squad.pointB : squad.pointA;
                e.set<Lu::Component::NavTarget>(Lu::Component::NavTarget::toPoint(next, 0.0f, 0.8f));
            });
    }
};

} // namespace

int main() {
    Lu::App("LuEngine — Phase 5 DetourCrowd (Press SPACE to Start / Freeze)", false, 1280, 720)
        .registerMeshPipe(Lu::GraphicsPipelineConfig{
            .name           = "MeshPipe::Simple",
            .capacity       = 4096,
            .vertexShader   = "shader/mesh_basic.vert.spv",
            .fragmentShader = "shader/mesh_pbr.frag.spv",
            .cullMode       = VK_CULL_MODE_NONE,
        })
        .registerShape("Mesh::Cube", Lu::Shape::Cube{.halfSize = glm::vec3(0.5f)}, /*keepForNav=*/true)
        .importModule<Lu::Module::NavDebugModule>()
        .importModule<NavCrowdDemoModule>()
        .run();

    return 0;
}
