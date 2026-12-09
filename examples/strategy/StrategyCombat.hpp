#pragma once

#include "StrategyCore.hpp"
#include "StrategyCamera.hpp"
#include "StrategyUnits.hpp"
#include "StrategyBuildings.hpp"
#include "StrategyEconomy.hpp"

#include "AIComponents.hpp"
#include "AITactics.hpp"
#include "UITheme.hpp"
#include "component/Mesh2D.hpp"
#include "component/Transform2D.hpp"
#include "component/Transform2DGpu.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace Strategy {

struct CombatComponent {
    flecs::entity targetEntity{};
    bool          attackMoveActive{false};
    glm::vec3     attackMoveGoal{0.0f};
    float         attackCooldown{0.0f};
    float         attackInterval{1.15f};
    float         animReturnTimer{0.0f}; // returns from Slash/Shoot/Hit/Wave back to Locomotion
    float         rallyBuffTimer{0.0f};  // > 0 grants +25% dmg & +20% speed
    float         rallyCooldown{0.0f};   // Commander active ability cooldown
    bool          dying{false};
    float         deathTimer{0.0f};
};

struct WatchtowerComponent {
    float fireCooldown{0.0f};
    float fireInterval{0.95f};
    float range{16.5f};
    float damage{22.0f};
};

struct StrategyProjectile {
    Faction       sourceFaction{Faction::Player};
    flecs::entity targetEntity{};
    glm::vec3     lastTargetPos{0.0f};
    float         speed{26.0f};
    float         damage{14.0f};
    float         lifetime{3.0f};
    flecs::entity meshChild{};
};

struct RallyRingEffect {
    float         elapsed{0.0f};
    float         duration{0.85f};
    float         maxRadius{14.0f};
    glm::vec3     origin{0.0f};
    flecs::entity meshChild{};
};

struct WorldHpBarSlot {
    flecs::entity bgT{};
    flecs::entity bgM{};
    flecs::entity fillT{};
    flecs::entity fillM{};
};

struct StrategyCombatState {
    bool                        attackMoveCursorMode{false}; // 'A' pressed, awaiting LMB
    uint32_t                    unitsKilled[3]{0, 0, 0};
    uint32_t                    unitsLost[3]{0, 0, 0};
    uint32_t                    buildingsRazed[3]{0, 0, 0};
    float                       underAttackAlertCooldown{0.0f};
    std::vector<WorldHpBarSlot> hpBars{};
};

inline bool isEntityAliveTarget(flecs::entity e) {
    if (!e.is_alive()) return false;
    if (const auto* cc = e.try_get<CombatComponent>(); cc && cc->dying) return false;
    if (const auto* su = e.try_get<StrategyUnit>()) return su->hp > 0.0f;
    if (const auto* pb = e.try_get<PlacedBuilding>()) return pb->hp > 0.0f;
    return false;
}

inline glm::vec3 getTargetWorldPos(flecs::entity e) {
    if (!e.is_alive()) return glm::vec3(0.0f);
    if (const auto* pb = e.try_get<PlacedBuilding>()) return pb->basePosition;
    if (const auto* tr = e.try_get<Lu::Component::Transform>()) return tr->position;
    return glm::vec3(0.0f);
}

inline float getTargetExtraRadius(flecs::entity e) {
    if (!e.is_alive()) return 0.5f;
    if (const auto* pb = e.try_get<PlacedBuilding>()) {
        return std::max(pb->boxHalfExtents.x, pb->boxHalfExtents.z) + 0.45f;
    }
    if (const auto* su = e.try_get<StrategyUnit>()) {
        return getArchetypeSpec(su->archetype).capsuleRadius + 0.35f;
    }
    return 0.5f;
}

inline Faction getEntityFaction(flecs::entity e) {
    if (!e.is_alive()) return Faction::Neutral;
    if (const auto* su = e.try_get<StrategyUnit>()) return su->faction;
    if (const auto* pb = e.try_get<PlacedBuilding>()) return pb->faction;
    return Faction::Neutral;
}

