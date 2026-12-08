#pragma once

#include "StrategyCore.hpp"
#include "StrategyCamera.hpp"
#include "StrategyUnits.hpp"
#include "StrategyBuildings.hpp"
#include "StrategyEconomy.hpp"
#include "NavDebugModule.hpp"

#include "UITheme.hpp"
#include "UIAnchor.hpp"
#include "UIPanel.hpp"
#include "UILabel.hpp"
#include "UIButton.hpp"
#include "UIGauge.hpp"
#include "UITextInput.hpp"
#include "UITooltip.hpp"
#include "UIStack.hpp"
#include "component/Transform2D.hpp"
#include "component/Transform2DGpu.hpp"

#include <cmath>
#include <cstdio>
#include <memory>
#include <string>

namespace Strategy {

struct Phase1HudState {
    flecs::entity clockLabel{};
    flecs::entity resourceLabel{};
    flecs::entity cameraLabel{};
    flecs::entity cursorLabel{};
    flecs::entity selectionLabel{};
    flecs::entity buildStatusLabel{};
    flecs::entity gatingLabel{};
    flecs::entity trainStatusLabel{};
    flecs::entity trainProgressGauge{};
    flecs::entity edgePanBtn{};
    flecs::entity speedBtn{};
    std::string   trainFeedbackMsg{};
    float         trainFeedbackTimer{0.0f};
};

struct StrategyPhase1HudModule {
    explicit StrategyPhase1HudModule(flecs::world& world) {
        using namespace Lu::Component;

        auto hud = std::make_shared<Phase1HudState>();

        // ---------------------------------------------------------------------
        // 1. Top Strategy Bar (StretchTop, blockPointer = true)
        // ---------------------------------------------------------------------
        auto topBar = world.entity("StrategyTopBar")
            .set<Transform2D>({.positionZ = Lu::UI::Layer::HUD + 10u})
            .add<Transform2DGpu>()
            .set(UIAnchor{.preset = UIAnchorPreset::StretchTop, .size = {0.f, 48.f}})
            .set(UIPanel{.size = {1440.f, 48.f}, .useThemeSurface = true, .glass = true, .blockPointer = true});

        world.entity("StrategyTitleLabel")
            .set(flecs::Parent{topBar})
            .set<Transform2D>({.position = {14.f, 14.f}, .positionZ = 4u})
            .add<Transform2DGpu>()
            .set(UILabel{
                .text     = "CROWN & BASTION  |  PHASE 5",
                .fontSize = 14.f,
                .color    = Lu::UI::srgb(0.95f, 0.82f, 0.42f, 1.f)
            });

        hud->clockLabel = world.entity("StrategyClockLabel")
            .set(flecs::Parent{topBar})
            .set<Transform2D>({.position = {275.f, 15.f}, .positionZ = 4u})
            .add<Transform2DGpu>()
            .set(UILabel{
                .text     = "TIME 00:00  |  1.0x",
                .fontSize = 12.f,
                .color    = Lu::UI::srgb(0.84f, 0.88f, 0.94f, 1.f)
            });

        // Sim Speed Cycle Button
        hud->speedBtn = world.entity("StrategySpeedBtn")
            .set(flecs::Parent{topBar})
            .set<Transform2D>({.position = {450.f, 9.f}, .positionZ = 4u})
            .add<Transform2DGpu>()
            .set(UIButton{
                .text     = "Speed: 1x",
                .fontSize = 12.f,
                .useStyle = true,
                .variant  = UIButtonVariant::Secondary,
                .size     = {96.f, 30.f},
                .onClicked = [hud](flecs::entity e) {
                    auto* gs = e.world().try_get_mut<StrategyGameState>();
                    if (!gs) return;
                    if (gs->phase == MatchPhase::Paused) {
                        gs->phase    = MatchPhase::Playing;
                        gs->simSpeed = 1.0f;
                    } else if (gs->simSpeed < 1.5f) {
                        gs->simSpeed = 2.0f;
                    } else {
                        gs->phase    = MatchPhase::Paused;
                        gs->simSpeed = 0.0f;
                    }
                    if (auto* b = e.try_get_mut<UIButton>()) {
                        if (gs->phase == MatchPhase::Paused) b->text = "Paused";
                        else if (gs->simSpeed > 1.5f)        b->text = "Speed: 2x";
                        else                                 b->text = "Speed: 1x";
                        e.add<UIButtonDirty>();
                    }
                }
            });

        // Recenter on Player Base Button
        world.entity("StrategyRecenterBtn")
            .set(flecs::Parent{topBar})
            .set<Transform2D>({.position = {554.f, 9.f}, .positionZ = 4u})
            .add<Transform2DGpu>()
            .set(UIButton{
                .text     = "Base (Space)",
                .fontSize = 12.f,
                .useStyle = true,
                .variant  = UIButtonVariant::Primary,
                .size     = {108.f, 30.f},
                .onClicked = [](flecs::entity e) {
                    const auto* gs = e.world().try_get<StrategyGameState>();
                    if (gs && gs->cameraEntity.is_alive()) {
                        if (auto* cam = gs->cameraEntity.try_get_mut<RtsCamera>()) {
                            cam->focusOn(kPlayerBasePos, 28.0f);
                        }
                    }
                }
            })
            .set(UITooltip{
                .title    = "Focus Player Base",
                .subtitle = "Hotkey: Space / Home",
                .body     = "Smoothly centers the RTS camera on the South-West Player Base plaza.",
                .delay    = 0.2f
            });

        // Focus Enemy Base Button
        world.entity("StrategyEnemyBaseBtn")
            .set(flecs::Parent{topBar})
            .set<Transform2D>({.position = {670.f, 9.f}, .positionZ = 4u})
            .add<Transform2DGpu>()
            .set(UIButton{
                .text     = "Enemy Base",
                .fontSize = 12.f,
                .useStyle = true,
                .variant  = UIButtonVariant::Secondary,
                .size     = {98.f, 30.f},
                .onClicked = [](flecs::entity e) {
                    const auto* gs = e.world().try_get<StrategyGameState>();
                    if (gs && gs->cameraEntity.is_alive()) {
                        if (auto* cam = gs->cameraEntity.try_get_mut<RtsCamera>()) {
                            cam->focusOn(kEnemyBasePos, 28.0f);
                        }
                    }
                }
            });

        // Edge-Pan Toggle Button
        hud->edgePanBtn = world.entity("StrategyEdgePanBtn")
            .set(flecs::Parent{topBar})
            .set<Transform2D>({.position = {776.f, 9.f}, .positionZ = 4u})
            .add<Transform2DGpu>()
            .set(UIButton{
                .text     = "Edge Pan: OFF",
                .fontSize = 12.f,
                .useStyle = true,
                .variant  = UIButtonVariant::Secondary,
                .mode     = UIButtonMode::Toggle,
                .size     = {112.f, 30.f},
                .onClicked = [](flecs::entity e) {
                    auto* gs = e.world().try_get_mut<StrategyGameState>();
                    auto* b  = e.try_get_mut<UIButton>();
                    if (!gs || !b) return;
                    gs->edgePanEnabled = b->selected;
                    b->text = gs->edgePanEnabled ? "Edge Pan: ON" : "Edge Pan: OFF";
                    e.add<UIButtonDirty>();
                }
            });

        // Keyboard Gating Verification Input Box
        world.entity("StrategyInputGateTest")
            .set(flecs::Parent{topBar})
            .set<Transform2D>({.position = {898.f, 9.f}, .positionZ = 4u})
            .add<Transform2DGpu>()
            .set(UITextInput{
                .placeholder     = "Type here (tests WASD gate)...",
                .showSearchIcon  = false,
                .showClearButton = true,
                .fontSize        = 12.f,
                .size            = {210.f, 30.f}
            })
            .set(UITooltip{
                .title    = "Keyboard Input Gate Test",
                .subtitle = "UIInputContext::keyboardCapturedByUI",
                .body     = "Focus this box and press WASD / Q / E / Space — the 3D RTS camera must remain completely still.",
                .delay    = 0.2f
            });

        // Build Mode Toggle Button
        world.entity("StrategyBuildToggleBtn")
            .set(flecs::Parent{topBar})
            .set<Transform2D>({.position = {1118.f, 9.f}, .positionZ = 4u})
            .add<Transform2DGpu>()
            .set(UIButton{
                .text     = "Build (B)",
                .fontSize = 12.f,
                .useStyle = true,
                .variant  = UIButtonVariant::Primary,
                .size     = {92.f, 30.f},
                .onClicked = [](flecs::entity e) {
                    if (auto* gs = e.world().try_get_mut<StrategyGameState>()) {
                        gs->buildModeActive = !gs->buildModeActive;
                    }
                }
            });

        // Start with NavDebug wireframe overlay OFF (scoped under Lu::Module::NavDebugModule)
        if (auto s1 = world.lookup("Lu::Module::NavDebugModule::SyncNavDebug"); s1.is_alive()) s1.disable();
        if (auto s2 = world.lookup("Lu::Module::NavDebugModule::SyncNavPathDebug"); s2.is_alive()) s2.disable();

        // Demolish Selected Building Button
        world.entity("StrategyDemolishBtn")
            .set(flecs::Parent{topBar})
            .set<Transform2D>({.position = {1218.f, 9.f}, .positionZ = 4u})
            .add<Transform2DGpu>()
            .set(UIButton{
                .text     = "Demolish (X)",
                .fontSize = 12.f,
                .useStyle = true,
                .variant  = UIButtonVariant::Danger,
                .size     = {102.f, 30.f},
                .onClicked = [](flecs::entity e) {
                    flecs::world w = e.world();
                    if (auto* bm = w.try_get_mut<BuildingManagerState>()) {
                        if (bm->selectedBuilding.is_alive()) {
                            collapseBuildingIntoDebris(w, *bm, bm->selectedBuilding);
                        }
                    }
                }
            });

        // Toggle NavMesh / Agent Path Debug Overlay (zero-destruction safe hide/show!)
        world.entity("StrategyNavDebugBtn")
            .set(flecs::Parent{topBar})
            .set<Transform2D>({.position = {1326.f, 9.f}, .positionZ = 4u})
            .add<Transform2DGpu>()
            .set(UIButton{
                .text     = "NavMesh",
                .fontSize = 12.f,
                .useStyle = true,
                .variant  = UIButtonVariant::Secondary,
                .mode     = UIButtonMode::Toggle,
                .size     = {96.f, 30.f},
                .onClicked = [](flecs::entity e) {
                    flecs::world w = e.world();
                    auto* b  = e.try_get_mut<UIButton>();
                    auto* gs = w.try_get_mut<StrategyGameState>();
                    if (!b || !gs) return;
                    gs->navDebugVisible = b->selected;
                    auto s1 = w.lookup("Lu::Module::NavDebugModule::SyncNavDebug");
                    auto s2 = w.lookup("Lu::Module::NavDebugModule::SyncNavPathDebug");
                    if (gs->navDebugVisible) {
                        // Force SyncNavDebug / SyncNavPathDebug to restore transforms cleanly in NavPostUpdate
                        w.each([](flecs::entity, Lu::Component::NavDebugHandle& h) {
                            h.builtVersion = 0;
                            h.builtGeometryVersion = 0;
                        });
                        w.each([](flecs::entity, Lu::Component::NavDebugPathHandle& h) {
                            h.builtPathVersion = 0;
                        });
                        if (s1.is_alive()) s1.enable();
                        if (s2.is_alive()) s2.enable();
                    } else {
                        if (s1.is_alive()) s1.disable();
                        if (s2.is_alive()) s2.disable();
                        // Collapse wireframe transforms safely (no structural remove/destruct inside UI callback!)
                        w.each([](flecs::entity, Lu::Component::NavDebugHandle& h) {
                            for (auto edge : h.edges) {
                                if (edge.is_alive()) {
                                    if (auto* tr = edge.try_get_mut<Lu::Component::Transform>()) {
                                        tr->scale = glm::vec3(0.0f);
                                    }
                                }
                            }
                        });
                        w.each([](flecs::entity, Lu::Component::NavDebugPathHandle& h) {
                            for (auto seg : h.segments) {
                                if (seg.is_alive()) {
                                    if (auto* tr = seg.try_get_mut<Lu::Component::Transform>()) {
                                        tr->scale = glm::vec3(0.0f);
                                    }
                                }
                            }
                        });
                    }
                }
            })
            .set(UITooltip{
                .title    = "NavMesh & Path Debug Overlay",
                .subtitle = "NavDebugModule (DetourTileCache)",
                .body     = "Visualizes the baked tiled NavMesh, dynamic building cutouts, and live DetourCrowd unit paths.",
                .delay    = 0.18f
            });

        // ---------------------------------------------------------------------
        // 1a. Live Economy Resource Strip (Top-Left below TopBar)
        // ---------------------------------------------------------------------
        auto resStrip = world.entity("StrategyResourceStrip")
            .set<Transform2D>({.positionZ = Lu::UI::Layer::HUD + 10u})
            .add<Transform2DGpu>()
            .set(UIAnchor{.preset = UIAnchorPreset::TopLeft, .offset = {14.f, 54.f}, .size = {630.f, 34.f}})
            .set(UIPanel{.size = {630.f, 34.f}, .useThemeSurface = true, .glass = true, .blockPointer = true});

        hud->resourceLabel = world.entity("StrategyResourceLabel")
            .set(flecs::Parent{resStrip})
            .set<Transform2D>({.position = {14.f, 9.f}, .positionZ = 4u})
            .add<Transform2DGpu>()
            .set(UILabel{
                .text     = "WOOD 350  |  STONE 250  |  GOLD 200  |  FOOD 250  |  SCI 0  |  POP 12/18",
                .fontSize = 13.f,
                .color    = Lu::UI::srgb(0.96f, 0.88f, 0.56f, 1.f)
            });

        // ---------------------------------------------------------------------
        // 1b. Bottom-Right Quick Build & Train Palette (7 Blueprints + 3 Units + Progress)
        // ---------------------------------------------------------------------
        auto buildPanel = world.entity("StrategyBuildPalettePanel")
            .set<Transform2D>({.positionZ = Lu::UI::Layer::HUD + 10u})
            .add<Transform2DGpu>()
            .set(UIAnchor{.preset = UIAnchorPreset::BottomRight, .offset = {-14.f, -14.f}, .size = {340.f, 246.f}})
            .set(UIPanel{.size = {340.f, 246.f}, .useThemeSurface = true, .glass = true, .blockPointer = true});

        world.entity("StrategyBuildPaletteTitle")
            .set(flecs::Parent{buildPanel})
            .set<Transform2D>({.position = {12.f, 8.f}, .positionZ = 4u})
            .add<Transform2DGpu>()
            .set(UILabel{
                .text     = "BUILD & TRAIN  (R: Rotate | Tab: Next | RMB: Exit)",
                .fontSize = 11.f,
                .color    = Lu::UI::srgb(0.95f, 0.82f, 0.42f, 1.f)
            });

        if (const auto* bmInit = world.try_get<BuildingManagerState>()) {
            for (uint32_t i = 0; i < static_cast<uint32_t>(bmInit->blueprints.size()); ++i) {
                const auto& bp = bmInit->blueprints[i];
                const uint32_t col = i % 3u;
                const uint32_t row = i / 3u;
                const float bx = 10.f + static_cast<float>(col) * 108.f;
                const float by = 28.f + static_cast<float>(row) * 36.f;
                std::string costStr;
                if (bp.costWood > 0)  costStr += std::to_string(bp.costWood)  + "W ";
                if (bp.costStone > 0) costStr += std::to_string(bp.costStone) + "S ";
                if (bp.costGold > 0)  costStr += std::to_string(bp.costGold)  + "G ";
                world.entity(("BuildBtn_" + std::to_string(i)).c_str())
                    .set(flecs::Parent{buildPanel})
                    .set<Transform2D>({.position = {bx, by}, .positionZ = 4u})
                    .add<Transform2DGpu>()
                    .set(UIButton{
                        .text     = bp.name,
                        .fontSize = 11.f,
                        .useStyle = true,
                        .variant  = UIButtonVariant::Secondary,
                        .size     = {102.f, 30.f},
                        .onClicked = [i](flecs::entity e) {
                            flecs::world w = e.world();
                            if (auto* gs = w.try_get_mut<StrategyGameState>()) gs->buildModeActive = true;
                            if (auto* bm = w.try_get_mut<BuildingManagerState>()) {
                                bm->currentBlueprint = i;
                                rebuildBuildingGhostPreview(w, *bm);
                            }
                        }
                    })
                    .set(UITooltip{
                        .title    = bp.name + "  [" + costStr + "]",
                        .subtitle = "HP " + std::to_string(static_cast<int>(bp.maxHp)) + "  |  Build " + std::to_string(static_cast<int>(bp.buildSeconds)) + "s",
                        .body     = bp.roleHint,
                        .delay    = 0.16f
                    });
            }
        }

        // Quick Train Buttons (Villager from Town Hall, Footman & Marksman from Barracks)
        auto addTrainBtn = [&](const char* name, const char* label, float x, UnitArchetype arch, BuildingType reqBuilding, const char* tip) {
            world.entity(name)
                .set(flecs::Parent{buildPanel})
                .set<Transform2D>({.position = {x, 164.f}, .positionZ = 4u})
                .add<Transform2DGpu>()
                .set(UIButton{
                    .text     = label,
                    .fontSize = 11.f,
                    .useStyle = true,
                    .variant  = UIButtonVariant::Primary,
                    .size     = {102.f, 32.f},
                    .onClicked = [hud, arch, reqBuilding](flecs::entity e) {
                        flecs::world w = e.world();
                        // Prefer selected building if it matches, else find any completed friendly building of reqBuilding
                        flecs::entity producer{};
                        if (const auto* bm = w.try_get<BuildingManagerState>(); bm && bm->selectedBuilding.is_alive()) {
                            if (const auto* pb = bm->selectedBuilding.try_get<PlacedBuilding>();
                                pb && pb->faction == Faction::Player && !pb->underConstruction && pb->type == reqBuilding) {
                                producer = bm->selectedBuilding;
                            }
                        }
                        if (!producer.is_alive()) {
                            w.each<const PlacedBuilding>([&](flecs::entity bEnt, const PlacedBuilding& pb) {
                                if (!producer.is_alive() && pb.faction == Faction::Player &&
                                    !pb.underConstruction && pb.type == reqBuilding) {
                                    producer = bEnt;
                                }
                            });
                        }
                        std::string msg;
                        if (!producer.is_alive()) {
                            msg = std::string("Build a ") + buildingTypeName(reqBuilding) + " first!";
                        } else {
                            enqueueUnitTraining(w, producer, arch, &msg);
                        }
                        hud->trainFeedbackMsg   = msg;
                        hud->trainFeedbackTimer = 2.6f;
                    }
                })
                .set(UITooltip{
                    .title    = std::string("Train ") + archetypeName(arch),
                    .subtitle = std::string("Requires ") + buildingTypeName(reqBuilding),
                    .body     = tip,
                    .delay    = 0.16f
                });
        };
        addTrainBtn("TrainVilBtn",  "+Villager",  10.f, UnitArchetype::Villager, BuildingType::TownHall, "Cost: 50 Food | Gathers resources & constructs buildings");
        addTrainBtn("TrainFootBtn", "+Footman",  118.f, UnitArchetype::Footman,  BuildingType::Barracks, "Cost: 60 Food, 30 Gold | Frontline melee infantry");
        addTrainBtn("TrainMarkBtn", "+Marksman", 226.f, UnitArchetype::Marksman, BuildingType::Barracks, "Cost: 50 Wood, 40 Gold, 40 Food | Ranged infantry");

        // Live Training Queue Status + Progress Bar
        hud->trainStatusLabel = world.entity("StrategyTrainStatusLabel")
            .set(flecs::Parent{buildPanel})
            .set<Transform2D>({.position = {12.f, 202.f}, .positionZ = 4u})
            .add<Transform2DGpu>()
            .set(UILabel{
                .text     = "Training Queue: Idle",
                .fontSize = 11.f,
                .color    = Lu::UI::srgb(0.84f, 0.88f, 0.94f, 1.f)
            });

        hud->trainProgressGauge = world.entity("StrategyTrainProgressGauge")
            .set(flecs::Parent{buildPanel})
            .set<Transform2D>({.position = {12.f, 222.f}, .positionZ = 4u})
            .add<Transform2DGpu>()
            .set(UIProgressBar{
                .value           = 0.0f,
                .size            = {316.f, 14.f},
                .valueSmoothTime = 0.06f,
                .trailSmoothTime = 0.0f,
                .fillColor       = Lu::UI::srgb(0.95f, 0.78f, 0.24f, 1.f),
                .shimmerSpeed    = 0.6f,
                .leadingSpark    = 0.65f
            });

        // ---------------------------------------------------------------------
        // 2. Bottom-Left Tactical Telemetry & Input-Gating Inspector
        // ---------------------------------------------------------------------
        auto telemetryPanel = world.entity("StrategyPhase1TelemetryPanel")
            .set<Transform2D>({.positionZ = Lu::UI::Layer::HUD + 10u})
            .add<Transform2DGpu>()
            .set(UIAnchor{.preset = UIAnchorPreset::BottomLeft, .offset = {14.f, -14.f}, .size = {540.f, 152.f}})
            .set(UIPanel{.size = {540.f, 152.f}, .useThemeSurface = true, .glass = true, .blockPointer = true});

        hud->cameraLabel = world.entity("StrategyCamTelemetry")
            .set(flecs::Parent{telemetryPanel})
            .set<Transform2D>({.position = {12.f, 8.f}, .positionZ = 4u})
            .add<Transform2DGpu>()
            .set(UILabel{.text = "Camera: --", .fontSize = 12.f});

        hud->cursorLabel = world.entity("StrategyCursorTelemetry")
            .set(flecs::Parent{telemetryPanel})
            .set<Transform2D>({.position = {12.f, 28.f}, .positionZ = 4u})
            .add<Transform2DGpu>()
            .set(UILabel{.text = "Cursor: --", .fontSize = 12.f});

        hud->selectionLabel = world.entity("StrategySelectionTelemetry")
            .set(flecs::Parent{telemetryPanel})
            .set<Transform2D>({.position = {12.f, 48.f}, .positionZ = 4u})
            .add<Transform2DGpu>()
            .set(UILabel{
                .text     = "Squad: None selected",
                .fontSize = 12.f,
                .color    = Lu::UI::srgb(0.45f, 0.86f, 1.0f, 1.f)
            });

        hud->buildStatusLabel = world.entity("StrategyBuildStatusTelemetry")
            .set(flecs::Parent{telemetryPanel})
            .set<Transform2D>({.position = {12.f, 68.f}, .positionZ = 4u})
            .add<Transform2DGpu>()
            .set(UILabel{
                .text     = "Building: None selected",
                .fontSize = 12.f,
                .color    = Lu::UI::srgb(0.96f, 0.82f, 0.40f, 1.f)
            });

        hud->gatingLabel = world.entity("StrategyGateTelemetry")
            .set(flecs::Parent{telemetryPanel})
            .set<Transform2D>({.position = {12.f, 88.f}, .positionZ = 4u})
            .add<Transform2DGpu>()
            .set(UILabel{
                .text     = "Input Gate: 3D WORLD ACTIVE",
                .fontSize = 12.f,
                .color    = Lu::UI::srgb(0.42f, 0.90f, 0.56f, 1.f)
            });

        world.entity("StrategyControlsHint")
            .set(flecs::Parent{telemetryPanel})
            .set<Transform2D>({.position = {12.f, 118.f}, .positionZ = 4u})
            .add<Transform2DGpu>()
            .set(UILabel{
                .text     = "B: Build | R: Rotate | X: Demolish | LMB/Drag: Select | RMB: Move",
                .fontSize = 11.f,
                .color    = Lu::UI::srgb(0.72f, 0.76f, 0.84f, 0.92f)
            });

        // ---------------------------------------------------------------------
        // 3. Zero-Rebuild Per-Frame Telemetry Refresh System
        // ---------------------------------------------------------------------
        world.system<const StrategyGameState, const CursorWorldState>("StrategyPhase1HudUpdate")
            .kind(flecs::OnUpdate)
            .each([hud](flecs::iter& it, size_t, const StrategyGameState& gs, const CursorWorldState& cw) {
                char buf[256];

                if (hud->resourceLabel.is_alive()) {
                    if (const auto* eco = it.world().try_get<EconomyManagerState>()) {
                        const auto& pe = eco->get(Faction::Player);
                        std::snprintf(buf, sizeof(buf),
                                      "WOOD %d   |   STONE %d   |   GOLD %d   |   FOOD %d   |   SCI %.0f   |   POP %d/%d",
                                      pe.wood, pe.stone, pe.gold, pe.food, pe.science, pe.popUsed, pe.popCap);
                        if (auto* l = hud->resourceLabel.try_get_mut<UILabel>()) l->text = buf;
                    }
                }

                // Update live Training Queue status & progress bar
                if (hud->trainFeedbackTimer > 0.0f) {
                    hud->trainFeedbackTimer = std::max(0.0f, hud->trainFeedbackTimer - it.delta_time());
                }
                {
                    size_t totalQueued = 0u;
                    bool hasActive = false;
                    UnitArchetype activeType = UnitArchetype::Villager;
                    float activeRem = 0.0f, activeTot = 1.0f;

                    it.world().each([&](flecs::entity, const PlacedBuilding& pb, const ProductionQueue& pq) {
                        if (pb.faction != Faction::Player || pq.queue.empty()) return;
                        totalQueued += pq.queue.size();
                        if (!hasActive) {
                            hasActive  = true;
                            activeType = pq.queue.front().archetype;
                            activeRem  = pq.queue.front().remainingSeconds;
                            activeTot  = std::max(0.1f, pq.queue.front().totalSeconds);
                        }
                    });

                    const auto* eco = it.world().try_get<EconomyManagerState>();
                    const bool popCapped = eco && (eco->get(Faction::Player).popUsed >= eco->get(Faction::Player).popCap);

                    if (hud->trainStatusLabel.is_alive()) {
                        if (auto* l = hud->trainStatusLabel.try_get_mut<UILabel>()) {
                            if (hud->trainFeedbackTimer > 0.0f && !hasActive) {
                                l->text  = hud->trainFeedbackMsg;
                                l->color = Lu::UI::srgb(0.98f, 0.62f, 0.28f, 1.f);
                            } else if (hasActive && popCapped) {
                                std::snprintf(buf, sizeof(buf), "PAUSED (Pop Cap!): %s  [Queue: %zu]",
                                              archetypeName(activeType), totalQueued);
                                l->text  = buf;
                                l->color = Lu::UI::srgb(0.98f, 0.45f, 0.28f, 1.f);
                            } else if (hasActive) {
                                std::snprintf(buf, sizeof(buf), "Training: %s (%.1fs)   [Queue: %zu]",
                                              archetypeName(activeType), std::max(0.0f, activeRem), totalQueued);
                                l->text  = buf;
                                l->color = Lu::UI::srgb(0.96f, 0.86f, 0.44f, 1.f);
                            } else {
                                l->text  = "Training Queue: Idle";
                                l->color = Lu::UI::srgb(0.76f, 0.80f, 0.86f, 1.f);
                            }
                        }
                    }
                    if (hud->trainProgressGauge.is_alive()) {
                        if (auto* g = hud->trainProgressGauge.try_get_mut<UIProgressBar>()) {
                            g->value = hasActive ? glm::clamp(1.0f - (activeRem / activeTot), 0.0f, 1.0f) : 0.0f;
                        }
                    }
                }

                if (hud->buildStatusLabel.is_alive()) {
                    const auto* bm = it.world().try_get<BuildingManagerState>();
                    if (bm && gs.buildModeActive && !bm->blueprints.empty()) {
                        const auto& bp = bm->blueprints[bm->currentBlueprint % bm->blueprints.size()];
                        std::snprintf(buf, sizeof(buf), "BUILD MODE: %s  |  %s%s",
                                      bp.name.c_str(),
                                      bm->ghostBlocked ? "BLOCKED" : "READY (LMB to place)",
                                      bm->ghostSnapped ? " [SNAPPED]" : "");
                        if (auto* l = hud->buildStatusLabel.try_get_mut<UILabel>()) l->text = buf;
                    } else if (bm && bm->selectedBuilding.is_alive()) {
                        if (const auto* pb = bm->selectedBuilding.try_get<PlacedBuilding>()) {
                            std::snprintf(buf, sizeof(buf), "Selected Building: %s  |  HP %.0f/%.0f%s  (X: Demolish)",
                                          buildingTypeName(pb->type), pb->hp, pb->maxHp,
                                          pb->underConstruction ? " [Building...]" : "");
                            if (auto* l = hud->buildStatusLabel.try_get_mut<UILabel>()) l->text = buf;
                        }
                    } else {
                        if (auto* l = hud->buildStatusLabel.try_get_mut<UILabel>()) {
                            l->text = "Building: Click a structure to inspect/demolish, or press B to build";
                        }
                    }
                }

                if (hud->selectionLabel.is_alive()) {
                    const auto* sel = it.world().try_get<SquadSelectionState>();
                    if (!sel || sel->selectedUnits.empty()) {
                        if (auto* l = hud->selectionLabel.try_get_mut<UILabel>()) {
                            l->text = "Squad: None selected (Click or Drag-Box friendly units)";
                        }
                    } else {
                        uint32_t counts[4] = {0, 0, 0, 0};
                        for (auto u : sel->selectedUnits) {
                            if (!u.is_alive()) continue;
                            if (const auto* su = u.try_get<StrategyUnit>()) {
                                counts[static_cast<size_t>(su->archetype) % 4u]++;
                            }
                        }
                        std::snprintf(buf, sizeof(buf),
                                      "Squad (%zu):  %u Cmdr  |  %u Footman  |  %u Marksman  |  %u Villager",
                                      sel->selectedUnits.size(), counts[3], counts[1], counts[2], counts[0]);
                        if (auto* l = hud->selectionLabel.try_get_mut<UILabel>()) l->text = buf;
                    }
                }

                if (hud->clockLabel.is_alive()) {
                    const int totalSec = static_cast<int>(gs.elapsedSimSeconds);
                    const int mins = totalSec / 60;
                    const int secs = totalSec % 60;
                    std::snprintf(buf, sizeof(buf), "TIME %02d:%02d  |  %s",
                                  mins, secs,
                                  gs.phase == MatchPhase::Paused ? "PAUSED"
                                  : (gs.simSpeed > 1.5f ? "2.0x" : "1.0x"));
                    if (auto* l = hud->clockLabel.try_get_mut<UILabel>()) l->text = buf;
                }

                if (hud->cameraLabel.is_alive() && gs.cameraEntity.is_alive()) {
                    if (const auto* cam = gs.cameraEntity.try_get<RtsCamera>()) {
                        std::snprintf(buf, sizeof(buf),
                                      "Camera Target: (%+5.1f, %+5.1f)  |  Zoom: %4.1fm  |  Yaw: %+4.0f deg",
                                      cam->target.x, cam->target.z, cam->zoomDistance, glm::degrees(cam->yaw));
                        if (auto* l = hud->cameraLabel.try_get_mut<UILabel>()) l->text = buf;
                    }
                }

                if (hud->cursorLabel.is_alive()) {
                    if (cw.valid) {
                        std::snprintf(buf, sizeof(buf),
                                      "Cursor World: (%+5.1f, %+4.1f, %+5.1f)  |  Hit: %s",
                                      cw.worldPoint.x, cw.worldPoint.y, cw.worldPoint.z,
                                      cw.hitEntityName.c_str());
                    } else {
                        std::snprintf(buf, sizeof(buf), "Cursor World: (Off-Map)");
                    }
                    if (auto* l = hud->cursorLabel.try_get_mut<UILabel>()) l->text = buf;
                }

                if (hud->gatingLabel.is_alive()) {
                    uint32_t navPolys = 0u, navTiles = 0u;
                    if (gs.navMeshEntity.is_alive()) {
                        if (const auto* nms = gs.navMeshEntity.try_get<Lu::Component::NavMeshState>(); nms && nms->runtime) {
                            navPolys = nms->runtime->polyCount;
                            navTiles = nms->runtime->tileCount;
                        }
                    }
                    std::snprintf(buf, sizeof(buf),
                                  "NavMesh: %u tiles / %u polys  |  Gate: %s",
                                  navTiles, navPolys,
                                  (cw.pointerBlockedByUI || cw.keyboardBlockedByUI) ? "UI" : "3D WORLD");
                    if (auto* l = hud->gatingLabel.try_get_mut<UILabel>()) {
                        l->text  = buf;
                        l->color = (cw.pointerBlockedByUI || cw.keyboardBlockedByUI)
                            ? Lu::UI::srgb(0.98f, 0.72f, 0.28f, 1.f)
                            : Lu::UI::srgb(0.42f, 0.90f, 0.56f, 1.f);
                    }
                }
            });
    }
};

} // namespace Strategy
