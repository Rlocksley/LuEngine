#pragma once

#include "Global.hpp"
#include "flecs.h"
#include "AIBlackboard.hpp"
#include "AIComponents.hpp"
#include "AIGraph.hpp"
#include "NavComponents.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace Lu::Component {

// Bitflags queued by NavArrived / NavBlocked / NavStuck observers and dispatched
// safely in immediate mode during AIDecide.
namespace AIEventBit {
inline constexpr uint8_t kNavArrived = 1u << 0;
inline constexpr uint8_t kNavBlocked = 1u << 1;
inline constexpr uint8_t kNavStuck   = 1u << 2;
} // namespace AIEventBit

// Per-entity Hybrid HFSM + Utility AI runtime component (mirrors AnimationStateMachine).
struct AIBrain {
    Core::AIGraphId graph{Core::kInvalidAIGraph};
    Core::AIStateId currentState{Core::kNoAIState};
    Core::AIStateId requestedState{Core::kNoAIState};
    float stateTime{0.0f};
    float evalInterval{0.1f}; // Staggered evaluation interval (0 = every frame)
    float evalTimer{0.0f};
    uint8_t pendingEvents{0};
    bool initialized{false};
    std::array<float, Core::kMaxAIStates> stateCooldowns{};

    static AIBrain create(
        const std::string& graphName,
        float evalIntervalSeconds = 0.1f,
        float initialPhaseOffset = 0.0f) {
        const Core::AIGraphId id = Core::GetAILibrary().findGraph(graphName);
        LU_ASSERT(id != Core::kInvalidAIGraph, "AIBrain", "create", "Unknown AI graph: " + graphName);
        AIBrain b;
        b.graph = id;
        b.evalInterval = std::max(evalIntervalSeconds, 0.0f);
        b.evalTimer = b.evalInterval + initialPhaseOffset; // evaluate immediately on first tick unless staggered
        return b;
    }

    void requestState(const std::string& stateName) {
        if (auto g = Core::GetAILibrary().getGraph(graph)) {
            const Core::AIStateId id = g->findState(stateName);
            if (id != Core::kNoAIState) requestedState = id;
        }
    }

    std::string activeStateName() const {
        if (auto g = Core::GetAILibrary().getGraph(graph)) {
            if (currentState < g->states.size()) return g->states[currentState].name;
        }
        return {};
    }
};

} // namespace Lu::Component

