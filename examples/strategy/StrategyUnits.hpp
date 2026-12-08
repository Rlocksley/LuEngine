#pragma once

#include "StrategyCore.hpp"
#include "StrategyCamera.hpp"

#include "CharacterCapsule.hpp"
#include "component/AnimationStateMachine.hpp"
#include "component/Skeleton.hpp"
#include "component/Material.hpp"
#include "component/Transform2D.hpp"
#include "component/Transform2DGpu.hpp"
#include "UIPanel.hpp"
#include "UITheme.hpp"

#include <GLFW/glfw3.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace Strategy {

enum class UnitArchetype : uint8_t {
    Villager  = 0,
    Footman   = 1,
    Marksman  = 2,
    Commander = 3,
    Count     = 4
};

inline const char* archetypeName(UnitArchetype a) {
    switch (a) {
        case UnitArchetype::Villager:  return "Villager";
        case UnitArchetype::Footman:   return "Footman";
        case UnitArchetype::Marksman:  return "Marksman";
        case UnitArchetype::Commander: return "Commander";
        default:                       return "Unit";
    }
}

struct UnitArchetypeSpec {
    UnitArchetype archetype;
    const char*   baseModel;
    const char*   graphName;
    float         meshScale;
    float         capsuleRadius;
    float         capsuleHalfHeight;
    float         moveSpeed;
    float         maxHp;
    float         attackDamage;
    float         attackRange;
    glm::vec3     playerTint;
    glm::vec3     enemyTint;
    float         tintStrength;
    float         roughness;
    float         metallic;
    float         emissionStrength;
};

inline const UnitArchetypeSpec& getArchetypeSpec(UnitArchetype a) {
    static const UnitArchetypeSpec kSpecs[4] = {
        // Villager (Adventurer — warm linen/cerulean vs ash/maroon)
        {
            .archetype         = UnitArchetype::Villager,
            .baseModel         = kModelAdventurer,
            .graphName         = "Strategy::AdventurerGraph",
            .meshScale         = 0.55f,
            .capsuleRadius     = 0.34f,
            .capsuleHalfHeight = 0.52f,
            .moveSpeed         = 4.6f,
            .maxHp             = 60.0f,
            .attackDamage      = 5.0f,
            .attackRange       = 1.6f,
            .playerTint        = glm::vec3(0.76f, 0.86f, 0.96f),
            .enemyTint         = glm::vec3(0.84f, 0.66f, 0.64f),
            .tintStrength      = 0.55f,
            .roughness         = 0.76f,
            .metallic          = 0.04f,
            .emissionStrength  = 0.0f
        },
        // Footman (Adventurer — steel & royal blue vs dark iron & crimson)
        {
            .archetype         = UnitArchetype::Footman,
            .baseModel         = kModelAdventurer,
            .graphName         = "Strategy::AdventurerGraph",
            .meshScale         = 0.63f,
            .capsuleRadius     = 0.38f,
            .capsuleHalfHeight = 0.58f,
            .moveSpeed         = 5.2f,
            .maxHp             = 120.0f,
            .attackDamage      = 16.0f,
            .attackRange       = 1.9f,
            .playerTint        = glm::vec3(0.24f, 0.54f, 0.96f),
            .enemyTint         = glm::vec3(0.92f, 0.22f, 0.22f),
            .tintStrength      = 0.72f,
            .roughness         = 0.36f,
            .metallic          = 0.45f,
            .emissionStrength  = 0.05f
        },
        // Marksman (Adventurer — forest-teal & gold vs burnt-amber & charcoal)
        {
            .archetype         = UnitArchetype::Marksman,
            .baseModel         = kModelAdventurer,
            .graphName         = "Strategy::AdventurerGraph",
            .meshScale         = 0.58f,
            .capsuleRadius     = 0.35f,
            .capsuleHalfHeight = 0.54f,
            .moveSpeed         = 5.5f,
            .maxHp             = 80.0f,
            .attackDamage      = 14.0f,
            .attackRange       = 12.5f,
            .playerTint        = glm::vec3(0.20f, 0.84f, 0.64f),
            .enemyTint         = glm::vec3(0.96f, 0.56f, 0.18f),
            .tintStrength      = 0.70f,
            .roughness         = 0.52f,
            .metallic          = 0.18f,
            .emissionStrength  = 0.04f
        },
        // Commander (King — sapphire & gold vs obsidian & glowing crimson)
        {
            .archetype         = UnitArchetype::Commander,
            .baseModel         = kModelKing,
            .graphName         = "Strategy::KingGraph",
            .meshScale         = 0.74f,
            .capsuleRadius     = 0.44f,
            .capsuleHalfHeight = 0.66f,
            .moveSpeed         = 5.6f,
            .maxHp             = 280.0f,
            .attackDamage      = 28.0f,
            .attackRange       = 2.2f,
            .playerTint        = glm::vec3(0.32f, 0.62f, 1.00f),
            .enemyTint         = glm::vec3(0.94f, 0.18f, 0.26f),
            .tintStrength      = 0.62f,
            .roughness         = 0.30f,
            .metallic          = 0.62f,
            .emissionStrength  = 0.14f
        }
    };
    const size_t idx = static_cast<size_t>(a) < 4 ? static_cast<size_t>(a) : 0;
    return kSpecs[idx];
}

