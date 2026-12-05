#include "App.hpp"
#include "UITheme.hpp"
#include "UIAnchor.hpp"
#include "UIGauge.hpp"
#include "UIToastStack.hpp"
#include "UIToastStackModule.hpp"
#include "UITooltip.hpp"
#include "UIDropdown.hpp"
#include "UIStack.hpp"
#include "UIPanel.hpp"
#include "UILabel.hpp"
#include "UIButton.hpp"
#include "component/Transform2D.hpp"
#include "component/Transform2DGpu.hpp"
#include "component/InputState.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <string>

namespace Demo26 {

static std::string findFont() {
    for (const auto& path : {
             "C:/Windows/Fonts/segoeui.ttf",
             "C:/Windows/Fonts/arial.ttf",
             "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
             "/usr/share/fonts/TTF/DejaVuSans.ttf"}) {
        if (std::filesystem::exists(path)) return path;
    }
    return {};
}

struct SpellSlot {
    const char* name;
    const char* hotkey;
    Lu::KeyCode key;
    uint8_t icon;
    float maxCooldown;
    float remaining{0.f};
    float manaCost{0.f};
    float hpDelta{0.f};
    flecs::entity entity{};
};

struct CombatState {
    float hp{0.82f};
    float mp{0.68f};
    float xp{0.42f};
    uint32_t level{42u};

    // Cast bar
    bool casting{false};
    float castElapsed{0.f};
    float castDuration{2.2f};
    std::string castName{"Pyroblast"};

    // Civ VI Next-Turn Ring
    uint32_t turnNumber{14u};
    bool advancingTurn{false};
    float turnProgress{1.f};

    std::array<SpellSlot, 6> spells{{
        {"Firebolt",      "1", Lu::KeyCode::key1, Lu::UI::IconKind::Star,         2.5f, 0.f, 0.08f,  0.f},
        {"Shield Wall",   "2", Lu::KeyCode::key2, Lu::UI::IconKind::Lock,         6.0f, 0.f, 0.12f,  0.f},
        {"Rejuvenate",    "3", Lu::KeyCode::key3, Lu::UI::IconKind::Plus,         4.5f, 0.f, 0.14f,  0.22f},
        {"Blood Pact",    "4", Lu::KeyCode::key4, Lu::UI::IconKind::Minus,        5.0f, 0.f, -0.30f, -0.15f},
        {"Arcane Surge",  "5", Lu::KeyCode::key5, Lu::UI::IconKind::Gear,         8.0f, 0.f, 0.20f,  0.f},
        {"Meteor Strike", "6", Lu::KeyCode::key6, Lu::UI::IconKind::Cross,       10.0f, 0.f, 0.28f,  0.f}
    }};

