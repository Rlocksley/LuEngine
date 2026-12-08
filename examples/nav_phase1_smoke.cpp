#include "flecs.h"
#include "PhysicsModule.hpp"
#include "NavMeshModule.hpp"
#include "NavAgentModule.hpp"

#include <iostream>
#include <string>
#include <vector>

int main() {
    // 1. Verify Recast / Detour / DetourCrowd / DetourTileCache linkage & allocation
    if (!Lu::Core::verifyRecastDetourLinkage()) {
        std::cerr << "[FAIL] verifyRecastDetourLinkage() returned false.\n";
        return 1;
    }

    // 2. Verify Flecs phase wiring (PhysicsModule + NavMeshModule + NavAgentModule)
    flecs::world world;
    world.import<Lu::Module::PhysicsModule>();
    world.import<Lu::Module::NavMeshModule>();
    world.import<Lu::Module::NavAgentModule>();

    std::vector<std::string> executionOrder;

    auto record = [&](const char* label, flecs::entity_t phase) {
        const std::string sysName = std::string("SmokeTest_") + label;
        world.system(sysName.c_str()).kind(phase).run([&executionOrder, label](flecs::iter& it) {
            while (it.next()) {
                executionOrder.emplace_back(label);
            }
        });
    };

    record("PreUpdate",     flecs::PreUpdate);
    record("NavPreUpdate",  world.lookup("NavPreUpdate").id());
    record("NavUpdate",     world.lookup("NavUpdate").id());
    record("PrePhysics",    world.lookup("PrePhysics").id());
    record("PhysicsStep",   world.lookup("PhysicsStep").id());
    record("PostPhysics",   world.lookup("PostPhysics").id());
    record("NavPostUpdate", world.lookup("NavPostUpdate").id());
    record("OnUpdate",      flecs::OnUpdate);

    // 3. Verify component registration & relations
    auto nav = world.entity("HumanoidNav")
        .set<Lu::Component::NavMesh>({.agentRadius = 0.35f, .tileSize = 64});

    auto floor = world.entity("Floor")
        .set<Lu::Component::NavSurface>({.area = Lu::NavArea::Walkable})
        .add<Lu::Component::NavMemberOf>(nav);

    auto agent = world.entity("Agent")
        .set<Lu::Component::NavAgent>({.maxSpeed = 4.5f})
        .set<Lu::Component::NavTarget>(Lu::Component::NavTarget::toPoint({5.0f, 0.0f, 5.0f}))
        .add<Lu::Component::NavMemberOf>(nav);

    (void)floor;
    (void)agent;

    world.progress(1.0f / 60.0f);

    const std::vector<std::string> expected = {
        "PreUpdate",
        "NavPreUpdate",
        "NavUpdate",
        "PrePhysics",
        "PhysicsStep",
        "PostPhysics",
        "NavPostUpdate",
        "OnUpdate"
    };

    if (executionOrder != expected) {
        std::cerr << "[FAIL] Unexpected phase execution order:\n";
        for (const auto& s : executionOrder) {
            std::cerr << "  - " << s << '\n';
        }
        return 2;
    }

    std::cout << "[PASS] Phase 1 smoke test succeeded (Recast/Detour linked, 8/8 phases ordered cleanly).\n";
    return 0;
}
