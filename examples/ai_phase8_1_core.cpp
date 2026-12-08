#include "flecs.h"
#include "PhysicsModule.hpp"
#include "NavMeshModule.hpp"
#include "NavAgentModule.hpp"
#include "AIModule.hpp"

#include <cmath>
#include <iostream>
#include <string>
#include <type_traits>
#include <vector>

static_assert(std::is_trivially_copyable_v<Lu::Component::AIBlackboard>,
              "AIBlackboard must remain trivially copyable for fast Flecs archetype moves.");

int main() {
    flecs::world world;
    world.import<Lu::Module::PhysicsModule>();
    world.import<Lu::Module::NavMeshModule>();
    world.import<Lu::Module::NavAgentModule>();
    world.import<Lu::Module::AIModule>();

    // ---- Test 1: Verify full Physics + Navigation + AI phase execution order ----
    std::vector<std::string> order;
    auto record = [&](const char* label, flecs::entity_t phase) {
        const std::string sysName = std::string("AIPhaseTest_") + label;
        world.system(sysName.c_str()).kind(phase).run([&order, label](flecs::iter& it) {
            while (it.next()) order.emplace_back(label);
        });
    };

    record("PreUpdate",       flecs::PreUpdate);
    record("NavPreUpdate",    world.lookup("NavPreUpdate").id());
    record("NavObstacleSync", world.lookup("NavObstacleSync").id());
    record("NavUpdate",       world.lookup("NavUpdate").id());
    record("PrePhysics",      world.lookup("PrePhysics").id());
    record("PhysicsStep",     world.lookup("PhysicsStep").id());
    record("PostPhysics",     world.lookup("PostPhysics").id());
    record("NavPostUpdate",   world.lookup("NavPostUpdate").id());
    record("OnUpdate",        flecs::OnUpdate);
    record("AISense",         world.lookup("AISense").id());
    record("AIDecide",        world.lookup("AIDecide").id());
    record("AIAct",           world.lookup("AIAct").id());
    record("OnValidate",      flecs::OnValidate);

    world.progress(1.0f / 60.0f);

    const std::vector<std::string> expected = {
        "PreUpdate", "NavPreUpdate", "NavObstacleSync", "NavUpdate",
        "PrePhysics", "PhysicsStep", "PostPhysics", "NavPostUpdate",
        "OnUpdate", "AISense", "AIDecide", "AIAct", "OnValidate"
    };
    if (order != expected) {
        std::cerr << "[FAIL] Test 1 (Phase order): got " << order.size() << " phases:\n";
        for (const auto& s : order) std::cerr << "  - " << s << '\n';
        return 1;
    }

    // ---- Test 2: AIKeyRegistry interning & AIBlackboard typed read/write ----
    const auto kHp     = Lu::Core::internAIKey("hpRatio");
    const auto kAlert  = Lu::Core::internAIKey("isAlerted");
    const auto kAmmo   = Lu::Core::internAIKey("ammoCount");
    const auto kPos    = Lu::Core::internAIKey("lastKnownTargetPos");
    const auto kTarget = Lu::Core::internAIKey("target");

    if (kHp != Lu::Core::internAIKey("hpRatio") || Lu::Core::GetAIKeyRegistry().nameOf(kPos) != "lastKnownTargetPos") {
        std::cerr << "[FAIL] Test 2 (AIKeyRegistry interning).\n";
        return 2;
    }

    auto player = world.entity("Player");
    auto guard  = world.entity("Guard")
        .add<Lu::AIState::Patrol>()
        .set<Lu::Component::AIBlackboard>({});

    auto& bb = guard.get_mut<Lu::Component::AIBlackboard>();
    bb.setFloat(kHp, 0.75f);
    bb.setBool(kAlert, true);
    bb.setInt(kAmmo, 12);
    bb.setVec3(kPos, {4.0f, 1.5f, -3.0f});
    bb.setEntity(kTarget, player);

    if (bb.size() != 5 ||
        std::fabs(bb.getFloat("hpRatio") - 0.75f) > 1e-5f ||
        !bb.getBool(kAlert) ||
        bb.getInt("ammoCount") != 12 ||
        glm::length(bb.getVec3(kPos) - glm::vec3(4.0f, 1.5f, -3.0f)) > 1e-5f ||
        bb.getEntity(world, kTarget) != player) {
        std::cerr << "[FAIL] Test 2 (AIBlackboard typed values).\n";
        return 3;
    }

    // Overwrite, erase, and fallback checks
    bb.setFloat(kHp, 0.2f);
    bb.erase(kAmmo);
    if (bb.size() != 4 || std::fabs(bb.getFloat(kHp) - 0.2f) > 1e-5f || bb.getInt(kAmmo, -1) != -1) {
        std::cerr << "[FAIL] Test 2 (AIBlackboard overwrite/erase/fallback).\n";
        return 4;
    }

    // Dead entity safety check
    player.destruct();
    if (bb.getEntity(world, kTarget).is_alive()) {
        std::cerr << "[FAIL] Test 2 (AIBlackboard dead entity check).\n";
        return 5;
    }

    std::cout << "[PASS] Phase 8.1 AIModule core test succeeded (13/13 phases ordered, AIBlackboard verified).\n";
    return 0;
}