struct StrategyUnit {
    Faction       faction{Faction::Player};
    UnitArchetype archetype{UnitArchetype::Footman};
    float         hp{100.0f};
    float         maxHp{100.0f};
    float         attackDamage{15.0f};
    float         attackRange{2.0f};
    uint32_t      unitId{0u};
};

struct UnitMoveOrder {
    glm::vec3 destination{0.0f};
    bool      active{false};
};

struct UnitAnimDriver {
    Lu::Core::ParamId speedParam{};
    Lu::Core::StateId locomotionState{};
    Lu::Core::StateId interactState{};
    Lu::Core::StateId slashState{};
    Lu::Core::StateId shootState{};
    Lu::Core::StateId waveState{};
    Lu::Core::StateId hitState{};
    Lu::Core::StateId deathState{};
};

struct UnitMarkers {
    flecs::entity factionRing{};
    flecs::entity selectionRing{};
};

struct SquadSelectionState {
    std::vector<flecs::entity>                selectedUnits{};
    std::array<std::vector<flecs::entity>, 5> controlGroups{};
    flecs::entity                             unitPrefabs[3][4]{}; // [Faction][UnitArchetype]
    uint32_t                                  nextUnitId{1u};

    // Drag-box marquee state
    bool          leftMouseDownOnWorld{false};
    bool          marqueeActive{false};
    glm::vec2     dragStartPx{0.0f};
    glm::vec2     dragCurrentPx{0.0f};
    flecs::entity marqueePanel{};

    // Double-click same-type selection
    flecs::entity lastClickedUnit{};
    double        lastClickTime{-10.0};

    // Pulsing destination beacon
    flecs::entity destinationBeacon{};
    glm::vec3     beaconPos{0.0f};
    float         beaconTimer{0.0f};

    bool isSelected(flecs::entity e) const {
        return std::find(selectedUnits.begin(), selectedUnits.end(), e) != selectedUnits.end();
    }

    void pruneDead() {
        auto eraseDead = [](std::vector<flecs::entity>& list) {
            list.erase(std::remove_if(list.begin(), list.end(),
                [](flecs::entity e) { return !e.is_alive(); }), list.end());
        };
        eraseDead(selectedUnits);
        for (auto& grp : controlGroups) eraseDead(grp);
    }
};

inline void buildStrategyAnimationGraph(const std::string& graphName, const std::string& modelName) {
    Lu::AnimationGraphBuilder(graphName, modelName)
        .clip("Idle", "Idle")
        .clip("Run", "Run")
        .blend1D("Locomotion", "speed", {{"Idle", 0.0f}, {"Run", 1.0f}})
        .clip("Interact", "Interact", true)
        .clip("SwordSlash", "Sword_Slash", false)
        .clip("GunShoot", "Gun_Shoot", false)
        .clip("Wave", "Wave", false)
        .clip("Hit", "HitRecieve", false)
        .clip("Death", "Death", false)
        .start("Locomotion")
        .build();
}

// Clones a loaded Skeleton::* prefab and applies per-archetype/faction PBR material overrides.
inline flecs::entity createUnitVariantPrefab(
    flecs::world& world,
    Faction faction,
    UnitArchetype archetype)
{
    const auto& spec = getArchetypeSpec(archetype);
    const std::string baseName = std::string("Skeleton::") + spec.baseModel;
    const flecs::entity basePrefab = world.lookup(baseName.c_str());
    if (!basePrefab.is_alive()) return {};

    const auto* baseSkel = basePrefab.try_get<Lu::Component::Skeleton>();
    if (!baseSkel) return {};

    const char* facTag = (faction == Faction::Player) ? "Player"
                       : (faction == Faction::Enemy)  ? "Enemy" : "Neutral";
    const std::string variantName = std::string("UnitPrefab::") + facTag + "_" + archetypeName(archetype);

    flecs::entity variant = world.entity(variantName.c_str())
        .add(flecs::Prefab)
        .add<Lu::Component::TransformGpu>()
        .set<Lu::Component::Skeleton>(*baseSkel);

    const glm::vec3 tint = (faction == Faction::Enemy) ? spec.enemyTint : spec.playerTint;

    uint32_t childIdx = 0;
    basePrefab.children([&](flecs::entity child) {
        const auto* sm  = child.try_get<Lu::Component::SkeletonMesh>();
        const auto* mat = child.try_get<Lu::Component::Material>();
        if (!sm || !mat) return;

        Lu::Component::Material overrideMat = *mat;
        const glm::vec3 baseCol(overrideMat.albedo);
        // Preserve very dark eyes/hair slightly more while strongly tinting armor/clothing
        const float lum = 0.299f * baseCol.r + 0.587f * baseCol.g + 0.114f * baseCol.b;
        const float mixAmt = (lum < 0.08f) ? (spec.tintStrength * 0.25f) : spec.tintStrength;
        const glm::vec3 tinted = glm::mix(baseCol, tint, mixAmt);

        overrideMat.albedo    = glm::vec4(tinted, overrideMat.albedo.a);
        overrideMat.ambient   = glm::vec4(tinted * 0.28f, 1.0f);
        overrideMat.emission  = glm::vec4(tint * spec.emissionStrength, 0.0f);
        overrideMat.roughness = spec.roughness;
        overrideMat.metallic  = spec.metallic;

        const std::string childName = variantName + "::Part_" + std::to_string(childIdx++);
        world.entity(childName.c_str())
            .child_of(variant)
            .set<Lu::Component::SkeletonMesh>(*sm)
            .set<Lu::Component::Material>(overrideMat);
    });

    return variant;
}

