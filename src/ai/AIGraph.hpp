#pragma once

#include "Global.hpp"
#include "flecs.h"
#include "AIBlackboard.hpp"
#include "AIComponents.hpp"
#include "NavComponents.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <vector>

namespace Lu::Core {

using AIGraphId = uint32_t;
using AIStateId = uint16_t;

inline constexpr AIGraphId kInvalidAIGraph = UINT32_MAX;
inline constexpr AIStateId kNoAIState      = UINT16_MAX;
inline constexpr size_t    kMaxAIStates    = 32;

using AIStateActionFn  = std::function<void(flecs::entity, Component::AIBlackboard&)>;
using AIStateUpdateFn  = std::function<void(flecs::entity, Component::AIBlackboard&, float)>;
using AIPredicateFn    = std::function<bool(flecs::entity, const Component::AIBlackboard&)>;
using AIUtilityFn      = std::function<float(flecs::entity, const Component::AIBlackboard&)>;
using AITagMutatorFn   = std::function<void(flecs::entity)>;

struct AIStateDef {
    std::string name;
    AIStateId parent{kNoAIState};
    AITagMutatorFn addTag;
    AITagMutatorFn removeTag;

    AIStateActionFn onEnter;
    AIStateUpdateFn onUpdate;
    AIStateActionFn onExit;

    AIStateActionFn onNavArrived;
    AIStateActionFn onNavBlocked;
    AIStateActionFn onNavStuck;
};

struct AITransitionDef {
    AIStateId from{kNoAIState}; // kNoAIState = transitionAny
    AIStateId to{kNoAIState};
    AIPredicateFn predicate;
    AIUtilityFn utilityFn;
    float minUtility{0.0f};
    float cooldown{0.0f};
    float minStateTime{0.0f};
};

struct AIGraph {
    std::string name;
    AIGraphId id{kInvalidAIGraph};
    AIStateId start{0};
    std::vector<AIStateDef> states;
    std::unordered_map<std::string, AIStateId> stateByName;
    std::vector<AITransitionDef> transitions;

    AIStateId findState(const std::string& stateName) const {
        auto it = stateByName.find(stateName);
        return it != stateByName.end() ? it->second : kNoAIState;
    }

    bool isAncestorOf(AIStateId ancestor, AIStateId state) const noexcept {
        if (ancestor == kNoAIState || state == kNoAIState) return false;
        AIStateId cur = state;
        int guard = 0;
        while (cur != kNoAIState && cur < states.size() && guard++ < static_cast<int>(kMaxAIStates)) {
            if (cur == ancestor) return true;
            cur = states[cur].parent;
        }
        return false;
    }
};

// Registry of shared, immutable AI graphs (mirroring Lu::Core::AnimationLibrary).
class AILibrary {
public:
    AIGraphId registerGraph(AIGraph graph) {
        std::lock_guard<std::mutex> lock(mutex_);
        auto it = nameToId_.find(graph.name);
        if (it != nameToId_.end()) {
            graph.id = it->second;
            graphs_[it->second] = std::make_shared<const AIGraph>(std::move(graph));
            return it->second;
        }
        const AIGraphId id = static_cast<AIGraphId>(graphs_.size());
        graph.id = id;
        nameToId_.emplace(graph.name, id);
        graphs_.push_back(std::make_shared<const AIGraph>(std::move(graph)));
        return id;
    }

    AIGraphId findGraph(const std::string& name) const {
        std::lock_guard<std::mutex> lock(mutex_);
        auto it = nameToId_.find(name);
        return it != nameToId_.end() ? it->second : kInvalidAIGraph;
    }

    bool unregisterGraph(const std::string& name) {
        std::lock_guard<std::mutex> lock(mutex_);
        auto it = nameToId_.find(name);
        if (it == nameToId_.end()) return false;
        const AIGraphId id = it->second;
        if (id < graphs_.size()) {
            graphs_[id].reset();
        }
        nameToId_.erase(it);
        return true;
    }

    void clearAll() {
        std::lock_guard<std::mutex> lock(mutex_);
        nameToId_.clear();
        graphs_.clear();
    }

    std::shared_ptr<const AIGraph> getGraph(AIGraphId id) const {
        std::lock_guard<std::mutex> lock(mutex_);
        if (id >= graphs_.size()) return nullptr;
        return graphs_[id];
    }

private:
    mutable std::mutex mutex_;
    std::vector<std::shared_ptr<const AIGraph>> graphs_;
    std::unordered_map<std::string, AIGraphId> nameToId_;
};

inline AILibrary& GetAILibrary() {
    static AILibrary lib;
    return lib;
}

} // namespace Lu::Core

