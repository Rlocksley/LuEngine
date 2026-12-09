#pragma once

#include "StrategyCore.hpp"
#include "StrategyCamera.hpp"

#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/CollideShape.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace Strategy {

enum class BuildingType : uint8_t {
    TownHall   = 0,
    Cottage    = 1,
    LumberCamp = 2,
    Quarry     = 3,
    Barracks   = 4,
    Watchtower = 5,
    Road       = 6,
    Count      = 7
};

inline const char* buildingTypeName(BuildingType t) {
    switch (t) {
        case BuildingType::TownHall:   return "Town Hall";
        case BuildingType::Cottage:    return "Cottage";
        case BuildingType::LumberCamp: return "Lumber Camp";
        case BuildingType::Quarry:     return "Quarry";
        case BuildingType::Barracks:   return "Barracks";
        case BuildingType::Watchtower: return "Watchtower";
        case BuildingType::Road:       return "Road";
        default:                       return "Building";
    }
}

struct BuildingPartSpec {
    flecs::entity            meshEntity{};
    Lu::Component::ShapeKind physicsShape{Lu::Component::ShapeKind::Box};
    glm::vec3                localOffset{0.0f};
    glm::quat                localRotation{1.0f, 0.0f, 0.0f, 0.0f};
    glm::vec3                scale{1.0f};
    glm::vec3                baseColor{1.0f};
    bool                     useFactionTint{false};
    float                    roughness{0.55f};
    float                    metallic{0.08f};
};

struct BuildingBlueprint {
    BuildingType                  type{BuildingType::Cottage};
    std::string                   name{};
    std::string                   roleHint{};
    glm::vec3                     boundingHalfExtents{1.5f};
    float                         maxHp{300.0f};
    float                         buildSeconds{4.0f};
    int32_t                       costWood{0};
    int32_t                       costStone{0};
    int32_t                       costGold{0};
    int32_t                       popBonus{0};
    bool                          isWalkableRoad{false};
    std::vector<BuildingPartSpec> parts{};
};

struct BuildingVisualPart {
    flecs::entity transformEntity{};
    flecs::entity meshEntity{};
    glm::vec3     localOffset{0.0f};
    glm::quat     localRotation{1.0f, 0.0f, 0.0f, 0.0f};
    glm::vec3     baseScale{1.0f};
    glm::vec3     baseColor{1.0f};
    float         roughness{0.55f};
    float         metallic{0.08f};
};

struct PlacedBuilding {
    BuildingType                    type{BuildingType::Cottage};
    uint32_t                        blueprintIndex{0u};
    Faction                         faction{Faction::Player};
    glm::vec3                       basePosition{0.0f};
    float                           yaw{0.0f};
    glm::quat                       rotation{1.0f, 0.0f, 0.0f, 0.0f};
    glm::vec3                       boxCenter{0.0f};
    glm::vec3                       boxHalfExtents{1.0f};
    float                           hp{300.0f};
    float                           maxHp{300.0f};
    bool                            underConstruction{false};
    float                           buildProgress{1.0f};   // 0.0 -> 1.0
    float                           buildSeconds{4.0f};
    bool                            autoBuildPreview{true}; // Phase 4 switches to Villager-driven
    bool                            isHighlighted{false};
    std::vector<BuildingVisualPart> visualParts{};
};

struct BuildingDebrisPiece {
    flecs::entity meshChild{};
    float         remainingSeconds{3.0f};
};

struct BuildingManagerState {
    std::vector<BuildingBlueprint>  blueprints{};
    uint32_t                        currentBlueprint{1u}; // Default to Cottage
    float                           userYawRadians{0.0f};
    float                           ghostYawRadians{0.0f};
    glm::vec3                       ghostBasePos{0.0f};
    glm::quat                       ghostRotation{1.0f, 0.0f, 0.0f, 0.0f};
    bool                            ghostVisible{false};
    bool                            ghostSnapped{false};
    bool                            ghostBlocked{false};
    std::vector<BuildingVisualPart> ghostParts{};
    flecs::entity                   hoveredBuilding{};
    flecs::entity                   selectedBuilding{};
    flecs::entity                   solidPipeline{};
    flecs::entity                   ghostPipeline{};
    flecs::entity                   floorEntity{};
    uint32_t                        nextBuildingId{1u};

    // Economy hooks wired by StrategyEconomyModule (Phase 5+)
    std::function<bool(flecs::world&, Faction, int32_t, int32_t, int32_t)>                canAffordBuilding{};
    std::function<void(flecs::world&, Faction, int32_t, int32_t, int32_t, flecs::entity)> onBuildingPlaced{};
};

inline glm::vec3 factionBannerColor(Faction f) {
    if (f == Faction::Player) return glm::vec3(0.20f, 0.48f, 0.92f);
    if (f == Faction::Enemy)  return glm::vec3(0.86f, 0.20f, 0.20f);
    return glm::vec3(0.65f, 0.62f, 0.56f);
}

inline void destroyBuildingVisualPart(BuildingVisualPart& p) {
    if (p.meshEntity.is_alive()) {
        p.meshEntity.remove<Lu::Component::Mesh>();
        p.meshEntity.destruct();
    }
    if (p.transformEntity.is_alive()) {
        p.transformEntity.destruct();
    }
}

inline BuildingVisualPart spawnBuildingVisualPart(
    flecs::world& world,
    const glm::vec3& worldPos,
    const glm::quat& worldRot,
    const glm::vec3& scale,
    const BuildingPartSpec& spec,
    const glm::vec3& resolvedColor,
    flecs::entity pipeline,
    const Lu::Component::Material& mat)
{
    Lu::Component::Transform tr{};
    tr.position = worldPos;
    tr.rotation = worldRot;
    tr.scale    = scale;

    flecs::entity root = world.entity()
        .set<Lu::Component::Transform>(tr)
        .add<Lu::Component::TransformGpu>();

    flecs::entity child = world.entity()
        .set(flecs::Parent{root})
        .set<Lu::Component::Mesh>({.mesh = spec.meshEntity, .pipeline = pipeline})
        .set<Lu::Component::Material>(mat);

    return BuildingVisualPart{
        .transformEntity = root,
        .meshEntity      = child,
        .localOffset     = spec.localOffset,
        .localRotation   = spec.localRotation,
        .baseScale       = spec.scale,
        .baseColor       = resolvedColor,
        .roughness       = spec.roughness,
        .metallic        = spec.metallic
    };
}