inline flecs::entity spawnStrategyUnit(
    flecs::world& world,
    SquadSelectionState& sel,
    Faction faction,
    UnitArchetype archetype,
    const glm::vec3& position,
    float initialYawRad = 0.0f)
{
    const auto& spec = getArchetypeSpec(archetype);
    const flecs::entity prefab = sel.unitPrefabs[static_cast<size_t>(faction)][static_cast<size_t>(archetype)];
    if (!prefab.is_alive()) return {};

    const uint32_t id = sel.nextUnitId++;
    const char* facTag = (faction == Faction::Player) ? "Player" : "Enemy";
    const std::string entityName = std::string(facTag) + "_" + archetypeName(archetype) + "_" + std::to_string(id);

    auto anim = Lu::Component::AnimationStateMachine::create(spec.graphName);
    UnitAnimDriver driver{};
    driver.speedParam      = anim.findParam("speed");
    driver.locomotionState = anim.findState("Locomotion");
    driver.interactState   = anim.findState("Interact");
    driver.slashState      = anim.findState("SwordSlash");
    driver.shootState      = anim.findState("GunShoot");
    driver.waveState       = anim.findState("Wave");
    driver.hitState        = anim.findState("Hit");
    driver.deathState      = anim.findState("Death");

    Lu::Component::Transform tr(position, initialYawRad, glm::vec3(0.0f, 1.0f, 0.0f), glm::vec3(1.0f));
    Lu::Component::MeshTransform mtr(glm::vec3(0.0f), glm::radians(180.0f), glm::vec3(0.0f, 1.0f, 0.0f), glm::vec3(spec.meshScale));

    // Create subtle ground faction ring + selection ring (OIT Cylinder)
    const auto cylMesh   = world.lookup(kMeshCylinder);
    const auto ghostPipe = world.lookup(kPipeGhost);

    const glm::vec3 facRingCol = (faction == Faction::Player)
        ? (archetype == UnitArchetype::Commander ? glm::vec3(0.98f, 0.82f, 0.25f) : glm::vec3(0.22f, 0.60f, 1.0f))
        : glm::vec3(0.95f, 0.22f, 0.22f);

    Lu::Component::Transform ringTr{};
    ringTr.position = position + glm::vec3(0.0f, 0.11f, 0.0f);
    ringTr.scale    = glm::vec3(spec.capsuleRadius * 1.65f, 0.015f, spec.capsuleRadius * 1.65f);
    flecs::entity facRing = world.entity()
        .set<Lu::Component::Transform>(ringTr)
        .add<Lu::Component::TransformGpu>();
    if (cylMesh.is_alive() && ghostPipe.is_alive()) {
        world.entity()
            .set(flecs::Parent{facRing})
            .set<Lu::Component::Mesh>({.mesh = cylMesh, .pipeline = ghostPipe})
            .set<Lu::Component::Material>(makeGhostMaterial(facRingCol, 0.34f, 0.25f));
    }

    Lu::Component::Transform selTr{};
    selTr.scale = glm::vec3(0.0f);
    flecs::entity selRing = world.entity()
        .set<Lu::Component::Transform>(selTr)
        .add<Lu::Component::TransformGpu>();
    if (cylMesh.is_alive() && ghostPipe.is_alive()) {
        world.entity()
            .set(flecs::Parent{selRing})
            .set<Lu::Component::Mesh>({.mesh = cylMesh, .pipeline = ghostPipe})
            .set<Lu::Component::Material>(makeGhostMaterial(glm::vec3(0.28f, 0.96f, 0.56f), 0.58f, 0.45f));
    }

    Lu::Component::CharacterCapsule capsule{};
    capsule.radius            = spec.capsuleRadius;
    capsule.halfHeight        = spec.capsuleHalfHeight;
    capsule.maxRunSpeed       = spec.moveSpeed;
    capsule.yaw               = initialYawRad;
    capsule.faceMoveDirection = true;

    flecs::entity unit = world.entity(entityName.c_str())
        .is_a(prefab)
        .set<Lu::Component::Transform>(tr)
        .set<Lu::Component::MeshTransform>(mtr)
        .set<Lu::Component::AnimationStateMachine>(anim)
        .set<Lu::Component::CharacterCapsule>(capsule)
        .set<StrategyUnit>({
            .faction      = faction,
            .archetype    = archetype,
            .hp           = spec.maxHp,
            .maxHp        = spec.maxHp,
            .attackDamage = spec.attackDamage,
            .attackRange  = spec.attackRange,
            .unitId       = id
        })
        .set<UnitMoveOrder>({})
        .set<UnitAnimDriver>(driver)
        .set<UnitMarkers>({.factionRing = facRing, .selectionRing = selRing})
        .add<Lu::Component::PhysicsFocus>();

    return unit;
}