inline void applyDamageToTarget(
    flecs::world& world,
    Faction attackerFaction,
    flecs::entity target,
    float damage)
{
    if (!target.is_alive() || damage <= 0.0f) return;

    auto* cs = world.try_get_mut<StrategyCombatState>();

    // Case 1: Unit target
    if (auto* su = target.try_get_mut<StrategyUnit>()) {
        auto* cc = target.try_get_mut<CombatComponent>();
        if (cc && cc->dying) return;

        su->hp = std::max(0.0f, su->hp - damage);

        // Notify Player if their unit is under attack (throttled every 12s)
        if (su->faction == Faction::Player && cs && cs->underAttackAlertCooldown <= 0.0f) {
            cs->underAttackAlertCooldown = 12.0f;
            if (auto* gs = world.try_get_mut<StrategyGameState>()) {
                const glm::vec3 pos = getTargetWorldPos(target);
                gs->pushAlert("Under Attack!", "Click to defend your forces", pos, true, 3u);
            }
        }

        if (su->hp <= 0.0f) {
            if (cs) {
                cs->unitsLost[static_cast<size_t>(su->faction) % 3u]++;
                cs->unitsKilled[static_cast<size_t>(attackerFaction) % 3u]++;
            }
            if (cc) {
                cc->dying        = true;
                cc->deathTimer   = 2.0f;
                cc->targetEntity = {};
            }
            // Disable collision, nav, and perception so dead unit doesn't block or get targeted
            if (target.has<Lu::Component::NavTarget>())        target.remove<Lu::Component::NavTarget>();
            if (target.has<Lu::Component::NavAgent>())         target.remove<Lu::Component::NavAgent>();
            if (target.has<Lu::Component::AIPerceivable>())    target.remove<Lu::Component::AIPerceivable>();
            if (target.has<Lu::Component::CharacterCapsule>()) target.remove<Lu::Component::CharacterCapsule>();

            // Hide rings
            if (const auto* m = target.try_get<UnitMarkers>()) {
                if (m->factionRing.is_alive())   if (auto* t = m->factionRing.try_get_mut<Lu::Component::Transform>())   t->scale = glm::vec3(0.0f);
                if (m->selectionRing.is_alive()) if (auto* t = m->selectionRing.try_get_mut<Lu::Component::Transform>()) t->scale = glm::vec3(0.0f);
            }
            // Play Death clip
            if (auto* anim = target.try_get_mut<Lu::Component::AnimationStateMachine>()) {
                if (const auto* drv = target.try_get<UnitAnimDriver>()) {
                    anim->setState(drv->deathState, true);
                }
            }
        } else {
            // Brief hit reaction if not currently mid-swing
            if (cc && cc->animReturnTimer <= 0.05f) {
                if (auto* anim = target.try_get_mut<Lu::Component::AnimationStateMachine>()) {
                    if (const auto* drv = target.try_get<UnitAnimDriver>()) {
                        anim->crossFade(drv->hitState, 0.08f);
                        cc->animReturnTimer = 0.35f;
                    }
                }
            }
        }
        return;
    }

    // Case 2: Building target
    if (auto* pb = target.try_get_mut<PlacedBuilding>()) {
        pb->hp = std::max(0.0f, pb->hp - damage);

        if (pb->faction == Faction::Player && cs && cs->underAttackAlertCooldown <= 0.0f) {
            cs->underAttackAlertCooldown = 12.0f;
            if (auto* gs = world.try_get_mut<StrategyGameState>()) {
                gs->pushAlert("Base Under Siege!", std::string(buildingTypeName(pb->type)) + " is taking fire",
                              pb->basePosition, true, 3u);
            }
        }

        if (pb->hp <= 0.0f) {
            if (cs) cs->buildingsRazed[static_cast<size_t>(attackerFaction) % 3u]++;
            if (auto* bm = world.try_get_mut<BuildingManagerState>()) {
                collapseBuildingIntoDebris(world, *bm, target);
            }
        }
    }
}

inline void spawnCombatProjectile(
    flecs::world& world,
    Faction sourceFaction,
    const glm::vec3& startPos,
    flecs::entity targetEnt,
    float damage,
    float speed = 26.0f)
{
    const auto sphMesh   = world.lookup(kMeshSphere);
    const auto solidPipe = world.lookup(kPipeSolid);
    if (!sphMesh.is_alive() || !solidPipe.is_alive()) return;

    const glm::vec3 col = (sourceFaction == Faction::Player)
        ? glm::vec3(0.32f, 0.88f, 1.00f)
        : glm::vec3(1.00f, 0.42f, 0.16f);

    Lu::Component::Transform tr{};
    tr.position = startPos;
    tr.scale    = glm::vec3(0.16f, 0.16f, 0.34f);

    flecs::entity root = world.entity()
        .set<Lu::Component::Transform>(tr)
        .add<Lu::Component::TransformGpu>();

    flecs::entity meshChild = world.entity()
        .set(flecs::Parent{root})
        .set<Lu::Component::Mesh>({.mesh = sphMesh, .pipeline = solidPipe})
        .set<Lu::Component::Material>(makeSolidMaterial(col, 0.2f, 0.1f, col * 1.4f));

    root.set<StrategyProjectile>({
        .sourceFaction = sourceFaction,
        .targetEntity  = targetEnt,
        .lastTargetPos = getTargetWorldPos(targetEnt) + glm::vec3(0.0f, 0.9f, 0.0f),
        .speed         = speed,
        .damage        = damage,
        .lifetime      = 2.5f,
        .meshChild     = meshChild
    });
}

