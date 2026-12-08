// ============================================================================
//  Phase 6 Big Interactive Showcase: Dynamic Worlds
//
//  Exercises EVERY Phase 6 feature in one 3D fortress arena:
//    1. DetourTileCache Dynamic Gate (NavObstacle Box) — press [G] to open/close!
//    2. Moving Dynamic Barricade (NavObstacle Cylinder) sliding in the north bypass!
//    3. Swamp vs. Paved Road (NavAreaVolume + per-agent NavQueryFilter):
//         - Blue Soldiers avoid the murky Swamp and take the golden Road detour.
//         - Green Swamp Rangers (custom filter) cut straight through the Swamp!
//    4. Jump-Pad Watchtower (NavOffMeshLink):
//         - Purple Jumpers leap across the magenta off-mesh link onto the high deck!
//    5. Random Wander Scouts (ECS NavQuery::RandomPointInRadius):
//         - White/Gold Explorers continuously query random reachable points!
//
//  Controls:
//    WASD + Right-Click Drag : Fly camera
//    SPACE                   : Start / Freeze all agents
//    G                       : Toggle Main Gate (NavObstacle) open / closed
//    R                       : Pick new random NavQuery targets for Explorers
// ============================================================================
#include "App.hpp"
#include "Shape.hpp"
#include "FlyingCamera.hpp"
#include "NavDebugModule.hpp"

#include <cmath>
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

struct ShuttleRole {
    glm::vec3 pointA{0.0f};
    glm::vec3 pointB{0.0f};
    bool headingToB{true};
    float speed{4.2f};
};

struct WanderExplorerTag {};

