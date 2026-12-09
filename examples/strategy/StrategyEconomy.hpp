#pragma once

#include "StrategyCore.hpp"
#include "StrategyCamera.hpp"
#include "StrategyUnits.hpp"
#include "StrategyBuildings.hpp"

#include "AIGraph.hpp"
#include "AIBrain.hpp"
#include "AIBlackboard.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace Strategy {

enum class ResourceType : uint8_t {
    Wood  = 0,
    Stone = 1,
    Gold  = 2,
    Food  = 3
};

inline const char* resourceTypeName(ResourceType t) {
    switch (t) {
        case ResourceType::Wood:  return "Wood";
        case ResourceType::Stone: return "Stone";
        case ResourceType::Gold:  return "Gold";
        case ResourceType::Food:  return "Food";
        default:                  return "Resource";
    }
}

struct ResourceNode {
    ResourceType               type{ResourceType::Wood};
    int32_t                    remaining{300};
    int32_t                    maxAmount{300};
    float                      gatherRadius{2.1f};
    glm::vec3                  basePosition{0.0f};
    std::vector<flecs::entity> visualRoots{};
    std::vector<glm::vec3>     visualBaseScales{};
};

struct FactionEconomy {
    int32_t wood{350};
    int32_t stone{250};
    int32_t gold{200};
    int32_t food{250};
    float   science{0.0f};
    int32_t popUsed{0};
    int32_t popCap{12};
    float   passiveTimer{0.0f};
    int32_t totalGathered{0};
    int32_t unitsTrained{0};

    bool canAfford(int32_t w, int32_t s, int32_t g, int32_t f = 0) const {
        return wood >= w && stone >= s && gold >= g && food >= f;
    }

    bool spend(int32_t w, int32_t s, int32_t g, int32_t f = 0) {
        if (!canAfford(w, s, g, f)) return false;
        wood  -= w;
        stone -= s;
        gold  -= g;
        food  -= f;
        return true;
    }

    void deposit(ResourceType t, int32_t amount) {
        if (amount <= 0) return;
        totalGathered += amount;
        switch (t) {
            case ResourceType::Wood:  wood  += amount; break;
            case ResourceType::Stone: stone += amount; break;
            case ResourceType::Gold:  gold  += amount; break;
            case ResourceType::Food:  food  += amount; break;
        }
    }
};

struct EconomyManagerState {
    FactionEconomy factions[3]{}; // indexed by static_cast<size_t>(Faction)
    uint32_t       nextNodeId{1u};

    FactionEconomy& get(Faction f) {
        return factions[static_cast<size_t>(f) % 3u];
    }
    const FactionEconomy& get(Faction f) const {
        return factions[static_cast<size_t>(f) % 3u];
    }
};

struct UnitTrainCost {
    UnitArchetype archetype;
    int32_t       wood{0};
    int32_t       stone{0};
    int32_t       gold{0};
    int32_t       food{0};
    float         trainSeconds{4.0f};
};

inline UnitTrainCost getUnitTrainCost(UnitArchetype a) {
    switch (a) {
        case UnitArchetype::Villager:  return {a, 0,  0,  0,  50, 4.0f};
        case UnitArchetype::Footman:   return {a, 0,  0, 30,  60, 5.0f};
        case UnitArchetype::Marksman:  return {a, 50, 0, 40,  40, 5.5f};
        case UnitArchetype::Commander: return {a, 0,  0,150, 150, 8.0f};
        default:                       return {a, 0,  0,  0,  50, 4.0f};
    }
}

struct ProductionOrder {
    UnitArchetype archetype{UnitArchetype::Villager};
    float         remainingSeconds{4.0f};
    float         totalSeconds{4.0f};
};

struct ProductionQueue {
    std::vector<ProductionOrder> queue{};
    glm::vec3                    rallyPoint{0.0f};
    bool                         hasRallyPoint{false};
    static constexpr size_t      kMaxQueue = 5u;
};

// Custom Worker AI State Tags for Lu::AIGraphBuilder("Strategy::WorkerAI")
namespace WorkerState {
struct Idle {};
struct MoveToNode {};
struct Gather {};
struct ReturnToDropoff {};
struct MoveToBuild {};
struct Construct {};
} // namespace WorkerState

enum class WorkerJob : uint8_t {
    None      = 0,
    Gather    = 1,
    Construct = 2
};

struct WorkerComponent {
    WorkerJob     job{WorkerJob::None};
    flecs::entity targetNode{};
    ResourceType  lastResourceType{ResourceType::Wood};
    flecs::entity targetBuilding{};
    flecs::entity dropoffBuilding{};
    int32_t       carryAmount{0};
    int32_t       carryCapacity{20};
    ResourceType  carryType{ResourceType::Wood};
    float         actionTimer{0.0f};
};

inline bool enqueueUnitTraining(
    flecs::world& world,
    flecs::entity buildingEnt,
    UnitArchetype archetype,
    std::string* outStatus = nullptr)
{
    if (!buildingEnt.is_alive()) {
        if (outStatus) *outStatus = "No production building found!";
        return false;
    }
    const auto* pb = buildingEnt.try_get<PlacedBuilding>();
    if (!pb || pb->underConstruction) {
        if (outStatus) *outStatus = "Building still under construction!";
        return false;
    }

    // Validate building can train this unit type
    const bool validForTownHall = (pb->type == BuildingType::TownHall) &&
        (archetype == UnitArchetype::Villager || archetype == UnitArchetype::Commander);
    const bool validForBarracks = (pb->type == BuildingType::Barracks) &&
        (archetype == UnitArchetype::Footman || archetype == UnitArchetype::Marksman);
    if (!validForTownHall && !validForBarracks) {
        if (outStatus) *outStatus = "Wrong building for this unit!";
        return false;
    }

    auto* eco = world.try_get_mut<EconomyManagerState>();
    if (!eco) return false;
    const auto cost = getUnitTrainCost(archetype);

    auto* existingPq = buildingEnt.try_get_mut<ProductionQueue>();
    if (existingPq && existingPq->queue.size() >= ProductionQueue::kMaxQueue) {
        if (outStatus) *outStatus = "Production queue full (max 5)!";
        return false;
    }

    if (!eco->get(pb->faction).spend(cost.wood, cost.stone, cost.gold, cost.food)) {
        if (outStatus) {
            std::string need = "Need ";
            if (cost.wood > 0) need += std::to_string(cost.wood) + "W ";
            if (cost.gold > 0) need += std::to_string(cost.gold) + "G ";
            if (cost.food > 0) need += std::to_string(cost.food) + "F";
            *outStatus = need;
        }
        return false;
    }

    const ProductionOrder order{
        .archetype        = archetype,
        .remainingSeconds = cost.trainSeconds,
        .totalSeconds     = cost.trainSeconds
    };

    size_t newCount = 1u;
    if (existingPq) {
        existingPq->queue.push_back(order);
        newCount = existingPq->queue.size();
    } else {
        // Deferred-safe: populate ProductionQueue locally BEFORE calling .set() once!
        ProductionQueue pq{};
        pq.rallyPoint    = pb->basePosition + pb->rotation * glm::vec3(0.0f, 0.0f, pb->boxHalfExtents.z + 3.2f);
        pq.hasRallyPoint = true;
        pq.queue.push_back(order);
        buildingEnt.set<ProductionQueue>(std::move(pq));
    }

    if (outStatus) {
        *outStatus = std::string("Queued ") + archetypeName(archetype) +
                     " (" + std::to_string(newCount) + "/" + std::to_string(ProductionQueue::kMaxQueue) + ")";
    }
    return true;
}