namespace Lu::AI::Detail {

// Collects the ancestor chain from root down to `state` (inclusive).
inline std::vector<Core::AIStateId> stateChain(const Core::AIGraph& g, Core::AIStateId state) {
    std::vector<Core::AIStateId> chain;
    Core::AIStateId cur = state;
    int guard = 0;
    while (cur != Core::kNoAIState && cur < g.states.size() && guard++ < static_cast<int>(Core::kMaxAIStates)) {
        chain.push_back(cur);
        cur = g.states[cur].parent;
    }
    std::reverse(chain.begin(), chain.end());
    return chain;
}

// Transitions `e` from `oldState` to `newState`, exiting/entering only the states
// that differ in the HFSM hierarchy and updating Flecs state tags cleanly.
inline void transitionBrainState(
    flecs::entity e,
    Component::AIBrain& brain,
    Component::AIBlackboard& bb,
    const Core::AIGraph& g,
    Core::AIStateId newState,
    float exitCooldown = 0.0f) {
    if (newState == Core::kNoAIState || newState >= g.states.size()) return;

    const auto oldChain = stateChain(g, brain.currentState);
    const auto newChain = stateChain(g, newState);

    size_t common = 0;
    while (common < oldChain.size() && common < newChain.size() && oldChain[common] == newChain[common]) {
        ++common;
    }

    // Exit deepest-first
    for (size_t i = oldChain.size(); i-- > common; ) {
        const auto& st = g.states[oldChain[i]];
        if (st.onExit) st.onExit(e, bb);
        if (st.removeTag) st.removeTag(e);
    }

    if (exitCooldown > 0.0f && newState < Core::kMaxAIStates) {
        brain.stateCooldowns[newState] = std::max(brain.stateCooldowns[newState], exitCooldown);
    }

    brain.currentState = newState;
    brain.stateTime = 0.0f;
    brain.initialized = true;

    // Enter shallowest-first
    for (size_t i = common; i < newChain.size(); ++i) {
        const auto& st = g.states[newChain[i]];
        if (st.addTag) st.addTag(e);
        if (st.onEnter) st.onEnter(e, bb);
    }
}

inline void installBrainSystems(flecs::world& world, flecs::entity aiDecide, flecs::entity aiAct) {
    using namespace Component;

    world.component<AIBrain>();

    // ---- Queue navigation lifecycle events into AIBrain::pendingEvents -----
    // Observers never perform structural mutations or call user callbacks directly.
    world.observer<AIBrain>("AIBrainOnNavArrived")
        .event(flecs::OnAdd)
        .with<NavArrived>()
        .each([](flecs::entity, AIBrain& b) { b.pendingEvents |= AIEventBit::kNavArrived; });

    world.observer<AIBrain>("AIBrainOnNavBlocked")
        .event(flecs::OnAdd)
        .with<NavBlocked>()
        .each([](flecs::entity, AIBrain& b) { b.pendingEvents |= AIEventBit::kNavBlocked; });

    world.observer<AIBrain>("AIBrainOnNavStuck")
        .event(flecs::OnAdd)
        .with<NavStuck>()
        .each([](flecs::entity, AIBrain& b) { b.pendingEvents |= AIEventBit::kNavStuck; });

    // Clean up active state tags when AIBrain is removed
    world.observer<const AIBrain>("AIBrainCleanup")
        .event(flecs::OnRemove)
        .each([](flecs::entity e, const AIBrain& b) {
            if (ecs_is_fini(e.world().c_ptr())) return;
            auto g = Core::GetAILibrary().getGraph(b.graph);
            if (!g || b.currentState == Core::kNoAIState) return;
            const auto chain = stateChain(*g, b.currentState);
            for (Core::AIStateId id : chain) {
                if (g->states[id].removeTag) g->states[id].removeTag(e);
            }
        });

    // ---- AIDecide: Initialize brains, dispatch nav events, evaluate utility transitions ----
    world.system<AIBrain>("AIBrainDecide")
        .kind(aiDecide)
        .immediate()
        .run([](flecs::iter& it) {
            const float dt = std::min(std::max(it.delta_time(), 0.0f), 0.1f);
            std::vector<flecs::entity> entities;
            while (it.next()) {
                for (auto i : it) entities.push_back(it.entity(i));
            }

            for (flecs::entity e : entities) {
                if (!e.is_alive()) continue;
                if (!e.has<AIBlackboard>()) e.set<AIBlackboard>({});

                auto* brainPtr = e.try_get_mut<AIBrain>();
                auto* bbPtr    = e.try_get_mut<AIBlackboard>();
                if (!brainPtr || !bbPtr) continue;

                // Copy brain & blackboard locally so tag mutations inside transitionBrainState
                // never invalidate pointers across Flecs archetype moves.
                AIBrain brain = *brainPtr;
                AIBlackboard bb = *bbPtr;

                auto g = Core::GetAILibrary().getGraph(brain.graph);
                if (!g || g->states.empty()) continue;

                // 1. Initial entry into start state
                if (!brain.initialized) {
                    transitionBrainState(e, brain, bb, *g, g->start, 0.0f);
                }

                // 2. Tick timers & cooldowns
                brain.stateTime += dt;
                brain.evalTimer += dt;
                for (float& cd : brain.stateCooldowns) {
                    if (cd > 0.0f) cd = std::max(0.0f, cd - dt);
                }

                // 3. Dispatch queued navigation lifecycle events (deepest state first)
                const uint8_t events = brain.pendingEvents;
                brain.pendingEvents = 0;
                if (events != 0 && brain.currentState < g->states.size()) {
                    const auto chain = stateChain(*g, brain.currentState);
                    auto dispatchBit = [&](uint8_t bit, auto memberFnPtr) {
                        if ((events & bit) == 0) return;
                        for (size_t i = chain.size(); i-- > 0; ) {
                            const auto& fn = g->states[chain[i]].*memberFnPtr;
                            if (fn) {
                                fn(e, bb);
                                break;
                            }
                        }
                    };
                    dispatchBit(AIEventBit::kNavArrived, &Core::AIStateDef::onNavArrived);
                    dispatchBit(AIEventBit::kNavBlocked, &Core::AIStateDef::onNavBlocked);
                    dispatchBit(AIEventBit::kNavStuck,   &Core::AIStateDef::onNavStuck);
                }

                // 4. Manual override or staggered utility-scored transition evaluation
                if (brain.requestedState != Core::kNoAIState && brain.requestedState != brain.currentState) {
                    const Core::AIStateId req = brain.requestedState;
                    brain.requestedState = Core::kNoAIState;
                    transitionBrainState(e, brain, bb, *g, req, 0.0f);
                } else if (brain.evalInterval <= 0.0f || brain.evalTimer >= brain.evalInterval) {
                    brain.evalTimer = 0.0f;

                    int bestIdx = -1;
                    float bestScore = -1e9f;

                    for (size_t ti = 0; ti < g->transitions.size(); ++ti) {
                        const auto& tr = g->transitions[ti];
                        if (tr.to == Core::kNoAIState || tr.to == brain.currentState) continue;

                        // Check source state match (exact, HFSM parent inheritance, or transitionAny)
                        const bool fromMatches = (tr.from == Core::kNoAIState) ||
                                                 g->isAncestorOf(tr.from, brain.currentState);
                        if (!fromMatches) continue;

                        if (brain.stateTime < tr.minStateTime) continue;
                        if (tr.to < Core::kMaxAIStates && brain.stateCooldowns[tr.to] > 0.0f) continue;
                        if (tr.predicate && !tr.predicate(e, bb)) continue;

                        const float score = tr.utilityFn ? tr.utilityFn(e, bb) : 1.0f;
                        if (score < tr.minUtility) continue;
                        if (score > bestScore) {
                            bestScore = score;
                            bestIdx = static_cast<int>(ti);
                        }
                    }

                    if (bestIdx >= 0) {
                        const auto& win = g->transitions[static_cast<size_t>(bestIdx)];
                        transitionBrainState(e, brain, bb, *g, win.to, win.cooldown);
                    }
                }

                // Commit updated brain & blackboard back once
                if (e.is_alive()) {
                    e.set<AIBlackboard>(bb);
                    e.set<AIBrain>(brain);
                }
            }
        });

    // ---- AIAct: Run per-frame onUpdate callbacks on active state chain -----
    world.system<const AIBrain>("AIBrainAct")
        .kind(aiAct)
        .immediate()
        .run([](flecs::iter& it) {
            const float dt = std::min(std::max(it.delta_time(), 0.0f), 0.1f);
            std::vector<flecs::entity> entities;
            while (it.next()) {
                for (auto i : it) entities.push_back(it.entity(i));
            }

            for (flecs::entity e : entities) {
                if (!e.is_alive()) continue;
                const auto* brain = e.try_get<AIBrain>();
                const auto* bbPtr = e.try_get<AIBlackboard>();
                if (!brain || !bbPtr || !brain->initialized) continue;

                auto g = Core::GetAILibrary().getGraph(brain->graph);
                if (!g || brain->currentState >= g->states.size()) continue;

                AIBlackboard bb = *bbPtr;
                const auto chain = stateChain(*g, brain->currentState);
                bool anyRan = false;
                for (Core::AIStateId id : chain) {
                    if (g->states[id].onUpdate) {
                        g->states[id].onUpdate(e, bb, dt);
                        anyRan = true;
                    }
                }
                if (anyRan && e.is_alive()) {
                    e.set<AIBlackboard>(bb);
                }
            }
        });
}

} // namespace Lu::AI::Detail
