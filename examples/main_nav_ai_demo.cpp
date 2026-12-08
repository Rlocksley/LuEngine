// ============================================================================
//  Phase 8.4 Big 3D Showcase: Stealth & Tactical Guard AI
//
//  Demonstrates the complete AIModule + NavMeshModule + PhysicsModule stack:
//    1. Vision Cones + Jolt Narrow-Phase LOS:
//         - Hide behind the fortress walls/pillars to break guard line-of-sight!
//    2. Hearing + Squad Alert Propagation:
//         - Press [N] to emit an AINoiseEvent at the player's position.
//         - Guards spotting the player call AI::emitSquadAlert() to rally allies!
//    3. Hybrid HFSM + Utility AI (AIGraphBuilder + staggered AIBrain):
//         - Green  = Patrol      (cycles courtyard patrol waypoints)
//         - Yellow = Investigate (walks to noise/alert origin, searches, resumes)
//         - Orange = Chase       (pursues player with DetourCrowd avoidance)
//         - Purple = Flee        (injured guards query NavQuery::RandomPointInRadius
//                                 away from the player and sprint to safety!)
//    4. Dynamic Gate (DetourTileCache NavObstacle):
//         - Press [G] to open/close the central gate and watch chasing guards reroute!
//    5. AIDebugModule + NavDebugModule:
//         - Live 3D vision cones, target tethers, NavMesh overlay, and paths.
//
//  Controls:
//    Arrow Keys / IJKL  : Move Player (Cyan Cylinder)
//    WASD + RMB Drag    : Fly Camera
//    [N]                : Emit Decoy Noise pulse at player position
//    [G]                : Toggle Dynamic Gate open / closed
//    [H]                : Toggle Guard Injury (triggers tactical Flee!)
//    [C]                : Toggle Player Stealth Crouch (reduces visibility)
// ============================================================================
#include "App.hpp"
#include "Shape.hpp"
#include "FlyingCamera.hpp"
#include "NavDebugModule.hpp"
#include "AIDebugModule.hpp"
#include "PhysicsComponents.hpp"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