// Triggers Commander's active Royal Rally Aura (+25% dmg, +20% speed for 8s within 14m)
inline bool triggerCommanderRallyAura(flecs::world& world, Faction faction) {
    flecs::entity cmdr{};
    world.each([&](flecs::entity e, const StrategyUnit& su, const CombatComponent& cc) {
        if (!cmdr.is_alive() && su.faction == faction && su.archetype == UnitArchetype::Commander &&
            !cc.dying && cc.rallyCooldown <= 0.0f) {
            cmdr = e;
        }
    });
    if (!cmdr.is_alive()) return false;

    const auto* tr = cmdr.try_get<Lu::Component::Transform>();
    auto* cc       = cmdr.try_get_mut<CombatComponent>();
    if (!tr || !cc) return false;

    cc->rallyCooldown   = 16.0f;
    cc->animReturnTimer = 0.95f;
    if (auto* anim = cmdr.try_get_mut<Lu::Component::AnimationStateMachine>()) {
        if (const auto* drv = cmdr.try_get<UnitAnimDriver>()) {
            anim->setState(drv->waveState, true);
        }
    }

    const glm::vec3 origin = tr->position;
    const auto* gsRead = world.try_get<StrategyGameState>();
    const float auraRadius = 14.0f + ((faction == Faction::Player && gsRead) ? gsRead->playerMods.rallyRadiusBonus : 0.0f);
    const bool  heals      = (faction == Faction::Player && gsRead) && gsRead->playerMods.rallyHeals;

    // Buff all nearby friendly units
    world.each([&](flecs::entity, StrategyUnit& su, const Lu::Component::Transform& utr, CombatComponent& ucc) {
        if (su.faction != faction || ucc.dying) return;
        const float d = glm::length(glm::vec2(utr.position.x - origin.x, utr.position.z - origin.z));
        if (d <= auraRadius) {
            ucc.rallyBuffTimer = 8.0f;
            if (heals) su.hp = std::min(su.maxHp, su.hp + 25.0f);
        }
    });

    // Spawn expanding gold OIT shockwave ring
    const auto cylMesh   = world.lookup(kMeshCylinder);
    const auto ghostPipe = world.lookup(kPipeGhost);
    if (cylMesh.is_alive() && ghostPipe.is_alive()) {
        Lu::Component::Transform rt{};
        rt.position = origin + glm::vec3(0.0f, 0.16f, 0.0f);
        rt.scale    = glm::vec3(1.0f, 0.04f, 1.0f);
        flecs::entity ringRoot = world.entity()
            .set<Lu::Component::Transform>(rt)
            .add<Lu::Component::TransformGpu>();
        flecs::entity ringMesh = world.entity()
            .set(flecs::Parent{ringRoot})
            .set<Lu::Component::Mesh>({.mesh = cylMesh, .pipeline = ghostPipe})
            .set<Lu::Component::Material>(makeGhostMaterial(glm::vec3(1.0f, 0.84f, 0.24f), 0.55f, 0.65f));
        ringRoot.set<RallyRingEffect>({
            .elapsed   = 0.0f,
            .duration  = 0.85f,
            .maxRadius = auraRadius,
            .origin    = origin,
            .meshChild = ringMesh
        });
    }

    if (faction == Faction::Player) {
        if (auto* gs = world.try_get_mut<StrategyGameState>()) {
            gs->rallyUsedEver = true;
            gs->pushAlert("Royal Rally!", heals ? "+25% Dmg, +20% Spd & +25 HP!" : "+25% Damage & +20% Speed for 8s", origin, true, 1u);
        }
    }
    Lu::AI::emitNoise(world, origin, 22.0f, 0.9f, cmdr);
    return true;
}

inline flecs::entity findNearestHostile(
    flecs::world world,
    Faction myFaction,
    const glm::vec3& origin,
    float maxRange)
{
    flecs::entity best{};
    float bestDistSq = maxRange * maxRange;

    // Prefer hostile units first
    world.each([&](flecs::entity e, const StrategyUnit& su, const Lu::Component::Transform& tr) {
        if (su.faction == myFaction || su.faction == Faction::Neutral || su.hp <= 0.0f) return;
        if (const auto* cc = e.try_get<CombatComponent>(); cc && cc->dying) return;
        const glm::vec2 d(tr.position.x - origin.x, tr.position.z - origin.z);
        const float dSq = glm::dot(d, d);
        if (dSq < bestDistSq) {
            bestDistSq = dSq;
            best = e;
        }
    });
    if (best.is_alive()) return best;

    // Fallback to hostile buildings
    world.each([&](flecs::entity e, const PlacedBuilding& pb) {
        if (pb.faction == myFaction || pb.faction == Faction::Neutral || pb.hp <= 0.0f) return;
        const glm::vec2 d(pb.basePosition.x - origin.x, pb.basePosition.z - origin.z);
        const float dSq = glm::dot(d, d);
        if (dSq < bestDistSq) {
            bestDistSq = dSq;
            best = e;
        }
    });
    return best;
}