// Assigns tidy oriented grid formation destinations around `targetCenter`.
inline void issueFormationMoveOrder(
    const std::vector<flecs::entity>& units,
    const glm::vec3& targetCenter)
{
    std::vector<flecs::entity> alive;
    alive.reserve(units.size());
    glm::vec3 centroid(0.0f);
    for (auto u : units) {
        if (!u.is_alive()) continue;
        if (const auto* t = u.try_get<Lu::Component::Transform>()) {
            alive.push_back(u);
            centroid += t->position;
        }
    }
    if (alive.empty()) return;
    centroid /= static_cast<float>(alive.size());

    glm::vec3 travel(targetCenter.x - centroid.x, 0.0f, targetCenter.z - centroid.z);
    glm::vec3 fwd = (glm::length(travel) > 0.25f) ? glm::normalize(travel) : glm::vec3(0.0f, 0.0f, -1.0f);
    glm::vec3 right = glm::normalize(glm::cross(fwd, glm::vec3(0.0f, 1.0f, 0.0f)));

    const size_t n = alive.size();
    const size_t cols = std::max<size_t>(1, static_cast<size_t>(std::ceil(std::sqrt(static_cast<double>(n)))));
    const size_t rows = (n + cols - 1) / cols;
    const float spacing = 2.0f;

    for (size_t i = 0; i < n; ++i) {
        const size_t r = i / cols;
        const size_t c = i % cols;
        const size_t rowCols = (r == rows - 1 && (n % cols) != 0) ? (n % cols) : cols;
        const float colOffset = (static_cast<float>(c) - 0.5f * static_cast<float>(rowCols - 1)) * spacing;
        const float rowOffset = (static_cast<float>(r) - 0.5f * static_cast<float>(rows - 1)) * spacing;

        glm::vec3 slot = targetCenter + right * colOffset - fwd * rowOffset;
        slot.x = std::clamp(slot.x, -kCameraBoundHalf, kCameraBoundHalf);
        slot.z = std::clamp(slot.z, -kCameraBoundHalf, kCameraBoundHalf);
        slot.y = kFloorTopY;

        alive[i].set<UnitMoveOrder>({.destination = slot, .active = true});
    }
}

