#pragma once

#include "StrategyCore.hpp"
#include "StrategyCamera.hpp"
#include "StrategyUnits.hpp"
#include "StrategyBuildings.hpp"
#include "StrategyEconomy.hpp"
#include "StrategyCombat.hpp"
#include "NavDebugModule.hpp"
#include "AIDebugModule.hpp"

#include "UITheme.hpp"
#include "UIThemeModule.hpp"
#include "UIAnchor.hpp"
#include "UIPanel.hpp"
#include "UILabel.hpp"
#include "UIButton.hpp"
#include "UIGauge.hpp"
#include "UIToggle.hpp"
#include "UIDrawer.hpp"
#include "UIDrawerModule.hpp"
#include "UITooltip.hpp"
#include "UIToastStack.hpp"
#include "UIToastStackModule.hpp"
#include "component/Mesh2D.hpp"
#include "component/Transform2D.hpp"
#include "component/Transform2DGpu.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

namespace Strategy {

inline void attachNestedResourceTooltip(
    flecs::entity target,
    const std::string& title,
    const std::string& summary,
    const glm::vec4& accent,
    const std::string& kwTitle,
    const std::string& kwBody)
{
    target.set<Lu::Component::UITooltip>({
        .accentColor      = accent,
        .delay            = 0.16f,
        .lockAfterSeconds = 0.65f,
        .padding          = {12.f, 10.f},
        .customSize       = {258.f, 134.f},
        .createContent    = [=](flecs::entity root) {
            flecs::world w = root.world();
            w.entity().set(flecs::Parent{root})
                .set<Lu::Component::Transform2D>({.position = {0.f, 0.f}, .positionZ = 1u})
                .add<Lu::Component::Transform2DGpu>()
                .set(Lu::Component::UILabel{.text = title, .fontSize = 14.f, .color = accent});

            w.entity().set(flecs::Parent{root})
                .set<Lu::Component::Transform2D>({.position = {0.f, 22.f}, .positionZ = 1u})
                .add<Lu::Component::Transform2DGpu>()
                .set(Lu::Component::UILabel{.text = summary, .fontSize = 11.5f, .maxWidth = 236.f});

            auto kwBtn = w.entity().set(flecs::Parent{root})
                .set<Lu::Component::Transform2D>({.position = {0.f, 70.f}, .positionZ = 2u})
                .add<Lu::Component::Transform2DGpu>()
                .set(Lu::Component::UIButton{
                    .text     = kwTitle,
                    .fontSize = 11.f,
                    .useStyle = true,
                    .variant  = Lu::Component::UIButtonVariant::Secondary,
                    .size     = {164.f, 24.f}
                });
            kwBtn.set<Lu::Component::UITooltip>({
                .title       = kwTitle,
                .subtitle    = "Empire Mechanic",
                .body        = kwBody,
                .accentColor = accent,
                .maxWidth    = 240.f,
                .delay       = 0.10f
            });

            w.entity().set(flecs::Parent{root})
                .set<Lu::Component::Transform2D>({.position = {0.f, 100.f}, .positionZ = 1u})
                .add<Lu::Component::Transform2DGpu>()
                .set(Lu::Component::UILabel{
                    .text     = "Hold 0.65s or Middle-Click to Lock",
                    .fontSize = 10.f,
                    .color    = Lu::UI::srgb(0.68f, 0.66f, 0.58f, 1.f)
                });
        }
    });
}

inline void setNavDebugOverlayVisible(flecs::world& w, bool visible) {
    if (auto* gs = w.try_get_mut<StrategyGameState>()) {
        gs->navDebugVisible = visible;
    }
    auto s1 = w.lookup("Lu::Module::NavDebugModule::SyncNavDebug");
    auto s2 = w.lookup("Lu::Module::NavDebugModule::SyncNavPathDebug");
    if (visible) {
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

inline void setAIDebugOverlayVisible(flecs::world& w, bool visible) {
    auto s = w.lookup("Lu::Module::AIDebugModule::AIDebugUpdate");
    if (visible) {
        if (s.is_alive()) s.enable();
    } else {
        if (s.is_alive()) s.disable();
        w.each([](flecs::entity, Lu::Component::AIDebugConeHandle& h) {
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

struct MinimapDot {
    flecs::entity transformEnt{};
    flecs::entity meshEnt{};
};

struct StrategyHudState {
    // Top bar resource pills
    flecs::entity woodPill{};
    flecs::entity stonePill{};
    flecs::entity goldPill{};
    flecs::entity foodPill{};
    flecs::entity sciPill{};
    flecs::entity popPill{};
    flecs::entity clockLabel{};
    flecs::entity speedBtn{};

    // Drawers & Toasts
    flecs::entity buildDrawer{};
    flecs::entity lensesDrawer{};
    flecs::entity toastStack{};

    // Training Queue inside Build Drawer
    flecs::entity trainStatusLabel{};
    flecs::entity trainProgressGauge{};
    std::string   trainFeedbackMsg{};
    float         trainFeedbackTimer{0.0f};

    // Selection Inspector (Bottom-Left)
    flecs::entity inspectorTitle{};
    flecs::entity inspectorSubtitle{};
    flecs::entity inspectorHpBar{};
    flecs::entity inspectorDetails{};
    flecs::entity inspectorActionHint{};

    // Optional compact debug telemetry strip
    flecs::entity debugStripPanel{};
    flecs::entity debugStripLabel{};

    // Bottom-Right Tactical Minimap
    flecs::entity           minimapPanel{};
    std::vector<MinimapDot> minimapDots{};
    bool                    minimapDragging{false};
    float                   minimapSize{196.f};

    // Cached last pill values to avoid redundant UIButtonDirty marks
    int32_t lastWood{-1}, lastStone{-1}, lastGold{-1}, lastFood{-1}, lastSci{-1}, lastPopU{-1}, lastPopC{-1};
};

struct StrategyHudModule {
    explicit StrategyHudModule(flecs::world& world) {
        using namespace Lu::Component;

        auto hud = std::make_shared<StrategyHudState>();

        // Start with NavDebug & AIDebug wireframe overlays OFF
        setNavDebugOverlayVisible(world, false);
        setAIDebugOverlayVisible(world, false);

        // =====================================================================
        // 1. TOP EMPIRE TELEMETRY BAR (StretchTop + Nested Lockable Tooltips)
        // =====================================================================
        auto topBar = world.entity("StrategyTopBar")
            .set<Transform2D>({.positionZ = Lu::UI::Layer::HUD + 20u})
            .add<Transform2DGpu>()
            .set(UIAnchor{.preset = UIAnchorPreset::StretchTop, .size = {0.f, 48.f}})
            .set(UIPanel{.size = {1440.f, 48.f}, .useThemeSurface = true, .glass = false, .blockPointer = true});

        auto makeResPill = [&](const char* name, float x, float w, const char* initText,
                               const glm::vec4& accent, const char* tipTitle, const char* tipBody,
                               const char* kwTitle, const char* kwBody) {
            auto btn = world.entity(name)
                .set(flecs::Parent{topBar})
                .set<Transform2D>({.position = {x, 9.f}, .positionZ = 4u})
                .add<Transform2DGpu>()
                .set(UIButton{
                    .text     = initText,
                    .fontSize = 12.f,
                    .useStyle = true,
                    .variant  = UIButtonVariant::Secondary,
                    .size     = {w, 30.f}
                });
            attachNestedResourceTooltip(btn, tipTitle, tipBody, accent, kwTitle, kwBody);
            return btn;
        };

        hud->woodPill = makeResPill("HudWoodPill", 10.f, 92.f, "W 350",
            Lu::UI::srgb(0.42f, 0.78f, 0.36f, 1.f),
            "Timber Stockpile", "Harvested from Timber Groves by Villagers.\nUsed for Cottages, Camps, Barracks, Marksmen.",
            "Lumber Camp Bonus", "Dropping Wood at a Lumber Camp grants +15% bonus yield per trip.");

        hud->stonePill = makeResPill("HudStonePill", 108.f, 90.f, "S 250",
            Lu::UI::srgb(0.76f, 0.78f, 0.82f, 1.f),
            "Stone Stockpile", "Quarried from Stone Outcrops.\nUsed for Town Halls, Barracks, Watchtowers, Roads.",
            "Fortifications", "Watchtowers and Barracks require Stone for high structural HP.");

        hud->goldPill = makeResPill("HudGoldPill", 204.f, 92.f, "G 200",
            Lu::UI::srgb(0.96f, 0.78f, 0.24f, 1.f),
            "Royal Treasury", "Mined from Gold Veins + passive Cottage taxes.\nFunds Footmen, Marksmen, and Commanders.",
            "Cottage Tax", "Each completed Cottage generates +4 Gold every 5 seconds.");

        hud->foodPill = makeResPill("HudFoodPill", 302.f, 90.f, "F 250",
            Lu::UI::srgb(0.94f, 0.42f, 0.36f, 1.f),
            "Food Supply", "Foraged from Berry Groves.\nRequired to train Villagers and Soldiers.",
            "Training Cost", "Villagers cost 50 Food; Footmen cost 60 Food + 30 Gold.");

        hud->sciPill = makeResPill("HudSciPill", 398.f, 82.f, "SCI 0",
            Lu::UI::srgb(0.28f, 0.80f, 0.98f, 1.f),
            "Imperial Science", "Generated passively by completed Town Halls.\nUnlocks Ages & Technologies in Phase 8.",
            "Tech Tree", "Higher Science accelerates research across Settlement, Citadel, and Dominion Ages.");

        hud->popPill = makeResPill("HudPopPill", 486.f, 94.f, "POP 12/18",
            Lu::UI::srgb(0.84f, 0.68f, 0.96f, 1.f),
            "Population Capacity", "Current active units vs. Housing cap.\nBuild Cottages (+6 Pop) to expand your army.",
            "Housing Cap", "Training pauses automatically if Population reaches Cap until a new Cottage finishes.");

        // Center Age & Clock Readout
        hud->clockLabel = world.entity("HudClockLabel")
            .set(flecs::Parent{topBar})
            .set<Transform2D>({.position = {602.f, 15.f}, .positionZ = 4u})
            .add<Transform2DGpu>()
            .set(UILabel{
                .text     = "SETTLEMENT  |  00:00  |  1x",
                .fontSize = 12.f,
                .color    = Lu::UI::srgb(0.95f, 0.84f, 0.44f, 1.f)
            });

        // Right-side Quick Controls
        hud->speedBtn = world.entity("HudSpeedBtn")
            .set(flecs::Parent{topBar})
            .set<Transform2D>({.position = {838.f, 9.f}, .positionZ = 4u})
            .add<Transform2DGpu>()
            .set(UIButton{
                .text     = "1x",
                .fontSize = 12.f,
                .useStyle = true,
                .variant  = UIButtonVariant::Secondary,
                .size     = {52.f, 30.f},
                .onClicked = [](flecs::entity e) {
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
                        b->text = (gs->phase == MatchPhase::Paused) ? "||" : (gs->simSpeed > 1.5f ? "2x" : "1x");
                        e.add<UIButtonDirty>();
                    }
                }
            });

        auto addTopBtn = [&](const char* name, float x, float w, const char* label,
                             UIButtonVariant var, std::function<void(flecs::entity)> fn) {
            return world.entity(name)
                .set(flecs::Parent{topBar})
                .set<Transform2D>({.position = {x, 9.f}, .positionZ = 4u})
                .add<Transform2DGpu>()
                .set(UIButton{
                    .text      = label,
                    .fontSize  = 12.f,
                    .useStyle  = true,
                    .variant   = var,
                    .size      = {w, 30.f},
                    .onClicked = std::move(fn)
                });
        };

        addTopBtn("HudBaseBtn", 896.f, 58.f, "Base", UIButtonVariant::Secondary, [](flecs::entity e) {
            const auto* gs = e.world().try_get<StrategyGameState>();
            if (gs && gs->cameraEntity.is_alive()) {
                if (auto* cam = gs->cameraEntity.try_get_mut<RtsCamera>()) cam->focusOn(kPlayerBasePos, 28.0f);
            }
        });
        addTopBtn("HudTechBtn", 960.f, 86.f, "Tech (T)", UIButtonVariant::Primary, [](flecs::entity e) {
            flecs::world w = e.world();
            const auto* gs = w.try_get<StrategyGameState>();
            if (gs && gs->techWindowEntity.is_alive()) {
                if (auto* win = gs->techWindowEntity.try_get_mut<UIWindow>()) {
                    win->visible = !win->visible;
                    if (win->visible) Lu::Module::UIWindowDetail::focusWindow(w, gs->techWindowEntity);
                }
            }
        });
        addTopBtn("HudEmpireBtn", 1052.f, 102.f, "Empire (C)", UIButtonVariant::Primary, [](flecs::entity e) {
            flecs::world w = e.world();
            const auto* gs = w.try_get<StrategyGameState>();
            if (gs && gs->empireWindowEntity.is_alive()) {
                if (auto* win = gs->empireWindowEntity.try_get_mut<UIWindow>()) {
                    win->visible = !win->visible;
                    if (win->visible) Lu::Module::UIWindowDetail::focusWindow(w, gs->empireWindowEntity);
                }
            }
        });
        addTopBtn("HudBuildDrawerBtn", 1160.f, 114.f, "Build & Train", UIButtonVariant::Secondary, [hud](flecs::entity) {
            if (hud->buildDrawer.is_alive()) Lu::UI::toggleDrawer(hud->buildDrawer);
        });
        addTopBtn("HudLensesDrawerBtn", 1280.f, 82.f, "Lenses", UIButtonVariant::Secondary, [hud](flecs::entity) {
            if (hud->lensesDrawer.is_alive()) Lu::UI::toggleDrawer(hud->lensesDrawer);
        });
        addTopBtn("HudEnemyBtn", 1368.f, 62.f, "Enemy", UIButtonVariant::Danger, [](flecs::entity e) {
            const auto* gs = e.world().try_get<StrategyGameState>();
            if (gs && gs->cameraEntity.is_alive()) {
                if (auto* cam = gs->cameraEntity.try_get_mut<RtsCamera>()) cam->focusOn(kEnemyBasePos, 28.0f);
            }
        });

        // =====================================================================
        // 2. LEFT SLIDE-OUT DRAWER: BUILD PALETTE & UNIT TRAINING QUEUE
        // =====================================================================
        hud->buildDrawer = world.entity("StrategyBuildDrawer")
            .set<Transform2D>({.positionZ = Lu::UI::Layer::ActiveWindow + 2000u})
            .add<Transform2DGpu>()
            .set(UIDrawer{
                .edge           = UIDrawerEdge::Left,
                .extent         = 334.f,
                .marginStart    = 50.f,
                .marginEnd      = 176.f,
                .title          = "BUILD & PRODUCTION",
                .subtitle       = "R: Rotate  |  Tab: Next  |  RMB: Exit",
                .titleIconKind  = Lu::UI::IconKind::Gear,
                .contentPadding = {12.f, 10.f},
                .open           = false,
                .glass          = true,
                .createContent  = [hud](flecs::entity slot, glm::vec2) {
                    flecs::world w = slot.world();

                    w.entity().set(flecs::Parent{slot})
                        .set<Transform2D>({.position = {0.f, 0.f}, .positionZ = 2u})
                        .add<Transform2DGpu>()
                        .set(UILabel{
                            .text     = "STRUCTURES (Click to Place)",
                            .fontSize = 11.f,
                            .color    = Lu::UI::srgb(0.95f, 0.82f, 0.42f, 1.f)
                        });

                    if (const auto* bmInit = w.try_get<BuildingManagerState>()) {
                        for (uint32_t i = 0; i < static_cast<uint32_t>(bmInit->blueprints.size()); ++i) {
                            const auto& bp = bmInit->blueprints[i];
                            const uint32_t col = i % 2u;
                            const uint32_t row = i / 2u;
                            std::string costStr;
                            if (bp.costWood > 0)  costStr += std::to_string(bp.costWood)  + "W ";
                            if (bp.costStone > 0) costStr += std::to_string(bp.costStone) + "S ";
                            if (bp.costGold > 0)  costStr += std::to_string(bp.costGold)  + "G";

                            w.entity(("DrawerBuildBtn_" + std::to_string(i)).c_str())
                                .set(flecs::Parent{slot})
                                .set<Transform2D>({.position = {col * 156.f, 22.f + row * 48.f}, .positionZ = 3u})
                                .add<Transform2DGpu>()
                                .set(UIButton{
                                    .text     = bp.name + "\n" + costStr,
                                    .fontSize = 11.f,
                                    .useStyle = true,
                                    .variant  = UIButtonVariant::Secondary,
                                    .size     = {148.f, 42.f},
                                    .onClicked = [i](flecs::entity e) {
                                        flecs::world cw = e.world();
                                        if (auto* gs = cw.try_get_mut<StrategyGameState>()) gs->buildModeActive = true;
                                        if (auto* bm = cw.try_get_mut<BuildingManagerState>()) {
                                            bm->currentBlueprint = i;
                                            rebuildBuildingGhostPreview(cw, *bm);
                                        }
                                    }
                                })
                                .set(UITooltip{
                                    .title    = bp.name + "  [" + costStr + "]",
                                    .subtitle = "HP " + std::to_string(static_cast<int>(bp.maxHp)) +
                                                "  |  Build " + std::to_string(static_cast<int>(bp.buildSeconds)) + "s",
                                    .body     = bp.roleHint,
                                    .delay    = 0.16f
                                });
                        }
                    }

                    // Unit Training Section
                    const float trainY = 224.f;
                    w.entity().set(flecs::Parent{slot})
                        .set<Transform2D>({.position = {0.f, trainY}, .positionZ = 2u})
                        .add<Transform2DGpu>()
                        .set(UILabel{
                            .text     = "UNIT TRAINING (Town Hall & Barracks)",
                            .fontSize = 11.f,
                            .color    = Lu::UI::srgb(0.95f, 0.82f, 0.42f, 1.f)
                        });

                    auto addTrainBtn = [&](const char* name, const char* label, float x, float y,
                                           UnitArchetype arch, BuildingType reqBld, const char* tip) {
                        w.entity(name)
                            .set(flecs::Parent{slot})
                            .set<Transform2D>({.position = {x, y}, .positionZ = 3u})
                            .add<Transform2DGpu>()
                            .set(UIButton{
                                .text     = label,
                                .fontSize = 11.f,
                                .useStyle = true,
                                .variant  = UIButtonVariant::Primary,
                                .size     = {148.f, 40.f},
                                .onClicked = [hud, arch, reqBld](flecs::entity e) {
                                    flecs::world cw = e.world();
                                    flecs::entity producer{};
                                    if (const auto* bm = cw.try_get<BuildingManagerState>(); bm && bm->selectedBuilding.is_alive()) {
                                        if (const auto* pb = bm->selectedBuilding.try_get<PlacedBuilding>();
                                            pb && pb->faction == Faction::Player && !pb->underConstruction && pb->type == reqBld) {
                                            producer = bm->selectedBuilding;
                                        }
                                    }
                                    if (!producer.is_alive()) {
                                        cw.each<const PlacedBuilding>([&](flecs::entity bEnt, const PlacedBuilding& pb) {
                                            if (!producer.is_alive() && pb.faction == Faction::Player &&
                                                !pb.underConstruction && pb.type == reqBld) {
                                                producer = bEnt;
                                            }
                                        });
                                    }
                                    std::string msg;
                                    if (!producer.is_alive()) {
                                        msg = std::string("Build a ") + buildingTypeName(reqBld) + " first!";
                                    } else {
                                        enqueueUnitTraining(cw, producer, arch, &msg);
                                    }
                                    hud->trainFeedbackMsg   = msg;
                                    hud->trainFeedbackTimer = 2.6f;
                                }
                            })
                            .set(UITooltip{
                                .title    = std::string("Train ") + archetypeName(arch),
                                .subtitle = std::string("Requires ") + buildingTypeName(reqBld),
                                .body     = tip,
                                .delay    = 0.16f
                            });
                    };

                    addTrainBtn("DrawerTrainVil",  "+Villager\n50F",      0.f,   trainY + 22.f, UnitArchetype::Villager,  BuildingType::TownHall, "Gathers resources & constructs buildings.");
                    addTrainBtn("DrawerTrainFoot", "+Footman\n60F 30G", 156.f,   trainY + 22.f, UnitArchetype::Footman,   BuildingType::Barracks, "Frontline melee infantry.");
                    addTrainBtn("DrawerTrainMark", "+Marksman\n50W 40G",  0.f,   trainY + 68.f, UnitArchetype::Marksman,  BuildingType::Barracks, "Ranged marksman (50W, 40G, 40F).");
                    addTrainBtn("DrawerTrainCmdr", "+Commander\n150F 150G", 156.f, trainY + 68.f, UnitArchetype::Commander, BuildingType::TownHall, "Royal Hero with Rally Aura.");

                    hud->trainStatusLabel = w.entity("DrawerTrainStatusLabel")
                        .set(flecs::Parent{slot})
                        .set<Transform2D>({.position = {0.f, trainY + 120.f}, .positionZ = 3u})
                        .add<Transform2DGpu>()
                        .set(UILabel{.text = "Queue: Idle", .fontSize = 11.5f});

                    hud->trainProgressGauge = w.entity("DrawerTrainProgressBar")
                        .set(flecs::Parent{slot})
                        .set<Transform2D>({.position = {0.f, trainY + 142.f}, .positionZ = 3u})
                        .add<Transform2DGpu>()
                        .set(UIProgressBar{
                            .value           = 0.0f,
                            .size            = {304.f, 16.f},
                            .valueSmoothTime = 0.06f,
                            .trailSmoothTime = 0.0f,
                            .fillColor       = Lu::UI::srgb(0.95f, 0.78f, 0.24f, 1.f),
                            .shimmerSpeed    = 0.6f,
                            .leadingSpark    = 0.65f
                        });
                }
            });

        // =====================================================================
        // 3. RIGHT SLIDE-OUT DRAWER: TACTICAL LENSES & THEME SWITCHER
        // =====================================================================
        hud->lensesDrawer = world.entity("StrategyLensesDrawer")
            .set<Transform2D>({.positionZ = Lu::UI::Layer::ActiveWindow + 2000u})
            .add<Transform2DGpu>()
            .set(UIDrawer{
                .edge           = UIDrawerEdge::Right,
                .extent         = 292.f,
                .marginStart    = 50.f,
                .marginEnd      = 226.f,
                .title          = "TACTICAL LENSES",
                .subtitle       = "Overlays, Camera & UI Theme",
                .titleIconKind  = Lu::UI::IconKind::Search,
                .contentPadding = {14.f, 12.f},
                .open           = false,
                .glass          = true,
                .createContent  = [hud](flecs::entity slot, glm::vec2) {
                    flecs::world w = slot.world();

                    w.entity("LensNavToggle")
                        .set(flecs::Parent{slot})
                        .set<Transform2D>({.position = {0.f, 4.f}, .positionZ = 3u})
                        .add<Transform2DGpu>()
                        .set(UIToggle{
                            .checked   = false,
                            .label     = "NavMesh & Agent Paths",
                            .style     = UIToggleStyle::Switch,
                            .fontSize  = 13.f,
                            .onChanged = [](flecs::entity e, bool on) {
                                flecs::world cw = e.world();
                                setNavDebugOverlayVisible(cw, on);
                            }
                        });

                    w.entity("LensAIDebugToggle")
                        .set(flecs::Parent{slot})
                        .set<Transform2D>({.position = {0.f, 40.f}, .positionZ = 3u})
                        .add<Transform2DGpu>()
                        .set(UIToggle{
                            .checked   = false,
                            .label     = "AI Vision Cones & Tethers",
                            .style     = UIToggleStyle::Switch,
                            .fontSize  = 13.f,
                            .onChanged = [](flecs::entity e, bool on) {
                                flecs::world cw = e.world();
                                setAIDebugOverlayVisible(cw, on);
                            }
                        });

                    w.entity("LensEdgePanToggle")
                        .set(flecs::Parent{slot})
                        .set<Transform2D>({.position = {0.f, 76.f}, .positionZ = 3u})
                        .add<Transform2DGpu>()
                        .set(UIToggle{
                            .checked   = false,
                            .label     = "Screen-Edge Camera Pan",
                            .style     = UIToggleStyle::Switch,
                            .fontSize  = 13.f,
                            .onChanged = [](flecs::entity e, bool on) {
                                if (auto* gs = e.world().try_get_mut<StrategyGameState>()) {
                                    gs->edgePanEnabled = on;
                                }
                            }
                        });

                    w.entity("LensDebugStripToggle")
                        .set(flecs::Parent{slot})
                        .set<Transform2D>({.position = {0.f, 112.f}, .positionZ = 3u})
                        .add<Transform2DGpu>()
                        .set(UIToggle{
                            .checked   = false,
                            .label     = "Engine Telemetry Strip",
                            .style     = UIToggleStyle::Switch,
                            .fontSize  = 13.f,
                            .onChanged = [hud](flecs::entity e, bool on) {
                                if (auto* gs = e.world().try_get_mut<StrategyGameState>()) {
                                    gs->debugStripVisible = on;
                                }
                            }
                        });

                    w.entity().set(flecs::Parent{slot})
                        .set<Transform2D>({.position = {0.f, 160.f}, .positionZ = 2u})
                        .add<Transform2DGpu>()
                        .set(UILabel{
                            .text     = "INTERFACE THEME",
                            .fontSize = 11.f,
                            .color    = Lu::UI::srgb(0.95f, 0.82f, 0.42f, 1.f)
                        });

                    auto addThemeBtn = [&](const char* name, const char* label, float y, auto themeFn) {
                        w.entity(name)
                            .set(flecs::Parent{slot})
                            .set<Transform2D>({.position = {0.f, y}, .positionZ = 3u})
                            .add<Transform2DGpu>()
                            .set(UIButton{
                                .text     = label,
                                .fontSize = 12.f,
                                .useStyle = true,
                                .variant  = UIButtonVariant::Secondary,
                                .size     = {256.f, 32.f},
                                .onClicked = [themeFn](flecs::entity e) {
                                    Lu::UI::setTheme(e.world(), themeFn());
                                }
                            });
                    };
                    addThemeBtn("ThemeBtnGold",  "Imperial Gold (4X Strategy)",   182.f, Lu::UI::Themes::ImperialGold);
                    addThemeBtn("ThemeBtnArc",   "Arcane Obsidian (Fantasy)",     220.f, Lu::UI::Themes::ArcaneObsidian);
                    addThemeBtn("ThemeBtnIron",  "Grim Iron (Dark Medieval)",     258.f, Lu::UI::Themes::GrimIron);
                    addThemeBtn("ThemeBtnSlate", "Tactical Slate (High-Contrast)",296.f, Lu::UI::Themes::TacticalSlate);
                }
            });

        // =====================================================================
        // 4. BOTTOM-LEFT SELECTION INSPECTOR PANEL
        // =====================================================================
        auto inspector = world.entity("StrategySelectionInspector")
            .set<Transform2D>({.positionZ = Lu::UI::Layer::HUD + 12u})
            .add<Transform2DGpu>()
            .set(UIAnchor{.preset = UIAnchorPreset::BottomLeft, .offset = {14.f, -14.f}, .size = {430.f, 154.f}})
            .set(UIPanel{.size = {430.f, 154.f}, .useThemeSurface = true, .glass = true, .blockPointer = true});

        hud->inspectorTitle = world.entity("InspectorTitle")
            .set(flecs::Parent{inspector})
            .set<Transform2D>({.position = {14.f, 10.f}, .positionZ = 4u})
            .add<Transform2DGpu>()
            .set(UILabel{
                .text     = "CROWN & BASTION — TACTICAL COMMAND",
                .fontSize = 14.f,
                .color    = Lu::UI::srgb(0.95f, 0.84f, 0.44f, 1.f)
            });

        hud->inspectorSubtitle = world.entity("InspectorSubtitle")
            .set(flecs::Parent{inspector})
            .set<Transform2D>({.position = {14.f, 32.f}, .positionZ = 4u})
            .add<Transform2DGpu>()
            .set(UILabel{.text = "No unit or structure selected", .fontSize = 12.f});

        hud->inspectorHpBar = world.entity("InspectorHpBar")
            .set(flecs::Parent{inspector})
            .set<Transform2D>({.position = {14.f, 54.f}, .positionZ = 4u})
            .add<Transform2DGpu>()
            .set(UIProgressBar{
                .value           = 1.0f,
                .size            = {402.f, 14.f},
                .valueSmoothTime = 0.08f,
                .fillColor       = Lu::UI::srgb(0.28f, 0.84f, 0.46f, 1.f)
            });

        hud->inspectorDetails = world.entity("InspectorDetails")
            .set(flecs::Parent{inspector})
            .set<Transform2D>({.position = {14.f, 76.f}, .positionZ = 4u})
            .add<Transform2DGpu>()
            .set(UILabel{
                .text     = "LMB/Drag: Select  |  RMB: Move / Gather / Build  |  B: Build Drawer",
                .fontSize = 11.5f,
                .color    = Lu::UI::srgb(0.80f, 0.84f, 0.90f, 1.f)
            });

        // Quick Inspector Context Action Buttons
        auto addInspBtn = [&](const char* name, float x, float w, const char* label,
                              UIButtonVariant var, std::function<void(flecs::entity)> fn) {
            world.entity(name)
                .set(flecs::Parent{inspector})
                .set<Transform2D>({.position = {x, 112.f}, .positionZ = 4u})
                .add<Transform2DGpu>()
                .set(UIButton{
                    .text      = label,
                    .fontSize  = 11.f,
                    .useStyle  = true,
                    .variant   = var,
                    .size      = {w, 30.f},
                    .onClicked = std::move(fn)
                });
        };

        addInspBtn("InspHoldBtn", 14.f, 88.f, "Hold (H)", UIButtonVariant::Secondary, [](flecs::entity e) {
            flecs::world w = e.world();
            if (auto* sel = w.try_get_mut<SquadSelectionState>()) {
                for (auto u : sel->selectedUnits) {
                    if (!u.is_alive()) continue;
                    cancelWorkerJob(u);
                    if (u.has<Lu::Component::NavTarget>()) u.remove<Lu::Component::NavTarget>();
                    if (auto* cap = u.try_get_mut<Lu::Component::CharacterCapsule>()) cap->stop();
                }
            }
        });

        addInspBtn("InspFocusBtn", 108.f, 92.f, "Focus Cam", UIButtonVariant::Secondary, [](flecs::entity e) {
            flecs::world w = e.world();
            const auto* gs = w.try_get<StrategyGameState>();
            if (!gs || !gs->cameraEntity.is_alive()) return;
            auto* cam = gs->cameraEntity.try_get_mut<RtsCamera>();
            if (!cam) return;

            if (const auto* sel = w.try_get<SquadSelectionState>(); sel && !sel->selectedUnits.empty()) {
                glm::vec3 c(0.f); size_t cnt = 0;
                for (auto u : sel->selectedUnits) {
                    if (const auto* tr = u.try_get<Lu::Component::Transform>()) { c += tr->position; ++cnt; }
                }
                if (cnt > 0) cam->focusOn(c / static_cast<float>(cnt));
            } else if (const auto* bm = w.try_get<BuildingManagerState>(); bm && bm->selectedBuilding.is_alive()) {
                if (const auto* pb = bm->selectedBuilding.try_get<PlacedBuilding>()) cam->focusOn(pb->basePosition);
            }
        });

        addInspBtn("InspRallyBtn", 206.f, 102.f, "Rally (F)", UIButtonVariant::Primary, [](flecs::entity e) {
            flecs::world w = e.world();
            triggerCommanderRallyAura(w, Faction::Player);
        });

        addInspBtn("InspSelectArmy", 314.f, 102.f, "All Soldiers", UIButtonVariant::Secondary, [](flecs::entity e) {
            flecs::world w = e.world();
            if (auto* sel = w.try_get_mut<SquadSelectionState>()) {
                sel->selectedUnits.clear();
                w.each<const StrategyUnit>([&](flecs::entity u, const StrategyUnit& su) {
                    if (su.faction == Faction::Player && su.archetype != UnitArchetype::Villager) {
                        sel->selectedUnits.push_back(u);
                    }
                });
            }
        });

        // =====================================================================
        // 5. OPTIONAL COMPACT ENGINE TELEMETRY STRIP (Bottom-Center)
        // =====================================================================
        hud->debugStripPanel = world.entity("StrategyDebugStrip")
            .set<Transform2D>({.position = {-900.f, -900.f}, .positionZ = Lu::UI::Layer::HUD + 10u})
            .add<Transform2DGpu>()
            .set(UIPanel{.size = {460.f, 30.f}, .useThemeSurface = true, .glass = true, .blockPointer = false});

        hud->debugStripLabel = world.entity("StrategyDebugStripLabel")
            .set(flecs::Parent{hud->debugStripPanel})
            .set<Transform2D>({.position = {10.f, 7.f}, .positionZ = 4u})
            .add<Transform2DGpu>()
            .set(UILabel{.text = "NavMesh: --", .fontSize = 11.f});

        // =====================================================================
        // 6. BOTTOM-RIGHT INTERACTIVE TACTICAL MINIMAP (208 x 208)
        // =====================================================================
        const float mmPanelSz = hud->minimapSize + 12.f;
        hud->minimapPanel = world.entity("StrategyMinimapPanel")
            .set<Transform2D>({.positionZ = Lu::UI::Layer::HUD + 14u})
            .add<Transform2DGpu>()
            .set(UIAnchor{.preset = UIAnchorPreset::BottomRight, .offset = {-14.f, -14.f}, .size = {mmPanelSz, mmPanelSz}})
            .set(UIPanel{.size = {mmPanelSz, mmPanelSz}, .useThemeSurface = true, .glass = false, .blockPointer = true});

        // Pool 140 lightweight SDF dots for resources, buildings, units, and camera crosshair
        if (const auto* theme = Lu::UI::Style::tryGetTheme(world)) {
            constexpr size_t kPoolSize = 140u;
            hud->minimapDots.reserve(kPoolSize);
            for (size_t i = 0; i < kPoolSize; ++i) {
                Transform2D dt{};
                dt.position  = {-200.f, -200.f};
                dt.scale     = {0.f, 0.f};
                dt.positionZ = 6u;
                auto tEnt = world.entity()
                    .set(flecs::Parent{hud->minimapPanel})
                    .set<Transform2D>(dt)
                    .add<Transform2DGpu>();
                auto mEnt = world.entity()
                    .set(flecs::Parent{tEnt})
                    .set<Mesh2D>({
                        .mesh     = theme->quadMesh,
                        .pipeline = theme->crispSurfacePipeline,
                        .color    = glm::vec4(1.f),
                        .params   = {0.f, 0.f, 0.f, 0.f}
                    });
                hud->minimapDots.push_back({tEnt, mEnt});
            }
        }

        // =====================================================================
        // 7. TOP-RIGHT STRATEGY ALERT TOAST STACK (Civ VI Circular Badges)
        // =====================================================================
        hud->toastStack = world.entity("StrategyToastStack")
            .set<Transform2D>({.positionZ = Lu::UI::Layer::Toast})
            .add<Transform2DGpu>()
            .set(UIAnchor{.preset = UIAnchorPreset::TopRight, .offset = {-18.f, 62.f}, .size = {52.f, 340.f}})
            .set(UIToastStack{
                .width          = 300.f,
                .badgeDiameter  = 48.f,
                .badgePillWidth = 230.f,
                .spacing        = 8.f,
                .growUpward     = false,
                .maxVisible     = 5u
            });

        // Welcome badge
        Lu::UI::pushToast(hud->toastStack, UIToastDef{
            .style    = UIToastStyle::StrategyBadge,
            .severity = UIToastSeverity::Info,
            .title    = "Crown & Bastion Ready",
            .body     = "Click to open Build & Train Drawer",
            .iconKind = Lu::UI::IconKind::Star,
            .duration = 0.f,
            .onClick  = [hud]() {
                if (hud->buildDrawer.is_alive()) Lu::UI::openDrawer(hud->buildDrawer);
            }
        });

        // =====================================================================
        // 8. ZERO-REBUILD PER-FRAME HUD, MINIMAP & ALERT SYNC SYSTEM
        // =====================================================================
        world.system<StrategyGameState, const CursorWorldState, const Lu::Component::InputState>("StrategyHudUpdate")
            .kind(flecs::OnUpdate)
            .each([hud](flecs::iter& it, size_t, StrategyGameState& gs,
                        const CursorWorldState& cw, const Lu::Component::InputState& input) {
                flecs::world w = it.world();
                char buf[256];

                // ---- A. Drain StrategyGameState::pendingAlerts -> UIToastStack ----
                if (!gs.pendingAlerts.empty() && hud->toastStack.is_alive()) {
                    for (const auto& al : gs.pendingAlerts) {
                        const auto sev = static_cast<UIToastSeverity>(std::min<uint8_t>(al.severity, 3u));
                        const glm::vec3 pos = al.focusPos;
                        const bool hasPos = al.hasFocusPos;
                        const flecs::entity camEnt = gs.cameraEntity;
                        Lu::UI::pushToast(hud->toastStack, UIToastDef{
                            .style    = UIToastStyle::StrategyBadge,
                            .severity = sev,
                            .title    = al.title,
                            .body     = al.body,
                            .iconKind = (sev == UIToastSeverity::Danger) ? Lu::UI::IconKind::Cross : Lu::UI::IconKind::Star,
                            .duration = 0.f,
                            .onClick  = [camEnt, pos, hasPos]() {
                                if (hasPos && camEnt.is_alive()) {
                                    if (auto* cam = camEnt.try_get_mut<RtsCamera>()) cam->focusOn(pos, 26.0f);
                                }
                            }
                        });
                    }
                    gs.pendingAlerts.clear();
                }

                // ---- B. Update Top Bar Resource Pills (only mark dirty on value change) ----
                if (const auto* eco = w.try_get<EconomyManagerState>()) {
                    const auto& pe = eco->get(Faction::Player);
                    auto syncPill = [](flecs::entity pill, int32_t& cached, int32_t val, const char* prefix) {
                        if (cached == val || !pill.is_alive()) return;
                        cached = val;
                        if (auto* b = pill.try_get_mut<UIButton>()) {
                            b->text = std::string(prefix) + std::to_string(val);
                            pill.add<UIButtonDirty>();
                        }
                    };
                    syncPill(hud->woodPill,  hud->lastWood,  pe.wood,  "W ");
                    syncPill(hud->stonePill, hud->lastStone, pe.stone, "S ");
                    syncPill(hud->goldPill,  hud->lastGold,  pe.gold,  "G ");
                    syncPill(hud->foodPill,  hud->lastFood,  pe.food,  "F ");
                    syncPill(hud->sciPill,   hud->lastSci,   static_cast<int32_t>(pe.science), "SCI ");
                    if ((hud->lastPopU != pe.popUsed || hud->lastPopC != pe.popCap) && hud->popPill.is_alive()) {
                        hud->lastPopU = pe.popUsed;
                        hud->lastPopC = pe.popCap;
                        if (auto* b = hud->popPill.try_get_mut<UIButton>()) {
                            b->text = "POP " + std::to_string(pe.popUsed) + "/" + std::to_string(pe.popCap);
                            hud->popPill.add<UIButtonDirty>();
                        }
                    }
                }

                // ---- C. Clock & Age ----
                if (hud->clockLabel.is_alive()) {
                    const int totalSec = static_cast<int>(gs.elapsedSimSeconds);
                    std::snprintf(buf, sizeof(buf), "%s  |  %02d:%02d  |  %s",
                                  gs.currentAgeName.c_str(), totalSec / 60, totalSec % 60,
                                  gs.phase == MatchPhase::Paused ? "PAUSED"
                                  : (gs.simSpeed > 1.5f ? "2x" : "1x"));
                    if (auto* l = hud->clockLabel.try_get_mut<UILabel>()) l->text = buf;
                }

                // ---- D. Training Queue inside Build Drawer ----
                if (hud->trainFeedbackTimer > 0.0f) {
                    hud->trainFeedbackTimer = std::max(0.0f, hud->trainFeedbackTimer - it.delta_time());
                }
                size_t totalQueued = 0u;
                bool hasActiveTrain = false;
                UnitArchetype activeType = UnitArchetype::Villager;
                float activeRem = 0.0f, activeTot = 1.0f;
                w.each([&](flecs::entity, const PlacedBuilding& pb, const ProductionQueue& pq) {
                    if (pb.faction != Faction::Player || pq.queue.empty()) return;
                    totalQueued += pq.queue.size();
                    if (!hasActiveTrain) {
                        hasActiveTrain = true;
                        activeType     = pq.queue.front().archetype;
                        activeRem      = pq.queue.front().remainingSeconds;
                        activeTot      = std::max(0.1f, pq.queue.front().totalSeconds);
                    }
                });
                const auto* eco = w.try_get<EconomyManagerState>();
                const bool popCapped = eco && (eco->get(Faction::Player).popUsed >= eco->get(Faction::Player).popCap);

                if (hud->trainStatusLabel.is_alive()) {
                    if (auto* l = hud->trainStatusLabel.try_get_mut<UILabel>()) {
                        if (hud->trainFeedbackTimer > 0.0f && !hasActiveTrain) {
                            l->text  = hud->trainFeedbackMsg;
                            l->color = Lu::UI::srgb(0.98f, 0.62f, 0.28f, 1.f);
                        } else if (hasActiveTrain && popCapped) {
                            std::snprintf(buf, sizeof(buf), "PAUSED (Pop Cap!): %s  [Queue: %zu]",
                                          archetypeName(activeType), totalQueued);
                            l->text  = buf;
                            l->color = Lu::UI::srgb(0.98f, 0.45f, 0.28f, 1.f);
                        } else if (hasActiveTrain) {
                            std::snprintf(buf, sizeof(buf), "Training: %s (%.1fs)  [Queue: %zu]",
                                          archetypeName(activeType), std::max(0.0f, activeRem), totalQueued);
                            l->text  = buf;
                            l->color = Lu::UI::srgb(0.96f, 0.86f, 0.44f, 1.f);
                        } else {
                            l->text  = "Queue: Idle";
                            l->color = Lu::UI::srgb(0.76f, 0.80f, 0.86f, 1.f);
                        }
                    }
                }
                if (hud->trainProgressGauge.is_alive()) {
                    if (auto* g = hud->trainProgressGauge.try_get_mut<UIProgressBar>()) {
                        g->value = hasActiveTrain ? glm::clamp(1.0f - (activeRem / activeTot), 0.0f, 1.0f) : 0.0f;
                    }
                }

                // ---- E. Selection Inspector (Bottom-Left) ----
                const auto* sel = w.try_get<SquadSelectionState>();
                const auto* bm  = w.try_get<BuildingManagerState>();
                auto setInsp = [&](const std::string& t, const std::string& sub, float barVal, const std::string& det) {
                    if (hud->inspectorTitle.is_alive())    if (auto* l = hud->inspectorTitle.try_get_mut<UILabel>())    l->text = t;
                    if (hud->inspectorSubtitle.is_alive()) if (auto* l = hud->inspectorSubtitle.try_get_mut<UILabel>()) l->text = sub;
                    if (hud->inspectorHpBar.is_alive())    if (auto* g = hud->inspectorHpBar.try_get_mut<UIProgressBar>()) g->value = glm::clamp(barVal, 0.f, 1.f);
                    if (hud->inspectorDetails.is_alive())  if (auto* l = hud->inspectorDetails.try_get_mut<UILabel>())  l->text = det;
                };

                if (gs.buildModeActive && bm && !bm->blueprints.empty()) {
                    const auto& bp = bm->blueprints[bm->currentBlueprint % bm->blueprints.size()];
                    setInsp(
                        "BUILD MODE: " + bp.name,
                        std::string(bm->ghostBlocked ? "BLOCKED / UNAFFORDABLE" : "READY — Left-Click to Place") +
                            (bm->ghostSnapped ? "  [SNAPPED]" : ""),
                        bm->ghostBlocked ? 0.0f : 1.0f,
                        "R: Rotate 90 deg  |  Tab: Next Blueprint  |  Esc/RMB: Cancel");
                } else if (sel && sel->selectedUnits.size() == 1u && sel->selectedUnits[0].is_alive()) {
                    flecs::entity u = sel->selectedUnits[0];
                    if (const auto* su = u.try_get<StrategyUnit>()) {
                        std::string jobStr = u.has<Lu::Component::NavMoving>() ? "Moving" : "Idle";
                        if (const auto* wc = u.try_get<WorkerComponent>()) {
                            if (wc->job == WorkerJob::Gather)    jobStr = std::string("Gathering ") + resourceTypeName(wc->lastResourceType) + " (" + std::to_string(wc->carryAmount) + "/" + std::to_string(wc->carryCapacity) + ")";
                            if (wc->job == WorkerJob::Construct) jobStr = "Constructing / Repairing";
                        }
                        std::snprintf(buf, sizeof(buf), "HP %.0f/%.0f   |   ATK %.0f   |   RNG %.1fm   |   %s",
                                      su->hp, su->maxHp, su->attackDamage, su->attackRange, jobStr.c_str());
                        setInsp(
                            std::string(archetypeName(su->archetype)) + " #" + std::to_string(su->unitId),
                            su->faction == Faction::Player ? "Royal Vanguard (Player)" : "Crimson Host (Enemy)",
                            su->hp / std::max(1.f, su->maxHp),
                            buf);
                    }
                } else if (sel && sel->selectedUnits.size() > 1u) {
                    uint32_t counts[4] = {0, 0, 0, 0};
                    float sumHp = 0.f, sumMax = 0.f;
                    for (auto u : sel->selectedUnits) {
                        if (!u.is_alive()) continue;
                        if (const auto* su = u.try_get<StrategyUnit>()) {
                            counts[static_cast<size_t>(su->archetype) % 4u]++;
                            sumHp  += su->hp;
                            sumMax += su->maxHp;
                        }
                    }
                    std::snprintf(buf, sizeof(buf), "%u Cmdr  |  %u Footman  |  %u Marksman  |  %u Villager",
                                  counts[3], counts[1], counts[2], counts[0]);
                    setInsp(
                        "SQUAD SELECTED (" + std::to_string(sel->selectedUnits.size()) + " Units)",
                        buf,
                        sumHp / std::max(1.f, sumMax),
                        "RMB Ground: Formation Move  |  RMB Resource: Gather  |  Ctrl+1..5: Group");
                } else if (bm && bm->selectedBuilding.is_alive()) {
                    if (const auto* pb = bm->selectedBuilding.try_get<PlacedBuilding>()) {
                        std::string sub = (pb->faction == Faction::Player ? "Player Structure" : "Enemy Structure");
                        if (pb->underConstruction) {
                            std::snprintf(buf, sizeof(buf), "Under Construction: %d%%  (Right-click with Villager)",
                                          static_cast<int>(pb->buildProgress * 100.f));
                            setInsp(buildingTypeName(pb->type), sub, pb->buildProgress, buf);
                        } else {
                            size_t qSz = 0;
                            if (const auto* pq = bm->selectedBuilding.try_get<ProductionQueue>()) qSz = pq->queue.size();
                            std::snprintf(buf, sizeof(buf), "HP %.0f/%.0f   |   Queue: %zu   |   RMB: Set Rally   |   X: Demolish",
                                          pb->hp, pb->maxHp, qSz);
                            setInsp(buildingTypeName(pb->type), sub, pb->hp / std::max(1.f, pb->maxHp), buf);
                        }
                    }
                } else {
                    const auto* cs = w.try_get<StrategyCombatState>();
                    const uint32_t kills = cs ? cs->unitsKilled[static_cast<size_t>(Faction::Player)] : 0u;
                    const uint32_t razed = cs ? cs->buildingsRazed[static_cast<size_t>(Faction::Player)] : 0u;
                    std::snprintf(buf, sizeof(buf), "Kills: %u  |  Buildings Razed: %u  |  Shift+RMB: Attack-Move  |  F: Rally",
                                  kills, razed);
                    setInsp(
                        "CROWN & BASTION — PHASE 7",
                        buf,
                        1.0f,
                        "RMB Enemy: Focus Attack  |  B: Build  |  WASD: Pan  |  Space: Base");
                }

                // ---- F. Optional Telemetry Strip ----
                if (hud->debugStripPanel.is_alive()) {
                    if (auto* tr2 = hud->debugStripPanel.try_get_mut<Transform2D>()) {
                        if (gs.debugStripVisible) {
                            tr2->position = {460.f, static_cast<float>(Lu::Core::windowHeight) - 44.f};
                            uint32_t polys = 0, tiles = 0;
                            if (gs.navMeshEntity.is_alive()) {
                                if (const auto* nms = gs.navMeshEntity.try_get<Lu::Component::NavMeshState>(); nms && nms->runtime) {
                                    polys = nms->runtime->polyCount;
                                    tiles = nms->runtime->tileCount;
                                }
                            }
                            std::snprintf(buf, sizeof(buf), "NavMesh: %u tiles / %u polys  |  Cursor: (%+.1f, %+.1f)",
                                          tiles, polys, cw.worldPoint.x, cw.worldPoint.z);
                            if (hud->debugStripLabel.is_alive()) {
                                if (auto* l = hud->debugStripLabel.try_get_mut<UILabel>()) l->text = buf;
                            }
                        } else {
                            tr2->position = {-900.f, -900.f};
                        }
                    }
                }

                // ---- G. Interactive Tactical Minimap Click/Drag + Live Dot Pool ----
                if (hud->minimapPanel.is_alive()) {
                    const float winW = static_cast<float>(Lu::Core::windowWidth);
                    const float winH = static_cast<float>(Lu::Core::windowHeight);
                    const float mmSz = hud->minimapSize;
                    const float mmOriginX = winW - 14.f - (mmSz + 12.f) + 6.f;
                    const float mmOriginY = winH - 14.f - (mmSz + 12.f) + 6.f;

                    const glm::vec2 cur = input.cursor.position;
                    const bool overMinimap =
                        cur.x >= mmOriginX && cur.x <= mmOriginX + mmSz &&
                        cur.y >= mmOriginY && cur.y <= mmOriginY + mmSz;

                    if (overMinimap && input.wasMouseButtonPressedThisFrame(Lu::MouseButton::mouseLeft)) {
                        hud->minimapDragging = true;
                    }
                    if (!input.isMouseButtonDown(Lu::MouseButton::mouseLeft)) {
                        hud->minimapDragging = false;
                    }
                    if (hud->minimapDragging && gs.cameraEntity.is_alive()) {
                        const float nx = std::clamp((cur.x - mmOriginX) / mmSz, 0.f, 1.f);
                        const float nz = std::clamp((cur.y - mmOriginY) / mmSz, 0.f, 1.f);
                        const float wx = (nx * 2.f - 1.f) * kMapHalfExtent;
                        const float wz = (nz * 2.f - 1.f) * kMapHalfExtent;
                        if (auto* cam = gs.cameraEntity.try_get_mut<RtsCamera>()) {
                            cam->focusOn(glm::vec3(wx, 0.f, wz));
                        }
                    }

                    // Populate minimap dots
                    size_t dotIdx = 0u;
                    auto putDot = [&](const glm::vec3& wp, float sz, const glm::vec4& col) {
                        if (dotIdx >= hud->minimapDots.size()) return;
                        const float nx = std::clamp((wp.x / kMapHalfExtent) * 0.5f + 0.5f, 0.f, 1.f);
                        const float nz = std::clamp((wp.z / kMapHalfExtent) * 0.5f + 0.5f, 0.f, 1.f);
                        const float px = 6.f + nx * mmSz - sz * 0.5f;
                        const float py = 6.f + nz * mmSz - sz * 0.5f;
                        auto& d = hud->minimapDots[dotIdx++];
                        if (auto* tr = d.transformEnt.try_get_mut<Transform2D>()) {
                            tr->position = {px, py};
                            tr->scale    = {sz, sz};
                        }
                        if (auto* m = d.meshEnt.try_get_mut<Mesh2D>()) {
                            m->color = col;
                        }
                    };

                    // Resource nodes
                    w.each<const ResourceNode>([&](flecs::entity, const ResourceNode& rn) {
                        glm::vec4 c = Lu::UI::srgb(0.26f, 0.72f, 0.28f, 0.85f);
                        if (rn.type == ResourceType::Stone) c = Lu::UI::srgb(0.68f, 0.70f, 0.74f, 0.85f);
                        if (rn.type == ResourceType::Gold)  c = Lu::UI::srgb(0.98f, 0.82f, 0.22f, 0.95f);
                        if (rn.type == ResourceType::Food)  c = Lu::UI::srgb(0.92f, 0.30f, 0.40f, 0.85f);
                        putDot(rn.basePosition, 4.0f, c);
                    });
                    // Placed buildings
                    w.each<const PlacedBuilding>([&](flecs::entity, const PlacedBuilding& pb) {
                        const glm::vec4 c = (pb.faction == Faction::Player)
                            ? Lu::UI::srgb(0.24f, 0.62f, 1.00f, 1.0f)
                            : Lu::UI::srgb(0.96f, 0.24f, 0.24f, 1.0f);
                        putDot(pb.basePosition, pb.type == BuildingType::TownHall ? 8.5f : 6.0f, c);
                    });
                    // Live units
                    w.each([&](flecs::entity, const StrategyUnit& su, const Lu::Component::Transform& tr) {
                        glm::vec4 c = (su.faction == Faction::Player)
                            ? Lu::UI::srgb(0.32f, 0.96f, 0.90f, 1.0f)
                            : Lu::UI::srgb(1.00f, 0.44f, 0.20f, 1.0f);
                        if (su.archetype == UnitArchetype::Commander) c = Lu::UI::srgb(1.0f, 0.92f, 0.30f, 1.0f);
                        putDot(tr.position, su.archetype == UnitArchetype::Commander ? 6.0f : 4.2f, c);
                    });
                    // Camera target crosshair dot
                    if (gs.cameraEntity.is_alive()) {
                        if (const auto* cam = gs.cameraEntity.try_get<RtsCamera>()) {
                            putDot(cam->target, 7.0f, Lu::UI::srgb(1.0f, 1.0f, 1.0f, 0.92f));
                        }
                    }
                    // Hide unused pooled dots
                    for (; dotIdx < hud->minimapDots.size(); ++dotIdx) {
                        if (auto* tr = hud->minimapDots[dotIdx].transformEnt.try_get_mut<Transform2D>()) {
                            tr->scale = {0.f, 0.f};
                        }
                    }
                }
            });
    }
};

} // namespace Strategy