struct DynamicShowcaseModule {
    explicit DynamicShowcaseModule(flecs::world& world) {
        world.import<Lu::Module::FlyingCamera>();
        world.component<ShuttleRole>();
        world.component<WanderExplorerTag>();

        const auto cubeMesh = world.lookup("Mesh::Cube");
        const auto cylMesh  = world.lookup("Mesh::Cylinder");
        const auto pipe     = world.lookup("MeshPipe::Simple");

        // Elevated overview camera covering the whole 36x28 fortress arena
        const glm::vec3 camPos{0.0f, 26.0f, -26.0f};
        world.entity("Camera")
            .set<Lu::Component::Transform>(makeTransform(camPos))
            .add<Lu::Component::InputState>()
            .set<Lu::Component::FlyingCamera>({
                .position      = camPos,
                .angle         = Lu::Component::FlyingCamera::lookAt(camPos, {0.0f, 0.5f, 1.0f}),
                .speed         = 18.0f,
                .rotationSpeed = 0.004f,
                .fov           = glm::radians(60.0f),
                .nearClip      = 0.1f,
                .farClip       = 400.0f,
                .direction     = glm::normalize(glm::vec3(0.0f, 0.5f, 1.0f) - camPos),
            });

        auto sunParent = world.entity("SunParent")
            .set<Lu::Component::Transform>(makeTransform({0.0f, 35.0f, 0.0f}, {-0.85f, 0.45f, 0.0f}))
            .add<Lu::Component::TransformGpu>();
        world.entity("Sun")
            .child_of(sunParent)
            .set<Lu::Component::Light>({
                .type      = Lu::LightType::Directional,
                .color     = glm::vec3(1.0f, 0.96f, 0.90f),
                .intensity = 2.3f,
            });

        // Tiled NavMesh with DetourTileCache enabled (tileSize = 32 -> 8m tiles)
        auto nav = world.entity("FortressNav").set<Lu::Component::NavMesh>({
            .agentRadius     = 0.35f,
            .agentHeight     = 1.80f,
            .maxSlopeDegrees = 45.0f,
            .maxClimb        = 0.40f,
            .cellSize        = 0.25f,
            .cellHeight      = 0.15f,
            .tileSize        = 32,
            .maxAgents       = 128,
        });

        auto spawnBox = [&](const char* name, const glm::vec3& pos, const glm::vec3& size,
                            const glm::vec4& color, bool isNavSurface) -> flecs::entity {
            auto parent = world.entity((std::string(name) + "_Parent").c_str())
                .set<Lu::Component::Transform>(makeTransform(pos, {0.0f, 0.0f, 0.0f}, size))
                .add<Lu::Component::TransformGpu>();
            Lu::Component::Material mat{};
            mat.albedo = color;
            mat.ambient = glm::vec4(glm::vec3(color) * 0.25f, 1.0f);
            mat.roughness = 0.8f;

            auto mesh = world.entity(name)
                .child_of(parent)
                .set<Lu::Component::Mesh>({cubeMesh, pipe})
                .set<Lu::Component::Material>(mat);
            if (isNavSurface) {
                mesh.set<Lu::Component::NavSurface>({.area = Lu::NavArea::Walkable})
                    .add<Lu::Component::NavMemberOf>(nav);
            }
            return parent;
        };

        // ---- 1. Main Fortress Courtyard (36 x 28) --------------------------
        spawnBox("CourtyardFloor", {0.0f, -0.5f, 0.0f}, {36.0f, 1.0f, 28.0f}, {0.26f, 0.29f, 0.33f, 1.0f}, true);

        // Fortress dividing wall at x = -2 (separating West Courtyard from East Courtyard):
        //   - South wall:  z in [-14, -4.5]
        //   - Middle wall: z in [+0.5, +7.0]
        //   Leaves Main Gate at z in [-4.5, +0.5] (5m wide) and North Bypass at z in [+7.0, +14.0] (7m wide)
        spawnBox("WallSouth",  {-2.0f, 1.5f, -9.25f}, {1.2f, 3.0f, 9.5f}, {0.58f, 0.26f, 0.22f, 1.0f}, true);
        spawnBox("WallMiddle", {-2.0f, 1.5f,  3.75f}, {1.2f, 3.0f, 6.5f}, {0.58f, 0.26f, 0.22f, 1.0f}, true);

        // ---- 2. Dynamic Gate (NavObstacle Box — press [G] to open/close) ---
        auto gateRoot = world.entity("DynamicGate")
            .set<Lu::Component::Transform>(makeTransform({-2.0f, 1.25f, -2.0f}))
            .add<Lu::Component::TransformGpu>()
            .set<Lu::Component::MeshTransform>(makeTransform({0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}, {0.9f, 2.5f, 5.2f}))
            .set<Lu::Component::NavObstacle>({
                .shape       = Lu::NavObstacleShape::Box,
                .halfExtents = {0.75f, 1.5f, 2.75f},
                .active      = true, // starts CLOSED!
            })
            .add<Lu::Component::NavMemberOf>(nav);
        {
            Lu::Component::Material gMat{};
            gMat.albedo = {0.92f, 0.18f, 0.18f, 1.0f};
            gMat.ambient = {0.35f, 0.05f, 0.05f, 1.0f};
            gMat.emission = {0.25f, 0.02f, 0.02f, 0.0f};
            world.entity("DynamicGateVis").child_of(gateRoot)
                .set<Lu::Component::Mesh>({cubeMesh, pipe})
                .set<Lu::Component::Material>(gMat);
        }

        // ---- 3. Moving Barricade (NavObstacle Cylinder in North Bypass) ----
        auto barricadeRoot = world.entity("MovingBarricade")
            .set<Lu::Component::Transform>(makeTransform({-2.0f, 1.0f, 10.5f}))
            .add<Lu::Component::TransformGpu>()
            .set<Lu::Component::MeshTransform>(makeTransform({0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}, {1.1f, 1.0f, 1.1f}))
            .set<Lu::Component::NavObstacle>({
                .shape       = Lu::NavObstacleShape::Cylinder,
                .halfExtents = {1.1f, 1.2f, 1.1f},
                .active      = true,
            })
            .add<Lu::Component::NavMemberOf>(nav);
        {
            Lu::Component::Material bMat{};
            bMat.albedo = {0.95f, 0.80f, 0.15f, 1.0f};
            bMat.ambient = {0.30f, 0.25f, 0.05f, 1.0f};
            world.entity("MovingBarricadeVis").child_of(barricadeRoot)
                .set<Lu::Component::Mesh>({cylMesh, pipe})
                .set<Lu::Component::Material>(bMat);
        }

        // ---- 4. Swamp (NavArea::Mud) vs. Golden Road (NavArea::Road) -------
        // Located in the South-East quadrant (x in [+2, +14], z in [-12, -4])
        spawnBox("SwampVisual", {7.5f, -0.47f, -8.5f}, {6.5f, 1.0f, 4.5f}, {0.38f, 0.28f, 0.14f, 1.0f}, false);
        world.entity("SwampVolume")
            .set<Lu::Component::Transform>(makeTransform({7.5f, 0.0f, -8.5f}))
            .set<Lu::Component::NavAreaVolume>({
                .shape       = Lu::NavVolumeShape::Box,
                .halfExtents = {3.25f, 1.5f, 2.25f},
                .area        = Lu::NavArea::Mud,
            })
            .add<Lu::Component::NavMemberOf>(nav);

        // Golden road curving north of the swamp
        spawnBox("RoadVisual", {7.5f, -0.46f, -3.5f}, {12.0f, 1.0f, 2.5f}, {0.72f, 0.60f, 0.28f, 1.0f}, false);
        world.entity("RoadVolume")
            .set<Lu::Component::Transform>(makeTransform({7.5f, 0.0f, -3.5f}))
            .set<Lu::Component::NavAreaVolume>({
                .shape       = Lu::NavVolumeShape::Box,
                .halfExtents = {6.0f, 1.5f, 1.25f},
                .area        = Lu::NavArea::Road,
            })
            .add<Lu::Component::NavMemberOf>(nav);

        // ---- 5. High Watchtower + Bidirectional NavOffMeshLink Jump-Pad ----
        // Elevated deck at x in [+9, +16], z in [+5, +12], top surface at y = 2.6m (NO ramp!)
        spawnBox("WatchtowerDeck", {12.5f, 1.3f, 8.5f}, {7.0f, 2.6f, 7.0f}, {0.34f, 0.38f, 0.48f, 1.0f}, true);
        // Visual jump-pad markers
        spawnBox("JumpPadBottom", {7.0f, 0.05f, 8.5f}, {1.2f, 0.1f, 1.2f}, {0.95f, 0.20f, 0.95f, 1.0f}, false);
        spawnBox("JumpPadTop",    {10.0f, 2.65f, 8.5f},{1.2f, 0.1f, 1.2f}, {0.95f, 0.20f, 0.95f, 1.0f}, false);

        world.entity("WatchtowerJumpLink")
            .set<Lu::Component::NavOffMeshLink>({
                .start         = { 7.0f, 0.0f, 8.5f},
                .end           = {10.0f, 2.6f, 8.5f},
                .radius        = 0.8f,
                .bidirectional = true,
                .area          = Lu::NavArea::Jump,
            })
            .add<Lu::Component::NavMemberOf>(nav);

        // ---- 6. Spawn the 4 Distinct Agent Squads (start frozen until SPACE) ----
        auto spawnAgent = [&](const std::string& name, const glm::vec3& start, const glm::vec4& color,
                              float speed, const Lu::Component::NavQueryFilter* customFilter = nullptr) -> flecs::entity {
            auto e = world.entity(name.c_str())
                .set<Lu::Component::Transform>(makeTransform(start))
                .add<Lu::Component::TransformGpu>()
                .set<Lu::Component::MeshTransform>(makeTransform({0.0f, 0.8f, 0.0f}, {0.0f, 0.0f, 0.0f}, {0.65f, 1.6f, 0.65f}))
                .set<Lu::Component::NavAgent>({.radius = 0.35f, .maxSpeed = speed, .stoppingDistance = 0.7f, .avoidanceQuality = 3})
                .add<Lu::Component::NavMemberOf>(nav);
            if (customFilter) {
                e.set<Lu::Component::NavQueryFilter>(*customFilter);
            }
            Lu::Component::Material mat{};
            mat.albedo = color;
            mat.ambient = glm::vec4(glm::vec3(color) * 0.3f, 1.0f);
            world.entity((name + "_Vis").c_str())
                .child_of(e)
                .set<Lu::Component::Mesh>({cubeMesh, pipe})
                .set<Lu::Component::Material>(mat);
            return e;
        };

        // Squad A (6 Cyan Couriers): Shuttle across the Dynamic Gate!
        for (int i = 0; i < 6; ++i) {
            const float z = -3.5f + static_cast<float>(i) * 1.1f;
            auto e = spawnAgent("Courier_" + std::to_string(i), {-12.0f, 0.0f, z}, {0.15f, 0.88f, 0.96f, 1.0f}, 4.5f);
            e.set<ShuttleRole>({{-12.0f, 0.0f, z}, {3.0f, 0.0f, z}, true, 4.5f});
        }

        // Squad B (3 Blue Soldiers — avoid Swamp, take Golden Road)
        Lu::Component::NavQueryFilter soldierFilter{};
        soldierFilter.areaCosts[static_cast<size_t>(Lu::NavArea::Mud)]  = 12.0f;
        soldierFilter.areaCosts[static_cast<size_t>(Lu::NavArea::Road)] = 0.45f;
        for (int i = 0; i < 3; ++i) {
            const float z = -9.5f + static_cast<float>(i) * 1.0f;
            auto e = spawnAgent("Soldier_" + std::to_string(i), {1.5f, 0.0f, z}, {0.20f, 0.45f, 1.00f, 1.0f}, 4.0f, &soldierFilter);
            e.set<ShuttleRole>({{1.5f, 0.0f, z}, {14.5f, 0.0f, z}, true, 4.0f});
        }

        // Squad C (3 Green Swamp Rangers — cut straight through the Mud!)
        Lu::Component::NavQueryFilter rangerFilter{};
        rangerFilter.areaCosts[static_cast<size_t>(Lu::NavArea::Mud)]  = 0.75f;
        rangerFilter.areaCosts[static_cast<size_t>(Lu::NavArea::Road)] = 1.0f;
        for (int i = 0; i < 3; ++i) {
            const float z = -9.0f + static_cast<float>(i) * 1.0f;
            auto e = spawnAgent("Ranger_" + std::to_string(i), {1.5f, 0.0f, z}, {0.18f, 0.90f, 0.35f, 1.0f}, 4.0f, &rangerFilter);
            e.set<ShuttleRole>({{1.5f, 0.0f, z}, {14.5f, 0.0f, z}, true, 4.0f});
        }

        // Squad D (3 Purple Jumpers — leap across the OffMeshLink onto the Watchtower!)
        for (int i = 0; i < 3; ++i) {
            const float z = 7.0f + static_cast<float>(i) * 1.3f;
            auto e = spawnAgent("Jumper_" + std::to_string(i), {3.5f, 0.0f, z}, {0.82f, 0.25f, 0.98f, 1.0f}, 4.2f);
            e.set<ShuttleRole>({{3.5f, 0.0f, z}, {13.5f, 2.6f, z}, true, 4.2f});
        }

        // Squad E (4 Gold Explorers — wander randomly using ECS NavQuery::RandomPointInRadius!)
        for (int i = 0; i < 4; ++i) {
            auto e = spawnAgent("Explorer_" + std::to_string(i), {-12.0f + i * 2.0f, 0.0f, 9.0f}, {1.0f, 0.82f, 0.25f, 1.0f}, 3.8f);
            e.add<WanderExplorerTag>();
        }

        // ---- 7. Interactive Controls & Live Simulation Systems -------------
        struct ShowcaseState {
            bool running{false};
            bool gateClosed{true};
            bool spaceWasDown{false};
            bool gWasDown{false};
            bool rWasDown{false};
            float barricadeTime{0.0f};
        };
        auto state = std::make_shared<ShowcaseState>();
        auto shuttleQuery  = world.query<ShuttleRole>();
        auto explorerQuery = world.query<const WanderExplorerTag, const Lu::Component::Transform>();

        auto dispatchExplorerQueries = [explorerQuery, nav]() {
            explorerQuery.each([&](flecs::entity e, const WanderExplorerTag&, const Lu::Component::Transform& tf) {
                e.set<Lu::Component::NavQueryRequest>({
                    .kind    = Lu::NavQueryKind::RandomPointInRadius,
                    .origin  = tf.position,
                    .radius  = 12.0f,
                    .oneShot = true,
                });
                e.add<Lu::Component::NavQuery>();
                e.add<Lu::Component::NavMemberOf>(nav);
            });
        };

        std::cout << "=== LuEngine Phase 6 Dynamic Worlds Showcase ===\n"
                  << "  [SPACE] Start / Freeze all agents\n"
                  << "  [G]     Open / Close Dynamic Gate (DetourTileCache NavObstacle)\n"
                  << "  [R]     Pick new random NavQuery targets for Gold Explorers\n"
                  << "  [WASD + RMB] Fly camera\n" << std::flush;

        world.system<const Lu::Component::InputState>("ShowcaseInput")
            .kind(flecs::OnUpdate)
            .each([state, shuttleQuery, explorerQuery, dispatchExplorerQueries, gateRoot, barricadeRoot](
                flecs::iter& it, size_t, const Lu::Component::InputState& input) {
                // [SPACE] Start / Freeze
                const bool spaceDown = input.isKeyDown(Lu::KeyCode::keySpace);
                if (spaceDown && !state->spaceWasDown) {
                    state->running = !state->running;
                    shuttleQuery.each([&](flecs::entity e, ShuttleRole& s) {
                        if (state->running) {
                            const glm::vec3 dst = s.headingToB ? s.pointB : s.pointA;
                            e.set<Lu::Component::NavTarget>(Lu::Component::NavTarget::toPoint(dst, s.speed, 0.7f));
                        } else {
                            e.remove<Lu::Component::NavTarget>();
                        }
                    });
                    if (state->running) {
                        dispatchExplorerQueries();
                    } else {
                        explorerQuery.each([](flecs::entity e, const WanderExplorerTag&, const Lu::Component::Transform&) {
                            e.remove<Lu::Component::NavTarget>();
                        });
                    }
                    std::cout << (state->running ? "[Showcase] RUNNING\n" : "[Showcase] FROZEN\n") << std::flush;
                }
                state->spaceWasDown = spaceDown;

                // [G] Toggle Main Gate NavObstacle open / closed
                const bool gDown = input.isKeyDown(Lu::KeyCode::keyG);
                if (gDown && !state->gWasDown) {
                    state->gateClosed = !state->gateClosed;
                    if (gateRoot.is_alive()) {
                        gateRoot.set<Lu::Component::Transform>(makeTransform(
                            {-2.0f, state->gateClosed ? 1.25f : 4.2f, -2.0f}));
                        gateRoot.set<Lu::Component::NavObstacle>({
                            .shape       = Lu::NavObstacleShape::Box,
                            .halfExtents = {0.75f, 1.5f, 2.75f},
                            .active      = state->gateClosed,
                        });
                    }
                    std::cout << (state->gateClosed ? "[Showcase] Gate CLOSED (NavObstacle active — carving NavMesh)\n"
                                                    : "[Showcase] Gate OPEN (NavObstacle disabled — direct path restored)\n")
                              << std::flush;
                }
                state->gWasDown = gDown;

                // [R] Re-roll random NavQuery targets for Explorers
                const bool rDown = input.isKeyDown(Lu::KeyCode::keyR);
                if (rDown && !state->rWasDown && state->running) {
                    dispatchExplorerQueries();
                    std::cout << "[Showcase] Re-rolled Explorer NavQuery::RandomPointInRadius targets\n" << std::flush;
                }
                state->rWasDown = rDown;

                // Slide the yellow cylindrical barricade gently across the North Bypass when running
                if (state->running && barricadeRoot.is_alive()) {
                    state->barricadeTime += it.delta_time();
                    const float z = 10.5f + std::sin(state->barricadeTime * 0.9f) * 2.2f;
                    barricadeRoot.set<Lu::Component::Transform>(makeTransform({-2.0f, 1.0f, z}));
                }
            });

        // Bounce shuttle squads (Couriers, Soldiers, Rangers, Jumpers) back & forth on arrival
        world.observer<ShuttleRole>("ShuttleBounce")
            .event(flecs::OnAdd)
            .with<Lu::Component::NavArrived>()
            .each([state](flecs::entity e, ShuttleRole& s) {
                if (!state->running) return;
                s.headingToB = !s.headingToB;
                const glm::vec3 dst = s.headingToB ? s.pointB : s.pointA;
                e.set<Lu::Component::NavTarget>(Lu::Component::NavTarget::toPoint(dst, s.speed, 0.7f));
            });

        // Explorers: consume NavQueryResult when oneShot finishes, and issue a new query on NavArrived!
        world.system<const Lu::Component::NavQueryResult>("ApplyExplorerNavQuery")
            .with<WanderExplorerTag>()
            .without<Lu::Component::NavQuery>()
            .kind(flecs::OnUpdate)
            .each([state](flecs::entity e, const Lu::Component::NavQueryResult& res) {
                if (!state->running || !res.valid) return;
                e.set<Lu::Component::NavTarget>(Lu::Component::NavTarget::toPoint(res.point, 3.8f, 0.7f));
                e.remove<Lu::Component::NavQueryResult>();
            });

        world.observer<const Lu::Component::Transform>("ExplorerNextRandom")
            .event(flecs::OnAdd)
            .with<WanderExplorerTag>().filter()
            .with<Lu::Component::NavArrived>()
            .each([state, nav](flecs::entity e, const Lu::Component::Transform& tf) {
                if (!state->running) return;
                e.set<Lu::Component::NavQueryRequest>({
                    .kind    = Lu::NavQueryKind::RandomPointInRadius,
                    .origin  = tf.position,
                    .radius  = 12.0f,
                    .oneShot = true,
                });
                e.add<Lu::Component::NavQuery>();
                e.add<Lu::Component::NavMemberOf>(nav);
            });
    }
};

} // namespace

int main() {
    Lu::App("LuEngine — Phase 6 Dynamic Worlds (SPACE=Start/Pause, G=Toggle Gate, R=Random Query)", false, 1360, 780)
        .registerMeshPipe(Lu::GraphicsPipelineConfig{
            .name           = "MeshPipe::Simple",
            .capacity       = 4096,
            .vertexShader   = "shader/mesh_basic.vert.spv",
            .fragmentShader = "shader/mesh_pbr.frag.spv",
            .cullMode       = VK_CULL_MODE_NONE,
        })
        .registerShape("Mesh::Cube",     Lu::Shape::Cube{.halfSize = glm::vec3(0.5f)}, /*keepForNav=*/true)
        .registerShape("Mesh::Cylinder", Lu::Shape::Cylinder{.radius = 1.0f, .halfHeight = 1.0f, .segments = 20}, /*keepForNav=*/false)
        .importModule<Lu::Module::NavDebugModule>()
        .importModule<DynamicShowcaseModule>()
        .run();

    return 0;
}