// 3D Oriented Bounding Box (OBB) SAT overlap check (from main17.cpp)
inline bool obbIntersectsObb(
    const glm::vec3& centerA, const glm::vec3& halfA, const glm::quat& rotA,
    const glm::vec3& centerB, const glm::vec3& halfB, const glm::quat& rotB)
{
    const glm::mat3 axesA = glm::mat3_cast(rotA);
    const glm::mat3 axesB = glm::mat3_cast(rotB);
    const glm::vec3 diff  = centerB - centerA;

    const glm::vec3 aAxes[3] = {axesA[0], axesA[1], axesA[2]};
    const glm::vec3 bAxes[3] = {axesB[0], axesB[1], axesB[2]};

    auto overlapOnAxis = [&](const glm::vec3& axis) -> bool {
        const float lenSq = glm::dot(axis, axis);
        if (lenSq < 1e-6f) return true;
        const glm::vec3 n = axis / std::sqrt(lenSq);
        const float projA =
            halfA.x * std::abs(glm::dot(n, aAxes[0])) +
            halfA.y * std::abs(glm::dot(n, aAxes[1])) +
            halfA.z * std::abs(glm::dot(n, aAxes[2]));
        const float projB =
            halfB.x * std::abs(glm::dot(n, bAxes[0])) +
            halfB.y * std::abs(glm::dot(n, bAxes[1])) +
            halfB.z * std::abs(glm::dot(n, bAxes[2]));
        return std::abs(glm::dot(diff, n)) <= (projA + projB);
    };

    for (int i = 0; i < 3; ++i) {
        if (!overlapOnAxis(aAxes[i])) return false;
        if (!overlapOnAxis(bAxes[i])) return false;
    }
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j) {
            if (!overlapOnAxis(glm::cross(aAxes[i], bAxes[j]))) return false;
        }
    }
    return true;
}

class IgnoreFloorFilter final : public ::JPH::BodyFilter {
public:
    explicit IgnoreFloorFilter(::JPH::BodyID floorId) : mFloorId(floorId) {}
    bool ShouldCollide(const ::JPH::BodyID& inBodyID) const override {
        return inBodyID != mFloorId;
    }
private:
    ::JPH::BodyID mFloorId;
};

