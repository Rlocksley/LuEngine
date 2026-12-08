#include "flecs.h"
#include "PhysicsModule.hpp"
#include "NavMeshModule.hpp"
#include "NavAgentModule.hpp"
#include "AIModule.hpp"

#include <cmath>
#include <iostream>

namespace {

Lu::Component::Transform makeTransform(const glm::vec3& pos) {
    return Lu::Component::Transform(pos, glm::vec3(0.0f), glm::vec3(1.0f));
}

} // namespace

int main() {
    flecs::world world;
    world.import<Lu::Module::PhysicsModule>();
    world.import<Lu::Module::NavMeshModule>();
    world.import<Lu::Module::NavAgentModule>();
    world.import<Lu::Module::AIModule>();

    int spotEvents = 0;
    int loseEvents = 0;

    world.observer("TestOnPerceiveAdd")
        .event(flecs::OnAdd)
        .with<Lu::Component::AIPerceives>(flecs::Wildcard)
        .each([&](flecs::iter& it, size_t i) {
            (void)it; (void)i;
            ++spotEvents;
        });

    world.observer("TestOnPerceiveRemove")
        .event(flecs::OnRemove)
        .with<Lu::Component::AIPerceives>(flecs::Wildcard)
        .each([&](flecs::iter& it, size_t i) {
            (void)it; (void)i;
            ++loseEvents;
        });

    // Guard at origin facing +Z
    auto guard = world.entity("Guard")
        .set<Lu::Component::Transform>(makeTransform({0.0f, 0.0f, 0.0f}))
        .set<Lu::Component::AIVisionSensor>({
            .range         = 16.0f,
            .fovDegrees    = 90.0f,
            .eyeOffset     = {0.0f, 1.5f, 0.0f},
            .loseSightTime = 0.5f,
            .gainRate      = 2.0f,
            .decayRate     = 1.0f,
            .losCheck      = true,
        })
        .set<Lu::Component::AIHearingSensor>({
            .range       = 12.0f,
            .minLoudness = 0.25f,
            .memoryTime  = 0.5f,
        })
        .set<Lu::Component::AIBlackboard>({});

    // Player starts BEHIND guard (outside 90 deg FOV cone)
    auto player = world.entity("Player")
        .set<Lu::Component::Transform>(makeTransform({0.0f, 0.0f, -6.0f}))
        .set<Lu::Component::AIPerceivable>({.faction = 0, .targetOffset = {0.0f, 1.0f, 0.0f}, .visibility = 1.0f});

    // ---- Test 1: Behind guard -> NOT perceived ------------------------------
    world.progress(1.0f / 60.0f);
    if (guard.has<Lu::Component::AIPerceives>(player) || spotEvents != 0) {
        std::cerr << "[FAIL] Test 1 (Behind FOV): guard should not perceive player behind it.\n";
        return 1;
    }

    // ---- Test 2: Move player in front of guard -> spotted & synced to Blackboard ----
    player.set<Lu::Component::Transform>(makeTransform({0.0f, 0.0f, 8.0f}));
    world.progress(0.1f);
    world.progress(0.1f);

    if (!guard.has<Lu::Component::AIPerceives>(player) || spotEvents != 1) {
        std::cerr << "[FAIL] Test 2 (In FOV): expected guard to perceive player (spotEvents=" << spotEvents << ").\n";
        return 2;
    }
    const auto& bb = guard.get<Lu::Component::AIBlackboard>();
    if (bb.getEntity(world, "target") != player ||
        !bb.getBool("hasVisualTarget") ||
        bb.getFloat("alertLevel") <= 0.2f ||
        glm::length(bb.getVec3("lastKnownTargetPos") - glm::vec3(0.0f, 0.0f, 8.0f)) > 1e-3f) {
        std::cerr << "[FAIL] Test 2 (Blackboard sync): alert=" << bb.getFloat("alertLevel")
                  << " hasVis=" << bb.getBool("hasVisualTarget") << '\n';
        return 3;
    }

    // ---- Test 3: Jolt static wall blocks LOS -> loses sight & forgets after loseSightTime ----
    auto wall = world.entity("OccluderWall")
        .set<Lu::Component::Transform>(makeTransform({0.0f, 1.5f, 4.0f}))
        .set<Lu::Component::RigidBodyDesc>({
            .shape       = Lu::Component::ShapeKind::Box,
            .kind        = Lu::Component::BodyKind::Static,
            .halfExtents = {4.0f, 2.0f, 0.5f},
            .layer       = Lu::Layers::STATIC_ENVIRONMENT,
        });
    (void)wall;

    // Step physics + AI for 0.8s (> loseSightTime = 0.5s)
    for (int i = 0; i < 10; ++i) {
        world.progress(0.08f);
    }

    if (guard.has<Lu::Component::AIPerceives>(player) || loseEvents != 1) {
        std::cerr << "[FAIL] Test 3 (Jolt LOS occlusion): expected guard to forget occluded player (loseEvents="
                  << loseEvents << ").\n";
        return 4;
    }
    if (guard.get<Lu::Component::AIBlackboard>().getBool("hasVisualTarget")) {
        std::cerr << "[FAIL] Test 3: hasVisualTarget should be false after losing sight.\n";
        return 5;
    }

    // ---- Test 4: Hearing sensor detects AINoiseEvent behind guard -----------
    player.set<Lu::Component::Transform>(makeTransform({0.0f, 0.0f, -6.0f}));
    auto noise = Lu::AI::emitNoise(world, {0.0f, 0.0f, -6.0f}, 12.0f, 0.9f, player);

    world.progress(0.05f);

    if (!guard.has<Lu::Component::AIPerceives>(player) || spotEvents != 2) {
        std::cerr << "[FAIL] Test 4 (Hearing): hasPerceives=" << guard.has<Lu::Component::AIPerceives>(player)
                  << " spotEvents=" << spotEvents
                  << " hasHeard=" << guard.get<Lu::Component::AIBlackboard>().getBool("hasHeardNoise")
                  << " noiseAlive=" << noise.is_alive() << '\n';
        return 6;
    }
    const auto* pInfo = guard.try_get<Lu::Component::AIPerceptionInfo>(player);
    if (!pInfo || pInfo->lastStimulus != Lu::AIStimulusKind::Hearing) {
        std::cerr << "[FAIL] Test 4 (Hearing): expected AIStimulusKind::Hearing.\n";
        return 7;
    }
    if (!guard.get<Lu::Component::AIBlackboard>().getBool("hasHeardNoise")) {
        std::cerr << "[FAIL] Test 4 (Hearing): expected hasHeardNoise == true in AIBlackboard.\n";
        return 8;
    }
    if (noise.is_alive()) {
        std::cerr << "[FAIL] Test 4 (Noise cleanup): expected one-frame AINoiseEvent to be destroyed in PostFrame.\n";
        return 9;
    }

    std::cout << "[PASS] Phase 8.2 perception test succeeded (FOV, Jolt LOS occlusion, decay/forget, hearing, and Blackboard sync).\n";
    return 0;
}
