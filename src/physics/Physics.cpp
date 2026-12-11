#include "Physics.hpp"
#include <Jolt/RegisterTypes.h>
#include <Jolt/Core/Factory.h>
#include <Jolt/Core/Memory.h>
#include <algorithm>
#include <mutex>
#include <thread>

namespace Lu::Core {

namespace {
std::mutex& joltRuntimeMutex() {
    static std::mutex m;
    return m;
}
int& joltRuntimeRefCount() {
    static int count = 0;
    return count;
}

void acquireJoltRuntime() {
    std::lock_guard<std::mutex> lock(joltRuntimeMutex());
    if (joltRuntimeRefCount() == 0) {
        if (!::JPH::Factory::sInstance) {
            ::JPH::RegisterDefaultAllocator();
            ::JPH::Factory::sInstance = new ::JPH::Factory();
            ::JPH::RegisterTypes();
        }
    }
    ++joltRuntimeRefCount();
}

void releaseJoltRuntime() {
    std::lock_guard<std::mutex> lock(joltRuntimeMutex());
    if (joltRuntimeRefCount() <= 0) return;
    --joltRuntimeRefCount();
    if (joltRuntimeRefCount() == 0 && ::JPH::Factory::sInstance) {
        ::JPH::UnregisterTypes();
        delete ::JPH::Factory::sInstance;
        ::JPH::Factory::sInstance = nullptr;
    }
}
} // namespace

void Physics::init(const Component::PhysicsLayerRegistry& layerRegistry) {
    if (isInitialized()) return;

    acquireJoltRuntime();
    runtimeAcquired_ = true;

    // Copy finalized layer registry by value so Jolt's filter interfaces never hold
    // a dangling reference into Flecs singleton storage if archetype tables relocate.
    frozenLayers_ = layerRegistry;
    frozenLayers_.finalize();

    bodyTable.init(maxBodies);

    tempAllocator = std::make_unique<::JPH::TempAllocatorImpl>(tempAllocatorSize);
    const unsigned hw = std::max(1u, std::thread::hardware_concurrency());
    jobSystemThreadPool = std::make_unique<::JPH::JobSystemThreadPool>(
        ::JPH::cMaxPhysicsJobs, ::JPH::cMaxPhysicsBarriers, static_cast<int>(std::max(1u, hw - 1)));

    broadPhaseLayerInterface      = std::make_unique<DynamicBPLayerInterface>(frozenLayers_);
    objectVsBroadPhaseLayerFilter = std::make_unique<DynamicObjectVsBPLayerFilter>(frozenLayers_);
    objectLayerPairFilter         = std::make_unique<DynamicObjectLayerPairFilter>(frozenLayers_);

    physicsSystem = std::make_unique<::JPH::PhysicsSystem>();
    physicsSystem->Init(maxBodies, numBodyMutexes, maxBodyPairs, maxContactConstraints,
                        *broadPhaseLayerInterface, *objectVsBroadPhaseLayerFilter, *objectLayerPairFilter);

    contactListener = std::make_unique<FlecsContactListener>(bodyTable, contactQueue);
    characterContactListener = std::make_unique<FlecsCharacterContactListener>(bodyTable, contactQueue);
    physicsSystem->SetContactListener(contactListener.get());
    broadPhaseDirty_ = false;
    broadPhaseOptimizeCount_ = 0;

    if (detail::activePhysicsSlot() == nullptr) {
        SetActivePhysics(this);
    }
}

void Physics::init() {
    if (isInitialized()) return;
    Component::PhysicsLayerRegistry defaultLayers{};
    defaultLayers.finalize();
    init(defaultLayers);
}

void Physics::shutdown() {
    if (!isInitialized()) return;
    if (detail::activePhysicsSlot() == this) {
        SetActivePhysics(nullptr);
    }
    physicsSystem.reset();
    contactListener.reset();
    characterContactListener.reset();
    jobSystemThreadPool.reset();
    tempAllocator.reset();
    objectLayerPairFilter.reset();
    objectVsBroadPhaseLayerFilter.reset();
    broadPhaseLayerInterface.reset();
    bodyTable.clear();
    contactQueue.clear();
    accumulator = 0.0f;
    broadPhaseDirty_ = false;
    if (runtimeAcquired_) {
        releaseJoltRuntime();
        runtimeAcquired_ = false;
    }
}

::JPH::BodyID Physics::createBody(const ::JPH::BodyCreationSettings& settings, flecs::entity_t owner) {
    if (!physicsSystem) return ::JPH::BodyID();
    ::JPH::Body* body = getBodyInterface().CreateBody(settings);
    if (!body) return ::JPH::BodyID();
    body->SetUserData(static_cast<::JPH::uint64>(owner));
    bodyTable.set(body->GetID(), owner, settings.mIsSensor);
    return body->GetID();
}

bool Physics::isInWorld(::JPH::BodyID id) const {
    return physicsSystem && !id.IsInvalid() && physicsSystem->GetBodyInterface().IsAdded(id);
}

void Physics::addBody(::JPH::BodyID id, bool activate) {
    if (!physicsSystem || id.IsInvalid() || isInWorld(id)) return;
    getBodyInterface().AddBody(id, activate ? ::JPH::EActivation::Activate : ::JPH::EActivation::DontActivate);
}

void Physics::addBodies(std::span<::JPH::BodyID> ids, bool activate) {
    if (!physicsSystem || ids.empty()) return;
    std::vector<::JPH::BodyID> toAdd;
    toAdd.reserve(ids.size());
    auto& bi = getBodyInterface();
    for (const auto& id : ids) {
        if (!id.IsInvalid() && !bi.IsAdded(id)) toAdd.push_back(id);
    }
    if (toAdd.empty()) return;
    const auto mode = activate ? ::JPH::EActivation::Activate : ::JPH::EActivation::DontActivate;
    if (toAdd.size() == 1) {
        bi.AddBody(toAdd[0], mode);
        return;
    }
    auto handle = bi.AddBodiesPrepare(toAdd.data(), static_cast<int>(toAdd.size()));
    bi.AddBodiesFinalize(toAdd.data(), static_cast<int>(toAdd.size()), handle, mode);
}

void Physics::removeBody(::JPH::BodyID id) {
    if (!isInWorld(id)) return;
    getBodyInterface().RemoveBody(id);
}

void Physics::removeBodies(std::span<::JPH::BodyID> ids) {
    if (!physicsSystem || ids.empty()) return;
    std::vector<::JPH::BodyID> toRemove;
    toRemove.reserve(ids.size());
    auto& bi = getBodyInterface();
    for (const auto& id : ids) {
        if (!id.IsInvalid() && bi.IsAdded(id)) toRemove.push_back(id);
    }
    if (toRemove.empty()) return;
    if (toRemove.size() == 1) {
        bi.RemoveBody(toRemove[0]);
        return;
    }
    bi.RemoveBodies(toRemove.data(), static_cast<int>(toRemove.size()));
}

void Physics::destroyBody(::JPH::BodyID id) {
    if (!physicsSystem || id.IsInvalid()) return;
    removeBody(id);
    getBodyInterface().DestroyBody(id);
    bodyTable.erase(id);
}

void Physics::destroyBodies(std::span<::JPH::BodyID> ids) {
    if (!physicsSystem || ids.empty()) return;
    std::vector<::JPH::BodyID> valid;
    valid.reserve(ids.size());
    for (const auto& id : ids) {
        if (!id.IsInvalid()) valid.push_back(id);
    }
    if (valid.empty()) return;
    removeBodies(valid);
    auto& bi = getBodyInterface();
    if (valid.size() == 1) {
        bi.DestroyBody(valid[0]);
    } else {
        bi.DestroyBodies(valid.data(), static_cast<int>(valid.size()));
    }
    for (const auto& id : valid) {
        bodyTable.erase(id);
    }
}

void Physics::flushBroadPhaseOptimization() {
    if (!broadPhaseDirty_ || !physicsSystem) return;
    optimizeBroadPhase();
    broadPhaseDirty_ = false;
}

void Physics::optimizeBroadPhase() {
    if (!physicsSystem) return;
    physicsSystem->OptimizeBroadPhase();
    ++broadPhaseOptimizeCount_;
}

void Physics::setGravity(const glm::vec3& g) {
    if (physicsSystem) physicsSystem->SetGravity(toJoltVec3(g));
}

glm::vec3 Physics::getGravity() const {
    if (!physicsSystem) return glm::vec3(0.0f, -9.81f, 0.0f);
    const auto g = physicsSystem->GetGravity();
    return glm::vec3(g.GetX(), g.GetY(), g.GetZ());
}

int Physics::consumeSubSteps(float dt, float fixedDt, int maxSteps, float timeScale) {
    if (!physicsSystem || fixedDt <= 0.0f || maxSteps <= 0) return 0;
    const float scaled = std::min(std::max(dt, 0.0f), 0.25f) * std::max(timeScale, 0.0f);
    accumulator += scaled;
    int steps = 0;
    while (accumulator >= fixedDt && steps < maxSteps) {
        accumulator -= fixedDt;
        ++steps;
    }
    if (steps == maxSteps && accumulator >= fixedDt) {
        accumulator = 0.0f;
    }
    return steps;
}

void Physics::stepSingle(float fixedDt) {
    if (!physicsSystem || fixedDt <= 0.0f) return;
    physicsSystem->Update(fixedDt, 1, tempAllocator.get(), jobSystemThreadPool.get());
}

int Physics::step(float dt) {
    const int steps = consumeSubSteps(dt, fixedTimeStep, maxSubSteps, 1.0f);
    for (int i = 0; i < steps; ++i) {
        stepSingle(fixedTimeStep);
    }
    return steps;
}

} // namespace Lu::Core