inline std::vector<BuildingBlueprint> createStrategyBlueprints(flecs::world& world) {
    using SK = Lu::Component::ShapeKind;
    const auto cube  = world.lookup(kMeshCube);
    const auto sph   = world.lookup(kMeshSphere);
    const auto gable = world.lookup(kMeshGableRoof);
    const auto pyr   = world.lookup(kMeshPyramid);
    const auto cyl   = world.lookup(kMeshCylinder);
    const auto cone  = world.lookup(kMeshCone);

    std::vector<BuildingBlueprint> bps;

    // 0. Town Hall / Keep
    {
        BuildingBlueprint b;
        b.type = BuildingType::TownHall;
        b.name = "Town Hall";
        b.roleHint = "HQ, Resource Drop-Off, Trains Villagers (+6 Pop)";
        b.boundingHalfExtents = {2.75f, 2.85f, 2.55f};
        b.maxHp = 800.f; b.buildSeconds = 7.0f;
        b.costWood = 200; b.costStone = 150; b.popBonus = 6;

        // Stepped stone foundation
        b.parts.push_back({cube, SK::Box, {0.f, 0.22f, 0.f}, {1,0,0,0}, {2.60f, 0.22f, 2.40f}, {0.52f,0.51f,0.50f}, false, 0.72f, 0.06f});
        // Main hall block
        b.parts.push_back({cube, SK::Box, {0.f, 1.35f, 0.f}, {1,0,0,0}, {2.15f, 0.95f, 1.85f}, {0.86f,0.81f,0.72f}, false, 0.56f, 0.06f});
        // Faction-colored pitched roof
        b.parts.push_back({gable, SK::Box, {0.f, 2.85f, 0.f}, {1,0,0,0}, {2.32f, 0.60f, 2.00f}, {0.30f,0.45f,0.80f}, true, 0.42f, 0.16f});
        // Central keep tower + spire
        b.parts.push_back({cube, SK::Box, {0.f, 3.65f, -0.35f}, {1,0,0,0}, {0.82f, 1.15f, 0.82f}, {0.78f,0.75f,0.70f}, false, 0.55f, 0.08f});
        b.parts.push_back({pyr,  SK::Box, {0.f, 5.20f, -0.35f}, {1,0,0,0}, {1.00f, 0.55f, 1.00f}, {0.30f,0.45f,0.80f}, true, 0.38f, 0.22f});
        b.parts.push_back({sph,  SK::Sphere, {0.f, 5.88f, -0.35f}, {1,0,0,0}, {0.20f, 0.20f, 0.20f}, {0.96f,0.82f,0.24f}, false, 0.22f, 0.78f});
        // Front oak gate & flanking pillars
        b.parts.push_back({cube, SK::Box, {0.f, 0.92f, 1.88f}, {1,0,0,0}, {0.52f, 0.62f, 0.08f}, {0.36f,0.21f,0.10f}, false, 0.55f, 0.10f});
        b.parts.push_back({cyl,  SK::Box, {-0.85f, 1.15f, 1.98f}, {1,0,0,0}, {0.16f, 0.85f, 0.16f}, {0.88f,0.87f,0.84f}, false, 0.40f, 0.10f});
        b.parts.push_back({cyl,  SK::Box, { 0.85f, 1.15f, 1.98f}, {1,0,0,0}, {0.16f, 0.85f, 0.16f}, {0.88f,0.87f,0.84f}, false, 0.40f, 0.10f});
        bps.push_back(std::move(b));
    }

    // 1. Cottage
    {
        BuildingBlueprint b;
        b.type = BuildingType::Cottage;
        b.name = "Cottage";
        b.roleHint = "Housing (+6 Pop Cap, passive Gold tax)";
        b.boundingHalfExtents = {1.65f, 1.55f, 1.55f};
        b.maxHp = 250.f; b.buildSeconds = 3.5f;
        b.costWood = 60; b.popBonus = 6;

        b.parts.push_back({cube,  SK::Box, {0.f, 0.15f, 0.f}, {1,0,0,0}, {1.45f, 0.15f, 1.25f}, {0.52f,0.50f,0.48f}, false, 0.68f, 0.05f});
        b.parts.push_back({cube,  SK::Box, {0.f, 1.05f, 0.f}, {1,0,0,0}, {1.35f, 0.75f, 1.15f}, {0.92f,0.86f,0.74f}, false, 0.52f, 0.04f});
        b.parts.push_back({gable, SK::Box, {0.f, 2.35f, 0.f}, {1,0,0,0}, {1.55f, 0.58f, 1.32f}, {0.76f,0.32f,0.20f}, true,  0.44f, 0.12f});
        b.parts.push_back({cube,  SK::Box, {0.82f, 2.55f, -0.42f}, {1,0,0,0}, {0.20f, 0.52f, 0.20f}, {0.56f,0.24f,0.18f}, false, 0.60f, 0.05f});
        b.parts.push_back({cube,  SK::Box, {0.f, 0.72f, 1.16f}, {1,0,0,0}, {0.28f, 0.44f, 0.06f}, {0.40f,0.22f,0.11f}, false, 0.50f, 0.08f});
        b.parts.push_back({cube,  SK::Box, {-0.72f, 1.08f, 1.16f}, {1,0,0,0}, {0.25f, 0.25f, 0.05f}, {0.42f,0.74f,0.92f}, false, 0.18f, 0.40f});
        b.parts.push_back({cube,  SK::Box, { 0.72f, 1.08f, 1.16f}, {1,0,0,0}, {0.25f, 0.25f, 0.05f}, {0.42f,0.74f,0.92f}, false, 0.18f, 0.40f});
        bps.push_back(std::move(b));
    }

    // 2. Lumber Camp
    {
        BuildingBlueprint b;
        b.type = BuildingType::LumberCamp;
        b.name = "Lumber Camp";
        b.roleHint = "Wood Drop-Off (+15% nearby Wood gather)";
        b.boundingHalfExtents = {1.90f, 1.35f, 1.60f};
        b.maxHp = 280.f; b.buildSeconds = 3.5f;
        b.costWood = 80;

        // Timber deck
        b.parts.push_back({cube,  SK::Box, {0.f, 0.12f, 0.f}, {1,0,0,0}, {1.75f, 0.12f, 1.45f}, {0.48f,0.34f,0.20f}, false, 0.78f, 0.02f});
        // Four corner timber posts
        const float px[2] = {-1.35f, 1.35f};
        const float pz[2] = {-1.05f, 1.05f};
        for (float x : px) for (float z : pz) {
            b.parts.push_back({cyl, SK::Box, {x, 0.95f, z}, {1,0,0,0}, {0.14f, 0.85f, 0.14f}, {0.40f,0.25f,0.13f}, false, 0.76f, 0.02f});
        }
        // Timber gable canopy
        b.parts.push_back({gable, SK::Box, {0.f, 2.15f, 0.f}, {1,0,0,0}, {1.70f, 0.45f, 1.35f}, {0.52f,0.34f,0.18f}, true, 0.62f, 0.05f});
        // Stacked log pile
        const glm::quat logRot = glm::angleAxis(glm::radians(90.0f), glm::vec3(0.0f, 0.0f, 1.0f));
        b.parts.push_back({cyl, SK::Box, {-0.1f, 0.45f, -0.30f}, logRot, {0.22f, 0.95f, 0.22f}, {0.45f,0.28f,0.15f}, false, 0.80f, 0.02f});
        b.parts.push_back({cyl, SK::Box, {-0.1f, 0.45f,  0.22f}, logRot, {0.22f, 0.95f, 0.22f}, {0.42f,0.26f,0.14f}, false, 0.80f, 0.02f});
        b.parts.push_back({cyl, SK::Box, {-0.1f, 0.82f, -0.04f}, logRot, {0.22f, 0.95f, 0.22f}, {0.48f,0.30f,0.16f}, false, 0.80f, 0.02f});
        bps.push_back(std::move(b));
    }

    // 3. Stone Quarry / Mine Depot
    {
        BuildingBlueprint b;
        b.type = BuildingType::Quarry;
        b.name = "Quarry";
        b.roleHint = "Stone & Gold Drop-Off Depot";
        b.boundingHalfExtents = {1.95f, 1.55f, 1.70f};
        b.maxHp = 320.f; b.buildSeconds = 4.0f;
        b.costWood = 90;

        b.parts.push_back({cube, SK::Box, {0.f, 0.16f, 0.f}, {1,0,0,0}, {1.80f, 0.16f, 1.55f}, {0.44f,0.44f,0.46f}, false, 0.78f, 0.06f});
        // Cut granite blocks
        b.parts.push_back({cube, SK::Box, {-0.82f, 0.72f, -0.35f}, {1,0,0,0}, {0.58f, 0.44f, 0.54f}, {0.62f,0.62f,0.64f}, false, 0.70f, 0.08f});
        b.parts.push_back({cube, SK::Box, { 0.85f, 0.62f,  0.32f}, {1,0,0,0}, {0.52f, 0.34f, 0.50f}, {0.56f,0.56f,0.58f}, false, 0.70f, 0.08f});
        // Gold ore crate
        b.parts.push_back({pyr,  SK::Box, { 0.85f, 1.15f,  0.32f}, {1,0,0,0}, {0.35f, 0.28f, 0.35f}, {0.92f,0.74f,0.22f}, false, 0.28f, 0.72f});
        // Timber crane A-frame + crossbeam
        b.parts.push_back({cyl,  SK::Box, {-0.15f, 1.55f, -0.55f}, {1,0,0,0}, {0.14f, 1.35f, 0.14f}, {0.42f,0.26f,0.14f}, false, 0.72f, 0.04f});
        b.parts.push_back({cube, SK::Box, { 0.25f, 2.70f, -0.15f}, {1,0,0,0}, {0.95f, 0.12f, 0.14f}, {0.48f,0.32f,0.16f}, false, 0.70f, 0.05f});
        // Faction pennant on crane mast
        b.parts.push_back({pyr,  SK::Box, {-0.15f, 3.05f, -0.55f}, {1,0,0,0}, {0.34f, 0.30f, 0.34f}, {0.30f,0.50f,0.90f}, true, 0.40f, 0.20f});
        bps.push_back(std::move(b));
    }

    // 4. Barracks
    {
        BuildingBlueprint b;
        b.type = BuildingType::Barracks;
        b.name = "Barracks";
        b.roleHint = "Trains Footmen & Marksmen";
        b.boundingHalfExtents = {2.35f, 1.85f, 1.95f};
        b.maxHp = 480.f; b.buildSeconds = 5.0f;
        b.costWood = 120; b.costStone = 80;

        b.parts.push_back({cube,  SK::Box, {0.f, 0.18f, 0.f}, {1,0,0,0}, {2.20f, 0.18f, 1.80f}, {0.46f,0.46f,0.48f}, false, 0.72f, 0.08f});
        // Main fortified hall
        b.parts.push_back({cube,  SK::Box, {0.f, 1.15f, -0.15f}, {1,0,0,0}, {1.95f, 0.85f, 1.40f}, {0.64f,0.62f,0.60f}, false, 0.62f, 0.12f});
        // Faction roof
        b.parts.push_back({gable, SK::Box, {0.f, 2.48f, -0.15f}, {1,0,0,0}, {2.08f, 0.52f, 1.52f}, {0.28f,0.44f,0.85f}, true, 0.40f, 0.20f});
        // Two front corner bastions
        b.parts.push_back({cube,  SK::Box, {-1.75f, 1.35f, 1.15f}, {1,0,0,0}, {0.45f, 1.15f, 0.45f}, {0.56f,0.55f,0.56f}, false, 0.65f, 0.14f});
        b.parts.push_back({cube,  SK::Box, { 1.75f, 1.35f, 1.15f}, {1,0,0,0}, {0.45f, 1.15f, 0.45f}, {0.56f,0.55f,0.56f}, false, 0.65f, 0.14f});
        b.parts.push_back({pyr,   SK::Box, {-1.75f, 2.82f, 1.15f}, {1,0,0,0}, {0.55f, 0.36f, 0.55f}, {0.28f,0.44f,0.85f}, true, 0.38f, 0.25f});
        b.parts.push_back({pyr,   SK::Box, { 1.75f, 2.82f, 1.15f}, {1,0,0,0}, {0.55f, 0.36f, 0.55f}, {0.28f,0.44f,0.85f}, true, 0.38f, 0.25f});
        // Heavy iron-banded double gate
        b.parts.push_back({cube,  SK::Box, {0.f, 0.88f, 1.28f}, {1,0,0,0}, {0.65f, 0.58f, 0.10f}, {0.32f,0.22f,0.16f}, false, 0.48f, 0.35f});
        bps.push_back(std::move(b));
    }

    // 5. Watchtower
    {
        BuildingBlueprint b;
        b.type = BuildingType::Watchtower;
        b.name = "Watchtower";
        b.roleHint = "Defensive Tower (fires bolts at enemies)";
        b.boundingHalfExtents = {1.35f, 2.95f, 1.35f};
        b.maxHp = 400.f; b.buildSeconds = 4.5f;
        b.costWood = 60; b.costStone = 100;

        b.parts.push_back({cube, SK::Box, {0.f, 0.22f, 0.f}, {1,0,0,0}, {1.25f, 0.22f, 1.25f}, {0.48f,0.48f,0.50f}, false, 0.72f, 0.08f});
        b.parts.push_back({cube, SK::Box, {0.f, 2.05f, 0.f}, {1,0,0,0}, {0.88f, 1.65f, 0.88f}, {0.66f,0.64f,0.62f}, false, 0.65f, 0.10f});
        // Overhanging wooden hoarding / parapet
        b.parts.push_back({cube, SK::Box, {0.f, 3.95f, 0.f}, {1,0,0,0}, {1.20f, 0.45f, 1.20f}, {0.46f,0.30f,0.16f}, false, 0.68f, 0.06f});
        // Tall faction pyramid roof + brass finial
        b.parts.push_back({pyr,  SK::Box, {0.f, 5.05f, 0.f}, {1,0,0,0}, {1.32f, 0.70f, 1.32f}, {0.26f,0.48f,0.88f}, true, 0.38f, 0.22f});
        b.parts.push_back({sph,  SK::Sphere, {0.f, 5.88f, 0.f}, {1,0,0,0}, {0.18f, 0.18f, 0.18f}, {1.00f,0.82f,0.28f}, false, 0.20f, 0.70f});
        bps.push_back(std::move(b));
    }

    // 6. Cobblestone Road Segment
    {
        BuildingBlueprint b;
        b.type = BuildingType::Road;
        b.name = "Road";
        b.roleHint = "Connects districts (+15% unit speed)";
        b.boundingHalfExtents = {1.80f, 0.18f, 1.80f};
        b.maxHp = 150.f; b.buildSeconds = 1.2f;
        b.costStone = 10; b.isWalkableRoad = true;

        b.parts.push_back({cube, SK::Box, {0.f, 0.06f, 0.f}, {1,0,0,0}, {1.78f, 0.06f, 1.78f}, {0.44f,0.43f,0.42f}, false, 0.80f, 0.04f});
        b.parts.push_back({cube, SK::Box, {-1.52f, 0.12f, 0.f}, {1,0,0,0}, {0.24f, 0.12f, 1.78f}, {0.62f,0.61f,0.58f}, false, 0.68f, 0.05f});
        b.parts.push_back({cube, SK::Box, { 1.52f, 0.12f, 0.f}, {1,0,0,0}, {0.24f, 0.12f, 1.78f}, {0.62f,0.61f,0.58f}, false, 0.68f, 0.05f});
        bps.push_back(std::move(b));
    }

    return bps;
}