namespace Lu {

// Fluent builder for Hybrid HFSM + Utility AI graphs (modeled after AnimationGraphBuilder).
class AIGraphBuilder {
public:
    explicit AIGraphBuilder(std::string graphName) {
        graph_.name = std::move(graphName);
    }

    // Declares a top-level state mirrored by Flecs tag `StateTag`.
    template <typename StateTag>
    AIGraphBuilder& state(const std::string& name) {
        return addStateImpl<StateTag>(name, Core::kNoAIState);
    }

    // Declares a top-level state without a dedicated Flecs tag.
    AIGraphBuilder& state(const std::string& name) {
        return addUntaggedStateImpl(name, Core::kNoAIState);
    }

    // Declares a hierarchical HFSM sub-state under `parentName` (inherits parent transitions).
    template <typename StateTag>
    AIGraphBuilder& substate(const std::string& name, const std::string& parentName) {
        const Core::AIStateId parentId = graph_.findState(parentName);
        LU_ASSERT(parentId != Core::kNoAIState, "AIGraphBuilder", "substate",
                  "Unknown parent state: " + parentName);
        return addStateImpl<StateTag>(name, parentId);
    }

    AIGraphBuilder& onEnter(Core::AIStateActionFn fn) {
        LU_ASSERT(activeState_ != Core::kNoAIState, "AIGraphBuilder", "onEnter", "Call state() before onEnter().");
        graph_.states[activeState_].onEnter = std::move(fn);
        return *this;
    }

    AIGraphBuilder& onUpdate(Core::AIStateUpdateFn fn) {
        LU_ASSERT(activeState_ != Core::kNoAIState, "AIGraphBuilder", "onUpdate", "Call state() before onUpdate().");
        graph_.states[activeState_].onUpdate = std::move(fn);
        return *this;
    }

    AIGraphBuilder& onExit(Core::AIStateActionFn fn) {
        LU_ASSERT(activeState_ != Core::kNoAIState, "AIGraphBuilder", "onExit", "Call state() before onExit().");
        graph_.states[activeState_].onExit = std::move(fn);
        return *this;
    }

    // Binds a navigation lifecycle event handler (NavArrived, NavBlocked, NavStuck) to the current state.
    template <typename EventTag>
    AIGraphBuilder& onEvent(Core::AIStateActionFn fn) {
        LU_ASSERT(activeState_ != Core::kNoAIState, "AIGraphBuilder", "onEvent", "Call state() before onEvent().");
        if constexpr (std::is_same_v<EventTag, Component::NavArrived>) {
            graph_.states[activeState_].onNavArrived = std::move(fn);
        } else if constexpr (std::is_same_v<EventTag, Component::NavBlocked>) {
            graph_.states[activeState_].onNavBlocked = std::move(fn);
        } else if constexpr (std::is_same_v<EventTag, Component::NavStuck>) {
            graph_.states[activeState_].onNavStuck = std::move(fn);
        } else {
            static_assert(std::is_same_v<EventTag, Component::NavArrived>,
                          "Unsupported AI onEvent<T> tag (expected NavArrived, NavBlocked, or NavStuck).");
        }
        return *this;
    }

    // Declares a transition from `fromName` (or any child sub-state of `fromName`) to `toName`.
    AIGraphBuilder& transition(const std::string& fromName, const std::string& toName) {
        const Core::AIStateId fromId = graph_.findState(fromName);
        const Core::AIStateId toId   = graph_.findState(toName);
        LU_ASSERT(fromId != Core::kNoAIState, "AIGraphBuilder", "transition", "Unknown from state: " + fromName);
        LU_ASSERT(toId != Core::kNoAIState,   "AIGraphBuilder", "transition", "Unknown to state: " + toName);
        Core::AITransitionDef t{};
        t.from = fromId;
        t.to = toId;
        graph_.transitions.push_back(std::move(t));
        activeTransition_ = static_cast<int>(graph_.transitions.size()) - 1;
        return *this;
    }

    // Declares an any-state transition to `toName` (e.g. emergency Flee when HP < 25%).
    AIGraphBuilder& transitionAny(const std::string& toName) {
        const Core::AIStateId toId = graph_.findState(toName);
        LU_ASSERT(toId != Core::kNoAIState, "AIGraphBuilder", "transitionAny", "Unknown to state: " + toName);
        Core::AITransitionDef t{};
        t.from = Core::kNoAIState;
        t.to = toId;
        graph_.transitions.push_back(std::move(t));
        activeTransition_ = static_cast<int>(graph_.transitions.size()) - 1;
        return *this;
    }

