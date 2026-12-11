#pragma once
#include "Global.hpp"
#include "flecs.h"
#include "PhysicsLayers.hpp"
#include <Jolt/Jolt.h>
#include <Jolt/Core/JobSystemThreadPool.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Collision/ContactListener.h>
#include <Jolt/Physics/Character/CharacterVirtual.h>
#include <algorithm>
#include <cstdint>
#include <memory>
#include <mutex>
#include <span>
#include <vector>

namespace Lu {
namespace Core {

// -----------------------------------------------------------------------------
// glm <-> Jolt helpers
// -----------------------------------------------------------------------------
inline ::JPH::Vec3 toJoltVec3(const glm::vec3& v) { return ::JPH::Vec3(v.x, v.y, v.z); }
inline glm::vec3 toGlmVec3(::JPH::RVec3Arg v) { return glm::vec3((float)v.GetX(), (float)v.GetY(), (float)v.GetZ()); }
inline ::JPH::Quat toJoltQuat(const glm::quat& q) { return ::JPH::Quat(q.x, q.y, q.z, q.w); }
inline glm::quat toGlmQuat(const ::JPH::Quat& q) { return glm::quat(q.GetW(), q.GetX(), q.GetY(), q.GetZ()); }

// -----------------------------------------------------------------------------
// Raw events produced on Jolt worker threads, consumed on the ECS thread.
// -----------------------------------------------------------------------------
struct CollisionEvent {
    enum class Type : uint8_t { Begin, End, CharacterHit };
    Type type{Type::Begin};
    flecs::entity_t entity1{0};
    flecs::entity_t entity2{0};
    glm::vec3 point{0.f};
    glm::vec3 normal{0.f};   // Jolt: direction to push body2 out of body1 (points from 1 to 2)
    bool sensor{false};
};

class CollisionQueue {
public:
    void push(const CollisionEvent& e) {
        std::lock_guard<std::mutex> l(mutex);
        queue.push_back(e);
    }
    void drain(std::vector<CollisionEvent>& out) {
        out.clear();
        std::lock_guard<std::mutex> l(mutex);
        out.swap(queue);
    }
    void clear() {
        std::lock_guard<std::mutex> l(mutex);
        queue.clear();
    }
    void pruneDead(const flecs::world& world) {
        std::lock_guard<std::mutex> l(mutex);
        queue.erase(
            std::remove_if(queue.begin(), queue.end(), [&](const CollisionEvent& e) {
                return !world.is_alive(e.entity1) || !world.is_alive(e.entity2);
            }),
            queue.end());
    }
private:
    std::mutex mutex;
    std::vector<CollisionEvent> queue;
};

// -----------------------------------------------------------------------------
// Flat O(1) BodyID -> entity table indexed by BodyID::GetIndex() with sequence
// number validation. Pre-sized at Physics::init() so worker-thread reads during
// Update() never race with reallocation and require zero locking.
// -----------------------------------------------------------------------------
class BodyEntityTable {
public:
    struct Entry {
        flecs::entity_t entity{0};
        uint8_t sequence{0};
        bool isSensor{false};
    };

    void init(size_t maxBodies) {
        entries_.assign(maxBodies, Entry{});
        activeCount_ = 0;
    }

    void set(::JPH::BodyID id, flecs::entity_t e, bool isSensor = false) {
        if (id.IsInvalid()) return;
        const uint32_t idx = id.GetIndex();
        if (idx >= entries_.size()) return;
        if (entries_[idx].entity == 0 && e != 0) ++activeCount_;
        else if (entries_[idx].entity != 0 && e == 0 && activeCount_ > 0) --activeCount_;
        entries_[idx] = Entry{e, id.GetSequenceNumber(), isSensor};
    }

    void erase(::JPH::BodyID id) {
        if (id.IsInvalid()) return;
        const uint32_t idx = id.GetIndex();
        if (idx >= entries_.size()) return;
        if (entries_[idx].entity != 0 && entries_[idx].sequence == id.GetSequenceNumber()) {
            entries_[idx].entity = 0;
            entries_[idx].isSensor = false;
            if (activeCount_ > 0) --activeCount_;
        }
    }

    void clear() {
        std::fill(entries_.begin(), entries_.end(), Entry{});
        activeCount_ = 0;
    }

    flecs::entity_t get(::JPH::BodyID id) const {
        if (id.IsInvalid()) return 0;
        const uint32_t idx = id.GetIndex();
        if (idx >= entries_.size()) return 0;
        const Entry& e = entries_[idx];
        return (e.entity != 0 && e.sequence == id.GetSequenceNumber()) ? e.entity : 0;
    }