struct StrategyUnitModule {
    explicit StrategyUnitModule(flecs::world& world) {
        world.import<Lu::Module::CharacterCapsuleModule>();

        world.component<StrategyUnit>();
        world.component<UnitMoveOrder>();
        world.component<UnitAnimDriver>();
        world.component<UnitMarkers>();
        world.component<SquadSelectionState>().add(flecs::Singleton);

        // 1. Build shared animation graphs for Adventurer & King
        buildStrategyAnimationGraph("Strategy::AdventurerGraph", kModelAdventurer);
        buildStrategyAnimationGraph("Strategy::KingGraph",       kModelKing);

        // 2. Build material-variant prefabs for Player & Enemy factions across all 4 archetypes
        SquadSelectionState selInit{};
        for (uint8_t f = 1; f <= 2; ++f) {
            const Faction fac = static_cast<Faction>(f);
            for (uint8_t a = 0; a < static_cast<uint8_t>(UnitArchetype::Count); ++a) {
                selInit.unitPrefabs[f][a] = createUnitVariantPrefab(world, fac, static_cast<UnitArchetype>(a));
            }
        }

        // 3. Create 2D drag-box marquee UIPanel (hidden by default, blockPointer = false)
        Lu::Component::UISurface marqueeSurf{};
        marqueeSurf.fill         = Lu::UI::srgb(0.24f, 0.78f, 0.98f, 0.16f);
        marqueeSurf.border       = Lu::UI::srgb(0.38f, 0.92f, 1.00f, 0.88f);
        marqueeSurf.borderWidth  = 1.8f;
        marqueeSurf.cornerRadius = 3.0f;

        selInit.marqueePanel = world.entity("StrategyMarqueeBox")
            .set<Lu::Component::Transform2D>({.position = {-500.f, -500.f}, .positionZ = Lu::UI::Layer::HUD + 40u})
            .add<Lu::Component::Transform2DGpu>()
            .set<Lu::Component::UIPanel>({
                .size            = {0.f, 0.f},
                .useThemeSurface = false,
                .glass           = false,
                .surface         = marqueeSurf,
                .blockPointer    = false
            });

        // 4. Create pulsing OIT destination beacon
        const auto cylMesh   = world.lookup(kMeshCylinder);
        const auto ghostPipe = world.lookup(kPipeGhost);
        Lu::Component::Transform beaconTr{};
        beaconTr.scale = glm::vec3(0.0f);
        selInit.destinationBeacon = world.entity("StrategyDestinationBeacon")
            .set<Lu::Component::Transform>(beaconTr)
            .add<Lu::Component::TransformGpu>();
        if (cylMesh.is_alive() && ghostPipe.is_alive()) {
            world.entity()
                .set(flecs::Parent{selInit.destinationBeacon})
                .set<Lu::Component::Mesh>({.mesh = cylMesh, .pipeline = ghostPipe})
                .set<Lu::Component::Material>(makeGhostMaterial(glm::vec3(0.25f, 0.96f, 0.58f), 0.55f, 0.45f));
        }

        // 5. Spawn Initial Player Army (SW Base) & Enemy Army (NE Base + Valley Patrol)
        // Player Commander + 4 Villagers + 4 Footmen + 3 Marksmen
        spawnStrategyUnit(world, selInit, Faction::Player, UnitArchetype::Commander, kPlayerBasePos + glm::vec3(0.0f, 0.0f, 0.0f), glm::radians(45.0f));
        for (int i = 0; i < 4; ++i) {
            spawnStrategyUnit(world, selInit, Faction::Player, UnitArchetype::Villager,
                kPlayerBasePos + glm::vec3(-4.5f + i * 2.2f, 0.0f, 4.5f), glm::radians(45.0f));
        }
        for (int i = 0; i < 4; ++i) {
            spawnStrategyUnit(world, selInit, Faction::Player, UnitArchetype::Footman,
                kPlayerBasePos + glm::vec3(3.5f + i * 2.0f, 0.0f, -3.5f - i * 0.6f), glm::radians(45.0f));
        }
        for (int i = 0; i < 3; ++i) {
            spawnStrategyUnit(world, selInit, Faction::Player, UnitArchetype::Marksman,
                kPlayerBasePos + glm::vec3(1.5f + i * 2.1f, 0.0f, -6.2f), glm::radians(45.0f));
        }

        // Enemy Commander + 3 Villagers + 4 Footmen + 3 Marksmen (NE Base)
        spawnStrategyUnit(world, selInit, Faction::Enemy, UnitArchetype::Commander, kEnemyBasePos + glm::vec3(0.0f, 0.0f, 0.0f), glm::radians(-135.0f));
        for (int i = 0; i < 3; ++i) {
            spawnStrategyUnit(world, selInit, Faction::Enemy, UnitArchetype::Villager,
                kEnemyBasePos + glm::vec3(-2.5f + i * 2.4f, 0.0f, -4.5f), glm::radians(-135.0f));
        }
        for (int i = 0; i < 4; ++i) {
            spawnStrategyUnit(world, selInit, Faction::Enemy, UnitArchetype::Footman,
                kEnemyBasePos + glm::vec3(-4.5f - i * 1.8f, 0.0f, 3.8f + i * 0.5f), glm::radians(-135.0f));
        }
        for (int i = 0; i < 3; ++i) {
            spawnStrategyUnit(world, selInit, Faction::Enemy, UnitArchetype::Marksman,
                kEnemyBasePos + glm::vec3(-2.5f - i * 2.0f, 0.0f, 6.2f), glm::radians(-135.0f));
        }

        // Small enemy vanguard scouts near the central valley so player can spot them quickly
        spawnStrategyUnit(world, selInit, Faction::Enemy, UnitArchetype::Footman,  glm::vec3( 4.0f, 0.0f, -4.0f), glm::radians(-135.0f));
        spawnStrategyUnit(world, selInit, Faction::Enemy, UnitArchetype::Marksman, glm::vec3( 6.5f, 0.0f, -6.5f), glm::radians(-135.0f));

        world.set<SquadSelectionState>(std::move(selInit));

        // ---------------------------------------------------------------------
        // System 1 (OnUpdate): Selection (Click, Double-Click, Drag-Marquee, Ctrl+1..5)
        //                      & Right-Click Formation Move Command
        // ---------------------------------------------------------------------
        auto unitQuery = world.query<const StrategyUnit, const Lu::Component::Transform>();

        world.system<SquadSelectionState, const CursorWorldState, const StrategyGameState, const Lu::Component::InputState>("StrategyUnitSelectionAndOrders")
            .kind(flecs::OnUpdate)
            .each([unitQuery](flecs::iter& it, size_t, SquadSelectionState& sel,
                              const CursorWorldState& cw, const StrategyGameState& gs,
                              const Lu::Component::InputState& input) {
                flecs::world w = it.world();
                sel.pruneDead();

                const auto* uiCtx = w.try_get<Lu::Component::UIInputContext>();
                const bool blockPointer  = cw.pointerBlockedByUI || gs.buildModeActive;
                const bool blockKeyboard = cw.keyboardBlockedByUI;
                if (gs.buildModeActive) {
                    sel.leftMouseDownOnWorld = false;
                    sel.marqueeActive        = false;
                }
                const bool ctrlDown = input.isKeyDown(static_cast<Lu::KeyCode>(GLFW_KEY_LEFT_CONTROL)) ||
                                      input.isKeyDown(static_cast<Lu::KeyCode>(GLFW_KEY_RIGHT_CONTROL));
                const bool altDown  = uiCtx && uiCtx->modifiers.alt;

                const auto* cam = gs.cameraEntity.is_alive() ? gs.cameraEntity.try_get<RtsCamera>() : nullptr;

                // ---- Control Groups (1..5) ----
                if (!blockKeyboard) {
                    const Lu::KeyCode groupKeys[5] = {
                        Lu::KeyCode::key1, Lu::KeyCode::key2, Lu::KeyCode::key3,
                        Lu::KeyCode::key4, Lu::KeyCode::key5
                    };
                    for (size_t g = 0; g < 5; ++g) {
                        if (!input.wasKeyPressedThisFrame(groupKeys[g])) continue;
                        if (ctrlDown) {
                            sel.controlGroups[g] = sel.selectedUnits;
                        } else if (!sel.controlGroups[g].empty()) {
                            sel.selectedUnits = sel.controlGroups[g];
                            // Focus camera on group centroid if Shift is held
                            if (input.isKeyDown(Lu::KeyCode::keyShift) && gs.cameraEntity.is_alive()) {
                                glm::vec3 c(0.0f);
                                size_t cnt = 0;
                                for (auto u : sel.selectedUnits) {
                                    if (const auto* t = u.try_get<Lu::Component::Transform>()) { c += t->position; ++cnt; }
                                }
                                if (cnt > 0) {
                                    if (auto* mutCam = gs.cameraEntity.try_get_mut<RtsCamera>()) {
                                        mutCam->focusOn(c / static_cast<float>(cnt));
                                    }
                                }
                            }
                        }
                    }
                    // 'S' stops selected units? No — WASD pans camera! Use 'H' (Hold/Stop) instead.
                    if (input.wasKeyPressedThisFrame(Lu::KeyCode::keyH)) {
                        for (auto u : sel.selectedUnits) {
                            if (auto* ord = u.try_get_mut<UnitMoveOrder>()) ord->active = false;
                        }
                    }
                }

                // ---- Left Mouse Press / Drag Marquee / Release ----
                if (!blockPointer && !altDown && input.wasMouseButtonPressedThisFrame(Lu::MouseButton::mouseLeft)) {
                    sel.leftMouseDownOnWorld = true;
                    sel.marqueeActive        = false;
                    sel.dragStartPx          = input.cursor.position;
                    sel.dragCurrentPx        = input.cursor.position;
                }

                if (sel.leftMouseDownOnWorld && input.isMouseButtonDown(Lu::MouseButton::mouseLeft)) {
                    sel.dragCurrentPx = input.cursor.position;
                    if (glm::length(sel.dragCurrentPx - sel.dragStartPx) > 6.0f) {
                        sel.marqueeActive = true;
                    }
                }

                if (sel.leftMouseDownOnWorld && input.wasMouseButtonReleasedThisFrame(Lu::MouseButton::mouseLeft)) {
                    sel.leftMouseDownOnWorld = false;

                    if (sel.marqueeActive && cam) {
                        // Box-select all Player units projecting inside the marquee rectangle
                        const glm::vec2 mn = glm::min(sel.dragStartPx, sel.dragCurrentPx);
                        const glm::vec2 mx = glm::max(sel.dragStartPx, sel.dragCurrentPx);
                        if (!ctrlDown) sel.selectedUnits.clear();

                        unitQuery.each([&](flecs::entity e, const StrategyUnit& su, const Lu::Component::Transform& tr) {
                            if (su.faction != Faction::Player) return;
                            glm::vec2 sp{};
                            if (cam->worldToScreen(tr.position + glm::vec3(0.0f, 0.85f, 0.0f), sp)) {
                                if (sp.x >= mn.x && sp.x <= mx.x && sp.y >= mn.y && sp.y <= mx.y) {
                                    if (!sel.isSelected(e)) sel.selectedUnits.push_back(e);
                                }
                            }
                        });
                    } else if (!blockPointer) {
                        // Single click (or Double-click same archetype)
                        flecs::entity clicked = cw.hitEntity;
                        const auto* su = (clicked.is_alive()) ? clicked.try_get<StrategyUnit>() : nullptr;
                        if (su && su->faction == Faction::Player) {
                            const double now = glfwGetTime();
                            const bool isDoubleClick = (clicked == sel.lastClickedUnit) && ((now - sel.lastClickTime) < 0.35);
                            sel.lastClickedUnit = clicked;
                            sel.lastClickTime   = now;

                            if (isDoubleClick && cam) {
                                // Select all visible player units of the same archetype
                                const UnitArchetype targetType = su->archetype;
                                if (!ctrlDown) sel.selectedUnits.clear();
                                const float winW = static_cast<float>(Lu::Core::windowWidth);
                                const float winH = static_cast<float>(Lu::Core::windowHeight);
                                unitQuery.each([&](flecs::entity e, const StrategyUnit& other, const Lu::Component::Transform& tr) {
                                    if (other.faction != Faction::Player || other.archetype != targetType) return;
                                    glm::vec2 sp{};
                                    if (cam->worldToScreen(tr.position + glm::vec3(0.0f, 0.85f, 0.0f), sp)) {
                                        if (sp.x >= 0.f && sp.x <= winW && sp.y >= 0.f && sp.y <= winH) {
                                            if (!sel.isSelected(e)) sel.selectedUnits.push_back(e);
                                        }
                                    }
                                });
                            } else {
                                if (!ctrlDown) {
                                    sel.selectedUnits.clear();
                                    sel.selectedUnits.push_back(clicked);
                                } else {
                                    auto found = std::find(sel.selectedUnits.begin(), sel.selectedUnits.end(), clicked);
                                    if (found != sel.selectedUnits.end()) sel.selectedUnits.erase(found);
                                    else sel.selectedUnits.push_back(clicked);
                                }
                            }
                        } else if (!ctrlDown) {
                            // Clicked ground or non-player entity -> deselect
                            sel.selectedUnits.clear();
                        }
                    }

                    sel.marqueeActive = false;
                }

                // Update 2D Marquee UIPanel geometry (zero-rebuild mutation of Transform2D + UIPanel size)
                if (sel.marqueePanel.is_alive()) {
                    if (sel.marqueeActive) {
                        const glm::vec2 mn = glm::min(sel.dragStartPx, sel.dragCurrentPx);
                        const glm::vec2 sz = glm::max(glm::abs(sel.dragCurrentPx - sel.dragStartPx), glm::vec2(2.0f));
                        if (auto* tr2 = sel.marqueePanel.try_get_mut<Lu::Component::Transform2D>()) {
                            tr2->position = mn;
                        }
                        if (auto* p = sel.marqueePanel.try_get_mut<Lu::Component::UIPanel>()) {
                            if (glm::length(p->size - sz) > 0.5f) {
                                p->size = sz;
                                sel.marqueePanel.add<Lu::Component::UIPanelDirty>();
                            }
                        }
                    } else {
                        if (auto* tr2 = sel.marqueePanel.try_get_mut<Lu::Component::Transform2D>()) {
                            tr2->position = {-500.f, -500.f};
                        }
                        if (auto* p = sel.marqueePanel.try_get_mut<Lu::Component::UIPanel>()) {
                            if (p->size.x > 0.f || p->size.y > 0.f) {
                                p->size = {0.f, 0.f};
                                sel.marqueePanel.add<Lu::Component::UIPanelDirty>();
                            }
                        }
                    }
                }

                // ---- Right-Click Ground Move Order ----
                if (!blockPointer && cw.valid && !sel.selectedUnits.empty() &&
                    input.wasMouseButtonPressedThisFrame(Lu::MouseButton::mouseRight)) {
                    const glm::vec3 dest(cw.worldPoint.x, kFloorTopY, cw.worldPoint.z);
                    issueFormationMoveOrder(sel.selectedUnits, dest);
                    sel.beaconPos   = dest;
                    sel.beaconTimer = 1.1f;
                }

                // ---- Update Pulsing Destination Beacon ----
                if (sel.destinationBeacon.is_alive()) {
                    if (auto* bt = sel.destinationBeacon.try_get_mut<Lu::Component::Transform>()) {
                        if (sel.beaconTimer > 0.0f) {
                            sel.beaconTimer = std::max(0.0f, sel.beaconTimer - it.delta_time());
                            const float t = sel.beaconTimer / 1.1f;
                            const float r = 0.55f + (1.0f - t) * 0.75f;
                            bt->position = sel.beaconPos + glm::vec3(0.0f, 0.14f, 0.0f);
                            bt->scale    = glm::vec3(r, 0.03f, r);
                        } else {
                            bt->scale = glm::vec3(0.0f);
                        }
                    }
                }
            });

        // ---------------------------------------------------------------------
        // System 2 (PrePhysics): Locomotion, Local Separation Steering & Animation
        // ---------------------------------------------------------------------
        flecs::entity prePhysics = world.lookup("PrePhysics");
        auto allUnitsPosQuery = world.query<const StrategyUnit, const Lu::Component::Transform>();

        world.system<Lu::Component::CharacterCapsule, Lu::Component::AnimationStateMachine,
                     const Lu::Component::Transform, UnitMoveOrder, const UnitAnimDriver, const StrategyUnit>("StrategyUnitLocomotion")
            .kind(prePhysics)
            .each([allUnitsPosQuery](flecs::iter& it, size_t idx,
                                     Lu::Component::CharacterCapsule& capsule,
                                     Lu::Component::AnimationStateMachine& anim,
                                     const Lu::Component::Transform& tr,
                                     UnitMoveOrder& order,
                                     const UnitAnimDriver& drv,
                                     const StrategyUnit& su) {
                const auto* gs = it.world().try_get<StrategyGameState>();
                const bool paused = gs && (gs->phase == MatchPhase::Paused);
                const float simSpeed = gs ? gs->simSpeed : 1.0f;

                if (paused) {
                    capsule.stop();
                    anim.speed = 0.0f;
                    return;
                }
                anim.speed = std::max(0.1f, simSpeed);
                const float baseRun = getArchetypeSpec(su.archetype).moveSpeed;
                capsule.maxRunSpeed = baseRun * simSpeed;

                if (!order.active) {
                    capsule.stop();
                } else {
                    const glm::vec3 delta(order.destination.x - tr.position.x, 0.0f,
                                          order.destination.z - tr.position.z);
                    const float dist = glm::length(delta);
                    if (dist < 0.30f) {
                        capsule.stop();
                        order.active = false;
                    } else {
                        glm::vec3 steer = delta / dist;

                        // Lightweight local separation from nearby units so squads flow smoothly
                        const flecs::entity selfEnt = it.entity(idx);
                        glm::vec3 sep(0.0f);
                        allUnitsPosQuery.each([&](flecs::entity other, const StrategyUnit&, const Lu::Component::Transform& otr) {
                            if (other == selfEnt) return;
                            glm::vec3 away(tr.position.x - otr.position.x, 0.0f, tr.position.z - otr.position.z);
                            const float d = glm::length(away);
                            if (d > 0.001f && d < 1.35f) {
                                sep += (away / d) * ((1.35f - d) / 1.35f);
                            }
                        });

                        if (glm::length(sep) > 0.01f) {
                            steer = glm::normalize(steer + sep * 0.65f);
                        }

                        capsule.setMove(steer, true);
                        capsule.yaw = std::atan2(steer.x, steer.z);
                    }
                }

                const float normSpeed = (capsule.maxRunSpeed > 0.01f)
                    ? glm::clamp(capsule.moveSpeed / (capsule.maxRunSpeed * 0.85f), 0.0f, 1.0f)
                    : 0.0f;
                anim.setParam(drv.speedParam, normSpeed);
            });

        // ---------------------------------------------------------------------
        // System 3 (OnUpdate): Sync Ground Faction & Selection Rings to Units
        // ---------------------------------------------------------------------
        world.system<const Lu::Component::Transform, const UnitMarkers, const StrategyUnit>("StrategyUnitRingSync")
            .kind(flecs::OnUpdate)
            .each([](flecs::iter& it, size_t idx, const Lu::Component::Transform& tr,
                     const UnitMarkers& markers, const StrategyUnit& su) {
                const auto* sel = it.world().try_get<SquadSelectionState>();
                const auto& spec = getArchetypeSpec(su.archetype);
                const float r = spec.capsuleRadius * 1.65f;

                if (markers.factionRing.is_alive()) {
                    if (auto* ft = markers.factionRing.try_get_mut<Lu::Component::Transform>()) {
                        ft->position = tr.position + glm::vec3(0.0f, 0.11f, 0.0f);
                        ft->scale    = glm::vec3(r, 0.015f, r);
                    }
                }

                if (markers.selectionRing.is_alive()) {
                    const bool selected = sel && sel->isSelected(it.entity(idx));
                    if (auto* st = markers.selectionRing.try_get_mut<Lu::Component::Transform>()) {
                        if (selected) {
                            st->position = tr.position + glm::vec3(0.0f, 0.15f, 0.0f);
                            st->scale    = glm::vec3(r * 1.38f, 0.015f, r * 1.38f);
                        } else {
                            st->scale = glm::vec3(0.0f);
                        }
                    }
                }
            });
    }
};

} // namespace Strategy