inline flecs::entity findNearestDropoff(
    flecs::world world,
    Faction faction,
    ResourceType resType,
    const glm::vec3& fromPos)
{
    flecs::entity best{};
    float bestDistSq = 1e12f;
    world.each<const PlacedBuilding>([&](flecs::entity e, const PlacedBuilding& pb) {
        if (pb.faction != faction || pb.underConstruction) return;
        const bool accepts =
            (pb.type == BuildingType::TownHall) ||
            (resType == ResourceType::Wood && pb.type == BuildingType::LumberCamp) ||
            ((resType == ResourceType::Stone || resType == ResourceType::Gold) && pb.type == BuildingType::Quarry);
        if (!accepts) return;
        const glm::vec2 d(pb.basePosition.x - fromPos.x, pb.basePosition.z - fromPos.z);
        const float dSq = glm::dot(d, d);
        if (dSq < bestDistSq) {
            bestDistSq = dSq;
            best = e;
        }
    });
    return best;
}

inline flecs::entity findNearestResourceNode(
    flecs::world world,
    ResourceType resType,
    const glm::vec3& fromPos,
    float maxSearchDist = 42.0f)
{
    flecs::entity best{};
    float bestDistSq = maxSearchDist * maxSearchDist;
    world.each<const ResourceNode>([&](flecs::entity e, const ResourceNode& rn) {
        if (rn.type != resType || rn.remaining <= 0) return;
        const glm::vec2 d(rn.basePosition.x - fromPos.x, rn.basePosition.z - fromPos.z);
        const float dSq = glm::dot(d, d);
        if (dSq < bestDistSq) {
            bestDistSq = dSq;
            best = e;
        }
    });
    return best;
}

inline void destroyResourceNode(flecs::entity nodeEnt) {
    if (!nodeEnt.is_alive()) return;
    if (const auto* rn = nodeEnt.try_get<ResourceNode>()) {
        for (auto root : rn->visualRoots) {
            if (!root.is_alive()) continue;
            std::vector<flecs::entity> kids;
            root.children([&](flecs::entity c) { kids.push_back(c); });
            for (auto c : kids) {
                if (c.is_alive()) {
                    c.remove<Lu::Component::Mesh>();
                    c.destruct();
                }
            }
            root.destruct();
        }
    }
    nodeEnt.destruct(); // Automatically removes NavObstacle & RigidBody
}

inline flecs::entity spawnResourceNode(
    flecs::world& world,
    EconomyManagerState& eco,
    ResourceType type,
    const glm::vec3& basePos,
    int32_t amount = 300)
{
    const auto cube  = world.lookup(kMeshCube);
    const auto pyr   = world.lookup(kMeshPyramid);
    const auto cyl   = world.lookup(kMeshCylinder);
    const auto cone  = world.lookup(kMeshCone);
    const auto sph   = world.lookup(kMeshSphere);
    const auto pipe  = world.lookup(kPipeSolid);

    const std::string name = std::string("Resource_") + resourceTypeName(type) + "_" + std::to_string(eco.nextNodeId++);
    const float radius = (type == ResourceType::Wood) ? 1.15f : 1.35f;

    Lu::Component::Transform tr{};
    tr.position = basePos + glm::vec3(0.0f, 1.0f, 0.0f);
    tr.scale    = glm::vec3(1.0f);

    flecs::entity nodeEnt = world.entity(name.c_str())
        .set<Lu::Component::Transform>(tr)
        .set<Lu::Component::RigidBodyDesc>({
            .shape       = Lu::Component::ShapeKind::Box,
            .kind        = Lu::Component::BodyKind::Static,
            .halfExtents = glm::vec3(radius, 1.1f, radius),
            .friction    = 0.8f,
            .layer       = Lu::Layers::STATIC_ENVIRONMENT
        });

    if (const auto* gs = world.try_get<StrategyGameState>(); gs && gs->navMeshEntity.is_alive()) {
        nodeEnt.set<Lu::Component::NavObstacle>({
                .shape       = Lu::NavObstacleShape::Cylinder,
                .halfExtents = glm::vec3(radius + 0.15f, 1.2f, radius + 0.15f),
                .active      = true
            })
            .add<Lu::Component::NavMemberOf>(gs->navMeshEntity);
    }

    ResourceNode rn{};
    rn.type         = type;
    rn.remaining    = amount;
    rn.maxAmount    = amount;
    rn.gatherRadius = radius + 0.55f;
    rn.basePosition = basePos;

    auto addVis = [&](const glm::vec3& offset, const glm::vec3& scale, float yawDeg,
                      flecs::entity mesh, const Lu::Component::Material& mat) {
        Lu::Component::Transform vt{};
        vt.position = basePos + offset;
        vt.rotation = glm::angleAxis(glm::radians(yawDeg), glm::vec3(0.0f, 1.0f, 0.0f));
        vt.scale    = scale;
        flecs::entity r = world.entity().set<Lu::Component::Transform>(vt).add<Lu::Component::TransformGpu>();
        world.entity().set(flecs::Parent{r})
            .set<Lu::Component::Mesh>({.mesh = mesh, .pipeline = pipe})
            .set<Lu::Component::Material>(mat);
        rn.visualRoots.push_back(r);
        rn.visualBaseScales.push_back(scale);
    };

    if (type == ResourceType::Wood) {
        const auto trunkMat = makeSolidMaterial({0.38f, 0.24f, 0.12f}, 0.80f, 0.02f);
        const auto leafMat  = makeSolidMaterial({0.13f, 0.42f, 0.18f}, 0.68f, 0.02f);
        addVis({0.0f, 0.95f, 0.0f}, {0.28f, 0.95f, 0.28f}, 0.f,  cyl,  trunkMat);
        addVis({0.0f, 2.25f, 0.0f}, {1.20f, 1.25f, 1.20f}, 15.f, cone, leafMat);
        addVis({0.0f, 3.35f, 0.0f}, {0.88f, 1.00f, 0.88f}, 45.f, cone, leafMat);
    } else if (type == ResourceType::Stone) {
        const auto stoneMat = makeSolidMaterial({0.58f, 0.59f, 0.62f}, 0.78f, 0.06f);
        addVis({ 0.00f, 0.80f,  0.00f}, {1.10f, 0.85f, 1.00f},  18.f, pyr,  stoneMat);
        addVis({ 0.72f, 0.48f,  0.52f}, {0.65f, 0.50f, 0.60f}, -35.f, cube, stoneMat);
        addVis({-0.65f, 0.55f, -0.45f}, {0.70f, 0.58f, 0.65f},  42.f, pyr,  stoneMat);
    } else if (type == ResourceType::Gold) {
        const auto darkRock = makeSolidMaterial({0.34f, 0.32f, 0.30f}, 0.74f, 0.12f);
        const auto goldOre  = makeSolidMaterial({0.98f, 0.78f, 0.20f}, 0.24f, 0.82f, {0.22f, 0.15f, 0.02f});
        addVis({ 0.00f, 0.78f,  0.00f}, {1.05f, 0.80f, 1.00f},  12.f, pyr, darkRock);
        addVis({ 0.58f, 0.62f,  0.48f}, {0.55f, 0.65f, 0.55f},  35.f, pyr, goldOre);
        addVis({-0.55f, 0.55f, -0.40f}, {0.50f, 0.55f, 0.50f}, -28.f, pyr, goldOre);
    } else { // Food (Berry Grove)
        const auto bushMat  = makeSolidMaterial({0.18f, 0.52f, 0.22f}, 0.72f, 0.02f);
        const auto berryMat = makeSolidMaterial({0.88f, 0.16f, 0.26f}, 0.36f, 0.08f, {0.14f, 0.02f, 0.04f});
        addVis({ 0.00f, 0.55f,  0.00f}, {0.95f, 0.60f, 0.95f}, 0.f, sph, bushMat);
        addVis({ 0.65f, 0.42f,  0.45f}, {0.62f, 0.45f, 0.62f}, 0.f, sph, bushMat);
        addVis({-0.58f, 0.42f, -0.35f}, {0.60f, 0.42f, 0.60f}, 0.f, sph, bushMat);
        addVis({ 0.15f, 0.92f,  0.25f}, {0.18f, 0.18f, 0.18f}, 0.f, sph, berryMat);
        addVis({-0.25f, 0.85f, -0.15f}, {0.16f, 0.16f, 0.16f}, 0.f, sph, berryMat);
    }

    nodeEnt.set<ResourceNode>(std::move(rn));
    return nodeEnt;
}