    bool isSensor(::JPH::BodyID id) const {
        if (id.IsInvalid()) return false;
        const uint32_t idx = id.GetIndex();
        if (idx >= entries_.size()) return false;
        const Entry& e = entries_[idx];
        return (e.entity != 0 && e.sequence == id.GetSequenceNumber()) ? e.isSensor : false;
    }

    size_t activeCount() const { return activeCount_; }

private:
    std::vector<Entry> entries_;
    size_t activeCount_{0};
};

// Backward-compatible alias
using BodyEntityMap = BodyEntityTable;

class FlecsContactListener final : public ::JPH::ContactListener {
public:
    FlecsContactListener(const BodyEntityTable& table, CollisionQueue& queue)
        : table_(table), queue_(queue) {}

    void OnContactAdded(const ::JPH::Body& b1, const ::JPH::Body& b2,
                        const ::JPH::ContactManifold& m, ::JPH::ContactSettings&) override {
        const auto e1 = static_cast<flecs::entity_t>(b1.GetUserData());
        const auto e2 = static_cast<flecs::entity_t>(b2.GetUserData());
        if (!e1 || !e2) return;
        queue_.push({CollisionEvent::Type::Begin, e1, e2,
                     toGlmVec3(m.GetWorldSpaceContactPointOn2(0)),
                     toGlmVec3(m.mWorldSpaceNormal),
                     b1.IsSensor() || b2.IsSensor()});
    }

    // Jolt gives no Body pointers here (they may already be removed) -> use the flat table.
    void OnContactRemoved(const ::JPH::SubShapeIDPair& p) override {
        const auto e1 = table_.get(p.GetBody1ID());
        const auto e2 = table_.get(p.GetBody2ID());
        if (!e1 || !e2) return;
        const bool sensor = table_.isSensor(p.GetBody1ID()) || table_.isSensor(p.GetBody2ID());
        queue_.push({CollisionEvent::Type::End, e1, e2, glm::vec3(0.f), glm::vec3(0.f), sensor});
    }
private:
    const BodyEntityTable& table_;
    CollisionQueue& queue_;
};

// CharacterVirtual contacts are reported as CharacterContact records, and sensor
// overlaps are ALSO bridged into the unified Begin/End sensor event pipeline.
class FlecsCharacterContactListener final : public ::JPH::CharacterContactListener {
public:
    FlecsCharacterContactListener(const BodyEntityTable& table, CollisionQueue& queue)
        : table_(table), queue_(queue) {}

    void OnContactAdded(const ::JPH::CharacterVirtual* character,
                        const ::JPH::CharacterContact& contact,
                        ::JPH::CharacterContactSettings&) override {
        const auto e1 = static_cast<flecs::entity_t>(character->GetUserData());
        const auto e2 = table_.get(contact.mBodyB);
        if (!e1 || !e2) return;
        const glm::vec3 pt = toGlmVec3(contact.mPosition);
        const glm::vec3 nm = toGlmVec3(contact.mContactNormal);
        queue_.push({CollisionEvent::Type::CharacterHit, e1, e2, pt, nm, contact.mIsSensorB});
        if (contact.mIsSensorB) {
            queue_.push({CollisionEvent::Type::Begin, e1, e2, pt, nm, true});
        }
    }

    void OnContactRemoved(const ::JPH::CharacterVirtual* character,
                          const ::JPH::BodyID& inBodyID2,
                          const ::JPH::SubShapeID&) override {
        const auto e1 = static_cast<flecs::entity_t>(character->GetUserData());
        const auto e2 = table_.get(inBodyID2);
        if (!e1 || !e2) return;
        if (table_.isSensor(inBodyID2)) {
            queue_.push({CollisionEvent::Type::End, e1, e2, glm::vec3(0.f), glm::vec3(0.f), true});
        }
    }
private:
    const BodyEntityTable& table_;
    CollisionQueue& queue_;
};

// -----------------------------------------------------------------------------
// World-scoped Physics manager (owned by Component::PhysicsWorldContext)
// -----------------------------------------------------------------------------
class Physics {
public:
    Physics() = default;
    ~Physics() { shutdown(); }
    Physics(const Physics&) = delete;
    Physics& operator=(const Physics&) = delete;

    // Initializes Jolt using a finalized world-scoped PhysicsLayerRegistry.
    void init(const Component::PhysicsLayerRegistry& layerRegistry);
    // Legacy overload: initializes with default legacy 8-layer preset.
    void init();
    void shutdown();
    bool isInitialized() const { return physicsSystem != nullptr; }