    AIGraphBuilder& when(Core::AIPredicateFn fn) {
        LU_ASSERT(activeTransition_ >= 0, "AIGraphBuilder", "when", "Call transition() before when().");
        graph_.transitions[static_cast<size_t>(activeTransition_)].predicate = std::move(fn);
        return *this;
    }

    AIGraphBuilder& when(std::function<bool(const Component::AIBlackboard&)> fn) {
        return when([f = std::move(fn)](flecs::entity, const Component::AIBlackboard& bb) { return f(bb); });
    }

    AIGraphBuilder& utility(Core::AIUtilityFn fn) {
        LU_ASSERT(activeTransition_ >= 0, "AIGraphBuilder", "utility", "Call transition() before utility().");
        graph_.transitions[static_cast<size_t>(activeTransition_)].utilityFn = std::move(fn);
        return *this;
    }

    AIGraphBuilder& utility(std::function<float(const Component::AIBlackboard&)> fn) {
        return utility([f = std::move(fn)](flecs::entity, const Component::AIBlackboard& bb) { return f(bb); });
    }

    AIGraphBuilder& minUtility(float v) {
        LU_ASSERT(activeTransition_ >= 0, "AIGraphBuilder", "minUtility", "Call transition() before minUtility().");
        graph_.transitions[static_cast<size_t>(activeTransition_)].minUtility = v;
        return *this;
    }

    AIGraphBuilder& cooldown(float seconds) {
        LU_ASSERT(activeTransition_ >= 0, "AIGraphBuilder", "cooldown", "Call transition() before cooldown().");
        graph_.transitions[static_cast<size_t>(activeTransition_)].cooldown = seconds;
        return *this;
    }

    AIGraphBuilder& minStateTime(float seconds) {
        LU_ASSERT(activeTransition_ >= 0, "AIGraphBuilder", "minStateTime", "Call transition() before minStateTime().");
        graph_.transitions[static_cast<size_t>(activeTransition_)].minStateTime = seconds;
        return *this;
    }

    AIGraphBuilder& start(const std::string& startStateName) {
        const Core::AIStateId id = graph_.findState(startStateName);
        LU_ASSERT(id != Core::kNoAIState, "AIGraphBuilder", "start", "Unknown start state: " + startStateName);
        graph_.start = id;
        return *this;
    }

    Core::AIGraphId build() {
        LU_ASSERT(!graph_.states.empty(), "AIGraphBuilder", "build", "AIGraph must define at least one state.");
        return Core::GetAILibrary().registerGraph(std::move(graph_));
    }

private:
    template <typename StateTag>
    AIGraphBuilder& addStateImpl(const std::string& name, Core::AIStateId parentId) {
        LU_ASSERT(graph_.states.size() < Core::kMaxAIStates, "AIGraphBuilder", "state",
                  "Exceeded Core::kMaxAIStates (32).");
        Core::AIStateDef def{};
        def.name = name;
        def.parent = parentId;
        def.addTag = [](flecs::entity e) { if (e.is_alive() && !e.has<StateTag>()) e.add<StateTag>(); };
        def.removeTag = [](flecs::entity e) { if (e.is_alive() && e.has<StateTag>()) e.remove<StateTag>(); };
        const Core::AIStateId id = static_cast<Core::AIStateId>(graph_.states.size());
        graph_.stateByName[name] = id;
        graph_.states.push_back(std::move(def));
        activeState_ = id;
        activeTransition_ = -1;
        return *this;
    }

    AIGraphBuilder& addUntaggedStateImpl(const std::string& name, Core::AIStateId parentId) {
        LU_ASSERT(graph_.states.size() < Core::kMaxAIStates, "AIGraphBuilder", "state",
                  "Exceeded Core::kMaxAIStates (32).");
        Core::AIStateDef def{};
        def.name = name;
        def.parent = parentId;
        const Core::AIStateId id = static_cast<Core::AIStateId>(graph_.states.size());
        graph_.stateByName[name] = id;
        graph_.states.push_back(std::move(def));
        activeState_ = id;
        activeTransition_ = -1;
        return *this;
    }

    Core::AIGraph graph_;
    Core::AIStateId activeState_{Core::kNoAIState};
    int activeTransition_{-1};
};

} // namespace Lu