inline void rebuildBuildingGhostPreview(flecs::world& world, BuildingManagerState& bm) {
    for (auto& p : bm.ghostParts) destroyBuildingVisualPart(p);
    bm.ghostParts.clear();
    if (bm.blueprints.empty()) return;

    const auto& bp = bm.blueprints[bm.currentBlueprint % bm.blueprints.size()];
    const glm::vec3 facCol = factionBannerColor(Faction::Player);
    bm.ghostParts.reserve(bp.parts.size());

    for (const auto& spec : bp.parts) {
        const glm::vec3 col = spec.useFactionTint ? facCol : spec.baseColor;
        const auto mat = bm.ghostBlocked
            ? makeGhostMaterial(glm::vec3(1.0f, 0.16f, 0.16f), 0.56f, 0.45f)
            : makeGhostMaterial(col, 0.46f, 0.22f);
        bm.ghostParts.push_back(spawnBuildingVisualPart(
            world, glm::vec3(0.f, -500.f, 0.f), glm::quat(1.f,0.f,0.f,0.f), glm::vec3(0.f),
            spec, col, bm.ghostPipeline, mat));
    }
}

inline void applyBuildingHighlight(PlacedBuilding& pb, bool highlight) {
    if (pb.isHighlighted == highlight || pb.underConstruction) return;
    pb.isHighlighted = highlight;
    for (auto& part : pb.visualParts) {
        if (!part.meshEntity.is_alive()) continue;
        const glm::vec3 em = highlight ? (part.baseColor * 0.35f + glm::vec3(0.18f, 0.14f, 0.04f)) : glm::vec3(0.0f);
        part.meshEntity.set<Lu::Component::Material>(
            makeSolidMaterial(part.baseColor, highlight ? part.roughness * 0.7f : part.roughness, part.metallic, em));
    }
}

