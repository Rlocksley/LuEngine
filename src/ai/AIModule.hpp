#pragma once

#include "Global.hpp"
#include "flecs.h"
#include "AIBlackboard.hpp"
#include "AIComponents.hpp"
#include "AIPerception.hpp"
#include "AIGraph.hpp"
#include "AIBrain.hpp"
#include "AITactics.hpp"
#include "NavMeshModule.hpp"
#include "NavAgentModule.hpp"

namespace Lu::Module {

// Declares Game AI ECS phases (AISense -> AIDecide -> AIAct) ordered inside OnUpdate
// (after NavPostUpdate & PostPhysics, before OnValidate) and registers core AI components.
struct AIModule {
    explicit AIModule(flecs::world& world) {
        using namespace Component;

        // Ensure navigation modules are imported so NavPostUpdate -> OnUpdate exists.
        world.import<NavMeshModule>();
        world.import<NavAgentModule>();

        // ---- Register core components & built-in state tags ----------------
        world.component<AIBlackboard>();
        world.component<AIState::Idle>();
        world.component<AIState::Patrol>();
        world.component<AIState::Investigate>();
        world.component<AIState::Chase>();
        world.component<AIState::Attack>();
        world.component<AIState::Flee>();

        // ---- Declare AI ECS phases: OnUpdate -> AISense -> AIDecide -> AIAct -> OnValidate ----
        auto aiSense = world.entity("AISense")
            .add(flecs::Phase)
            .depends_on(flecs::OnUpdate);
        auto aiDecide = world.entity("AIDecide")
            .add(flecs::Phase)
            .depends_on(aiSense);
        auto aiAct = world.entity("AIAct")
            .add(flecs::Phase)
            .depends_on(aiDecide);

        world.entity(flecs::OnValidate).depends_on(aiAct);

        // Ensure 3D transform propagation & GPU request generation run strictly
        // AFTER AIAct & OnValidate (so AI / AIDebugModule spawns always get
        // CreateTransform before CreateMesh in the same frame).
        if (auto wt3d = world.lookup("Lu::Module::EcsRequestPhases::EcsWorldTransform3D"); wt3d) {
            wt3d.depends_on(aiAct);
            wt3d.depends_on(flecs::OnValidate);
        }

        // Publish root aliases matching PhysicsModule and NavMeshModule.
        world.use(aiSense,  "AISense");
        world.use(aiDecide, "AIDecide");
        world.use(aiAct,    "AIAct");

        // Install Phase 8.2 perception systems (Vision, Hearing, Jolt LOS, Blackboard sync)
        AI::Detail::installPerceptionSystems(world, aiSense);

        // Install Phase 8.3 Hybrid HFSM + Utility AI brain systems
        AI::Detail::installBrainSystems(world, aiDecide, aiAct);

        // Install Phase 8.4 tactical & squad cooldown systems
        AI::Detail::installTacticalSystems(world, aiSense);
    }
};

} // namespace Lu::Module
