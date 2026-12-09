#pragma once

#include "Global.hpp"
#include "flecs.h"
#include "component/Material.hpp"
#include "component/Mesh.hpp"
#include "component/Transform.hpp"
#include "component/TransformGpu.hpp"
#include "PhysicsComponents.hpp"
#include "NavComponents.hpp"
#include "AIComponents.hpp"

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace Strategy {

// Battlefield geometry constants (160 x 160 playable arena, floor top at y = 0)
constexpr float kMapHalfExtent   = 80.0f;
constexpr float kCameraBoundHalf = 72.0f;
constexpr float kFloorHalfHeight = 1.0f;
constexpr float kFloorTopY       = 0.0f;

// Base spawn anchors (SW = Player, NE = Enemy AI)
constexpr glm::vec3 kPlayerBasePos{-44.0f, 0.0f,  44.0f};
constexpr glm::vec3 kEnemyBasePos { 44.0f, 0.0f, -44.0f};

// Shared asset & pipeline registry names
constexpr const char* kPipeSolid    = "MeshPipe::StrategySolid";
constexpr const char* kPipeGhost    = "MeshPipe::StrategyGhost";
constexpr const char* kPipeSkeleton = "SkeletonPipe::StrategyUnits";

constexpr const char* kMeshCube      = "Mesh::UnitCube";
constexpr const char* kMeshSphere    = "Mesh::UnitSphere";
constexpr const char* kMeshGableRoof = "Mesh::UnitGableRoof";
constexpr const char* kMeshPyramid   = "Mesh::UnitPyramid";
constexpr const char* kMeshCylinder  = "Mesh::UnitCylinder";
constexpr const char* kMeshCone      = "Mesh::UnitCone";

constexpr const char* kModelAdventurer     = "Adventurer";
constexpr const char* kModelAdventurerFile = "asset\\adventurer\\Adventurer.gltf";
constexpr const char* kModelKing           = "King";
constexpr const char* kModelKingFile       = "asset\\king\\King.gltf";

enum class Faction : uint8_t {
    Neutral = 0,
    Player  = 1,
    Enemy   = 2
};

enum class MatchPhase : uint8_t {
    Playing = 0,
    Paused  = 1,
    Victory = 2,
    Defeat  = 3
};

struct StrategyAlert {
    std::string title{};
    std::string body{};
    glm::vec3   focusPos{0.0f};
    bool        hasFocusPos{false};
    uint8_t     severity{0u}; // 0=Info, 1=Success, 2=Warning, 3=Danger
};

struct FactionModifiers {
    float woodGatherMult{1.0f};
    float goldTaxMult{1.0f};
    float scienceMult{1.0f};
    float buildingHpMult{1.0f};
    float footmanDmgMult{1.0f};
    float marksmanDmgMult{1.0f};
    float marksmanRangeBonus{0.0f};
    float unitSpeedMult{1.0f};
    float siegeDmgMult{1.0f};
    float rallyRadiusBonus{0.0f};
    bool  rallyHeals{false};
    bool  imperialWonderUnlocked{false};
};

struct StrategyGameState {
    MatchPhase phase{MatchPhase::Playing};
    float      simSpeed{1.0f};          // 0.0 = paused, 0.5, 1.0, 2.0
    double     elapsedSimSeconds{0.0};
    bool       edgePanEnabled{false};
    bool       buildModeActive{false};  // Reserves 'R'+Scroll rotation & clicks for building placement
    bool       navDebugVisible{false};  // Runtime toggle for NavDebugModule wireframe overlay
    bool       debugStripVisible{false};
    std::string currentAgeName{"SETTLEMENT"};
    FactionModifiers playerMods{};
    bool       rallyUsedEver{false};

    // Key world handles cached for cross-module lookup
    flecs::entity cameraEntity{};
    flecs::entity cursorAimEntity{};
    flecs::entity floorEntity{};
    flecs::entity navMeshEntity{};
    flecs::entity solidPipeline{};
    flecs::entity ghostPipeline{};
    flecs::entity techWindowEntity{};
    flecs::entity empireWindowEntity{};

    // Event queue drained by StrategyHudModule into UIToastStack StrategyBadges
    std::vector<StrategyAlert> pendingAlerts{};

    void pushAlert(const std::string& title, const std::string& body,
                   const glm::vec3& pos = glm::vec3(0.0f), bool hasPos = false, uint8_t severity = 0u) {
        if (pendingAlerts.size() < 16u) {
            pendingAlerts.push_back({title, body, pos, hasPos, severity});
        }
    }

    float effectiveDt(float rawDt) const {
        if (phase != MatchPhase::Playing) return 0.0f;
        return rawDt * simSpeed;
    }
};

inline std::string findSystemFont() {
    for (const auto& path : {
             "C:/Windows/Fonts/segoeui.ttf",
             "C:/Windows/Fonts/arial.ttf",
             "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
             "/usr/share/fonts/TTF/DejaVuSans.ttf"}) {
        if (std::filesystem::exists(path)) return path;
    }
    return {};
}

inline Lu::Component::Material makeSolidMaterial(
    const glm::vec3& color,
    float roughness = 0.65f,
    float metallic  = 0.05f,
    const glm::vec3& emission = glm::vec3(0.0f))
{
    Lu::Component::Material mat{};
    mat.albedo    = glm::vec4(color, 1.0f);
    mat.ambient   = glm::vec4(color * 0.24f, 1.0f);
    mat.emission  = glm::vec4(emission, 0.0f);
    mat.roughness = roughness;
    mat.metallic  = metallic;
    return mat;
}

inline Lu::Component::Material makeGhostMaterial(
    const glm::vec3& color,
    float alpha = 0.48f,
    float emissionScale = 0.22f)
{
    Lu::Component::Material mat{};
    mat.albedo    = glm::vec4(color, alpha);
    mat.ambient   = glm::vec4(color * 0.40f, 1.0f);
    mat.emission  = glm::vec4(color * emissionScale, 0.0f);
    mat.roughness = 0.35f;
    mat.metallic  = 0.05f;
    return mat;
}

inline flecs::entity spawnStaticProp(
    flecs::world& world,
    const std::string& name,
    const glm::vec3& position,
    const glm::vec3& scale,
    const glm::quat& rotation,
    flecs::entity mesh,
    flecs::entity pipeline,
    const Lu::Component::Material& material,
    bool withCollider = true,
    const glm::vec3& colliderHalfExtents = glm::vec3(0.0f),
    bool isNavSurface = false,
    flecs::entity navMesh = {})
{
    Lu::Component::Transform t{};
    t.position = position;
    t.rotation = rotation;
    t.scale    = scale;

    flecs::entity root = name.empty() ? world.entity() : world.entity(name.c_str());
    root.set<Lu::Component::Transform>(t)
        .add<Lu::Component::TransformGpu>();

    if (withCollider) {
        const glm::vec3 halfExt = glm::length(colliderHalfExtents) > 1e-4f
            ? colliderHalfExtents
            : glm::max(scale, glm::vec3(0.08f));
        root.set<Lu::Component::RigidBodyDesc>({
            .shape       = Lu::Component::ShapeKind::Box,
            .kind        = Lu::Component::BodyKind::Static,
            .halfExtents = halfExt,
            .friction    = 0.85f,
            .restitution = 0.05f,
            .layer       = Lu::Layers::STATIC_ENVIRONMENT
        });
    }

    auto meshChild = world.entity()
        .set(flecs::Parent{root})
        .set<Lu::Component::Mesh>({.mesh = mesh, .pipeline = pipeline})
        .set<Lu::Component::Material>(material);

    if (isNavSurface && navMesh.is_alive()) {
        meshChild
            .set<Lu::Component::NavSurface>({.area = Lu::NavArea::Walkable})
            .add<Lu::Component::NavMemberOf>(navMesh);
    }

    return root;
}

struct StrategyCoreModule {
    explicit StrategyCoreModule(flecs::world& world) {
        world.component<StrategyGameState>().add(flecs::Singleton);

        StrategyGameState init{};
        init.solidPipeline = world.lookup(kPipeSolid);
        init.ghostPipeline = world.lookup(kPipeGhost);
        world.set<StrategyGameState>(init);

        world.system<StrategyGameState>("StrategySimClock")
            .kind(flecs::PreUpdate)
            .each([](flecs::iter& it, size_t, StrategyGameState& gs) {
                gs.elapsedSimSeconds += static_cast<double>(gs.effectiveDt(it.delta_time()));
            });
    }
};

} // namespace Strategy