inline flecs::entity spawnPlacedBuilding(
    flecs::world& world,
    BuildingManagerState& bm,
    uint32_t blueprintIndex,
    Faction faction,
    const glm::vec3& basePos,
    float yawRadians,
    bool startUnderConstruction)
{
    const auto& bp = bm.blueprints[blueprintIndex % bm.blueprints.size()];
    const glm::quat rot = glm::angleAxis(yawRadians, glm::vec3(0.0f, 1.0f, 0.0f));
    const glm::vec3 boxCenter = basePos + glm::vec3(0.0f, bp.boundingHalfExtents.y, 0.0f);

    Lu::Component::Transform boxTr{};
    boxTr.position = boxCenter;
    boxTr.rotation = rot;
    boxTr.scale    = glm::vec3(1.0f);

    const char* facTag = (faction == Faction::Player) ? "Player" : "Enemy";
    const std::string entName = std::string(facTag) + "_" + bp.name + "_" + std::to_string(bm.nextBuildingId++);

    flecs::entity bEnt = world.entity(entName.c_str())
        .set<Lu::Component::Transform>(boxTr)
        .set<Lu::Component::RigidBodyDesc>({
            .shape       = Lu::Component::ShapeKind::Box,
            .kind        = Lu::Component::BodyKind::Static,
            .halfExtents = bp.boundingHalfExtents,
            .friction    = 0.80f,
            .restitution = 0.05f,
            .layer       = Lu::Layers::STATIC_ENVIRONMENT
        })
        .set<Lu::Component::AIPerceivable>({
            .faction      = static_cast<uint32_t>(faction),
            .targetOffset = {0.0f, bp.boundingHalfExtents.y * 0.5f, 0.0f},
            .visibility   = 1.0f
        });

    if (!bp.isWalkableRoad) {
        if (const auto* gs = world.try_get<StrategyGameState>(); gs && gs->navMeshEntity.is_alive()) {
            bEnt.set<Lu::Component::NavObstacle>({
                    .shape       = Lu::NavObstacleShape::Box,
                    .halfExtents = bp.boundingHalfExtents,
                    .active      = true
                })
                .add<Lu::Component::NavMemberOf>(gs->navMeshEntity);
        }
    }

    PlacedBuilding pb{};
    pb.type              = bp.type;
    pb.blueprintIndex    = blueprintIndex;
    pb.faction           = faction;
    pb.basePosition      = basePos;
    pb.yaw               = yawRadians;
    pb.rotation          = rot;
    pb.boxCenter         = boxCenter;
    pb.boxHalfExtents    = bp.boundingHalfExtents;
    pb.maxHp             = bp.maxHp;
    pb.hp                = startUnderConstruction ? (bp.maxHp * 0.25f) : bp.maxHp;
    pb.underConstruction = startUnderConstruction;
    pb.buildProgress     = startUnderConstruction ? 0.05f : 1.0f;
    pb.buildSeconds      = bp.buildSeconds;
    pb.autoBuildPreview  = true;
    pb.visualParts.reserve(bp.parts.size());

    const glm::vec3 facCol = factionBannerColor(faction);
    const flecs::entity pipe = startUnderConstruction ? bm.ghostPipeline : bm.solidPipeline;

    for (const auto& spec : bp.parts) {
        const glm::vec3 col = spec.useFactionTint ? facCol : spec.baseColor;
        const float yFactor = startUnderConstruction ? 0.25f : 1.0f;
        const glm::vec3 localOff(spec.localOffset.x, spec.localOffset.y * yFactor, spec.localOffset.z);
        const glm::vec3 worldPos = basePos + rot * localOff;
        const glm::quat worldRot = rot * spec.localRotation;
        const glm::vec3 partScale(spec.scale.x, spec.scale.y * yFactor, spec.scale.z);

        const auto mat = startUnderConstruction
            ? makeGhostMaterial(glm::mix(col, glm::vec3(0.95f, 0.82f, 0.42f), 0.35f), 0.52f, 0.25f)
            : makeSolidMaterial(col, spec.roughness, spec.metallic);

        pb.visualParts.push_back(spawnBuildingVisualPart(world, worldPos, worldRot, partScale, spec, col, pipe, mat));
    }

    bEnt.set<PlacedBuilding>(std::move(pb));
    return bEnt;
}

inline void finalizeBuildingConstruction(flecs::world& world, BuildingManagerState& bm, PlacedBuilding& pb) {
    for (auto& p : pb.visualParts) destroyBuildingVisualPart(p);
    pb.visualParts.clear();

    const auto& bp = bm.blueprints[pb.blueprintIndex % bm.blueprints.size()];
    const glm::vec3 facCol = factionBannerColor(pb.faction);
    pb.underConstruction = false;
    pb.buildProgress     = 1.0f;
    if (pb.faction == Faction::Player) {
        if (const auto* gs = world.try_get<StrategyGameState>()) {
            pb.maxHp = bp.maxHp * gs->playerMods.buildingHpMult;
        }
    }
    pb.hp                = pb.maxHp;
    pb.isHighlighted     = false;

    for (const auto& spec : bp.parts) {
        const glm::vec3 col = spec.useFactionTint ? facCol : spec.baseColor;
        const glm::vec3 worldPos = pb.basePosition + pb.rotation * spec.localOffset;
        const glm::quat worldRot = pb.rotation * spec.localRotation;
        pb.visualParts.push_back(spawnBuildingVisualPart(
            world, worldPos, worldRot, spec.scale, spec, col, bm.solidPipeline,
            makeSolidMaterial(col, spec.roughness, spec.metallic)));
    }

    if (pb.faction == Faction::Player) {
        if (auto* gs = world.try_get_mut<StrategyGameState>()) {
            gs->pushAlert(bp.name + " Complete", "Click to focus structure", pb.basePosition, true, 1u);
        }
    }
}