// Computes a NavMesh-walkable approach point right outside a node/building's NavObstacle rim.
inline glm::vec3 computeApproachPoint(const glm::vec3& fromPos, const glm::vec3& targetPos, float rimDist) {
    glm::vec2 delta(fromPos.x - targetPos.x, fromPos.z - targetPos.z);
    const float len = glm::length(delta);
    const glm::vec2 dir = (len > 0.05f) ? (delta / len) : glm::vec2(0.0f, 1.0f);
    return glm::vec3(targetPos.x + dir.x * rimDist, kFloorTopY, targetPos.z + dir.y * rimDist);
}

inline void assignWorkerGather(flecs::entity worker, flecs::entity nodeEnt) {
    if (!worker.is_alive() || !nodeEnt.is_alive()) return;
    const auto* rn = nodeEnt.try_get<ResourceNode>();
    if (!rn || rn->remaining <= 0) return;

    auto* wc = worker.try_get_mut<WorkerComponent>();
    if (!wc) return;
    wc->job              = WorkerJob::Gather;
    wc->targetNode       = nodeEnt;
    wc->lastResourceType = rn->type;
    wc->targetBuilding   = {};
    wc->actionTimer      = 0.0f;

    if (auto* bb = worker.try_get_mut<Lu::Component::AIBlackboard>()) {
        bb->setInt(Lu::Core::internAIKey("workerJob"), static_cast<int>(WorkerJob::Gather));
        bb->setBool(Lu::Core::internAIKey("needDropoff"), false);
        bb->setBool(Lu::Core::internAIKey("inWorkRange"), false);
    }
    if (auto* anim = worker.try_get_mut<Lu::Component::AnimationStateMachine>()) {
        if (const auto* drv = worker.try_get<UnitAnimDriver>()) {
            anim->crossFade(drv->locomotionState, 0.15f);
        }
    }
    const glm::vec3 curPos = worker.try_get<Lu::Component::Transform>() ? worker.try_get<Lu::Component::Transform>()->position : glm::vec3(0.f);
    const glm::vec3 standPt = computeApproachPoint(curPos, rn->basePosition, rn->gatherRadius);
    worker.set<Lu::Component::NavTarget>(
        Lu::Component::NavTarget::toPoint(standPt, 0.0f, 0.45f));
}

inline void assignWorkerBuild(flecs::entity worker, flecs::entity buildingEnt) {
    if (!worker.is_alive() || !buildingEnt.is_alive()) return;
    const auto* pb = buildingEnt.try_get<PlacedBuilding>();
    if (!pb) return;

    auto* wc = worker.try_get_mut<WorkerComponent>();
    if (!wc) return;
    wc->job            = WorkerJob::Construct;
    wc->targetBuilding = buildingEnt;
    wc->targetNode     = {};
    wc->actionTimer    = 0.0f;

    if (auto* bb = worker.try_get_mut<Lu::Component::AIBlackboard>()) {
        bb->setInt(Lu::Core::internAIKey("workerJob"), static_cast<int>(WorkerJob::Construct));
        bb->setBool(Lu::Core::internAIKey("needDropoff"), false);
        bb->setBool(Lu::Core::internAIKey("inWorkRange"), false);
    }
    if (auto* anim = worker.try_get_mut<Lu::Component::AnimationStateMachine>()) {
        if (const auto* drv = worker.try_get<UnitAnimDriver>()) {
            anim->crossFade(drv->locomotionState, 0.15f);
        }
    }
    const glm::vec3 curPos = worker.try_get<Lu::Component::Transform>() ? worker.try_get<Lu::Component::Transform>()->position : glm::vec3(0.f);
    const float rim = std::max(pb->boxHalfExtents.x, pb->boxHalfExtents.z) + 0.95f;
    const glm::vec3 standPt = computeApproachPoint(curPos, pb->basePosition, rim);
    worker.set<Lu::Component::NavTarget>(
        Lu::Component::NavTarget::toPoint(standPt, 0.0f, 0.50f));
}