    ::JPH::PhysicsSystem& getPhysicsSystem() { return *physicsSystem; }
    const ::JPH::PhysicsSystem& getPhysicsSystem() const { return *physicsSystem; }
    ::JPH::JobSystemThreadPool& getJobSystem() { return *jobSystemThreadPool; }
    ::JPH::TempAllocator* getTempAllocator() { return tempAllocator.get(); }
    ::JPH::BodyInterface& getBodyInterface() { return physicsSystem->GetBodyInterface(); }
    const ::JPH::BodyInterface& getBodyInterface() const { return physicsSystem->GetBodyInterface(); }
    const BodyEntityTable& getBodyMap() const { return bodyTable; }
    const BodyEntityTable& getBodyTable() const { return bodyTable; }
    void registerExternalBody(::JPH::BodyID id, flecs::entity_t owner, bool isSensor = false) {
        if (!id.IsInvalid()) bodyTable.set(id, owner, isSensor);
    }
    void unregisterExternalBody(::JPH::BodyID id) {
        if (!id.IsInvalid()) bodyTable.erase(id);
    }
    ::JPH::CharacterContactListener* getCharacterListener() { return characterContactListener.get(); }

    // Creates the body WITHOUT adding it to the world (it keeps all its state
    // while it is outside the world). Returns an invalid ID on failure.
    ::JPH::BodyID createBody(const ::JPH::BodyCreationSettings& settings, flecs::entity_t owner);
    void addBody(::JPH::BodyID id, bool activate = true);
    void addBodies(std::span<::JPH::BodyID> ids, bool activate = true);
    void removeBody(::JPH::BodyID id);
    void removeBodies(std::span<::JPH::BodyID> ids);
    void destroyBody(::JPH::BodyID id);
    void destroyBodies(std::span<::JPH::BodyID> ids);
    bool isInWorld(::JPH::BodyID id) const;

    void markBroadPhaseDirty() { broadPhaseDirty_ = true; }
    bool isBroadPhaseDirty() const { return broadPhaseDirty_; }
    void flushBroadPhaseOptimization();
    void optimizeBroadPhase();
    uint64_t broadPhaseOptimizeCount() const { return broadPhaseOptimizeCount_; }

    void setGravity(const glm::vec3& g);
    glm::vec3 getGravity() const;

    void resetAccumulator() { accumulator = 0.0f; }
    void pushContactEvent(const CollisionEvent& ev) { contactQueue.push(ev); }
    void drainContacts(std::vector<CollisionEvent>& out) { contactQueue.drain(out); }
    void pruneDeadContacts(const flecs::world& world) { contactQueue.pruneDead(world); }

    // Fixed-timestep substep helpers.
    int consumeSubSteps(float dt, float fixedDt, int maxSteps, float timeScale = 1.0f);
    void stepSingle(float fixedDt);
    float interpolationAlpha(float fixedDt) const {
        return (fixedDt > 0.0f) ? std::clamp(accumulator / fixedDt, 0.0f, 1.0f) : 1.0f;
    }

    // Legacy convenience fixed-timestep step. Returns number of simulated sub-steps.
    int step(float deltaTime);

    float fixedTimeStep{1.0f / 60.0f};
    int   maxSubSteps{4};

private:
    unsigned int maxBodies{65536};
    unsigned int maxBodyPairs{65536};
    unsigned int maxContactConstraints{10240};
    unsigned int numBodyMutexes{0};
    unsigned int tempAllocatorSize{64u * 1024u * 1024u};
    float accumulator{0.f};
    bool broadPhaseDirty_{false};
    uint64_t broadPhaseOptimizeCount_{0};
    bool runtimeAcquired_{false};

    Component::PhysicsLayerRegistry frozenLayers_;
    BodyEntityTable bodyTable;
    CollisionQueue contactQueue;
    std::unique_ptr<DynamicBPLayerInterface> broadPhaseLayerInterface;
    std::unique_ptr<DynamicObjectVsBPLayerFilter> objectVsBroadPhaseLayerFilter;
    std::unique_ptr<DynamicObjectLayerPairFilter> objectLayerPairFilter;
    std::unique_ptr<::JPH::PhysicsSystem> physicsSystem;
    std::unique_ptr<::JPH::JobSystemThreadPool> jobSystemThreadPool;
    std::unique_ptr<::JPH::TempAllocator> tempAllocator;
    std::unique_ptr<FlecsContactListener> contactListener;
    std::unique_ptr<FlecsCharacterContactListener> characterContactListener;
};

// Active-world pointer for backward compatibility with legacy callers that invoke
// Core::GetPhysics() without a flecs::world handle (e.g. AIPerception, old examples).
namespace detail {
inline Physics*& activePhysicsSlot() {
    static Physics* ptr = nullptr;
    return ptr;
}
inline Physics& fallbackPhysicsInstance() {
    static Physics instance;
    return instance;
}
} // namespace detail

inline void SetActivePhysics(Physics* ptr) {
    detail::activePhysicsSlot() = ptr;
}

inline Physics& GetPhysics() {
    if (Physics* active = detail::activePhysicsSlot()) return *active;
    return detail::fallbackPhysicsInstance();
}

} // namespace Core
} // namespace Lu