// Collapse any PlacedBuilding into tumbling dynamic Jolt physics debris (from main17.cpp)
inline void collapseBuildingIntoDebris(flecs::world& world, BuildingManagerState& bm, flecs::entity targetEnt) {
    if (!targetEnt.is_alive() || !targetEnt.has<PlacedBuilding>()) return;

    const auto* pbPtr = targetEnt.try_get<PlacedBuilding>();
    if (!pbPtr) return;
    PlacedBuilding pb = *pbPtr;
    const auto& bp = bm.blueprints[pb.blueprintIndex % bm.blueprints.size()];
    const glm::vec3 facCol = factionBannerColor(pb.faction);

    if (bm.hoveredBuilding == targetEnt)  bm.hoveredBuilding  = {};
    if (bm.selectedBuilding == targetEnt) bm.selectedBuilding = {};

    for (auto& p : pb.visualParts) destroyBuildingVisualPart(p);
    targetEnt.destruct(); // Also triggers NavObstacle OnRemove -> uncarves DetourTileCache!

    // Emit audible collapse noise pulse for nearby AI hearing sensors
    Lu::AI::emitNoise(world, pb.basePosition, 28.0f, 1.0f);
    if (auto* gs = world.try_get_mut<StrategyGameState>()) {
        gs->pushAlert(bp.name + " Destroyed", "Click to view ruins", pb.basePosition, true,
                      pb.faction == Faction::Player ? 3u : 1u);
    }

    uint32_t partIdx = 0;
    for (const auto& spec : bp.parts) {
        const glm::vec3 worldPos = pb.basePosition + pb.rotation * spec.localOffset;
        const glm::quat worldRot = pb.rotation * spec.localRotation;

        glm::vec3 radial = worldPos - (pb.basePosition + glm::vec3(0.0f, 0.35f, 0.0f));
        radial = (glm::length(radial) < 0.05f) ? glm::vec3(0.0f, 1.0f, 0.0f) : glm::normalize(radial);
        const float jitter = static_cast<float>((partIdx * 37u) % 11u) * 0.14f;
        const glm::vec3 vel = radial * (1.8f + jitter) + glm::vec3(0.0f, 2.5f + jitter * 0.6f, 0.0f);

        const glm::vec3 halfExt = glm::max(spec.scale, glm::vec3(0.08f));
        Lu::Component::Transform dTr{};
        dTr.position = worldPos;
        dTr.rotation = worldRot;
        dTr.scale    = spec.scale;

        flecs::entity debrisRoot = world.entity()
            .set<Lu::Component::Transform>(dTr)
            .set<Lu::Component::RigidBodyDesc>({
                .shape          = spec.physicsShape,
                .kind           = Lu::Component::BodyKind::Dynamic,
                .halfExtents    = halfExt,
                .mass           = 2.2f,
                .friction       = 0.65f,
                .restitution    = 0.25f,
                .layer          = Lu::Layers::DYNAMIC_ENVIRONMENT,
                .linearVelocity = vel
            })
            .add<Lu::Component::TransformGpu>();

        const glm::vec3 col = spec.useFactionTint ? facCol : spec.baseColor;
        flecs::entity meshChild = world.entity()
            .set(flecs::Parent{debrisRoot})
            .set<Lu::Component::Mesh>({.mesh = spec.meshEntity, .pipeline = bm.solidPipeline})
            .set<Lu::Component::Material>(makeSolidMaterial(col, spec.roughness, spec.metallic));

        debrisRoot.set<BuildingDebrisPiece>({.meshChild = meshChild, .remainingSeconds = 3.0f});
        ++partIdx;
    }
}

