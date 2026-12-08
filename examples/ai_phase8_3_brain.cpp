#include "flecs.h"
#include "PhysicsModule.hpp"
#include "NavMeshModule.hpp"
#include "NavAgentModule.hpp"
#include "AIModule.hpp"

#include <iostream>

struct CombatSuperStateTag {};

int main() {
    flecs::world world;
    world.import<Lu::Module::PhysicsModule>();
    world.import<Lu::Module::NavMeshModule>();
    world.import<Lu::Module::NavAgentModule>();
    world.import<Lu::Module::AIModule>();
    world.component<CombatSuperStateTag>();

    int patrolEnters  = 0;
    int arrivedEvents = 0;
    int blockedEvents = 0;
    int combatExits   = 0;
    int attackUpdates = 0;

    // Build a Hybrid HFSM + Utility AI graph once
    Lu::AIGraphBuilder("TestGuardBrain")
        .state<Lu::AIState::Patrol>("Patrol")
            .onEnter([&](flecs::entity, Lu::Component::AIBlackboard& bb) {
                ++patrolEnters;
                bb.setInt("patrolStep", bb.getInt("patrolStep", 0) + 1);
            })
            .onEvent<Lu::Component::NavArrived>([&](flecs::entity, Lu::Component::AIBlackboard& bb) {
                ++arrivedEvents;
                bb.setInt("patrolStep", bb.getInt("patrolStep", 0) + 1);
            })
            .onEvent<Lu::Component::NavBlocked>([&](flecs::entity, Lu::Component::AIBlackboard&) {
                ++blockedEvents;
            })

        .state<Lu::AIState::Investigate>("Investigate")

        // Hierarchical HFSM super-state "Combat" with sub-states "Chase" and "Attack"
        .state<CombatSuperStateTag>("Combat")
            .onExit([&](flecs::entity, Lu::Component::AIBlackboard&) {
                ++combatExits;
            })
        .substate<Lu::AIState::Chase>("Chase", "Combat")
        .substate<Lu::AIState::Attack>("Attack", "Combat")
            .onUpdate([&](flecs::entity, Lu::Component::AIBlackboard&, float) {
                ++attackUpdates;
            })

        .state<Lu::AIState::Flee>("Flee")

        // Utility-scored transitions out of Patrol (both can be true; higher utility wins!)
        .transition("Patrol", "Investigate")
            .when([](const Lu::Component::AIBlackboard& bb) { return bb.getBool("heardNoise"); })
            .utility([](const Lu::Component::AIBlackboard&) { return 0.6f; })

        .transition("Patrol", "Chase")
            .when([](const Lu::Component::AIBlackboard& bb) { return bb.getBool("sawEnemy"); })
            .utility([](const Lu::Component::AIBlackboard&) { return 0.95f; })

        // Combat internal transition: Chase -> Attack when in melee range
        .transition("Chase", "Attack")
            .when([](const Lu::Component::AIBlackboard& bb) { return bb.getFloat("enemyDist", 99.f) < 2.0f; })
            .utility([](const Lu::Component::AIBlackboard&) { return 1.0f; })

        // HFSM parent transition on "Combat" inherited by BOTH "Chase" and "Attack"!
        .transition("Combat", "Flee")
            .when([](const Lu::Component::AIBlackboard& bb) { return bb.getFloat("hpRatio", 1.0f) < 0.25f; })
            .utility([](const Lu::Component::AIBlackboard&) { return 2.0f; })
            .cooldown(1.0f)

        .transition("Flee", "Patrol")
            .when([](const Lu::Component::AIBlackboard& bb) { return bb.getFloat("hpRatio", 1.0f) >= 0.8f; })

        .start("Patrol")
        .build();

    auto guard = world.entity("Guard")
        .set<Lu::Component::AIBlackboard>({})
        .set<Lu::Component::AIBrain>(Lu::Component::AIBrain::create("TestGuardBrain", /*evalInterval=*/0.1f));

    // ---- Test 1: Initial entry -> Patrol + AIState::Patrol tag --------------
    world.progress(0.05f);
    if (!guard.has<Lu::AIState::Patrol>() || patrolEnters != 1 ||
        guard.get<Lu::Component::AIBrain>().activeStateName() != "Patrol") {
        std::cerr << "[FAIL] Test 1 (Initial entry): enters=" << patrolEnters
                  << " state=" << guard.get<Lu::Component::AIBrain>().activeStateName() << '\n';
        return 1;
    }

    // ---- Test 2: NavArrived & NavBlocked event dispatch ---------------------
    guard.add<Lu::Component::NavArrived>();
    guard.add<Lu::Component::NavBlocked>();
    world.progress(0.05f);
    if (arrivedEvents != 1 || blockedEvents != 1) {
        std::cerr << "[FAIL] Test 2 (Nav events): arrived=" << arrivedEvents << " blocked=" << blockedEvents << '\n';
        return 2;
    }

    // ---- Test 3: Utility tie-breaking (Investigate 0.6 vs Chase 0.95) -------
    {
        auto& bb = guard.get_mut<Lu::Component::AIBlackboard>();
        bb.setBool("heardNoise", true);
        bb.setBool("sawEnemy", true);
        bb.setFloat("hpRatio", 1.0f);
    }
    world.progress(0.12f); // exceeds evalInterval (0.1f)
    if (!guard.has<Lu::AIState::Chase>() || !guard.has<CombatSuperStateTag>() || guard.has<Lu::AIState::Patrol>()) {
        std::cerr << "[FAIL] Test 3 (Utility Chase + HFSM parent tag): state="
                  << guard.get<Lu::Component::AIBrain>().activeStateName() << '\n';
        return 3;
    }

    // ---- Test 4: Chase -> Attack (same HFSM parent: Combat does NOT exit!) --
    guard.get_mut<Lu::Component::AIBlackboard>().setFloat("enemyDist", 1.2f);
    world.progress(0.12f);
    if (!guard.has<Lu::AIState::Attack>() || !guard.has<CombatSuperStateTag>() || combatExits != 0 || attackUpdates != 1) {
        std::cerr << "[FAIL] Test 4 (Substate Attack): state="
                  << guard.get<Lu::Component::AIBrain>().activeStateName()
                  << " combatExits=" << combatExits << " updates=" << attackUpdates << '\n';
        return 4;
    }

    // ---- Test 5: HFSM inherited transition (Combat -> Flee) + cooldown ------
    guard.get_mut<Lu::Component::AIBlackboard>().setFloat("hpRatio", 0.15f);
    world.progress(0.12f);
    if (!guard.has<Lu::AIState::Flee>() || guard.has<CombatSuperStateTag>() || combatExits != 1) {
        std::cerr << "[FAIL] Test 5 (HFSM inherited Flee): state="
                  << guard.get<Lu::Component::AIBrain>().activeStateName()
                  << " combatExits=" << combatExits << '\n';
        return 5;
    }

    // Heal -> return to Patrol -> immediately re-enter Chase -> drop HP while Flee cooldown (1.0s) is active!
    {
        auto& bb = guard.get_mut<Lu::Component::AIBlackboard>();
        bb.setFloat("hpRatio", 1.0f);
    }
    world.progress(0.12f); // Flee -> Patrol
    world.progress(0.12f); // Patrol -> Chase
    guard.get_mut<Lu::Component::AIBlackboard>().setFloat("hpRatio", 0.10f);
    world.progress(0.12f); // Flee cooldown still active (~0.64s left) -> must stay in Chase/Attack!
    if (guard.has<Lu::AIState::Flee>()) {
        std::cerr << "[FAIL] Test 5 (Cooldown): Flee re-entered before cooldown expired.\n";
        return 6;
    }

    // Advance past 1.0s cooldown -> now Flee fires!
    for (int i = 0; i < 8; ++i) world.progress(0.12f);
    if (!guard.has<Lu::AIState::Flee>()) {
        std::cerr << "[FAIL] Test 5 (Post-cooldown Flee): expected Flee after cooldown expired.\n";
        return 7;
    }

    std::cout << "[PASS] Phase 8.3 Hybrid HFSM + Utility AI test succeeded (tags, utility scoring, HFSM inheritance, cooldowns, and Nav events).\n";
    return 0;
}