inline void cancelWorkerJob(flecs::entity worker) {
    if (!worker.is_alive()) return;
    if (auto* wc = worker.try_get_mut<WorkerComponent>()) {
        wc->job            = WorkerJob::None;
        wc->targetNode     = {};
        wc->targetBuilding = {};
        wc->actionTimer    = 0.0f;
    }
    if (auto* bb = worker.try_get_mut<Lu::Component::AIBlackboard>()) {
        bb->setInt(Lu::Core::internAIKey("workerJob"), static_cast<int>(WorkerJob::None));
        bb->setBool(Lu::Core::internAIKey("needDropoff"), false);
    }
    if (auto* anim = worker.try_get_mut<Lu::Component::AnimationStateMachine>()) {
        if (const auto* drv = worker.try_get<UnitAnimDriver>()) {
            anim->crossFade(drv->locomotionState, 0.15f);
        }
    }
}

struct StrategyEconomyModule {
    explicit StrategyEconomyModule(flecs::world& world) {
        world.component<ResourceNode>();
        world.component<ProductionQueue>();
        world.component<WorkerComponent>();
        world.component<WorkerState::Idle>();
        world.component<WorkerState::MoveToNode>();
        world.component<WorkerState::Gather>();
        world.component<WorkerState::ReturnToDropoff>();
        world.component<WorkerState::MoveToBuild>();
        world.component<WorkerState::Construct>();
        world.component<EconomyManagerState>().add(flecs::Singleton);

        // ---------------------------------------------------------------------
        // 1. Build Shared "Strategy::WorkerAI" HFSM Graph via Lu::AIGraphBuilder
        // ---------------------------------------------------------------------
        const auto kJob         = Lu::Core::internAIKey("workerJob");
        const auto kNeedDropoff = Lu::Core::internAIKey("needDropoff");
        const auto kInRange     = Lu::Core::internAIKey("inWorkRange");

        Lu::AIGraphBuilder("Strategy::WorkerAI")
            .state<WorkerState::Idle>("Idle")
                .onEnter([](flecs::entity e, Lu::Component::AIBlackboard&) {
                    if (auto* anim = e.try_get_mut<Lu::Component::AnimationStateMachine>()) {
                        if (const auto* drv = e.try_get<UnitAnimDriver>()) {
                            anim->crossFade(drv->locomotionState, 0.15f);
                        }
                    }
                })

            .state<WorkerState::MoveToNode>("MoveToNode")
                .onEnter([kInRange](flecs::entity e, Lu::Component::AIBlackboard& bb) {
                    bb.setBool(kInRange, false);
                    if (auto* anim = e.try_get_mut<Lu::Component::AnimationStateMachine>()) {
                        if (const auto* drv = e.try_get<UnitAnimDriver>()) {
                            anim->crossFade(drv->locomotionState, 0.15f);
                        }
                    }
                    const auto* tr = e.try_get<Lu::Component::Transform>();
                    if (const auto* wc = e.try_get<WorkerComponent>(); wc && tr && wc->targetNode.is_alive()) {
                        if (const auto* rn = wc->targetNode.try_get<ResourceNode>()) {
                            const glm::vec3 standPt = computeApproachPoint(tr->position, rn->basePosition, rn->gatherRadius);
                            e.set<Lu::Component::NavTarget>(
                                Lu::Component::NavTarget::toPoint(standPt, 0.0f, 0.45f));
                        }
                    }
                })
                .onUpdate([kInRange](flecs::entity e, Lu::Component::AIBlackboard& bb, float) {
                    auto* wc = e.try_get_mut<WorkerComponent>();
                    const auto* tr = e.try_get<Lu::Component::Transform>();
                    if (!wc || !tr) return;
                    if (!wc->targetNode.is_alive()) {
                        // Auto-seek nearest matching resource node
                        wc->targetNode = findNearestResourceNode(e.world(), wc->lastResourceType, tr->position);
                        if (!wc->targetNode.is_alive()) {
                            cancelWorkerJob(e);
                            return;
                        }
                        if (const auto* rn = wc->targetNode.try_get<ResourceNode>()) {
                            const glm::vec3 standPt = computeApproachPoint(tr->position, rn->basePosition, rn->gatherRadius);
                            e.set<Lu::Component::NavTarget>(
                                Lu::Component::NavTarget::toPoint(standPt, 0.0f, 0.45f));
                        }
                    }
                    if (const auto* rn = wc->targetNode.try_get<ResourceNode>()) {
                        const float d = glm::length(glm::vec2(rn->basePosition.x - tr->position.x,
                                                              rn->basePosition.z - tr->position.z));
                        // Strict physical distance check (never trust stale NavArrived!)
                        if (d <= rn->gatherRadius + 0.65f) {
                            bb.setBool(kInRange, true);
                        }
                    }
                })

            .state<WorkerState::Gather>("Gather")
                .onEnter([](flecs::entity e, Lu::Component::AIBlackboard&) {
                    if (e.has<Lu::Component::NavTarget>()) e.remove<Lu::Component::NavTarget>();
                    if (auto* cap = e.try_get_mut<Lu::Component::CharacterCapsule>()) cap->stop();
                    if (auto* anim = e.try_get_mut<Lu::Component::AnimationStateMachine>()) {
                        if (const auto* drv = e.try_get<UnitAnimDriver>()) {
                            anim->crossFade(drv->interactState, 0.15f);
                        }
                    }
                })
                .onUpdate([kNeedDropoff, kInRange](flecs::entity e, Lu::Component::AIBlackboard& bb, float dt) {
                    flecs::world w = e.world();
                    const auto* gs = w.try_get<StrategyGameState>();
                    const float effDt = gs ? gs->effectiveDt(dt) : dt;
                    if (effDt <= 0.0f) return;

                    auto* wc = e.try_get_mut<WorkerComponent>();
                    const auto* tr = e.try_get<Lu::Component::Transform>();
                    if (!wc || !tr) return;

                    if (!wc->targetNode.is_alive()) {
                        bb.setBool(kInRange, false);
                        if (wc->carryAmount > 0) bb.setBool(kNeedDropoff, true);
                        return;
                    }

                    auto* rn = wc->targetNode.try_get_mut<ResourceNode>();
                    if (!rn || rn->remaining <= 0) {
                        bb.setBool(kInRange, false);
                        if (wc->carryAmount > 0) bb.setBool(kNeedDropoff, true);
                        return;
                    }

                    // Face resource node while harvesting
                    if (auto* cap = e.try_get_mut<Lu::Component::CharacterCapsule>()) {
                        const glm::vec3 toNode = rn->basePosition - tr->position;
                        if (glm::length(glm::vec2(toNode.x, toNode.z)) > 0.1f) {
                            cap->yaw = std::atan2(toNode.x, toNode.z);
                        }
                    }

                    wc->actionTimer += effDt;
                    if (wc->actionTimer >= 1.1f) {
                        wc->actionTimer = 0.0f;
                        const int32_t space = std::max(0, wc->carryCapacity - wc->carryAmount);
                        const int32_t take  = std::min({10, space, rn->remaining});
                        rn->remaining   -= take;
                        wc->carryAmount += take;
                        wc->carryType    = rn->type;

                        // Shrink visual cluster proportionally as node depletes
                        const float ratio = std::max(0.35f, static_cast<float>(rn->remaining) / std::max(1, rn->maxAmount));
                        for (size_t i = 0; i < rn->visualRoots.size() && i < rn->visualBaseScales.size(); ++i) {
                            if (rn->visualRoots[i].is_alive()) {
                                if (auto* vt = rn->visualRoots[i].try_get_mut<Lu::Component::Transform>()) {
                                    vt->scale = rn->visualBaseScales[i] * ratio;
                                }
                            }
                        }

                        if (rn->remaining <= 0) {
                            const glm::vec3 depPos = rn->basePosition;
                            const std::string depName = std::string(resourceTypeName(rn->type)) + " Depleted";
                            flecs::entity deadNode = wc->targetNode;
                            wc->targetNode = {};
                            destroyResourceNode(deadNode);
                            if (auto* gsMut = w.try_get_mut<StrategyGameState>()) {
                                gsMut->pushAlert(depName, "Villager seeking next node", depPos, true, 2u);
                            }
                            bb.setBool(kInRange, false);
                            bb.setBool(kNeedDropoff, wc->carryAmount > 0);
                            return;
                        }

                        if (wc->carryAmount >= wc->carryCapacity) {
                            bb.setBool(kInRange, false);
                            bb.setBool(kNeedDropoff, true);
                        }
                    }
                })

            .state<WorkerState::ReturnToDropoff>("ReturnToDropoff")
                .onEnter([](flecs::entity e, Lu::Component::AIBlackboard&) {
                    if (auto* anim = e.try_get_mut<Lu::Component::AnimationStateMachine>()) {
                        if (const auto* drv = e.try_get<UnitAnimDriver>()) {
                            anim->crossFade(drv->locomotionState, 0.15f);
                        }
                    }
                    auto* wc = e.try_get_mut<WorkerComponent>();
                    const auto* su = e.try_get<StrategyUnit>();
                    const auto* tr = e.try_get<Lu::Component::Transform>();
                    if (!wc || !su || !tr) return;

                    wc->dropoffBuilding = findNearestDropoff(e.world(), su->faction, wc->carryType, tr->position);
                    if (wc->dropoffBuilding.is_alive()) {
                        if (const auto* pb = wc->dropoffBuilding.try_get<PlacedBuilding>()) {
                            const float rim = std::max(pb->boxHalfExtents.x, pb->boxHalfExtents.z) + 0.95f;
                            const glm::vec3 standPt = computeApproachPoint(tr->position, pb->basePosition, rim);
                            e.set<Lu::Component::NavTarget>(
                                Lu::Component::NavTarget::toPoint(standPt, 0.0f, 0.50f));
                        }
                    }
                })
                .onUpdate([kNeedDropoff](flecs::entity e, Lu::Component::AIBlackboard& bb, float) {
                    flecs::world w = e.world();
                    auto* wc = e.try_get_mut<WorkerComponent>();
                    const auto* su = e.try_get<StrategyUnit>();
                    const auto* tr = e.try_get<Lu::Component::Transform>();
                    if (!wc || !su || !tr) return;

                    if (!wc->dropoffBuilding.is_alive()) {
                        wc->dropoffBuilding = findNearestDropoff(w, su->faction, wc->carryType, tr->position);
                        if (!wc->dropoffBuilding.is_alive()) {
                            cancelWorkerJob(e);
                            return;
                        }
                    }
                    if (const auto* pb = wc->dropoffBuilding.try_get<PlacedBuilding>()) {
                        const float dropDist = std::max(pb->boxHalfExtents.x, pb->boxHalfExtents.z) + 1.65f;
                        const float d = glm::length(glm::vec2(pb->basePosition.x - tr->position.x,
                                                              pb->basePosition.z - tr->position.z));
                        if (d <= dropDist) {
                            int32_t amt = wc->carryAmount;
                            if (pb->type == BuildingType::LumberCamp && wc->carryType == ResourceType::Wood) {
                                amt = static_cast<int32_t>(std::round(amt * 1.15f)); // +15% Lumber Camp bonus
                            }
                            if (su->faction == Faction::Player && wc->carryType == ResourceType::Wood) {
                                if (const auto* gs = w.try_get<StrategyGameState>()) {
                                    amt = static_cast<int32_t>(std::round(amt * gs->playerMods.woodGatherMult));
                                }
                            }
                            if (auto* eco = w.try_get_mut<EconomyManagerState>()) {
                                eco->get(su->faction).deposit(wc->carryType, amt);
                            }
                            wc->carryAmount = 0;
                            bb.setBool(kNeedDropoff, false);
                        }
                    }
                })

            .state<WorkerState::MoveToBuild>("MoveToBuild")
                .onEnter([kInRange](flecs::entity e, Lu::Component::AIBlackboard& bb) {
                    bb.setBool(kInRange, false);
                    if (auto* anim = e.try_get_mut<Lu::Component::AnimationStateMachine>()) {
                        if (const auto* drv = e.try_get<UnitAnimDriver>()) {
                            anim->crossFade(drv->locomotionState, 0.15f);
                        }
                    }
                    const auto* tr = e.try_get<Lu::Component::Transform>();
                    if (const auto* wc = e.try_get<WorkerComponent>(); wc && tr && wc->targetBuilding.is_alive()) {
                        if (const auto* pb = wc->targetBuilding.try_get<PlacedBuilding>()) {
                            const float rim = std::max(pb->boxHalfExtents.x, pb->boxHalfExtents.z) + 0.95f;
                            const glm::vec3 standPt = computeApproachPoint(tr->position, pb->basePosition, rim);
                            e.set<Lu::Component::NavTarget>(
                                Lu::Component::NavTarget::toPoint(standPt, 0.0f, 0.50f));
                        }
                    }
                })
                .onUpdate([kInRange](flecs::entity e, Lu::Component::AIBlackboard& bb, float) {
                    const auto* wc = e.try_get<WorkerComponent>();
                    const auto* tr = e.try_get<Lu::Component::Transform>();
                    if (!wc || !tr || !wc->targetBuilding.is_alive()) {
                        cancelWorkerJob(e);
                        return;
                    }
                    if (const auto* pb = wc->targetBuilding.try_get<PlacedBuilding>()) {
                        if (!pb->underConstruction && pb->hp >= pb->maxHp - 0.5f) {
                            cancelWorkerJob(e);
                            return;
                        }
                        const float r = std::max(pb->boxHalfExtents.x, pb->boxHalfExtents.z) + 1.65f;
                        const float d = glm::length(glm::vec2(pb->basePosition.x - tr->position.x,
                                                              pb->basePosition.z - tr->position.z));
                        if (d <= r) {
                            bb.setBool(kInRange, true);
                        }
                    }
                })

            .state<WorkerState::Construct>("Construct")
                .onEnter([](flecs::entity e, Lu::Component::AIBlackboard&) {
                    if (e.has<Lu::Component::NavTarget>()) e.remove<Lu::Component::NavTarget>();
                    if (auto* cap = e.try_get_mut<Lu::Component::CharacterCapsule>()) cap->stop();
                    if (auto* anim = e.try_get_mut<Lu::Component::AnimationStateMachine>()) {
                        if (const auto* drv = e.try_get<UnitAnimDriver>()) {
                            anim->crossFade(drv->interactState, 0.15f);
                        }
                    }
                })
                .onUpdate([](flecs::entity e, Lu::Component::AIBlackboard&, float dt) {
                    flecs::world w = e.world();
                    const auto* gs = w.try_get<StrategyGameState>();
                    const float effDt = gs ? gs->effectiveDt(dt) : dt;
                    if (effDt <= 0.0f) return;

                    const auto* wc = e.try_get<WorkerComponent>();
                    const auto* tr = e.try_get<Lu::Component::Transform>();
                    if (!wc || !tr || !wc->targetBuilding.is_alive()) {
                        cancelWorkerJob(e);
                        return;
                    }
                    auto* pb = wc->targetBuilding.try_get_mut<PlacedBuilding>();
                    if (!pb) {
                        cancelWorkerJob(e);
                        return;
                    }

                    // Face building while hammering
                    if (auto* cap = e.try_get_mut<Lu::Component::CharacterCapsule>()) {
                        const glm::vec3 toB = pb->basePosition - tr->position;
                        if (glm::length(glm::vec2(toB.x, toB.z)) > 0.1f) {
                            cap->yaw = std::atan2(toB.x, toB.z);
                        }
                    }

                    if (pb->underConstruction) {
                        const float dur = std::max(0.5f, pb->buildSeconds);
                        pb->buildProgress = std::min(1.0f, pb->buildProgress + effDt / dur);
                        pb->hp = pb->maxHp * (0.25f + 0.75f * pb->buildProgress);
                    } else if (pb->hp < pb->maxHp) {
                        pb->hp = std::min(pb->maxHp, pb->hp + 25.0f * effDt);
                    } else {
                        cancelWorkerJob(e);
                    }
                })

            // Transitions
            .transition("Idle", "MoveToNode")
                .when([kJob, kNeedDropoff](flecs::entity, const Lu::Component::AIBlackboard& bb) {
                    return bb.getInt(kJob, 0) == static_cast<int>(WorkerJob::Gather) && !bb.getBool(kNeedDropoff, false);
                })
                .utility([](flecs::entity, const Lu::Component::AIBlackboard&) { return 0.9f; })
            .transition("Idle", "MoveToBuild")
                .when([kJob](flecs::entity, const Lu::Component::AIBlackboard& bb) {
                    return bb.getInt(kJob, 0) == static_cast<int>(WorkerJob::Construct);
                })
                .utility([](flecs::entity, const Lu::Component::AIBlackboard&) { return 0.95f; })
            .transition("MoveToNode", "Gather")
                .when([kInRange](flecs::entity, const Lu::Component::AIBlackboard& bb) {
                    return bb.getBool(kInRange, false);
                })
                .utility([](flecs::entity, const Lu::Component::AIBlackboard&) { return 0.9f; })
            .transition("Gather", "ReturnToDropoff")
                .when([kNeedDropoff](flecs::entity, const Lu::Component::AIBlackboard& bb) {
                    return bb.getBool(kNeedDropoff, false);
                })
                .utility([](flecs::entity, const Lu::Component::AIBlackboard&) { return 0.95f; })
            .transition("ReturnToDropoff", "MoveToNode")
                .when([kJob, kNeedDropoff](flecs::entity, const Lu::Component::AIBlackboard& bb) {
                    return bb.getInt(kJob, 0) == static_cast<int>(WorkerJob::Gather) && !bb.getBool(kNeedDropoff, false);
                })
                .utility([](flecs::entity, const Lu::Component::AIBlackboard&) { return 0.9f; })
            .transition("MoveToBuild", "Construct")
                .when([kInRange](flecs::entity, const Lu::Component::AIBlackboard& bb) {
                    return bb.getBool(kInRange, false);
                })
                .utility([](flecs::entity, const Lu::Component::AIBlackboard&) { return 0.95f; })
            .transitionAny("Idle")
                .when([kJob](flecs::entity, const Lu::Component::AIBlackboard& bb) {
                    return bb.getInt(kJob, 0) == static_cast<int>(WorkerJob::None);
                })
                .utility([](flecs::entity, const Lu::Component::AIBlackboard&) { return 1.0f; })
            .start("Idle")
            .build();

        // ---------------------------------------------------------------------
        // 2. Initialize Faction Economies & Spawn World Resource Nodes
        // ---------------------------------------------------------------------
        EconomyManagerState ecoInit{};
        // Timber Groves (SW Player + NE Enemy + Central Flanks)
        const glm::vec3 woodPositions[] = {
            {-54.f, 0.f,  30.f}, {-58.f, 0.f,  34.f}, {-52.f, 0.f,  26.f},
            {-28.f, 0.f,  54.f}, {-32.f, 0.f,  58.f},
            { 54.f, 0.f, -30.f}, { 58.f, 0.f, -34.f}, { 52.f, 0.f, -26.f},
            { 28.f, 0.f, -54.f}, { 32.f, 0.f, -58.f}
        };
        for (const auto& p : woodPositions) spawnResourceNode(world, ecoInit, ResourceType::Wood, p, 320);

        // Stone Outcrops
        const glm::vec3 stonePositions[] = {
            {-34.f, 0.f,  30.f}, {-30.f, 0.f,  33.f},
            { 34.f, 0.f, -30.f}, { 30.f, 0.f, -33.f},
            {-18.f, 0.f,  18.f}, { 18.f, 0.f, -18.f}
        };
        for (const auto& p : stonePositions) spawnResourceNode(world, ecoInit, ResourceType::Stone, p, 350);

        // Gold Veins (Near bases + rich contested valley veins)
        const glm::vec3 goldPositions[] = {
            {-56.f, 0.f,  52.f}, {-52.f, 0.f,  56.f},
            { 56.f, 0.f, -52.f}, { 52.f, 0.f, -56.f},
            { -6.f, 0.f,  -8.f}, {  6.f, 0.f,   8.f}
        };
        for (const auto& p : goldPositions) spawnResourceNode(world, ecoInit, ResourceType::Gold, p, 450);

        // Berry Groves (Food)
        const glm::vec3 foodPositions[] = {
            {-38.f, 0.f,  54.f}, {-42.f, 0.f,  57.f},
            { 38.f, 0.f, -54.f}, { 42.f, 0.f, -57.f}
        };
        for (const auto& p : foodPositions) spawnResourceNode(world, ecoInit, ResourceType::Food, p, 300);

        world.set<EconomyManagerState>(std::move(ecoInit));

        // ---------------------------------------------------------------------
        // 3. Attach WorkerComponent + AIBrain("Strategy::WorkerAI") to Villagers
        //    (both starter Villagers and any newly trained Villagers!)
        // ---------------------------------------------------------------------
        auto attachWorkerBrain = [](flecs::entity e, const StrategyUnit& su) {
            if (su.archetype != UnitArchetype::Villager) return;
            if (e.has<WorkerComponent>()) return;
            e.set<WorkerComponent>({})
             .set<Lu::Component::AIBlackboard>({})
             .set<Lu::Component::AIBrain>(
                 Lu::Component::AIBrain::create("Strategy::WorkerAI", 0.12f,
                     static_cast<float>(su.unitId % 11u) * 0.012f));
        };

        world.each<const StrategyUnit>(attachWorkerBrain);
        world.observer<const StrategyUnit>("AttachWorkerBrainOnSpawn")
            .event(flecs::OnSet)
            .each(attachWorkerBrain);

        // Pre-attach ProductionQueue to all TownHalls & Barracks so queues are always ready
        auto attachProductionQueue = [](flecs::entity e, const PlacedBuilding& pb) {
            if (pb.type != BuildingType::TownHall && pb.type != BuildingType::Barracks) return;
            if (e.has<ProductionQueue>()) return;
            ProductionQueue pq{};
            pq.rallyPoint    = pb.basePosition + pb.rotation * glm::vec3(0.0f, 0.0f, pb.boxHalfExtents.z + 3.2f);
            pq.hasRallyPoint = true;
            e.set<ProductionQueue>(std::move(pq));
        };
        world.each<const PlacedBuilding>(attachProductionQueue);
        world.observer<const PlacedBuilding>("AttachProductionQueueOnSpawn")
            .event(flecs::OnSet)
            .each(attachProductionQueue);

        // ---------------------------------------------------------------------
        // 4. Hook BuildingManagerState Affordability + Auto-Dispatch Idle Villager
        // ---------------------------------------------------------------------
        if (auto* bm = world.try_get_mut<BuildingManagerState>()) {
            bm->canAffordBuilding = [](flecs::world& w, Faction f, int32_t wood, int32_t stone, int32_t gold) -> bool {
                const auto* eco = w.try_get<EconomyManagerState>();
                return !eco || eco->get(f).canAfford(wood, stone, gold);
            };
            bm->onBuildingPlaced = [](flecs::world& w, Faction f, int32_t wood, int32_t stone, int32_t gold, flecs::entity siteEnt) {
                if (auto* eco = w.try_get_mut<EconomyManagerState>()) {
                    eco->get(f).spend(wood, stone, gold);
                }
                // Switch placed site to Villager-driven construction!
                if (auto* pb = siteEnt.try_get_mut<PlacedBuilding>()) {
                    pb->autoBuildPreview = false;
                }
                // Auto-dispatch the nearest idle friendly Villager to construct the new site
                const auto* pb = siteEnt.try_get<PlacedBuilding>();
                if (!pb) return;
                flecs::entity bestVillager{};
                float bestDistSq = 1e12f;
                w.each([&](flecs::entity v, const StrategyUnit& su, const WorkerComponent& wc, const Lu::Component::Transform& tr) {
                        if (su.faction != f || su.archetype != UnitArchetype::Villager) return;
                        if (wc.job != WorkerJob::None) return;
                        const glm::vec2 d(pb->basePosition.x - tr.position.x, pb->basePosition.z - tr.position.z);
                        const float dSq = glm::dot(d, d);
                        if (dSq < bestDistSq) {
                            bestDistSq   = dSq;
                            bestVillager = v;
                        }
                    });
                if (bestVillager.is_alive()) {
                    assignWorkerBuild(bestVillager, siteEnt);
                }
            };
        }

        // ---------------------------------------------------------------------
        // 5. System 1 (OnUpdate): Player Right-Click Context Orders for Villagers
        //                         (Gather Resource / Construct Building) & Rally Points
        // ---------------------------------------------------------------------
        world.system<const StrategyGameState, const CursorWorldState, const Lu::Component::InputState>("StrategyEconomyOrders")
            .kind(flecs::OnUpdate)
            .each([](flecs::iter& it, size_t, const StrategyGameState& gs,
                     const CursorWorldState& cw, const Lu::Component::InputState& input) {
                if (cw.pointerBlockedByUI || gs.buildModeActive || !cw.valid) return;
                if (!input.wasMouseButtonPressedThisFrame(Lu::MouseButton::mouseRight)) return;

                flecs::world w = it.world();
                const auto* sel = w.try_get<SquadSelectionState>();
                const auto* bm  = w.try_get<BuildingManagerState>();

                // Case A: Friendly TownHall or Barracks selected -> set Rally Point!
                if (bm && bm->selectedBuilding.is_alive() && (!sel || sel->selectedUnits.empty())) {
                    const auto* pb = bm->selectedBuilding.try_get<PlacedBuilding>();
                    if (pb && pb->faction == Faction::Player && !pb->underConstruction &&
                        (pb->type == BuildingType::TownHall || pb->type == BuildingType::Barracks)) {
                        if (!bm->selectedBuilding.has<ProductionQueue>()) {
                            bm->selectedBuilding.set<ProductionQueue>({});
                        }
                        if (auto* pq = bm->selectedBuilding.try_get_mut<ProductionQueue>()) {
                            pq->rallyPoint    = glm::vec3(cw.worldPoint.x, kFloorTopY, cw.worldPoint.z);
                            pq->hasRallyPoint = true;
                        }
                    }
                    return;
                }

                if (!sel || sel->selectedUnits.empty()) return;

                // Case B: Right-clicked a ResourceNode -> assign selected Villagers to gather!
                if (cw.hitEntity.is_alive() && cw.hitEntity.has<ResourceNode>()) {
                    for (auto u : sel->selectedUnits) {
                        if (!u.is_alive()) continue;
                        if (const auto* su = u.try_get<StrategyUnit>(); su && su->archetype == UnitArchetype::Villager) {
                            assignWorkerGather(u, cw.hitEntity);
                        }
                    }
                    return;
                }

                // Case C: Right-clicked a friendly ConstructionSite or damaged building -> build/repair!
                if (cw.hitEntity.is_alive() && cw.hitEntity.has<PlacedBuilding>()) {
                    const auto* pb = cw.hitEntity.try_get<PlacedBuilding>();
                    if (pb && pb->faction == Faction::Player && (pb->underConstruction || pb->hp < pb->maxHp)) {
                        for (auto u : sel->selectedUnits) {
                            if (!u.is_alive()) continue;
                            if (const auto* su = u.try_get<StrategyUnit>(); su && su->archetype == UnitArchetype::Villager) {
                                assignWorkerBuild(u, cw.hitEntity);
                            }
                        }
                        return;
                    }
                }

                // Case D: Right-clicked open ground -> cancel active worker jobs on selected Villagers
                for (auto u : sel->selectedUnits) {
                    if (!u.is_alive()) continue;
                    if (const auto* su = u.try_get<StrategyUnit>(); su && su->archetype == UnitArchetype::Villager) {
                        cancelWorkerJob(u);
                    }
                }
            });

        // ---------------------------------------------------------------------
        // 6. System 2 (OnUpdate): Population Sync, Passive Yields & Production Queues
        // ---------------------------------------------------------------------
        world.system<EconomyManagerState, const StrategyGameState>("StrategyEconomyTick")
            .kind(flecs::OnUpdate)
            .each([](flecs::iter& it, size_t, EconomyManagerState& eco, const StrategyGameState& gs) {
                flecs::world w = it.world();
                const float dt = gs.effectiveDt(it.delta_time());

                // Recompute live popUsed & popCap for Player & Enemy
                for (uint8_t f = 1; f <= 2; ++f) {
                    eco.factions[f].popUsed = 0;
                    eco.factions[f].popCap  = 6; // Base camp cap
                }
                w.each<const StrategyUnit>([&](flecs::entity, const StrategyUnit& su) {
                    const size_t fi = static_cast<size_t>(su.faction);
                    if (fi >= 1 && fi <= 2) eco.factions[fi].popUsed++;
                });
                const auto* bm = w.try_get<BuildingManagerState>();
                int32_t cottages[3] = {0, 0, 0};
                int32_t townHalls[3] = {0, 0, 0};
                w.each<const PlacedBuilding>([&](flecs::entity, const PlacedBuilding& pb) {
                    const size_t fi = static_cast<size_t>(pb.faction);
                    if (fi < 1 || fi > 2 || pb.underConstruction) return;
                    if (bm && pb.blueprintIndex < bm->blueprints.size()) {
                        eco.factions[fi].popCap += bm->blueprints[pb.blueprintIndex].popBonus;
                    }
                    if (pb.type == BuildingType::Cottage)  cottages[fi]++;
                    if (pb.type == BuildingType::TownHall) townHalls[fi]++;
                });

                if (dt <= 0.0f) return;

                // Passive income: Cottages yield Gold, Town Halls yield Science (scaled by Tech/Policy modifiers)
                for (uint8_t f = 1; f <= 2; ++f) {
                    const float sciMult  = (f == static_cast<uint8_t>(Faction::Player)) ? gs.playerMods.scienceMult : 1.0f;
                    const float goldMult = (f == static_cast<uint8_t>(Faction::Player)) ? gs.playerMods.goldTaxMult : 1.0f;
                    eco.factions[f].science += static_cast<float>(townHalls[f]) * 2.2f * sciMult * dt;
                    eco.factions[f].passiveTimer += dt;
                    if (eco.factions[f].passiveTimer >= 5.0f) {
                        eco.factions[f].passiveTimer -= 5.0f;
                        const int32_t tax = static_cast<int32_t>(std::round((cottages[f] * 4 + townHalls[f] * 5) * goldMult));
                        eco.factions[f].gold += tax;
                    }
                }

                // Tick ProductionQueues on completed buildings (collect spawns first to avoid deferred mutation during iteration)
                auto* sel = w.try_get_mut<SquadSelectionState>();
                if (!sel) return;

                struct PendingUnitSpawn {
                    Faction       faction;
                    UnitArchetype archetype;
                    glm::vec3     spawnPos;
                    float         yaw;
                    glm::vec3     rallyPoint;
                    bool          hasRally;
                };
                std::vector<PendingUnitSpawn> pendingSpawns;

                w.each([&](flecs::entity, const PlacedBuilding& pb, ProductionQueue& pq) {
                    if (pb.underConstruction || pq.queue.empty()) return;
                    auto& fe = eco.get(pb.faction);
                    if (fe.popUsed >= fe.popCap) return; // Waiting for housing

                    auto& front = pq.queue.front();
                    front.remainingSeconds -= dt;
                    if (front.remainingSeconds <= 0.0f) {
                        const UnitArchetype spawnType = front.archetype;
                        pq.queue.erase(pq.queue.begin());

                        const glm::vec3 spawnPos = pb.basePosition +
                            pb.rotation * glm::vec3(0.0f, 0.0f, pb.boxHalfExtents.z + 2.0f);
                        pendingSpawns.push_back({
                            pb.faction, spawnType, spawnPos, pb.yaw,
                            pq.rallyPoint, pq.hasRallyPoint
                        });
                        fe.popUsed++;
                        fe.unitsTrained++;
                    }
                });

                for (const auto& sp : pendingSpawns) {
                    flecs::entity newUnit = spawnStrategyUnit(w, *sel, sp.faction, sp.archetype, sp.spawnPos, sp.yaw);
                    if (newUnit.is_alive() && sp.hasRally) {
                        newUnit.set<Lu::Component::NavTarget>(
                            Lu::Component::NavTarget::toPoint(sp.rallyPoint, 0.0f, 0.8f));
                    }
                    if (sp.faction == Faction::Player) {
                        if (auto* gsMut = w.try_get_mut<StrategyGameState>()) {
                            gsMut->pushAlert(std::string(archetypeName(sp.archetype)) + " Ready",
                                             "Click to focus unit", sp.spawnPos, true, 0u);
                        }
                    }
                }
            });
    }
};

} // namespace Strategy