struct StrategyBuildingModule {
    explicit StrategyBuildingModule(flecs::world& world) {
        world.component<PlacedBuilding>();
        world.component<BuildingDebrisPiece>();
        world.component<BuildingManagerState>().add(flecs::Singleton);

        BuildingManagerState bm{};
        bm.solidPipeline = world.lookup(kPipeSolid);
        bm.ghostPipeline = world.lookup(kPipeGhost);
        if (const auto* gs = world.try_get<StrategyGameState>()) {
            bm.floorEntity = gs->floorEntity;
        }
        bm.blueprints       = createStrategyBlueprints(world);
        bm.currentBlueprint = static_cast<uint32_t>(BuildingType::Cottage);
        rebuildBuildingGhostPreview(world, bm);

        // Spawn Starter Settlements (SW Player Stronghold & NE Enemy Stronghold)
        spawnPlacedBuilding(world, bm, static_cast<uint32_t>(BuildingType::TownHall),   Faction::Player, kPlayerBasePos + glm::vec3(-2.5f, 0.f,  1.5f), glm::radians( 45.0f), false);
        spawnPlacedBuilding(world, bm, static_cast<uint32_t>(BuildingType::Cottage),    Faction::Player, kPlayerBasePos + glm::vec3(-8.5f, 0.f, -2.5f), glm::radians( 45.0f), false);
        spawnPlacedBuilding(world, bm, static_cast<uint32_t>(BuildingType::Barracks),   Faction::Player, kPlayerBasePos + glm::vec3( 5.5f, 0.f,  5.5f), glm::radians( 45.0f), false);
        spawnPlacedBuilding(world, bm, static_cast<uint32_t>(BuildingType::Watchtower), Faction::Player, kPlayerBasePos + glm::vec3( 7.5f, 0.f, -7.5f), glm::radians( 45.0f), false);

        spawnPlacedBuilding(world, bm, static_cast<uint32_t>(BuildingType::TownHall),   Faction::Enemy,  kEnemyBasePos  + glm::vec3( 2.5f, 0.f, -1.5f), glm::radians(-135.0f), false);
        spawnPlacedBuilding(world, bm, static_cast<uint32_t>(BuildingType::Barracks),   Faction::Enemy,  kEnemyBasePos  + glm::vec3(-5.0f, 0.f, -6.5f), glm::radians(-135.0f), false);
        spawnPlacedBuilding(world, bm, static_cast<uint32_t>(BuildingType::Watchtower), Faction::Enemy,  kEnemyBasePos  + glm::vec3(-7.5f, 0.f,  7.5f), glm::radians(-135.0f), false);

        world.set<BuildingManagerState>(std::move(bm));

        // ---------------------------------------------------------------------
        // System 1 (OnUpdate): Build Mode Toggle, Ghost Snapping/Rotation,
        //                      Placement, Selection Highlight & 'X' Demolition
        // ---------------------------------------------------------------------
        auto placedQuery = world.query<PlacedBuilding>();

        world.system<BuildingManagerState, StrategyGameState, const CursorWorldState, const Lu::Component::InputState>("StrategyBuildingUpdate")
            .kind(flecs::OnUpdate)
            .each([placedQuery](flecs::iter& it, size_t, BuildingManagerState& bm, StrategyGameState& gs,
                                const CursorWorldState& cw, const Lu::Component::InputState& input) {
                flecs::world w = it.world();
                const uint32_t numBp = static_cast<uint32_t>(bm.blueprints.size());
                if (numBp == 0) return;

                const bool blockPtr = cw.pointerBlockedByUI;
                const bool blockKey = cw.keyboardBlockedByUI;

                // Toggle build mode with 'B', cancel with 'Esc' or Right-Click in build mode
                if (!blockKey) {
                    if (input.wasKeyPressedThisFrame(Lu::KeyCode::keyB)) {
                        gs.buildModeActive = !gs.buildModeActive;
                    }
                    if (gs.buildModeActive && input.wasKeyPressedThisFrame(Lu::KeyCode::keyEsc)) {
                        gs.buildModeActive = false;
                    }
                    if (gs.buildModeActive && input.wasKeyPressedThisFrame(Lu::KeyCode::keyTab)) {
                        bm.currentBlueprint = (bm.currentBlueprint + 1u) % numBp;
                        rebuildBuildingGhostPreview(w, bm);
                    }
                }
                if (gs.buildModeActive && !blockPtr && input.wasMouseButtonPressedThisFrame(Lu::MouseButton::mouseRight)) {
                    gs.buildModeActive = false;
                }

                // Track hovered placed building
                bm.hoveredBuilding = {};
                if (!blockPtr && cw.hitEntity.is_alive() && cw.hitEntity.has<PlacedBuilding>()) {
                    bm.hoveredBuilding = cw.hitEntity;
                }

                // ---- BUILD MODE ACTIVE: Ghost Rotation, Snapping, Overlap Check & Placement ----
                if (gs.buildModeActive) {
                    const bool holdingR = !blockKey && input.isKeyDown(Lu::KeyCode::keyR);
                    if (!blockKey && input.wasKeyPressedThisFrame(Lu::KeyCode::keyR)) {
                        bm.userYawRadians += glm::radians(90.0f);
                    }
                    if (holdingR && !blockPtr && std::abs(input.scroll.deltaScroll.y) > 0.005f) {
                        const float step = bm.ghostSnapped ? glm::radians(90.0f) : glm::radians(15.0f);
                        bm.userYawRadians += (input.scroll.deltaScroll.y > 0.0f ? step : -step);
                    }

                    const auto& bp = bm.blueprints[bm.currentBlueprint % numBp];
                    bm.ghostVisible = cw.valid && !blockPtr;
                    bm.ghostSnapped = false;

                    if (bm.ghostVisible) {
                        glm::vec3 basePos(cw.worldPoint.x, kFloorTopY, cw.worldPoint.z);
                        basePos.x = std::clamp(basePos.x, -kCameraBoundHalf + 4.0f, kCameraBoundHalf - 4.0f);
                        basePos.z = std::clamp(basePos.z, -kCameraBoundHalf + 4.0f, kCameraBoundHalf - 4.0f);
                        float yaw = bm.userYawRadians;

                        // Smart side-snapping to nearest existing building/road within snap threshold
                        float bestDist = 1.65f;
                        glm::vec3 snappedPos = basePos;
                        float snappedYaw = yaw;
                        bool foundSnap = false;

                        placedQuery.each([&](flecs::entity, const PlacedBuilding& other) {
                            const glm::mat3 oAxes = glm::mat3_cast(other.rotation);
                            const glm::vec3 dirs[4] = {oAxes[0], -oAxes[0], oAxes[2], -oAxes[2]};
                            const float oExt[4] = {other.boxHalfExtents.x, other.boxHalfExtents.x, other.boxHalfExtents.z, other.boxHalfExtents.z};

                            // Align yaw to 90-degree increment relative to neighbor
                            const float relYaw = std::round((bm.userYawRadians - other.yaw) / glm::radians(90.0f)) * glm::radians(90.0f);
                            const float candYaw = other.yaw + relYaw;
                            const bool rotated90 = (static_cast<int>(std::abs(std::round(relYaw / glm::radians(90.0f)))) % 2) == 1;
                            const float myExtX = rotated90 ? bp.boundingHalfExtents.z : bp.boundingHalfExtents.x;
                            const float myExtZ = rotated90 ? bp.boundingHalfExtents.x : bp.boundingHalfExtents.z;
                            const float myExt[4] = {myExtX, myExtX, myExtZ, myExtZ};

                            for (int s = 0; s < 4; ++s) {
                                const glm::vec3 candPos = other.basePosition + dirs[s] * (oExt[s] + myExt[s] + 0.04f);
                                const float d = glm::length(glm::vec2(basePos.x - candPos.x, basePos.z - candPos.z));
                                if (d < bestDist) {
                                    bestDist   = d;
                                    snappedPos = glm::vec3(candPos.x, kFloorTopY, candPos.z);
                                    snappedYaw = candYaw;
                                    foundSnap  = true;
                                }
                            }
                        });

                        if (foundSnap) {
                            basePos         = snappedPos;
                            yaw             = snappedYaw;
                            bm.ghostSnapped = true;
                        }

                        bm.ghostBasePos    = basePos;
                        bm.ghostYawRadians = yaw;
                        bm.ghostRotation   = glm::angleAxis(yaw, glm::vec3(0.0f, 1.0f, 0.0f));

                        // Overlap check: OBB against placed buildings + Jolt BoxShape against static world rocks/pylons
                        const glm::vec3 ghostCenter = basePos + glm::vec3(0.0f, bp.boundingHalfExtents.y, 0.0f);
                        const glm::vec3 shrinkHalf  = glm::max(bp.boundingHalfExtents - glm::vec3(0.06f), glm::vec3(0.08f));
                        bool blocked = false;

                        placedQuery.each([&](flecs::entity, const PlacedBuilding& other) {
                            if (blocked) return;
                            if (obbIntersectsObb(ghostCenter, shrinkHalf, bm.ghostRotation,
                                                 other.boxCenter, other.boxHalfExtents - glm::vec3(0.05f), other.rotation)) {
                                blocked = true;
                            }
                        });

                        if (!blocked) {
                            auto& physics = Lu::Core::GetPhysics();
                            if (physics.isInitialized()) {
                                ::JPH::BoxShape testShape(::JPH::Vec3(shrinkHalf.x, shrinkHalf.y, shrinkHalf.z));
                                const ::JPH::RMat44 xform = ::JPH::RMat44::sRotationTranslation(
                                    ::JPH::Quat(bm.ghostRotation.x, bm.ghostRotation.y, bm.ghostRotation.z, bm.ghostRotation.w),
                                    ::JPH::RVec3(ghostCenter.x, ghostCenter.y, ghostCenter.z));
                                ::JPH::AnyHitCollisionCollector<::JPH::CollideShapeCollector> collector;
                                ::JPH::CollideShapeSettings settings;
                                ::JPH::BodyID floorId;
                                if (bm.floorEntity.is_alive()) {
                                    if (const auto* fb = bm.floorEntity.try_get<Lu::Component::PhysicsBody>()) floorId = fb->id;
                                }
                                IgnoreFloorFilter bodyFilter(floorId);
                                physics.getPhysicsSystem().GetNarrowPhaseQuery().CollideShape(
                                    &testShape, ::JPH::Vec3::sReplicate(1.0f), xform, settings,
                                    ::JPH::RVec3::sZero(), collector, {}, {}, bodyFilter);
                                if (collector.HadHit()) blocked = true;
                            }
                        }

                        if (!blocked && bm.canAffordBuilding &&
                            !bm.canAffordBuilding(w, Faction::Player, bp.costWood, bp.costStone, bp.costGold)) {
                            blocked = true;
                        }

                        if (bm.ghostBlocked != blocked) {
                            bm.ghostBlocked = blocked;
                            for (size_t i = 0; i < bm.ghostParts.size() && i < bp.parts.size(); ++i) {
                                if (!bm.ghostParts[i].meshEntity.is_alive()) continue;
                                const auto mat = blocked
                                    ? makeGhostMaterial(glm::vec3(1.0f, 0.16f, 0.16f), 0.56f, 0.45f)
                                    : makeGhostMaterial(bm.ghostParts[i].baseColor, 0.46f, 0.22f);
                                bm.ghostParts[i].meshEntity.set<Lu::Component::Material>(mat);
                            }
                        }

                        // Position ghost visual parts (slight +0.03m lift avoids coplanar Z-fighting with ground/plaza)
                        const glm::vec3 liftedGhostBase = bm.ghostBasePos + glm::vec3(0.0f, 0.03f, 0.0f);
                        for (size_t i = 0; i < bm.ghostParts.size() && i < bp.parts.size(); ++i) {
                            auto& gp = bm.ghostParts[i];
                            if (!gp.transformEntity.is_alive()) continue;
                            if (auto* tr = gp.transformEntity.try_get_mut<Lu::Component::Transform>()) {
                                tr->position = liftedGhostBase + bm.ghostRotation * gp.localOffset;
                                tr->rotation = bm.ghostRotation * gp.localRotation;
                                tr->scale    = gp.baseScale;
                            }
                        }

                        // Left-Click to place a new Construction Site!
                        if (!blocked && input.wasMouseButtonPressedThisFrame(Lu::MouseButton::mouseLeft)) {
                            flecs::entity site = spawnPlacedBuilding(w, bm, bm.currentBlueprint, Faction::Player,
                                                                     bm.ghostBasePos, bm.ghostYawRadians, true);
                            if (bm.onBuildingPlaced) {
                                bm.onBuildingPlaced(w, Faction::Player, bp.costWood, bp.costStone, bp.costGold, site);
                            }
                        }
                    } else {
                        for (auto& gp : bm.ghostParts) {
                            if (gp.transformEntity.is_alive()) {
                                if (auto* tr = gp.transformEntity.try_get_mut<Lu::Component::Transform>()) {
                                    tr->scale = glm::vec3(0.0f);
                                }
                            }
                        }
                    }
                } else {
                    // Not in build mode: hide ghost parts
                    for (auto& gp : bm.ghostParts) {
                        if (gp.transformEntity.is_alive()) {
                            if (auto* tr = gp.transformEntity.try_get_mut<Lu::Component::Transform>()) {
                                tr->scale = glm::vec3(0.0f);
                            }
                        }
                    }

                    // Click-select a building when not in build mode
                    if (!blockPtr && input.wasMouseButtonPressedThisFrame(Lu::MouseButton::mouseLeft)) {
                        if (bm.hoveredBuilding.is_alive()) {
                            bm.selectedBuilding = bm.hoveredBuilding;
                        } else if (!cw.hitEntity.is_alive() || !cw.hitEntity.has<PlacedBuilding>()) {
                            bm.selectedBuilding = {};
                        }
                    }
                }

                // Update highlight state on all placed buildings
                placedQuery.each([&](flecs::entity e, PlacedBuilding& pb) {
                    const bool hl = (e == bm.hoveredBuilding) || (e == bm.selectedBuilding);
                    applyBuildingHighlight(pb, hl);
                });

                // Press 'X' to demolish selected/hovered building into dynamic Jolt debris!
                if (!blockKey && input.wasKeyPressedThisFrame(Lu::KeyCode::keyX)) {
                    flecs::entity target = bm.selectedBuilding.is_alive() ? bm.selectedBuilding : bm.hoveredBuilding;
                    if (target.is_alive()) {
                        collapseBuildingIntoDebris(w, bm, target);
                    }
                }
            });

        // ---------------------------------------------------------------------
        // System 2 (OnUpdate): Advance Construction Sites & Rising Animation
        // ---------------------------------------------------------------------
        world.system<PlacedBuilding>("StrategyConstructionProgress")
            .kind(flecs::OnUpdate)
            .each([](flecs::iter& it, size_t, PlacedBuilding& pb) {
                if (!pb.underConstruction) return;
                flecs::world w = it.world();
                const auto* gs = w.try_get<StrategyGameState>();
                const float dt = gs ? gs->effectiveDt(it.delta_time()) : it.delta_time();
                if (dt <= 0.0f) return;

                if (pb.autoBuildPreview && pb.buildSeconds > 0.01f) {
                    pb.buildProgress = std::min(1.0f, pb.buildProgress + dt / pb.buildSeconds);
                    pb.hp = pb.maxHp * (0.25f + 0.75f * pb.buildProgress);
                }

                if (pb.buildProgress >= 1.0f) {
                    if (auto* bm = w.try_get_mut<BuildingManagerState>()) {
                        finalizeBuildingConstruction(w, *bm, pb);
                    }
                    return;
                }

                // Animate rising construction visual
                const float yFactor = 0.25f + 0.75f * pb.buildProgress;
                for (auto& part : pb.visualParts) {
                    if (!part.transformEntity.is_alive()) continue;
                    if (auto* tr = part.transformEntity.try_get_mut<Lu::Component::Transform>()) {
                        const glm::vec3 localOff(part.localOffset.x, part.localOffset.y * yFactor, part.localOffset.z);
                        tr->position = pb.basePosition + pb.rotation * localOff;
                        tr->scale    = glm::vec3(part.baseScale.x, part.baseScale.y * yFactor, part.baseScale.z);
                    }
                }
            });

        // ---------------------------------------------------------------------
        // System 3 (OnUpdate): Expire & Clean Up Collapsed Dynamic Debris
        // ---------------------------------------------------------------------
        world.system<BuildingDebrisPiece>("StrategyDebrisLifetime")
            .kind(flecs::OnUpdate)
            .each([](flecs::iter& it, size_t idx, BuildingDebrisPiece& debris) {
                debris.remainingSeconds -= it.delta_time();
                if (debris.remainingSeconds <= 0.0f) {
                    if (debris.meshChild.is_alive()) {
                        debris.meshChild.remove<Lu::Component::Mesh>();
                        debris.meshChild.destruct();
                    }
                    it.entity(idx).destruct();
                }
            });
    }
};

} // namespace Strategy