namespace {

Lu::Component::Transform makeTransform(
    const glm::vec3& pos,
    const glm::vec3& eulerRad = glm::vec3(0.0f),
    const glm::vec3& scale = glm::vec3(1.0f)) {
    return Lu::Component::Transform(pos, eulerRad, scale);
}

struct GuardPatrolRoute {
    std::vector<glm::vec3> waypoints;
    size_t index{0};
    flecs::entity bodyVis{};
    glm::vec4 lastTint{-1.0f};
};

struct DemoState {
    bool gateClosed{false};
    bool guardsInjured{false};
    bool playerStealth{false};
    bool gWasDown{false};
    bool nWasDown{false};
    bool hWasDown{false};
    bool cWasDown{false};
    float footstepTimer{0.0f};
};

struct GuardAIShowcaseModule {
    explicit GuardAIShowcaseModule(flecs::world& world) {
        using namespace Lu;
        using namespace Lu::Component;

        world.import<Module::FlyingCamera>();
        world.component<GuardPatrolRoute>();

        const auto cubeMesh = world.lookup("Mesh::Cube");
        const auto cylMesh  = world.lookup("Mesh::Cylinder");
        const auto pipe     = world.lookup("MeshPipe::Simple");

        // Elevated overview camera covering the 40x32 courtyard
        const glm::vec3 camPos{0.0f, 28.0f, -28.0f};
        world.entity("Camera")
            .set<Transform>(makeTransform(camPos))
            .add<InputState>()
            .set<FlyingCamera>({
                .position      = camPos,
                .angle         = FlyingCamera::lookAt(camPos, {0.0f, 0.5f, 0.0f}),
                .speed         = 20.0f,
                .rotationSpeed = 0.004f,
                .fov           = glm::radians(60.0f),
                .nearClip      = 0.1f,
                .farClip       = 400.0f,
                .direction     = glm::normalize(glm::vec3(0.0f, 0.5f, 0.0f) - camPos),
            });

        auto sunParent = world.entity("SunParent")
            .set<Transform>(makeTransform({0.0f, 38.0f, 0.0f}, {-0.85f, 0.45f, 0.0f}))
            .add<TransformGpu>();
        world.entity("Sun")
            .child_of(sunParent)
            .set<Light>({
                .type      = LightType::Directional,
                .color     = glm::vec3(1.0f, 0.96f, 0.90f),
                .intensity = 2.3f,
            });

        // Tiled DetourTileCache NavMesh (tileSize = 32 -> 8m tiles)
        auto nav = world.entity("GuardFortressNav").set<NavMesh>({
            .agentRadius     = 0.35f,
            .agentHeight     = 1.80f,
            .maxSlopeDegrees = 45.0f,
            .maxClimb        = 0.40f,
            .cellSize        = 0.25f,
            .cellHeight      = 0.15f,
            .tileSize        = 32,
            .maxAgents       = 64,
        });

        // Helper spawning a box with optional NavSurface + Jolt static ColliderBox (for LOS occlusion!)
        auto spawnStructure = [&](const char* name, const glm::vec3& pos, const glm::vec3& size,
                                  const glm::vec4& color, bool addPhysicsWall) -> flecs::entity {
            auto parent = world.entity((std::string(name) + "_Parent").c_str())
                .set<Transform>(makeTransform(pos, {0.0f, 0.0f, 0.0f}, size))
                .add<TransformGpu>();

            if (addPhysicsWall) {
                // Static Jolt body blocks AIVisionSensor narrow-phase LOS raycasts!
                parent.set<RigidBodyDesc>({
                    .shape       = ShapeKind::Box,
                    .kind        = BodyKind::Static,
                    .halfExtents = size * 0.5f,
                    .layer       = Layers::STATIC_ENVIRONMENT,
                });
            }

            Material mat{};
            mat.albedo = color;
            mat.ambient = glm::vec4(glm::vec3(color) * 0.28f, 1.0f);
            mat.roughness = 0.82f;

            world.entity(name)
                .child_of(parent)
                .set<Mesh>({cubeMesh, pipe})
                .set<Material>(mat)
                .set<NavSurface>({.area = NavArea::Walkable})
                .add<NavMemberOf>(nav);
            return parent;
        };

        // ---- 1. Courtyard Floor (40 x 32) & Cover Walls (Jolt LOS blockers!) ----
        spawnStructure("CourtyardFloor", {0.0f, -0.5f, 0.0f}, {40.0f, 1.0f, 32.0f}, {0.22f, 0.25f, 0.29f, 1.0f}, true);

        // Central dividing wall with a 5m Main Gate gap at z in [-2.5, +2.5]
        // and North/South bypass corridors at |z| > 10.5
        spawnStructure("CenterWallNorth", {0.0f, 1.5f,  6.5f}, {1.2f, 3.0f, 8.0f}, {0.50f, 0.28f, 0.24f, 1.0f}, true);
        spawnStructure("CenterWallSouth", {0.0f, 1.5f, -6.5f}, {1.2f, 3.0f, 8.0f}, {0.50f, 0.28f, 0.24f, 1.0f}, true);

        // Tactical stealth cover walls in West & East courtyards
        spawnStructure("WestCoverA", {-10.0f, 1.3f,  5.0f}, {5.0f, 2.6f, 1.2f}, {0.38f, 0.42f, 0.48f, 1.0f}, true);
        spawnStructure("WestCoverB", {-10.0f, 1.3f, -6.0f}, {1.2f, 2.6f, 6.0f}, {0.38f, 0.42f, 0.48f, 1.0f}, true);
        spawnStructure("EastCoverA", { 10.0f, 1.3f,  6.0f}, {1.2f, 2.6f, 6.0f}, {0.38f, 0.42f, 0.48f, 1.0f}, true);
        spawnStructure("EastCoverB", { 10.0f, 1.3f, -5.0f}, {5.0f, 2.6f, 1.2f}, {0.38f, 0.42f, 0.48f, 1.0f}, true);

        // ---- 2. Toggleable Dynamic Gate (DetourTileCache NavObstacle Box) ----
        auto gateRoot = world.entity("DynamicGate")
            .set<Transform>(makeTransform({0.0f, 4.2f, 0.0f}))
            .add<TransformGpu>()
            .set<MeshTransform>(makeTransform({0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}, {0.9f, 2.5f, 5.0f}))
            .set<NavObstacle>({
                .shape       = NavObstacleShape::Box,
                .halfExtents = {0.75f, 1.5f, 2.6f},
                .active      = false, // starts OPEN
            })
            .add<NavMemberOf>(nav);
        {
            Material gMat{};
            gMat.albedo = {0.92f, 0.18f, 0.18f, 1.0f};
            gMat.ambient = {0.35f, 0.05f, 0.05f, 1.0f};
            gMat.emission = {0.25f, 0.02f, 0.02f, 0.0f};
            world.entity("DynamicGateVis").child_of(gateRoot)
                .set<Mesh>({cubeMesh, pipe})
                .set<Material>(gMat);
        }

        // ---- 3. Controllable Player (Cyan Cylinder) ------------------------
        auto player = world.entity("Player")
            .set<Transform>(makeTransform({-15.0f, 0.0f, -12.0f}))
            .add<TransformGpu>()
            .set<MeshTransform>(makeTransform({0.0f, 0.9f, 0.0f}, {0.0f, 0.0f, 0.0f}, {0.42f, 0.9f, 0.42f}))
            .set<AIPerceivable>({
                .faction      = 1,
                .targetOffset = {0.0f, 1.0f, 0.0f},
                .visibility   = 1.0f,
            });
        world.entity("PlayerVis")
            .child_of(player)
            .set<Mesh>({cylMesh, pipe})
            .set<Material>({
                .albedo    = {0.10f, 0.92f, 0.98f, 1.0f},
                .ambient   = {0.05f, 0.35f, 0.40f, 1.0f},
                .emission  = {0.05f, 0.30f, 0.35f, 0.0f},
                .roughness = 0.35f,
            });

        // ---- 4. Build Shared "FortressGuardAI" HFSM + Utility Graph --------
        const auto& sk = AI::Detail::StandardBlackboardKeys::get();
        const auto& tk = AI::TacticalBlackboardKeys::get();
        const auto kHpRatio         = Core::internAIKey("hpRatio");
        const auto kInvestigateTime = Core::internAIKey("investigateTimer");

        AIGraphBuilder("FortressGuardAI")
            // PATROL: cycle waypoints around the guard's zone
            .state<AIState::Patrol>("Patrol")
                .onEnter([&](flecs::entity e, AIBlackboard& bb) {
                    bb.setBool(sk.hasHeardNoise, false);
                    bb.setBool(tk.squadAlerted, false);
                    if (const auto* route = e.try_get<GuardPatrolRoute>(); route && !route->waypoints.empty()) {
                        AI::moveToPoint(e, route->waypoints[route->index % route->waypoints.size()], 2.8f, 0.75f);
                    }
                })
                .onEvent<NavArrived>([](flecs::entity e, AIBlackboard&) {
                    if (auto* route = e.try_get_mut<GuardPatrolRoute>(); route && !route->waypoints.empty()) {
                        route->index = (route->index + 1) % route->waypoints.size();
                        AI::moveToPoint(e, route->waypoints[route->index], 2.8f, 0.75f);
                    }
                })

            // INVESTIGATE: move to noise / squad alert location, search briefly, then resume Patrol
            .state<AIState::Investigate>("Investigate")
                .onEnter([&](flecs::entity e, AIBlackboard& bb) {
                    bb.setFloat(kInvestigateTime, 0.0f);
                    const glm::vec3 dst = bb.getVec3(sk.heardNoisePos, bb.getVec3(sk.lastKnownTargetPos, {0.0f, 0.0f, 0.0f}));
                    AI::moveToPoint(e, dst, 3.8f, 1.0f);
                })
                .onUpdate([&](flecs::entity e, AIBlackboard& bb, float dt) {
                    if (!e.has<NavMoving>()) {
                        bb.setFloat(kInvestigateTime, bb.getFloat(kInvestigateTime, 0.0f) + dt);
                    }
                })

            // CHASE: pursue player with crowd avoidance & alert nearby squadmates
            .state<AIState::Chase>("Chase")
                .onEnter([&](flecs::entity e, AIBlackboard& bb) {
                    auto tgt = bb.getEntity(e.world(), sk.target);
                    if (tgt.is_alive()) {
                        AI::chaseEntity(e, tgt, 5.2f, 1.5f);
                        AI::emitSquadAlert(e, bb.getVec3(sk.lastKnownTargetPos, {0.0f, 0.0f, 0.0f}), tgt);
                    }
                })
                .onUpdate([&](flecs::entity e, AIBlackboard& bb, float) {
                    if (bb.getBool(sk.hasVisualTarget, false)) {
                        auto tgt = bb.getEntity(e.world(), sk.target);
                        if (tgt.is_alive()) {
                            AI::emitSquadAlert(e, bb.getVec3(sk.lastKnownTargetPos, {0.0f, 0.0f, 0.0f}), tgt);
                        }
                    }
                })

            // FLEE: injured guards query NavQuery::RandomPointInRadius away from threat
            .state<AIState::Flee>("Flee")
                .onEnter([&, nav](flecs::entity e, AIBlackboard& bb) {
                    bb.setBool(tk.hasTacticalPoint, false);
                    const glm::vec3 threat = bb.getVec3(sk.lastKnownTargetPos, {0.0f, 0.0f, 0.0f});
                    AI::requestRandomFleePoint(e, threat, 12.0f, 7.0f, nav);
                })
                .onUpdate([&](flecs::entity e, AIBlackboard& bb, float) {
                    NavQueryResult res{};
                    if (AI::consumeTacticalResult(e, bb, &res)) {
                        AI::moveToPoint(e, res.point, 5.6f, 0.8f);
                    }
                })
                .onEvent<NavArrived>([&, nav](flecs::entity e, AIBlackboard& bb) {
                    const glm::vec3 threat = bb.getVec3(sk.lastKnownTargetPos, {0.0f, 0.0f, 0.0f});
                    AI::requestRandomFleePoint(e, threat, 10.0f, 6.0f, nav);
                })

            // Transitions
            .transition("Patrol", "Investigate")
                .when([&](flecs::entity, const AIBlackboard& bb) {
                    return bb.getBool(sk.hasHeardNoise, false) || bb.getBool(tk.squadAlerted, false);
                })
                .utility([](flecs::entity, const AIBlackboard&) { return 0.65f; })
            .transition("Patrol", "Chase")
                .when([&](flecs::entity, const AIBlackboard& bb) {
                    return bb.getBool(sk.hasVisualTarget, false);
                })
                .utility([](flecs::entity, const AIBlackboard&) { return 0.95f; })
            .transition("Investigate", "Chase")
                .when([&](flecs::entity, const AIBlackboard& bb) {
                    return bb.getBool(sk.hasVisualTarget, false);
                })
                .utility([](flecs::entity, const AIBlackboard&) { return 0.98f; })
            .transition("Investigate", "Patrol")
                .when([&](flecs::entity, const AIBlackboard& bb) {
                    return bb.getFloat(kInvestigateTime, 0.0f) >= 2.8f;
                })
                .utility([](flecs::entity, const AIBlackboard&) { return 0.40f; })
            .transition("Chase", "Investigate")
                .when([&](flecs::entity, const AIBlackboard& bb) {
                    return !bb.getBool(sk.hasVisualTarget, false) && bb.getFloat(sk.timeSinceTargetSeen, 0.0f) > 2.0f;
                })
                .utility([](flecs::entity, const AIBlackboard&) { return 0.70f; })
            .transition("Flee", "Patrol")
                .when([&](flecs::entity, const AIBlackboard& bb) {
                    return bb.getFloat(kHpRatio, 1.0f) >= 0.5f;
                })
                .utility([](flecs::entity, const AIBlackboard&) { return 0.90f; })
            // Any-state emergency Flee when injured
            .transitionAny("Flee")
                .when([&](flecs::entity, const AIBlackboard& bb) {
                    return bb.getFloat(kHpRatio, 1.0f) < 0.3f;
                })
                .utility([](flecs::entity, const AIBlackboard&) { return 1.0f; })

            .start("Patrol")
            .build();

        // ---- 5. Spawn 6 Patrolling Guards across West & East Courtyards ----
        struct GuardSpawn {
            const char* name;
            glm::vec3 start;
            std::vector<glm::vec3> route;
        };
        const std::vector<GuardSpawn> spawns = {
            {"Guard_W1", {-14.0f, 0.0f,  10.0f}, {{-14.0f, 0.0f,  10.0f}, {-4.0f, 0.0f,  10.0f}, {-4.0f, 0.0f,   0.0f}, {-14.0f, 0.0f,  0.0f}}},
            {"Guard_W2", { -5.0f, 0.0f, -11.0f}, {{ -5.0f, 0.0f, -11.0f}, {-5.0f, 0.0f,  -1.0f}, {-15.0f, 0.0f, -1.0f}, {-15.0f, 0.0f, -9.0f}}},
            {"Guard_C1", { -3.0f, 0.0f,   0.0f}, {{ -3.0f, 0.0f,   0.0f}, { 3.0f, 0.0f,   0.0f}, {  3.0f, 0.0f,  12.0f}, { -3.0f, 0.0f, 12.0f}}},
            {"Guard_E1", {  6.0f, 0.0f,  10.0f}, {{  6.0f, 0.0f,  10.0f}, {16.0f, 0.0f,  10.0f}, { 16.0f, 0.0f,   0.0f}, {  6.0f, 0.0f,  0.0f}}},
            {"Guard_E2", { 15.0f, 0.0f, -10.0f}, {{ 15.0f, 0.0f, -10.0f}, { 5.0f, 0.0f, -10.0f}, {  5.0f, 0.0f,  -2.0f}, { 15.0f, 0.0f, -2.0f}}},
            {"Guard_S1", {  0.0f, 0.0f, -12.5f}, {{-12.0f, 0.0f, -12.5f}, {12.0f, 0.0f, -12.5f}}},
        };

        std::vector<flecs::entity> guards;
        for (size_t i = 0; i < spawns.size(); ++i) {
            const auto& sp = spawns[i];
            auto g = world.entity(sp.name)
                .set<Transform>(makeTransform(sp.start))
                .add<TransformGpu>()
                .set<MeshTransform>(makeTransform({0.0f, 0.9f, 0.0f}, {0.0f, 0.0f, 0.0f}, {0.38f, 0.9f, 0.38f}))
                .set<NavAgent>({
                    .radius           = 0.35f,
                    .height           = 1.80f,
                    .maxSpeed         = 5.5f,
                    .maxAcceleration  = 14.0f,
                    .turnSpeed        = 8.0f,
                    .stoppingDistance = 0.45f,
                    .locomotion       = NavLocomotion::DirectTransform,
                })
                .add<NavMemberOf>(nav)
                .set<AIVisionSensor>({
                    .range         = 13.0f,
                    .fovDegrees    = 85.0f,
                    .eyeOffset     = {0.0f, 1.4f, 0.0f},
                    .loseSightTime = 3.0f,
                    .gainRate      = 3.0f,
                    .decayRate     = 0.6f,
                    .factionMask   = (1u << 1u),
                    .losCheck      = true, // Jolt Physics narrow-phase LOS raycast!
                })
                .set<AIHearingSensor>({
                    .range       = 16.0f,
                    .minLoudness = 0.2f,
                    .memoryTime  = 4.0f,
                })
                .set<AISquadMember>({
                    .squadId       = 1,
                    .alertRadius   = 18.0f,
                    .alertCooldown = 3.5f,
                })
                .set<AIBlackboard>({})
                .set<AIBrain>(AIBrain::create("FortressGuardAI", 0.1f, static_cast<float>(i) * 0.015f));

            g.try_get_mut<AIBlackboard>()->setFloat(kHpRatio, 1.0f);

            auto vis = world.entity((std::string(sp.name) + "_Vis").c_str())
                .child_of(g)
                .set<Mesh>({cylMesh, pipe})
                .set<Material>({
                    .albedo    = {0.20f, 0.90f, 0.45f, 1.0f},
                    .ambient   = {0.08f, 0.30f, 0.15f, 1.0f},
                    .roughness = 0.5f,
                });

            g.set<GuardPatrolRoute>({sp.route, 0, vis});
            guards.push_back(g);
        }

        // ---- 6. Tint Guard Body Materials to Match Active AIState Tag ------
        world.system<GuardPatrolRoute>("TintGuardsByAIState")
            .kind(flecs::OnUpdate)
            .each([](flecs::entity e, GuardPatrolRoute& r) {
                if (!r.bodyVis.is_alive()) return;
                const glm::vec4 c = AI::colorForState(e);
                if (c == r.lastTint) return;
                r.lastTint = c;
                Material mat{};
                mat.albedo    = c;
                mat.ambient   = glm::vec4(glm::vec3(c) * 0.35f, 1.0f);
                mat.emission  = glm::vec4(glm::vec3(c) * 0.18f, 0.0f);
                mat.roughness = 0.45f;
                r.bodyVis.set<Material>(mat);
            });

        // ---- 7. Interactive Controls (Player Move, Gate, Noise, Flee, Stealth) ----
        auto state = std::make_shared<DemoState>();

        std::cout << "\n=== LuEngine Phase 8.4 Stealth & Tactical Guard AI Showcase ===\n"
                  << "  [Arrow Keys / IJKL] Move Player (Cyan Cylinder)\n"
                  << "  [WASD + RMB Drag]   Fly Camera\n"
                  << "  [N]                 Emit Decoy Noise Pulse (triggers Investigate)\n"
                  << "  [G]                 Toggle Dynamic Gate (DetourTileCache NavObstacle)\n"
                  << "  [H]                 Toggle Guard Injury (triggers Tactical Flee)\n"
                  << "  [C]                 Toggle Stealth Crouch (reduces Player visibility)\n"
                  << "  Guard Colors: Green=Patrol | Yellow=Investigate | Orange=Chase | Purple=Flee\n\n"
                  << std::flush;

        world.system<const InputState>("GuardDemoControls")
            .kind(flecs::OnUpdate)
            .each([state, player, gateRoot, guards, kHpRatio](flecs::iter& it, size_t, const InputState& input) {
                const float dt = it.delta_time();

                // Player movement (Arrow keys or IJKL)
                glm::vec3 move(0.0f);
                if (input.isKeyDown(KeyCode::keyUp)    || input.isKeyDown(KeyCode::keyI)) move.z += 1.0f;
                if (input.isKeyDown(KeyCode::keyDown)  || input.isKeyDown(KeyCode::keyK)) move.z -= 1.0f;
                if (input.isKeyDown(KeyCode::keyLeft)  || input.isKeyDown(KeyCode::keyJ)) move.x -= 1.0f;
                if (input.isKeyDown(KeyCode::keyRight) || input.isKeyDown(KeyCode::keyL)) move.x += 1.0f;

                if (player.is_alive() && glm::dot(move, move) > 1e-4f) {
                    const float speed = state->playerStealth ? 3.5f : 6.8f;
                    const glm::vec3 dir = glm::normalize(move);
                    auto tf = player.get<Transform>();
                    tf.position += dir * speed * dt;
                    tf.position.x = std::clamp(tf.position.x, -18.5f, 18.5f);
                    tf.position.z = std::clamp(tf.position.z, -14.5f, 14.5f);
                    player.set<Transform>(tf);

                    // Running (non-stealth) produces soft footsteps every 0.7s
                    if (!state->playerStealth) {
                        state->footstepTimer += dt;
                        if (state->footstepTimer >= 0.7f) {
                            state->footstepTimer = 0.0f;
                            AI::emitNoise(it.world(), tf.position, 6.0f, 0.35f, player);
                        }
                    }
                }

                // [N] Emit loud decoy noise pulse at player's position
                const bool nDown = input.isKeyDown(KeyCode::keyN);
                if (nDown && !state->nWasDown && player.is_alive()) {
                    const glm::vec3 p = player.get<Transform>().position;
                    AI::emitNoise(it.world(), p, 16.0f, 1.0f, player);
                    std::cout << "[AI Demo] Emitted loud AINoiseEvent at ("
                              << p.x << ", " << p.z << ") radius=16m\n" << std::flush;
                }
                state->nWasDown = nDown;

                // [G] Toggle Dynamic Gate
                const bool gDown = input.isKeyDown(KeyCode::keyG);
                if (gDown && !state->gWasDown && gateRoot.is_alive()) {
                    state->gateClosed = !state->gateClosed;
                    gateRoot.set<Transform>(makeTransform({0.0f, state->gateClosed ? 1.25f : 4.2f, 0.0f}));
                    gateRoot.set<NavObstacle>({
                        .shape       = NavObstacleShape::Box,
                        .halfExtents = {0.75f, 1.5f, 2.6f},
                        .active      = state->gateClosed,
                    });
                    std::cout << (state->gateClosed ? "[AI Demo] Gate CLOSED (NavObstacle active)\n"
                                                    : "[AI Demo] Gate OPEN (direct path restored)\n")
                              << std::flush;
                }
                state->gWasDown = gDown;

                // [H] Toggle Guard Injury -> triggers tactical Flee via NavQuery::RandomPointInRadius
                const bool hDown = input.isKeyDown(KeyCode::keyH);
                if (hDown && !state->hWasDown) {
                    state->guardsInjured = !state->guardsInjured;
                    const float hp = state->guardsInjured ? 0.15f : 1.0f;
                    for (flecs::entity g : guards) {
                        if (g.is_alive()) {
                            if (auto* bb = g.try_get_mut<AIBlackboard>()) {
                                bb->setFloat(kHpRatio, hp);
                            }
                        }
                    }
                    std::cout << (state->guardsInjured ? "[AI Demo] Guards INJURED (hpRatio=0.15 -> Tactical Flee!)\n"
                                                       : "[AI Demo] Guards HEALED (hpRatio=1.00 -> Resuming Patrol)\n")
                              << std::flush;
                }
                state->hWasDown = hDown;

                // [C] Toggle Player Stealth Crouch
                const bool cDown = input.isKeyDown(KeyCode::keyC);
                if (cDown && !state->cWasDown && player.is_alive()) {
                    state->playerStealth = !state->playerStealth;
                    player.set<AIPerceivable>({
                        .faction      = 1,
                        .targetOffset = {0.0f, state->playerStealth ? 0.5f : 1.0f, 0.0f},
                        .visibility   = state->playerStealth ? 0.35f : 1.0f,
                    });
                    player.set<MeshTransform>(makeTransform(
                        {0.0f, state->playerStealth ? 0.5f : 0.9f, 0.0f},
                        {0.0f, 0.0f, 0.0f},
                        {0.42f, state->playerStealth ? 0.5f : 0.9f, 0.42f}));
                    std::cout << (state->playerStealth ? "[AI Demo] Player STEALTH ON (visibility=0.35)\n"
                                                       : "[AI Demo] Player STEALTH OFF (visibility=1.0)\n")
                              << std::flush;
                }
                state->cWasDown = cDown;
            });
    }
};

} // namespace

int main() {
    Lu::App("LuEngine — Phase 8.4 Guard AI Showcase (Arrows/IJKL=Move, N=Noise, G=Gate, H=Flee, C=Stealth)", false, 1360, 780)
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
        .importModule<Lu::Module::AIDebugModule>()
        .importModule<GuardAIShowcaseModule>()
        .run();

    return 0;
}