struct StrategyCombatModule {
    explicit StrategyCombatModule(flecs::world& world) {
        world.component<CombatComponent>();
        world.component<WatchtowerComponent>();
        world.component<StrategyProjectile>();
        world.component<RallyRingEffect>();
        world.component<StrategyCombatState>().add(flecs::Singleton);

        // ---------------------------------------------------------------------
        // 1. Initialize CombatState + Pooled Floating 2D World Health Bars
        // ---------------------------------------------------------------------
        StrategyCombatState csInit{};
        if (const auto* theme = Lu::UI::Style::tryGetTheme(world)) {
            constexpr size_t kHpPool = 60u;
            csInit.hpBars.reserve(kHpPool);
            for (size_t i = 0; i < kHpPool; ++i) {
                Lu::Component::Transform2D bt{};
                bt.position  = {-200.f, -200.f};
                bt.scale     = {0.f, 0.f};
                bt.positionZ = Lu::UI::Layer::HUD - 4u;
                auto bgT = world.entity().set<Lu::Component::Transform2D>(bt).add<Lu::Component::Transform2DGpu>();
                auto bgM = world.entity().set(flecs::Parent{bgT}).set<Lu::Component::Mesh2D>({
                    .mesh     = theme->quadMesh,
                    .pipeline = theme->crispSurfacePipeline,
                    .color    = Lu::UI::srgb(0.06f, 0.07f, 0.09f, 0.92f)
                });

                Lu::Component::Transform2D ft = bt;
                ft.positionZ = Lu::UI::Layer::HUD - 2u;
                auto fillT = world.entity().set<Lu::Component::Transform2D>(ft).add<Lu::Component::Transform2DGpu>();
                auto fillM = world.entity().set(flecs::Parent{fillT}).set<Lu::Component::Mesh2D>({
                    .mesh     = theme->quadMesh,
                    .pipeline = theme->crispSurfacePipeline,
                    .color    = Lu::UI::srgb(0.24f, 0.88f, 0.40f, 1.0f)
                });
                csInit.hpBars.push_back({bgT, bgM, fillT, fillM});
            }
        }
        world.set<StrategyCombatState>(std::move(csInit));

        // ---------------------------------------------------------------------
        // 2. Attach CombatComponent + AIModule Vision/Hearing/Squad to Units
        // ---------------------------------------------------------------------
        auto attachCombat = [](flecs::entity e, const StrategyUnit& su) {
            if (!e.has<CombatComponent>()) {
                CombatComponent cc{};
                cc.attackInterval = (su.archetype == UnitArchetype::Marksman) ? 1.25f
                                  : (su.archetype == UnitArchetype::Commander) ? 0.95f : 1.10f;
                e.set<CombatComponent>(cc);
            }
            if (su.archetype != UnitArchetype::Villager && !e.has<Lu::Component::AIVisionSensor>()) {
                const uint32_t enemyFac = (su.faction == Faction::Player)
                    ? static_cast<uint32_t>(Faction::Enemy)
                    : static_cast<uint32_t>(Faction::Player);
                const float sightRange = (su.archetype == UnitArchetype::Marksman) ? 17.5f : 14.5f;
                e.set<Lu::Component::AIVisionSensor>({
                    .range         = sightRange,
                    .fovDegrees    = 260.0f, // Wide tactical awareness
                    .eyeOffset     = {0.0f, 1.35f, 0.0f},
                    .loseSightTime = 3.0f,
                    .gainRate      = 5.0f,
                    .decayRate     = 0.8f,
                    .factionMask   = (1u << enemyFac),
                    .losCheck      = true
                })
                .set<Lu::Component::AIHearingSensor>({
                    .range       = 18.0f,
                    .minLoudness = 0.25f,
                    .memoryTime  = 4.0f
                })
                .set<Lu::Component::AISquadMember>({
                    .squadId       = static_cast<uint32_t>(su.faction),
                    .alertRadius   = 18.0f,
                    .alertCooldown = 3.0f
                });
            }
        };
        world.each<const StrategyUnit>(attachCombat);
        world.observer<const StrategyUnit>("AttachCombatOnSpawn")
            .event(flecs::OnSet)
            .each(attachCombat);

        // Attach WatchtowerComponent to all Watchtowers
        auto attachTower = [](flecs::entity e, const PlacedBuilding& pb) {
            if (pb.type == BuildingType::Watchtower && !e.has<WatchtowerComponent>()) {
                e.set<WatchtowerComponent>({});
            }
        };
        world.each<const PlacedBuilding>(attachTower);
        world.observer<const PlacedBuilding>("AttachWatchtowerOnSpawn")
            .event(flecs::OnSet)
            .each(attachTower);

        // ---------------------------------------------------------------------
        // 3. System 1 (OnUpdate): Player Combat Commands (RMB Enemy, 'A' Attack-Move, 'F' Rally)
        // ---------------------------------------------------------------------
        world.system<StrategyCombatState, const StrategyGameState, const CursorWorldState, const Lu::Component::InputState>("StrategyCombatOrders")
            .kind(flecs::OnUpdate)
            .each([](flecs::iter& it, size_t, StrategyCombatState& cs, const StrategyGameState& gs,
                     const CursorWorldState& cw, const Lu::Component::InputState& input) {
                flecs::world w = it.world();
                if (cs.underAttackAlertCooldown > 0.0f) {
                    cs.underAttackAlertCooldown = std::max(0.0f, cs.underAttackAlertCooldown - it.delta_time());
                }

                // 'F' triggers Commander Royal Rally Aura
                if (!cw.keyboardBlockedByUI && input.wasKeyPressedThisFrame(Lu::KeyCode::keyF)) {
                    triggerCommanderRallyAura(w, Faction::Player);
                }

                if (cw.pointerBlockedByUI || gs.buildModeActive || !cw.valid) return;
                const auto* sel = w.try_get<SquadSelectionState>();
                if (!sel || sel->selectedUnits.empty()) return;

                // Right-click on Enemy Unit or Enemy Building -> Focus Attack!
                if (input.wasMouseButtonPressedThisFrame(Lu::MouseButton::mouseRight)) {
                    if (cw.hitEntity.is_alive() && getEntityFaction(cw.hitEntity) == Faction::Enemy &&
                        isEntityAliveTarget(cw.hitEntity)) {
                        for (auto u : sel->selectedUnits) {
                            if (!u.is_alive()) continue;
                            if (auto* cc = u.try_get_mut<CombatComponent>()) {
                                cc->targetEntity     = cw.hitEntity;
                                cc->attackMoveActive = false;
                            }
                        }
                        return;
                    }

                    // Shift + Right-Click on ground -> Attack-Move!
                    if (input.isKeyDown(Lu::KeyCode::keyShift)) {
                        const glm::vec3 goal(cw.worldPoint.x, kFloorTopY, cw.worldPoint.z);
                        for (auto u : sel->selectedUnits) {
                            if (!u.is_alive()) continue;
                            if (auto* cc = u.try_get_mut<CombatComponent>()) {
                                cc->targetEntity     = {};
                                cc->attackMoveActive = true;
                                cc->attackMoveGoal   = goal;
                            }
                        }
                        return;
                    }

                    // Normal Right-Click on ground -> disengage explicit target (move order takes priority)
                    for (auto u : sel->selectedUnits) {
                        if (!u.is_alive()) continue;
                        if (auto* cc = u.try_get_mut<CombatComponent>()) {
                            cc->targetEntity     = {};
                            cc->attackMoveActive = false;
                        }
                    }
                }
            });

        // ---------------------------------------------------------------------
        // 4. System 2 (OnUpdate): Unit Combat Execution, Auto-Aggro, Rally Buff & Deaths
        // ---------------------------------------------------------------------
        world.system<const StrategyGameState>("StrategyCombatTick")
            .kind(flecs::OnUpdate)
            .each([](flecs::iter& it, size_t, const StrategyGameState& gs) {
                flecs::world w = it.world();
                const float dt = gs.effectiveDt(it.delta_time());
                if (dt <= 0.0f) return;

                struct PendingMeleeHit { Faction attackerFac; flecs::entity target; float dmg; glm::vec3 pos; };
                struct PendingShot     { Faction attackerFac; glm::vec3 origin; flecs::entity target; float dmg; };
                std::vector<PendingMeleeHit> pendingMelee;
                std::vector<PendingShot>     pendingShots;
                std::vector<flecs::entity>   deadUnitsToRemove;

                w.each([&](flecs::entity e, StrategyUnit& su, CombatComponent& cc, const Lu::Component::Transform& tr) {
                    // Handle dying units
                    if (cc.dying) {
                        cc.deathTimer -= dt;
                        if (cc.deathTimer <= 0.0f) deadUnitsToRemove.push_back(e);
                        return;
                    }

                    // Cooldowns & buffs
                    if (cc.attackCooldown > 0.0f)  cc.attackCooldown  = std::max(0.0f, cc.attackCooldown - dt);
                    if (cc.rallyCooldown > 0.0f)   cc.rallyCooldown   = std::max(0.0f, cc.rallyCooldown - dt);
                    if (cc.rallyBuffTimer > 0.0f)  cc.rallyBuffTimer  = std::max(0.0f, cc.rallyBuffTimer - dt);

                    // Apply Rally Aura + Tech/Policy speed boost
                    const float baseSpeed = getArchetypeSpec(su.archetype).moveSpeed * gs.simSpeed;
                    const float techSpd   = (su.faction == Faction::Player) ? gs.playerMods.unitSpeedMult : 1.0f;
                    const float boosted   = baseSpeed * techSpd * (cc.rallyBuffTimer > 0.0f ? 1.20f : 1.0f);
                    if (auto* na = e.try_get_mut<Lu::Component::NavAgent>()) na->maxSpeed = boosted;
                    if (auto* cap = e.try_get_mut<Lu::Component::CharacterCapsule>()) cap->maxRunSpeed = boosted;

                    // Return one-shot animations (Slash/Shoot/Hit/Wave) cleanly back to Locomotion
                    if (cc.animReturnTimer > 0.0f) {
                        cc.animReturnTimer -= dt;
                        if (cc.animReturnTimer <= 0.0f) {
                            if (auto* anim = e.try_get_mut<Lu::Component::AnimationStateMachine>()) {
                                if (const auto* drv = e.try_get<UnitAnimDriver>()) {
                                    anim->crossFade(drv->locomotionState, 0.15f);
                                }
                            }
                        }
                    }

                    // Clear dead targets
                    if (cc.targetEntity.is_alive() && !isEntityAliveTarget(cc.targetEntity)) {
                        cc.targetEntity = {};
                    }

                    // Auto-Aggro for military units (when idle or on Attack-Move)
                    if (!cc.targetEntity.is_alive() && su.archetype != UnitArchetype::Villager) {
                        const bool isMovingWithoutAggro = e.has<Lu::Component::NavMoving>() && !cc.attackMoveActive;
                        if (!isMovingWithoutAggro) {
                            // First check AIModule perception (AIPerceives relation from AIVisionSensor)
                            flecs::entity sensed{};
                            float bestDistSq = 1e12f;
                            e.each<Lu::Component::AIPerceives>([&](flecs::entity tgt) {
                                if (!isEntityAliveTarget(tgt) || getEntityFaction(tgt) == su.faction) return;
                                const glm::vec3 tp = getTargetWorldPos(tgt);
                                const glm::vec2 d(tp.x - tr.position.x, tp.z - tr.position.z);
                                const float dSq = glm::dot(d, d);
                                if (dSq < bestDistSq) { bestDistSq = dSq; sensed = tgt; }
                            });
                            if (!sensed.is_alive()) {
                                const float scanRange = (su.archetype == UnitArchetype::Marksman) ? 15.0f : 11.5f;
                                sensed = findNearestHostile(w, su.faction, tr.position, scanRange);
                            }
                            if (sensed.is_alive()) {
                                cc.targetEntity = sensed;
                                Lu::AI::emitSquadAlert(e, getTargetWorldPos(sensed), sensed);
                            } else if (cc.attackMoveActive && !e.has<Lu::Component::NavMoving>()) {
                                const float dGoal = glm::length(glm::vec2(cc.attackMoveGoal.x - tr.position.x,
                                                                          cc.attackMoveGoal.z - tr.position.z));
                                if (dGoal > 1.5f) {
                                    e.set<Lu::Component::NavTarget>(
                                        Lu::Component::NavTarget::toPoint(cc.attackMoveGoal, 0.0f, 0.8f));
                                } else {
                                    cc.attackMoveActive = false;
                                }
                            }
                        }
                    }

                    if (!cc.targetEntity.is_alive()) return;

                    // Engage current target
                    const glm::vec3 tgtPos = getTargetWorldPos(cc.targetEntity);
                    const float bonusRng   = (su.faction == Faction::Player && su.archetype == UnitArchetype::Marksman)
                                           ? gs.playerMods.marksmanRangeBonus : 0.0f;
                    const float effRange   = su.attackRange + bonusRng + getTargetExtraRadius(cc.targetEntity);
                    const glm::vec2 delta(tgtPos.x - tr.position.x, tgtPos.z - tr.position.z);
                    const float dist = glm::length(delta);

                    if (dist > effRange) {
                        // Chase target via DetourCrowd NavTarget
                        if (cc.targetEntity.has<PlacedBuilding>()) {
                            const glm::vec3 rimPt = computeApproachPoint(tr.position, tgtPos, getTargetExtraRadius(cc.targetEntity) + 0.35f);
                            e.set<Lu::Component::NavTarget>(Lu::Component::NavTarget::toPoint(rimPt, 0.0f, 0.5f));
                        } else {
                            e.set<Lu::Component::NavTarget>(Lu::Component::NavTarget::toEntity(cc.targetEntity, effRange * 0.82f, 0.0f));
                        }
                    } else {
                        // In attack range: stop & face target
                        if (e.has<Lu::Component::NavTarget>()) e.remove<Lu::Component::NavTarget>();
                        if (auto* cap = e.try_get_mut<Lu::Component::CharacterCapsule>()) {
                            cap->stop();
                            if (dist > 0.05f) cap->yaw = std::atan2(delta.x, delta.y);
                        }

                        if (cc.attackCooldown <= 0.0f) {
                            cc.attackCooldown = cc.attackInterval;
                            float dmg = su.attackDamage * (cc.rallyBuffTimer > 0.0f ? 1.25f : 1.0f);
                            if (su.faction == Faction::Player) {
                                if (su.archetype == UnitArchetype::Footman)  dmg *= gs.playerMods.footmanDmgMult;
                                if (su.archetype == UnitArchetype::Marksman) dmg *= gs.playerMods.marksmanDmgMult;
                                if (cc.targetEntity.has<PlacedBuilding>())   dmg *= gs.playerMods.siegeDmgMult;
                            }

                            if (su.archetype == UnitArchetype::Marksman) {
                                if (auto* anim = e.try_get_mut<Lu::Component::AnimationStateMachine>()) {
                                    if (const auto* drv = e.try_get<UnitAnimDriver>()) {
                                        anim->setState(drv->shootState, true);
                                        cc.animReturnTimer = 0.55f;
                                    }
                                }
                                pendingShots.push_back({su.faction, tr.position + glm::vec3(0.f, 1.15f, 0.f), cc.targetEntity, dmg});
                            } else {
                                if (auto* anim = e.try_get_mut<Lu::Component::AnimationStateMachine>()) {
                                    if (const auto* drv = e.try_get<UnitAnimDriver>()) {
                                        anim->setState(drv->slashState, true);
                                        cc.animReturnTimer = 0.55f;
                                    }
                                }
                                pendingMelee.push_back({su.faction, cc.targetEntity, dmg, tr.position});
                            }
                        }
                    }
                });

                // Watchtower auto-fire
                w.each([&](flecs::entity, const PlacedBuilding& pb, WatchtowerComponent& wt) {
                    if (pb.underConstruction || pb.hp <= 0.0f) return;
                    if (wt.fireCooldown > 0.0f) {
                        wt.fireCooldown = std::max(0.0f, wt.fireCooldown - dt);
                        return;
                    }
                    flecs::entity target = findNearestHostile(w, pb.faction, pb.basePosition, wt.range);
                    if (target.is_alive()) {
                        wt.fireCooldown = wt.fireInterval;
                        pendingShots.push_back({pb.faction, pb.basePosition + glm::vec3(0.f, 4.4f, 0.f), target, wt.damage});
                    }
                });

                // Apply melee hits & spawn ranged projectiles outside entity iteration
                for (const auto& mh : pendingMelee) {
                    applyDamageToTarget(w, mh.attackerFac, mh.target, mh.dmg);
                    Lu::AI::emitNoise(w, mh.pos, 15.0f, 0.7f);
                }
                for (const auto& sh : pendingShots) {
                    spawnCombatProjectile(w, sh.attackerFac, sh.origin, sh.target, sh.dmg);
                    Lu::AI::emitNoise(w, sh.origin, 18.0f, 0.85f);
                }

                // Cleanly destruct expired dead units & their ground rings
                for (auto u : deadUnitsToRemove) {
                    if (!u.is_alive()) continue;
                    if (const auto* m = u.try_get<UnitMarkers>()) {
                        auto destroyRing = [](flecs::entity r) {
                            if (!r.is_alive()) return;
                            std::vector<flecs::entity> kids;
                            r.children([&](flecs::entity c) { kids.push_back(c); });
                            for (auto c : kids) if (c.is_alive()) { c.remove<Lu::Component::Mesh>(); c.destruct(); }
                            r.destruct();
                        };
                        destroyRing(m->factionRing);
                        destroyRing(m->selectionRing);
                    }
                    u.destruct();
                }
            });

        // ---------------------------------------------------------------------
        // 5. System 3 (OnUpdate): Projectile Flight, Impacts & Rally Shockwave Ring
        // ---------------------------------------------------------------------
        world.system<const StrategyGameState>("StrategyProjectileAndVfxTick")
            .kind(flecs::OnUpdate)
            .each([](flecs::iter& it, size_t, const StrategyGameState& gs) {
                flecs::world w = it.world();
                const float dt = gs.effectiveDt(it.delta_time());
                if (dt <= 0.0f) return;

                struct PendingImpact { flecs::entity proj; flecs::entity mesh; Faction fac; flecs::entity tgt; float dmg; bool hit; };
                std::vector<PendingImpact> impacts;

                w.each([&](flecs::entity e, StrategyProjectile& pr, Lu::Component::Transform& tr) {
                    pr.lifetime -= dt;
                    if (pr.targetEntity.is_alive() && isEntityAliveTarget(pr.targetEntity)) {
                        pr.lastTargetPos = getTargetWorldPos(pr.targetEntity) + glm::vec3(0.0f, 0.9f, 0.0f);
                    }
                    const glm::vec3 toTgt = pr.lastTargetPos - tr.position;
                    const float dist = glm::length(toTgt);
                    const float step = pr.speed * dt;
                    if (dist <= step + 0.45f || pr.lifetime <= 0.0f) {
                        impacts.push_back({e, pr.meshChild, pr.sourceFaction, pr.targetEntity, pr.damage, dist <= step + 0.55f});
                    } else {
                        const glm::vec3 dir = toTgt / dist;
                        tr.position += dir * step;
                        tr.rotation = glm::quatLookAt(dir, glm::vec3(0.0f, 1.0f, 0.0f));
                    }
                });

                for (const auto& imp : impacts) {
                    if (imp.hit && imp.tgt.is_alive()) {
                        applyDamageToTarget(w, imp.fac, imp.tgt, imp.dmg);
                    }
                    if (imp.mesh.is_alive()) { imp.mesh.remove<Lu::Component::Mesh>(); imp.mesh.destruct(); }
                    if (imp.proj.is_alive()) imp.proj.destruct();
                }

                // Expanding Rally Aura Rings
                std::vector<std::pair<flecs::entity, flecs::entity>> doneRings;
                w.each([&](flecs::entity e, RallyRingEffect& rr, Lu::Component::Transform& tr) {
                    rr.elapsed += dt;
                    const float t = std::clamp(rr.elapsed / rr.duration, 0.0f, 1.0f);
                    const float r = glm::mix(1.2f, rr.maxRadius, t);
                    tr.position = rr.origin + glm::vec3(0.0f, 0.18f, 0.0f);
                    tr.scale    = glm::vec3(r, 0.03f, r);
                    if (rr.elapsed >= rr.duration) doneRings.push_back({e, rr.meshChild});
                });
                for (auto& [root, child] : doneRings) {
                    if (child.is_alive()) { child.remove<Lu::Component::Mesh>(); child.destruct(); }
                    if (root.is_alive()) root.destruct();
                }
            });

        // ---------------------------------------------------------------------
        // 6. System 4 (OnUpdate): Floating 2D World Health Bars Above Damaged/Selected Entities
        // ---------------------------------------------------------------------
        world.system<StrategyCombatState, const StrategyGameState>("StrategyWorldHealthBars")
            .kind(flecs::OnUpdate)
            .each([](flecs::iter& it, size_t, StrategyCombatState& cs, const StrategyGameState& gs) {
                if (cs.hpBars.empty() || !gs.cameraEntity.is_alive()) return;
                const auto* cam = gs.cameraEntity.try_get<RtsCamera>();
                if (!cam) return;

                flecs::world w = it.world();
                const auto* sel = w.try_get<SquadSelectionState>();
                const float winW = static_cast<float>(Lu::Core::windowWidth);
                const float winH = static_cast<float>(Lu::Core::windowHeight);

                size_t slotIdx = 0u;
                auto drawBar = [&](const glm::vec3& worldTop, float ratio, float barW, const glm::vec4& fillCol) {
                    if (slotIdx >= cs.hpBars.size()) return;
                    glm::vec2 sp{};
                    if (!cam->worldToScreen(worldTop, sp)) return;
                    if (sp.x < -40.f || sp.x > winW + 40.f || sp.y < 48.f || sp.y > winH + 20.f) return;

                    auto& sl = cs.hpBars[slotIdx++];
                    const float barH = 5.0f;
                    const float x = sp.x - barW * 0.5f;
                    const float y = sp.y - barH;
                    if (auto* bt = sl.bgT.try_get_mut<Lu::Component::Transform2D>()) {
                        bt->position = {x - 1.f, y - 1.f};
                        bt->scale    = {barW + 2.f, barH + 2.f};
                    }
                    if (auto* ft = sl.fillT.try_get_mut<Lu::Component::Transform2D>()) {
                        ft->position = {x, y};
                        ft->scale    = {std::max(1.f, barW * glm::clamp(ratio, 0.f, 1.f)), barH};
                    }
                    if (auto* fm = sl.fillM.try_get_mut<Lu::Component::Mesh2D>()) {
                        fm->color = fillCol;
                    }
                };

                // Units: show bar if damaged OR selected
                w.each([&](flecs::entity e, const StrategyUnit& su, const Lu::Component::Transform& tr) {
                    if (su.hp <= 0.0f) return;
                    const bool damaged  = su.hp < su.maxHp - 0.5f;
                    const bool selected = sel && sel->isSelected(e);
                    if (!damaged && !selected) return;
                    const float ratio = su.hp / std::max(1.f, su.maxHp);
                    const glm::vec4 col = (su.faction == Faction::Player)
                        ? Lu::UI::srgb(0.24f, 0.90f, 0.44f, 1.f)
                        : Lu::UI::srgb(0.96f, 0.26f, 0.24f, 1.f);
                    drawBar(tr.position + glm::vec3(0.0f, 2.2f, 0.0f), ratio,
                            su.archetype == UnitArchetype::Commander ? 46.f : 34.f, col);
                });

                // Buildings: show bar if damaged or under construction
                w.each([&](flecs::entity, const PlacedBuilding& pb) {
                    if (pb.hp <= 0.0f) return;
                    if (!pb.underConstruction && pb.hp >= pb.maxHp - 0.5f) return;
                    const float ratio = pb.underConstruction ? pb.buildProgress : (pb.hp / std::max(1.f, pb.maxHp));
                    const glm::vec4 col = pb.underConstruction
                        ? Lu::UI::srgb(0.96f, 0.80f, 0.26f, 1.f)
                        : (pb.faction == Faction::Player ? Lu::UI::srgb(0.26f, 0.72f, 1.0f, 1.f)
                                                         : Lu::UI::srgb(0.96f, 0.26f, 0.24f, 1.f));
                    drawBar(pb.basePosition + glm::vec3(0.0f, pb.boxHalfExtents.y * 2.0f + 0.8f, 0.0f),
                            ratio, 56.f, col);
                });

                // Hide unused pooled bars
                for (; slotIdx < cs.hpBars.size(); ++slotIdx) {
                    if (auto* bt = cs.hpBars[slotIdx].bgT.try_get_mut<Lu::Component::Transform2D>())   bt->scale = {0.f, 0.f};
                    if (auto* ft = cs.hpBars[slotIdx].fillT.try_get_mut<Lu::Component::Transform2D>()) ft->scale = {0.f, 0.f};
                }
            });
    }
};

} // namespace Strategy
