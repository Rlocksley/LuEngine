// Phase 4 Visual Demo: Scout (DirectTransform) & Hero (CharacterCapsule) finding their own
// path around an S-curve wall maze to a single goal point behind the walls.
#include "App.hpp"
#include "Shape.hpp"
#include "FlyingCamera.hpp"
#include "CharacterCapsule.hpp"
#include "NavDebugModule.hpp"

namespace {

Lu::Component::Transform makeTransform(
    const glm::vec3& pos,
    const glm::vec3& eulerRad = glm::vec3(0.0f),
    const glm::vec3& scale = glm::vec3(1.0f)) {
    return Lu::Component::Transform(pos, eulerRad, scale);
}

struct NavAgentDemoModule {
    explicit NavAgentDemoModule(flecs::world& world) {
        world.import<Lu::Module::FlyingCamera>();
        world.import<Lu::Module::CharacterCapsuleModule>();

        const auto cubeMesh = world.lookup("Mesh::Cube");
        const auto pipe     = world.lookup("MeshPipe::Simple");

        // Elevated camera overlooking the entire maze (WASD + right-click drag)
        const glm::vec3 camPos{0.0f, 22.0f, -20.0f};
        world.entity("Camera")
            .set<Lu::Component::Transform>(makeTransform(camPos))
            .add<Lu::Component::InputState>()
            .set<Lu::Component::FlyingCamera>({
                .position      = camPos,
                .angle         = Lu::Component::FlyingCamera::lookAt(camPos, {0.0f, 0.0f, 1.0f}),
                .speed         = 14.0f,
                .rotationSpeed = 0.004f,
                .fov           = glm::radians(60.0f),
                .nearClip      = 0.1f,
                .farClip       = 300.0f,
                .direction     = glm::normalize(glm::vec3(0.0f, 0.0f, 1.0f) - camPos),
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
                            const glm::vec4& color, bool addNav, bool addPhysics) {
            auto parent = world.entity((std::string(name) + "_Parent").c_str())
                .set<Lu::Component::Transform>(makeTransform(pos, {0.0f, 0.0f, 0.0f}, size))
                .add<Lu::Component::TransformGpu>();
            if (addPhysics) {
                parent.set<Lu::Component::RigidBodyDesc>({
                    .shape       = Lu::Component::ShapeKind::Box,
                    .kind        = Lu::Component::BodyKind::Static,
                    .halfExtents = size * 0.5f,
                    .layer       = Lu::Layers::STATIC_ENVIRONMENT,
                });
            }

            Lu::Component::Material mat{};
            mat.albedo = color;
            mat.ambient = glm::vec4(glm::vec3(color) * 0.25f, 1.0f);
            mat.roughness = 0.8f;

            auto meshEntity = world.entity(name)
                .child_of(parent)
                .set<Lu::Component::Mesh>({cubeMesh, pipe})
                .set<Lu::Component::Material>(mat);

            if (addNav) {
                meshEntity
                    .set<Lu::Component::NavSurface>({.area = Lu::NavArea::Walkable})
                    .add<Lu::Component::NavMemberOf>(nav);
            }
        };

        // 24x24 arena floor
        spawnBox("Floor", {0.0f, -0.5f, 0.0f}, {24.0f, 1.0f, 24.0f}, {0.28f, 0.32f, 0.36f, 1.0f}, true, true);

        // S-curve maze walls (blocking the direct line to the goal behind them):
        // Wall 1 at z = -2 spans x = [-12, +6] -> forces agents through the RIGHT gap (x = +6..+12)
        spawnBox("Wall1", {-3.0f, 1.5f, -2.0f}, {18.0f, 3.0f, 1.5f}, {0.65f, 0.26f, 0.22f, 1.0f}, true, true);
        // Wall 2 at z = +4 spans x = [-6, +12] -> forces agents through the LEFT gap (x = -12..-6)
        spawnBox("Wall2", { 3.0f, 1.5f,  4.0f}, {18.0f, 3.0f, 1.5f}, {0.65f, 0.26f, 0.22f, 1.0f}, true, true);

        // Single target point behind BOTH walls
        const glm::vec3 goalPoint{8.0f, 0.0f, 8.5f};

        // Visual green beacon marker at the goal (not a NavSurface or collider)
        spawnBox("GoalBeacon", {goalPoint.x, 1.0f, goalPoint.z}, {0.6f, 2.0f, 0.6f}, {0.15f, 0.95f, 0.35f, 1.0f}, false, false);

        // Agent 1: Cyan Scout (DirectTransform) — given ONLY the single goal point behind the walls
        auto scout = world.entity("Scout")
            .set<Lu::Component::Transform>(makeTransform({-8.5f, 0.0f, -8.5f}))
            .add<Lu::Component::TransformGpu>()
            .set<Lu::Component::MeshTransform>(makeTransform({0.0f, 0.8f, 0.0f}, {0.0f, 0.0f, 0.0f}, {0.7f, 1.6f, 0.7f}))
            .set<Lu::Component::NavAgent>({.maxSpeed = 4.5f, .stoppingDistance = 0.5f})
            .set<Lu::Component::NavTarget>(Lu::Component::NavTarget::toPoint(goalPoint));

        Lu::Component::Material scoutMat{};
        scoutMat.albedo = {0.20f, 0.85f, 0.95f, 1.0f};
        scoutMat.ambient = {0.10f, 0.30f, 0.35f, 1.0f};
        world.entity("ScoutVisual").child_of(scout)
            .set<Lu::Component::Mesh>({cubeMesh, pipe})
            .set<Lu::Component::Material>(scoutMat);

        // Agent 2: Orange Hero (Jolt CharacterCapsule) — also given ONLY the single goal point behind the walls
        auto hero = world.entity("Hero")
            .set<Lu::Component::Transform>(makeTransform({-5.5f, 0.05f, -8.5f}))
            .add<Lu::Component::TransformGpu>()
            .set<Lu::Component::MeshTransform>(makeTransform({0.0f, 0.9f, 0.0f}, {0.0f, 0.0f, 0.0f}, {0.7f, 1.8f, 0.7f}))
            .set<Lu::Component::CharacterCapsule>({.radius = 0.35f, .halfHeight = 0.55f, .maxWalkSpeed = 3.0f, .maxRunSpeed = 5.0f})
            .set<Lu::Component::NavAgent>({.maxSpeed = 4.5f, .stoppingDistance = 0.7f, .locomotion = Lu::NavLocomotion::DriveCharacterCapsule})
            .set<Lu::Component::NavTarget>(Lu::Component::NavTarget::toPoint(goalPoint));

        Lu::Component::Material heroMat{};
        heroMat.albedo = {1.0f, 0.55f, 0.15f, 1.0f};
        heroMat.ambient = {0.35f, 0.20f, 0.05f, 1.0f};
        world.entity("HeroVisual").child_of(hero)
            .set<Lu::Component::Mesh>({cubeMesh, pipe})
            .set<Lu::Component::Material>(heroMat);
    }
};

} // namespace

int main() {
    Lu::App("LuEngine — Phase 4 Wall Maze Pathfinding Demo", false, 1280, 720)
        .registerMeshPipe(Lu::GraphicsPipelineConfig{
            .name           = "MeshPipe::Simple",
            .capacity       = 4096,
            .vertexShader   = "shader/mesh_basic.vert.spv",
            .fragmentShader = "shader/mesh_pbr.frag.spv",
            .cullMode       = VK_CULL_MODE_NONE,
        })
        .registerShape("Mesh::Cube", Lu::Shape::Cube{.halfSize = glm::vec3(0.5f)}, /*keepForNav=*/true)
        .importModule<Lu::Module::NavDebugModule>()
        .importModule<NavAgentDemoModule>()
        .run();

    return 0;
}