    flecs::entity hpBar{};
    flecs::entity mpBar{};
    flecs::entity castBar{};
    flecs::entity xpBar{};
    flecs::entity lifeOrb{};
    flecs::entity manaOrb{};
    flecs::entity turnRing{};
    flecs::entity bannerStack{};
    flecs::entity badgeStack{};
    flecs::entity statusLabel{};
    std::string statusMsg{"Click test buttons or press keys 1-6 to trigger spell cooldown sweeps, orbs, damage trails & toasts!"};
    uint32_t badgeCounter{0u};
};

struct CombatGaugesShowcase {
    explicit CombatGaugesShowcase(flecs::world& world) {
        using namespace Lu::Component;
        using namespace Lu::UI;

        auto st = std::make_shared<CombatState>();

        // ---- 1. Top Anchored Header + Theme Switcher ----
        world.entity("HeaderPanel")
            .set<Transform2D>({.positionZ = Layer::HUD})
            .add<Transform2DGpu>()
            .set(UIAnchor{.preset = UIAnchorPreset::StretchTop, .offset = {20.f, 14.f}, .size = {0.f, 54.f}, .matchParent = false})
            .set(UIPanel{
                .size = {1240.f, 54.f},
                .useThemeSurface = true,
                .title = "LUENGINE UI PHASE 5  -  COMBAT GAUGES, COOLDOWNS & NOTIFICATIONS",
                .titleSize = 17.f,
                .titlePadding = {18.f, 15.f}
            });

        world.entity("ThemeSwitcher")
            .set<Transform2D>({.positionZ = Layer::HUD + 20})
            .add<Transform2DGpu>()
            .set(UIAnchor{.preset = UIAnchorPreset::TopRight, .offset = {-32.f, 24.f}, .size = {320.f, 34.f}, .matchParent = false})
            .set(UISegmentedControl{
                .options = {"Arcane", "Imperial", "Grim", "Tactical"},
                .selectedIndex = 0u,
                .size = {320.f, 34.f},
                .onChanged = [st](flecs::entity e, uint32_t idx) {
                    const char* names[] = {"ArcaneObsidian", "ImperialGold", "GrimIron", "TacticalSlate"};
                    UITheme themes[] = {Themes::ArcaneObsidian(), Themes::ImperialGold(), Themes::GrimIron(), Themes::TacticalSlate()};
                    Lu::UI::setTheme(e.world(), themes[idx % 4]);
                    st->statusMsg = std::string("Theme switched to ") + names[idx % 4];
                }
            });

        // ---- 2. Toast Stacks (Top-Right Banners + Bottom-Right Strategy Badges) ----
        st->bannerStack = world.entity("BannerToastStack")
            .set<Transform2D>({.positionZ = Layer::Toast})
            .add<Transform2DGpu>()
            .set(UIAnchor{.preset = UIAnchorPreset::TopRight, .offset = {-22.f, 84.f}, .size = {0.f, 0.f}, .matchParent = false})
            .set(UIToastStack{
                .width = 320.f,
                .spacing = 10.f,
                .growUpward = false,
                .maxVisible = 5u
            });

        st->badgeStack = world.entity("StrategyBadgeStack")
            .set<Transform2D>({.positionZ = Layer::HUD + 80})
            .add<Transform2DGpu>()
            .set(UIAnchor{.preset = UIAnchorPreset::BottomRight, .offset = {-24.f, -86.f}, .size = {0.f, 0.f}, .matchParent = false})
            .set(UIToastStack{
                .badgeDiameter = 52.f,
                .badgePillWidth = 230.f,
                .spacing = 12.f,
                .growUpward = true,
                .maxVisible = 5u
            });

        // Seed 2 initial Civ VI-style strategy badges so they are immediately visible to hover/click
        Lu::UI::pushToast(st->badgeStack, UIToastDef{
            .style = UIToastStyle::StrategyBadge,
            .severity = UIToastSeverity::Warning,
            .title = "Choose Research",
            .body = "Left-click to open tech, right-click to dismiss",
            .iconKind = IconKind::Gear,
            .duration = 0.f,
            .onClick = [st]() { st->statusMsg = "Strategy Badge clicked: Opened Research Queue!"; }
        });
        Lu::UI::pushToast(st->badgeStack, UIToastDef{
            .style = UIToastStyle::StrategyBadge,
            .severity = UIToastSeverity::Danger,
            .title = "Barbarian Raid!",
            .body = "Northern outpost under attack",
            .iconKind = IconKind::Cross,
            .duration = 0.f,
            .onClick = [st]() { st->statusMsg = "Strategy Badge clicked: Jumped camera to Northern Outpost!"; }
        });

        // ---- 3. Left Panel: Linear UIProgressBars + Interactive Combat Controls ----
        auto barsPanel = world.entity("BarsPanel")
            .set<Transform2D>({.position = {20.f, 84.f}, .positionZ = Layer::HUD})
            .add<Transform2DGpu>()
            .set(UIPanel{
                .size = {460.f, 340.f},
                .useThemeSurface = true,
                .title = "UIProgressBar (Damage Trail, Segments, Shimmer)",
                .titleSize = 15.f,
                .titlePadding = {16.f, 12.f}
            });

        UIStack barsStack{};
        barsStack.direction = UIStackDirection::Vertical;
        barsStack.size = {428.f, 286.f};
        barsStack.spacing = {0.f, 12.f};

        // Health bar (10 segments + slower amber damage trail)
        barsStack.addItem([st](flecs::entity s, uint32_t) {
            st->hpBar = s;
            s.set(UIProgressBar{
                .value = st->hp,
                .size = {428.f, 28.f},
                .cornerRadius = 6.f,
                .valueSmoothTime = 0.05f,
                .trailSmoothTime = 0.60f,
                .fillColor = srgb(0.76f, 0.14f, 0.18f, 1.f),
                .fillEndColor = srgb(0.95f, 0.28f, 0.26f, 1.f),
                .trailColor = srgb(0.98f, 0.78f, 0.24f, 0.92f),
                .segments = 10u,
                .shimmerSpeed = 0.f,
                .leadingSpark = 0.55f,
                .formatLabel = [](float v) {
                    return "HP  " + std::to_string(static_cast<int>(std::round(v * 1000.f))) + " / 1000";
                },
                .fontSize = 13.f
            });
        });

        // Mana bar (animated shimmer)
        barsStack.addItem([st](flecs::entity s, uint32_t) {
            st->mpBar = s;
            s.set(UIProgressBar{
                .value = st->mp,
                .size = {428.f, 24.f},
                .cornerRadius = 6.f,
                .valueSmoothTime = 0.07f,
                .trailSmoothTime = 0.40f,
                .fillColor = srgb(0.12f, 0.34f, 0.82f, 1.f),
                .fillEndColor = srgb(0.24f, 0.76f, 0.98f, 1.f),
                .trailColor = srgb(0.62f, 0.88f, 1.f, 0.85f),
                .segments = 0u,
                .shimmerSpeed = 0.45f,
                .leadingSpark = 0.65f,
                .formatLabel = [](float v) {
                    return "MANA  " + std::to_string(static_cast<int>(std::round(v * 600.f))) + " / 600";
                },
                .fontSize = 12.f
            });
        });

        // Cast bar
        barsStack.addItem([st](flecs::entity s, uint32_t) {
            st->castBar = s;
            s.set(UIProgressBar{
                .value = 0.f,
                .size = {428.f, 22.f},
                .cornerRadius = 5.f,
                .valueSmoothTime = 0.f,
                .trailSmoothTime = 0.f,
                .fillColor = srgb(0.88f, 0.48f, 0.12f, 1.f),
                .fillEndColor = srgb(0.99f, 0.82f, 0.26f, 1.f),
                .segments = 0u,
                .shimmerSpeed = 0.85f,
                .leadingSpark = 0.90f,
                .label = "Ready to Cast",
                .fontSize = 12.f
            });
        });

        // XP bar (20 segments)
        barsStack.addItem([st](flecs::entity s, uint32_t) {
            st->xpBar = s;
            s.set(UIProgressBar{
                .value = st->xp,
                .size = {428.f, 18.f},
                .cornerRadius = 4.f,
                .valueSmoothTime = 0.10f,
                .trailSmoothTime = 0.f,
                .fillColor = srgb(0.18f, 0.68f, 0.42f, 1.f),
                .fillEndColor = srgb(0.56f, 0.92f, 0.44f, 1.f),
                .segments = 20u,
                .shimmerSpeed = 0.25f,
                .leadingSpark = 0.45f,
                .formatLabel = [st](float v) {
                    return "LVL " + std::to_string(st->level) + "  -  " + std::to_string(static_cast<int>(std::round(v * 100.f))) + "% XP";
                },
                .fontSize = 11.f
            });
        });

        // Combat test buttons row 1
        barsStack.addItem([st](flecs::entity rowSlot, uint32_t) {
            UIStack row{};
            row.direction = UIStackDirection::Horizontal;
            row.size = {428.f, 36.f};
            row.spacing = {8.f, 0.f};
            row.addItem([st](flecs::entity b, uint32_t) {
                b.set(UIButton{
                    .text = "Damage -18%", .fontSize = 13.f, .variant = UIButtonVariant::Danger, .size = {136.f, 36.f},
                    .onClicked = [st](flecs::entity) {
                        st->hp = std::max(0.f, st->hp - 0.18f);
                        st->statusMsg = "Took 180 damage! Watch the amber damage-lag trail ease down.";
                    }
                });
            });
            row.addItem([st](flecs::entity b, uint32_t) {
                b.set(UIButton{
                    .text = "Heal +25%", .fontSize = 13.f, .variant = UIButtonVariant::Primary, .size = {136.f, 36.f},
                    .onClicked = [st](flecs::entity) {
                        st->hp = std::min(1.f, st->hp + 0.25f);
                        st->statusMsg = "Healed +250 HP!";
                    }
                });
            });
            row.addItem([st](flecs::entity b, uint32_t) {
                b.set(UIButton{
                    .text = "Start Cast", .fontSize = 13.f, .variant = UIButtonVariant::Secondary, .size = {140.f, 36.f},
                    .onClicked = [st](flecs::entity) {
                        st->casting = true;
                        st->castElapsed = 0.f;
                        st->castName = "Pyroblast";
                        st->statusMsg = "Casting Pyroblast (2.2s)...";
                    }
                });
            });
            rowSlot.set(row);
        });

        // Combat test buttons row 2
        barsStack.addItem([st](flecs::entity rowSlot, uint32_t) {
            UIStack row{};
            row.direction = UIStackDirection::Horizontal;
            row.size = {428.f, 36.f};
            row.spacing = {8.f, 0.f};
            row.addItem([st](flecs::entity b, uint32_t) {
                b.set(UIButton{
                    .text = "Mana -20%", .fontSize = 13.f, .variant = UIButtonVariant::Secondary, .size = {136.f, 36.f},
                    .onClicked = [st](flecs::entity) {
                        st->mp = std::max(0.f, st->mp - 0.20f);
                        st->statusMsg = "Spent 120 Mana.";
                    }
                });
            });
            row.addItem([st](flecs::entity b, uint32_t) {
                b.set(UIButton{
                    .text = "Refill MP", .fontSize = 13.f, .variant = UIButtonVariant::Secondary, .size = {136.f, 36.f},
                    .onClicked = [st](flecs::entity) {
                        st->mp = 1.f;
                        st->statusMsg = "Mana restored to 100%!";
                    }
                });
            });
            row.addItem([st](flecs::entity b, uint32_t) {
                b.set(UIButton{
                    .text = "+20% XP", .fontSize = 13.f, .variant = UIButtonVariant::Primary, .size = {140.f, 36.f},
                    .onClicked = [st](flecs::entity) {
                        st->xp += 0.20f;
                        if (st->xp >= 1.f) {
                            st->xp -= 1.f;
                            ++st->level;
                            Lu::UI::pushToast(st->bannerStack, UIToastDef{
                                .style = UIToastStyle::Banner,
                                .severity = UIToastSeverity::Success,
                                .title = "Level Up! (Level " + std::to_string(st->level) + ")",
                                .body = "You gained +1 Skill Point and restored full HP/Mana.",
                                .iconKind = IconKind::Star,
                                .duration = 5.0f
                            });
                            st->hp = 1.f;
                            st->mp = 1.f;
                        }
                        st->statusMsg = "Gained +20% XP!";
                    }
                });
            });
            rowSlot.set(row);
        });

        world.entity("BarsStack").set(flecs::Parent{barsPanel})
            .set<Transform2D>({.position = {16.f, 44.f}, .positionZ = 4u})
            .add<Transform2DGpu>()
            .set(barsStack);

        // ---- 4. Center Panel: UIToastStack Triggers & Civ VI Next-Turn Ring ----
        auto notifyPanel = world.entity("NotifyPanel")
            .set<Transform2D>({.position = {500.f, 84.f}, .positionZ = Layer::HUD})
            .add<Transform2DGpu>()
            .set(UIPanel{
                .size = {400.f, 340.f},
                .useThemeSurface = true,
                .title = "UIRadialGauge (Ring) & UIToastStack Controls",
                .titleSize = 15.f,
                .titlePadding = {16.f, 12.f}
            });

        // Civ VI Next-Turn Ring Gauge
        st->turnRing = world.entity("NextTurnRing").set(flecs::Parent{notifyPanel})
            .set<Transform2D>({.position = {32.f, 56.f}, .positionZ = 4u})
            .add<Transform2DGpu>()
            .set(UIRadialGauge{
                .mode = UIRadialMode::Ring,
                .value = 1.f,
                .radius = 52.f,
                .thickness = 10.f,
                .smoothTime = 0.05f,
                .fillColor = srgb(0.24f, 0.76f, 0.98f, 1.f),
                .fillEndColor = srgb(0.96f, 0.76f, 0.24f, 1.f),
                .formatLabel = [st](float) { return "T" + std::to_string(st->turnNumber); },
                .fontSize = 18.f
            });

        world.entity("EndTurnBtn").set(flecs::Parent{notifyPanel})
            .set<Transform2D>({.position = {160.f, 88.f}, .positionZ = 4u})
            .add<Transform2DGpu>()
            .set(UIButton{
                .text = "End Turn", .variant = UIButtonVariant::Primary, .iconKind = IconKind::ChevronRight,
                .size = {210.f, 40.f},
                .onClicked = [st](flecs::entity) {
                    if (!st->advancingTurn) {
                        st->advancingTurn = true;
                        st->turnProgress = 0.f;
                        st->statusMsg = "Advancing to Turn " + std::to_string(st->turnNumber + 1) + "...";
                    }
                }
            });

        // Toast push buttons
        UIStack toastBtns{};
        toastBtns.direction = UIStackDirection::Vertical;
        toastBtns.size = {368.f, 150.f};
        toastBtns.spacing = {0.f, 10.f};

        toastBtns.addItem([st](flecs::entity rowSlot, uint32_t) {
            UIStack row{};
            row.direction = UIStackDirection::Horizontal;
            row.size = {368.f, 36.f};
            row.spacing = {8.f, 0.f};
            row.addItem([st](flecs::entity b, uint32_t) {
                b.set(UIButton{
                    .text = "Info Toast", .fontSize = 13.f, .variant = UIButtonVariant::Secondary, .size = {180.f, 36.f},
                    .onClicked = [st](flecs::entity) {
                        Lu::UI::pushToast(st->bannerStack, UIToastDef{
                            .style = UIToastStyle::Banner, .severity = UIToastSeverity::Info,
                            .title = "Quest Updated", .body = "Return to the High Citadel before dusk.",
                            .iconKind = IconKind::Search, .duration = 4.5f,
                            .onClick = [st]() { st->statusMsg = "Clicked Info Toast!"; }
                        });
                    }
                });
            });
            row.addItem([st](flecs::entity b, uint32_t) {
                b.set(UIButton{
                    .text = "Success Toast", .fontSize = 13.f, .variant = UIButtonVariant::Primary, .size = {180.f, 36.f},
                    .onClicked = [st](flecs::entity) {
                        Lu::UI::pushToast(st->bannerStack, UIToastDef{
                            .style = UIToastStyle::Banner, .severity = UIToastSeverity::Success,
                            .title = "Achievement Unlocked", .body = "Master of Analytical SDF Shaders!",
                            .iconKind = IconKind::Check, .duration = 5.0f
                        });
                    }
                });
            });
            rowSlot.set(row);
        });

        toastBtns.addItem([st](flecs::entity rowSlot, uint32_t) {
            UIStack row{};
            row.direction = UIStackDirection::Horizontal;
            row.size = {368.f, 36.f};
            row.spacing = {8.f, 0.f};
            row.addItem([st](flecs::entity b, uint32_t) {
                b.set(UIButton{
                    .text = "Warning Toast", .fontSize = 13.f, .variant = UIButtonVariant::Secondary, .size = {180.f, 36.f},
                    .onClicked = [st](flecs::entity) {
                        Lu::UI::pushToast(st->bannerStack, UIToastDef{
                            .style = UIToastStyle::Banner, .severity = UIToastSeverity::Warning,
                            .title = "Low Mana Warning", .body = "Mana reserves dropped below 25%.",
                            .iconKind = IconKind::Lock, .duration = 4.5f
                        });
                    }
                });
            });
            row.addItem([st](flecs::entity b, uint32_t) {
                b.set(UIButton{
                    .text = "Danger Toast", .fontSize = 13.f, .variant = UIButtonVariant::Danger, .size = {180.f, 36.f},
                    .onClicked = [st](flecs::entity) {
                        Lu::UI::pushToast(st->bannerStack, UIToastDef{
                            .style = UIToastStyle::Banner, .severity = UIToastSeverity::Danger,
                            .title = "Boss Enraged!", .body = "Incoming AoE devastation in 3 seconds!",
                            .iconKind = IconKind::Cross, .duration = 5.5f
                        });
                    }
                });
            });
            rowSlot.set(row);
        });

        toastBtns.addItem([st](flecs::entity b, uint32_t) {
            b.set(UIButton{
                .text = "+ Push Civ VI Strategy Badge (Bottom-Right)", .fontSize = 13.f,
                .variant = UIButtonVariant::Primary, .iconKind = IconKind::Plus, .size = {368.f, 38.f},
                .onClicked = [st](flecs::entity) {
                    ++st->badgeCounter;
                    const UIToastSeverity sevs[] = {UIToastSeverity::Info, UIToastSeverity::Success, UIToastSeverity::Warning, UIToastSeverity::Danger};
                    const uint8_t icons[] = {IconKind::Star, IconKind::Check, IconKind::Gear, IconKind::Cross};
                    const char* titles[] = {"Envoy Available", "Wonder Completed!", "Trade Route Ready", "City Under Siege"};
                    const uint32_t k = st->badgeCounter % 4;
                    Lu::UI::pushToast(st->badgeStack, UIToastDef{
                        .style = UIToastStyle::StrategyBadge,
                        .severity = sevs[k],
                        .title = titles[k],
                        .body = "Hover to inspect, right-click to dismiss",
                        .iconKind = icons[k],
                        .duration = 0.f,
                        .onClick = [st, title = std::string(titles[k])]() {
                            st->statusMsg = "Strategy Badge acted: " + title;
                        }
                    });
                }
            });
        });

        world.entity("ToastButtonsStack").set(flecs::Parent{notifyPanel})
            .set<Transform2D>({.position = {16.f, 184.f}, .positionZ = 4u})
            .add<Transform2DGpu>()
            .set(toastBtns);

        // ---- 5. Bottom-Center Path of Exile Liquid Orbs + 6-Slot Action Bar (UIButton + CooldownSweep) ----
        auto hudTray = world.entity("CombatActionTray")
            .set<Transform2D>({.positionZ = Layer::HUD + 10})
            .add<Transform2DGpu>()
            .set(UIAnchor{.preset = UIAnchorPreset::BottomCenter, .offset = {0.f, -66.f}, .size = {740.f, 148.f}, .matchParent = false});

        // Left Liquid Orb: LIFE
        st->lifeOrb = world.entity("LifeOrb").set(flecs::Parent{hudTray})
            .set<Transform2D>({.position = {0.f, 4.f}, .positionZ = 4u})
            .add<Transform2DGpu>()
            .set(UITooltip{.title = "Life LiquidOrb", .body = "Path of Exile-style SDF liquid globe with dual-sine meniscus, Fresnel rim & specular gloss."})
            .set(UIRadialGauge{
                .mode = UIRadialMode::LiquidOrb,
                .value = st->hp,
                .radius = 68.f,
                .waveAmplitude = 0.042f,
                .waveSpeed = 2.6f,
                .rimGlowStrength = 0.65f,
                .smoothTime = 0.09f,
                .fillColor = srgb(0.62f, 0.06f, 0.10f, 1.f),
                .fillEndColor = srgb(0.98f, 0.24f, 0.22f, 1.f),
                .frameColor = srgb(0.76f, 0.62f, 0.34f, 1.f),
                .formatLabel = [](float v) { return std::to_string(static_cast<int>(std::round(v * 100.f))) + "%"; },
                .fontSize = 18.f
            });

        // Right Liquid Orb: MANA
        st->manaOrb = world.entity("ManaOrb").set(flecs::Parent{hudTray})
            .set<Transform2D>({.position = {604.f, 4.f}, .positionZ = 4u})
            .add<Transform2DGpu>()
            .set(UITooltip{.title = "Mana LiquidOrb", .body = "Synced live to Mana reserves via zero-rebuild Mesh2D parameter updates."})
            .set(UIRadialGauge{
                .mode = UIRadialMode::LiquidOrb,
                .value = st->mp,
                .radius = 68.f,
                .waveAmplitude = 0.040f,
                .waveSpeed = 2.2f,
                .rimGlowStrength = 0.68f,
                .smoothTime = 0.09f,
                .fillColor = srgb(0.08f, 0.24f, 0.72f, 1.f),
                .fillEndColor = srgb(0.24f, 0.80f, 0.99f, 1.f),
                .frameColor = srgb(0.76f, 0.62f, 0.34f, 1.f),
                .formatLabel = [](float v) { return std::to_string(static_cast<int>(std::round(v * 100.f))) + "%"; },
                .fontSize = 18.f
            });

        // Center Action Bar Panel (6 composed UIButton + UIRadialGauge(CooldownSweep) slots)
        auto actionPanel = world.entity("ActionBarPanel").set(flecs::Parent{hudTray})
            .set<Transform2D>({.position = {152.f, 48.f}, .positionZ = 2u})
            .add<Transform2DGpu>()
            .set(UIPanel{.size = {436.f, 84.f}, .useThemeSurface = true, .glass = true});

        auto triggerSpell = [st](size_t idx) {
            auto& sp = st->spells[idx];
            if (sp.remaining > 0.f) {
                st->statusMsg = std::string(sp.name) + " is still on cooldown!";
                return;
            }
            if (sp.manaCost > 0.f && st->mp < sp.manaCost) {
                st->statusMsg = "Not enough Mana for " + std::string(sp.name) + "!";
                Lu::UI::pushToast(st->bannerStack, UIToastDef{
                    .style = UIToastStyle::Banner, .severity = UIToastSeverity::Warning,
                    .title = "Insufficient Mana", .body = std::string("Need more Mana to cast ") + sp.name + ".",
                    .iconKind = IconKind::Lock, .duration = 3.0f
                });
                return;
            }
            sp.remaining = sp.maxCooldown;
            st->mp = std::clamp(st->mp - sp.manaCost, 0.f, 1.f);
            st->hp = std::clamp(st->hp + sp.hpDelta, 0.f, 1.f);
            st->statusMsg = std::string("Cast ") + sp.name + " (Cooldown: " + std::to_string(static_cast<int>(sp.maxCooldown)) + "s)";
        };

        for (size_t i = 0; i < st->spells.size(); ++i) {
            const auto& sp = st->spells[i];
            const float x = 14.f + static_cast<float>(i) * 70.f;
            auto slotEnt = world.entity(("SpellSlot_" + std::to_string(i + 1)).c_str())
                .set(flecs::Parent{actionPanel})
                .set<Transform2D>({.position = {x, 12.f}, .positionZ = 4u})
                .add<Transform2DGpu>()
                .set(UITooltip{
                    .title = sp.name,
                    .subtitle = std::string("Hotkey: ") + sp.hotkey + "  |  CD: " + std::to_string(static_cast<int>(sp.maxCooldown)) + "s",
                    .body = "Single entity composing UIButton + UIRadialGauge(CooldownSweep) + UITooltip."
                })
                .set(UIButton{
                    .variant = UIButtonVariant::Secondary,
                    .iconKind = sp.icon,
                    .iconSize = {26.f, 26.f},
                    .hotkeyText = sp.hotkey,
                    .size = {60.f, 60.f},
                    .onClicked = [triggerSpell, i](flecs::entity) { triggerSpell(i); }
                })
                .set(UIRadialGauge{
                    .mode = UIRadialMode::CooldownSweep,
                    .value = 0.f,
                    .size = {60.f, 60.f},
                    .rimGlowStrength = 0.85f,
                    .smoothTime = 0.f,
                    .label = "",
                    .fontSize = 16.f,
                    .labelColor = srgb(1.f, 0.96f, 0.82f, 1.f)
                });
            st->spells[i].entity = slotEnt;
        }

        // ---- 6. Bottom Status Footer ----
        auto footer = world.entity("StatusFooter")
            .set<Transform2D>({.positionZ = Layer::HUD})
            .add<Transform2DGpu>()
            .set(UIAnchor{.preset = UIAnchorPreset::StretchBottom, .offset = {20.f, 10.f}, .size = {0.f, 38.f}, .matchParent = false})
            .set(UIPanel{.size = {1240.f, 38.f}, .useThemeSurface = true, .glass = true});

        st->statusLabel = world.entity("StatusText").set(flecs::Parent{footer})
            .set<Transform2D>({.position = {16.f, 10.f}, .positionZ = 8u})
            .add<Transform2DGpu>()
            .set(UILabel{.text = st->statusMsg, .fontSize = 13.f});

        // ---- 7. Per-Frame Combat Simulation & Live Zero-Rebuild Gauge Sync ----
        world.system<const InputState>("Phase5CombatSim")
            .each([st, triggerSpell](flecs::iter& it, size_t, const InputState& input) {
                const float dt = it.delta_time();

                // Hotkeys 1..6 trigger spell slots
                for (size_t i = 0; i < st->spells.size(); ++i) {
                    if (input.wasKeyPressedThisFrame(st->spells[i].key)) {
                        triggerSpell(i);
                    }
                }

                // Passive gentle mana regen
                st->mp = std::min(1.f, st->mp + dt * 0.015f);

                // Update spell cooldown sweeps
                for (auto& sp : st->spells) {
                    if (sp.remaining > 0.f) {
                        sp.remaining = std::max(0.f, sp.remaining - dt);
                    }
                    if (sp.entity.is_alive()) {
                        if (auto* g = sp.entity.try_get_mut<UIRadialGauge>()) {
                            g->value = (sp.maxCooldown > 0.f) ? (sp.remaining / sp.maxCooldown) : 0.f;
                            if (sp.remaining > 0.05f) {
                                char buf[16];
                                std::snprintf(buf, sizeof(buf), sp.remaining >= 1.f ? "%.0f" : "%.1f", sp.remaining);
                                g->label = buf;
                            } else {
                                g->label.clear();
                            }
                        }
                    }
                }

                // Update cast bar
                if (st->casting) {
                    st->castElapsed += dt;
                    if (st->castElapsed >= st->castDuration) {
                        st->casting = false;
                        st->castElapsed = 0.f;
                        st->statusMsg = st->castName + " finished casting!";
                        Lu::UI::pushToast(st->bannerStack, UIToastDef{
                            .style = UIToastStyle::Banner, .severity = UIToastSeverity::Info,
                            .title = st->castName + " Cast!", .body = "Dealt 420 critical fire damage.",
                            .iconKind = IconKind::Star, .duration = 3.5f
                        });
                    }
                }
                if (st->castBar.is_alive()) {
                    if (auto* cb = st->castBar.try_get_mut<UIProgressBar>()) {
                        if (st->casting) {
                            cb->value = std::clamp(st->castElapsed / st->castDuration, 0.f, 1.f);
                            char buf[48];
                            std::snprintf(buf, sizeof(buf), "%s  (%.1fs)", st->castName.c_str(), std::max(0.f, st->castDuration - st->castElapsed));
                            cb->label = buf;
                        } else {
                            cb->value = 0.f;
                            cb->label = "Ready to Cast";
                        }
                    }
                }

                // Update Civ VI Next-Turn ring
                if (st->advancingTurn) {
                    st->turnProgress += dt * 1.15f;
                    if (st->turnProgress >= 1.f) {
                        st->turnProgress = 1.f;
                        st->advancingTurn = false;
                        ++st->turnNumber;
                        st->statusMsg = "Turn " + std::to_string(st->turnNumber) + " has begun!";
                    }
                }
                if (st->turnRing.is_alive()) {
                    if (auto* tr = st->turnRing.try_get_mut<UIRadialGauge>()) tr->value = st->turnProgress;
                }

                // Sync HP / MP / XP bars & Liquid Orbs
                if (st->hpBar.is_alive()) { if (auto* b = st->hpBar.try_get_mut<UIProgressBar>()) b->value = st->hp; }
                if (st->mpBar.is_alive()) { if (auto* b = st->mpBar.try_get_mut<UIProgressBar>()) b->value = st->mp; }
                if (st->xpBar.is_alive()) { if (auto* b = st->xpBar.try_get_mut<UIProgressBar>()) b->value = st->xp; }
                if (st->lifeOrb.is_alive()) { if (auto* o = st->lifeOrb.try_get_mut<UIRadialGauge>()) o->value = st->hp; }
                if (st->manaOrb.is_alive()) { if (auto* o = st->manaOrb.try_get_mut<UIRadialGauge>()) o->value = st->mp; }
                if (st->statusLabel.is_alive()) {
                    if (auto* lbl = st->statusLabel.try_get_mut<UILabel>()) {
                        if (lbl->text != st->statusMsg) lbl->text = st->statusMsg;
                    }
                }
            });
    }
};

} // namespace Demo26

int main() {
    Lu::App("LuEngine UI Phase 5 - Combat Gauges, Cooldowns & Notifications", false, 1280, 720)
        .useDefaultUI(Demo26::findFont(), Lu::UI::Themes::ArcaneObsidian())
        .importModule<Demo26::CombatGaugesShowcase>()
        .run();
    return 0;
}
