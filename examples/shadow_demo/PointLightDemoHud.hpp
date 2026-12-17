#pragma once

#include "PointLightDemoState.hpp"
#include "PointLightDemoTelemetry.hpp"

#include "UITheme.hpp"
#include "UIThemeModule.hpp"
#include "UIAnchor.hpp"
#include "UIPanel.hpp"
#include "UILabel.hpp"
#include "UIButton.hpp"
#include "UIGauge.hpp"
#include "UITooltip.hpp"
#include "ClickBox2D.hpp"
#include "component/Mesh2D.hpp"
#include "component/Transform2D.hpp"
#include "component/Transform2DGpu.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <memory>
#include <string>

namespace Shadow2Sec6Demo {

namespace HudColors {
    inline glm::vec4 emerald() { return Lu::UI::srgb(0.22f, 0.86f, 0.56f, 1.0f); }
    inline glm::vec4 amber()   { return Lu::UI::srgb(0.98f, 0.74f, 0.22f, 1.0f); }
    inline glm::vec4 crimson() { return Lu::UI::srgb(0.96f, 0.34f, 0.36f, 1.0f); }
    inline glm::vec4 cyan()    { return Lu::UI::srgb(0.28f, 0.82f, 0.98f, 1.0f); }
    inline glm::vec4 violet()  { return Lu::UI::srgb(0.68f, 0.48f, 0.98f, 1.0f); }
    inline glm::vec4 muted()   { return Lu::UI::srgb(0.64f, 0.70f, 0.78f, 1.0f); }
    inline glm::vec4 bright()  { return Lu::UI::srgb(0.94f, 0.97f, 1.00f, 1.0f); }

    inline glm::vec4 fpsTierColor(float fps) {
        if (fps >= 60.0f) return emerald();
        if (fps >= 30.0f) return amber();
        return crimson();
    }

    inline glm::vec4 frameMsTierColor(float ms) {
        if (ms <= 16.67f) return emerald();
        if (ms <= 33.33f) return amber();
        return crimson();
    }
} // namespace HudColors

struct PointLightHudState {
    // Root anchored panels
    flecs::entity topBar{};
    flecs::entity statsCard{};

    // Top bar telemetry leaves
    flecs::entity fpsBadgePanel{};
    flecs::entity fpsValueLabel{};
    flecs::entity topSubMetricsLabel{};

    // Top bar interactive pipeline status pills
    flecs::entity pillCache{};
    flecs::entity pill25D{};
    flecs::entity pillOcc{};
    flecs::entity pillPcf{};
    flecs::entity pillBudget{};

    // Top bar right quick action buttons
    flecs::entity btnPause{};
    flecs::entity btnPip{};
    flecs::entity btnStats{};

    // Statistics Card leaves
    flecs::entity cardSubtitleLabel{};
    flecs::entity atlasGauge{};
    flecs::entity atlasSubLabel{};
    flecs::entity cacheGauge{};
    flecs::entity cacheSubLabel{};

    flecs::entity barRenderedViews{};
    flecs::entity barOccludedLights{};
    flecs::entity barAtlasScale{};

    flecs::entity historyRangeLabel{};
    std::array<flecs::entity, TelemetrySnapshot::kHistoryBars> historyBarTransforms{};
    std::array<flecs::entity, TelemetrySnapshot::kHistoryBars> historyBarMeshes{};
    float historyChartTopY{0.0f};
    float historyChartHeight{64.0f};
    float historyBarWidth{7.0f};
    float historyBarStartX{10.0f};
    float historyBarStride{9.2f};

    // Cached sync state
    float textRefreshAccum{0.0f};
    bool appliedHudVisible{true};
    bool appliedStatsCardVisible{true};
};

struct PointLightHudModule {
    explicit PointLightHudModule(flecs::world& world) {
        using namespace Lu::Component;

        auto hud = std::make_shared<PointLightHudState>();
        world.set<std::shared_ptr<PointLightHudState>>(hud);

        // =====================================================================
        // 1. TOP TELEMETRY PILL BAR (StretchTop, Glassmorphic)
        // =====================================================================
        hud->topBar = world.entity("PLDemoTopBar")
            .set<Transform2D>({.positionZ = Lu::UI::Layer::HUD + 20u})
            .add<Transform2DGpu>()
            .set(UIAnchor{.preset = UIAnchorPreset::StretchTop, .offset = {0.f, 0.f}, .size = {0.f, 48.f}})
            .set(UIPanel{.size = {1600.f, 48.f}, .useThemeSurface = true, .glass = true, .blockPointer = true});

        // FPS Badge Backdrop + Live FPS Number
        UISurface fpsSurf{};
        fpsSurf.fill = Lu::UI::srgb(0.06f, 0.14f, 0.12f, 0.92f);
        fpsSurf.border = HudColors::emerald();
        fpsSurf.glow = glm::vec4(glm::vec3(HudColors::emerald()), 0.25f);
        fpsSurf.cornerRadius = 7.f;
        fpsSurf.borderWidth = 1.5f;
        fpsSurf.gradient = 0.08f;
        fpsSurf.bevelStrength = 0.22f;

        hud->fpsBadgePanel = world.entity("PLDemoFpsBadge")
            .set(flecs::Parent{hud->topBar})
            .set<Transform2D>({.position = {12.f, 8.f}, .positionZ = 4u})
            .add<Transform2DGpu>()
            .set(UIPanel{
                .size = {96.f, 32.f},
                .useThemeSurface = false,
                .glass = false,
                .surface = fpsSurf,
                .shadowOffsetY = 1.f,
                .blockPointer = true
            })
            .set(UITooltip{
                .title = "Smoothed Frame Rate (FPS)",
                .subtitle = "Exponential Moving Average",
                .body = "Green >= 60 FPS | Amber 30-59 FPS | Red < 30 FPS.\nComputed from a 120-frame rolling window.",
                .accentColor = HudColors::emerald(),
                .maxWidth = 260.f,
                .delay = 0.18f
            });

        hud->fpsValueLabel = world.entity("PLDemoFpsLabel")
            .set(flecs::Parent{hud->fpsBadgePanel})
            .set<Transform2D>({.position = {48.f, 7.f}, .positionZ = 4u})
            .add<Transform2DGpu>()
            .set(UILabel{
                .text = "-- FPS",
                .fontSize = 15.f,
                .color = HudColors::emerald(),
                .align = Lu::TextAlign::Center
            });

        hud->topSubMetricsLabel = world.entity("PLDemoTopSubMetrics")
            .set(flecs::Parent{hud->topBar})
            .set<Transform2D>({.position = {120.f, 15.f}, .positionZ = 4u})
            .add<Transform2DGpu>()
            .set(UILabel{
                .text = "-- ms  |  1% Low -- FPS  |  256 Lights (224S / 32D)",
                .fontSize = 13.f,
                .color = HudColors::bright()
            });

        // Interactive Pipeline Status Pills (Center-Left Cluster)
        auto makeStatusPill = [&](const char* name, float x, float w, const char* label,
                                  const char* hotkey, bool initiallySelected,
                                  const char* tipTitle, const char* tipBody,
                                  const glm::vec4& accent,
                                  std::function<void(flecs::world&)> onToggle) {
            auto btn = world.entity(name)
                .set(flecs::Parent{hud->topBar})
                .set<Transform2D>({.position = {x, 9.f}, .positionZ = 5u})
                .add<Transform2DGpu>()
                .set(UIButton{
                    .text = label,
                    .fontSize = 11.5f,
                    .useStyle = true,
                    .variant = UIButtonVariant::Secondary,
                    .hotkeyText = hotkey,
                    .hotkeyFontSize = 9.5f,
                    .selected = initiallySelected,
                    .mode = UIButtonMode::Momentary,
                    .size = {w, 30.f},
                    .onClicked = [fn = std::move(onToggle)](flecs::entity e) {
                        flecs::world w = e.world();
                        fn(w);
                    }
                })
                .set(UITooltip{
                    .title = tipTitle,
                    .subtitle = std::string("Hotkey: [") + hotkey + "]",
                    .body = tipBody,
                    .accentColor = accent,
                    .maxWidth = 270.f,
                    .delay = 0.20f
                });
            return btn;
        };

        float px = 492.f;
        hud->pillCache = makeStatusPill("PLPillCache", px, 84.f, "CACHE", "C", true,
            "Static-Light Atlas Caching",
            "Skips re-rasterizing shadow faces for static point lights whose radius contains no moving casters.",
            HudColors::emerald(),
            [](flecs::world& w) {
                if (auto* ctrl = w.try_get_mut<ControlState>()) {
                    ctrl->staticCache = !ctrl->staticCache;
                    applyShadowControlsToEngine(*ctrl);
                }
            });
        px += 90.f;

        hud->pill25D = makeStatusPill("PLPill25D", px, 74.f, "2.5D", "T", true,
            "Harada 2.5D Depth-Bitmask Culling",
            "Uses a 32-bit depth-slice mask per 16x16 screen tile to cull point lights behind depth discontinuities.",
            HudColors::cyan(),
            [](flecs::world& w) {
                if (auto* ctrl = w.try_get_mut<ControlState>()) {
                    ctrl->cull25D = !ctrl->cull25D;
                    applyShadowControlsToEngine(*ctrl);
                }
            });
        px += 80.f;

        hud->pillOcc = makeStatusPill("PLPillOcc", px, 74.f, "OCC", "O", true,
            "GPU Light Occlusion Bitmask",
            "Skips shadow rendering for point lights that touched zero visible screen tiles in the depth prepass.",
            HudColors::violet(),
            [](flecs::world& w) {
                if (auto* ctrl = w.try_get_mut<ControlState>()) {
                    ctrl->gpuOcclusion = !ctrl->gpuOcclusion;
                    applyShadowControlsToEngine(*ctrl);
                }
            });
        px += 80.f;

        hud->pillPcf = makeStatusPill("PLPillPcf", px, 96.f, "PCF:AUTO", "Q", true,
            "Shadow PCF Tap Mode",
            "Cycles between distance-adaptive Vogel-disk PCF (16->8->4->1) and fixed 16 / 8 / 4 / 1-tap modes.",
            HudColors::amber(),
            [](flecs::world& w) {
                if (auto* ctrl = w.try_get_mut<ControlState>()) {
                    ctrl->pcfModeIdx = (ctrl->pcfModeIdx + 1u) % 5u;
                    applyShadowControlsToEngine(*ctrl);
                }
            });
        px += 102.f;

        hud->pillBudget = makeStatusPill("PLPillBudget", px, 108.f, "BUDGET:UNL", "B", false,
            "Per-Frame Shadow View Budget",
            "Toggles between Unlimited shadow views and a 128 views/frame cap to prevent worst-case frame spikes.",
            HudColors::amber(),
            [](flecs::world& w) {
                if (auto* ctrl = w.try_get_mut<ControlState>()) {
                    ctrl->budgetCapped = !ctrl->budgetCapped;
                    ctrl->viewBudget = ctrl->budgetCapped ? 128u : 0u;
                    applyShadowControlsToEngine(*ctrl);
                }
            });

        // Right-Anchored Quick Action Cluster inside Top Bar
        auto rightCluster = world.entity("PLDemoTopRightCluster")
            .set(flecs::Parent{hud->topBar})
            .set<Transform2D>({.positionZ = 6u})
            .add<Transform2DGpu>()
            .set(UIAnchor{.preset = UIAnchorPreset::TopRight, .offset = {-12.f, 9.f}, .size = {266.f, 30.f}});

        hud->btnPause = world.entity("PLBtnPause")
            .set(flecs::Parent{rightCluster})
            .set<Transform2D>({.position = {0.f, 0.f}, .positionZ = 2u})
            .add<Transform2DGpu>()
            .set(UIButton{
                .text = "Pause",
                .fontSize = 11.5f,
                .useStyle = true,
                .variant = UIButtonVariant::Secondary,
                .hotkeyText = "P",
                .hotkeyFontSize = 9.5f,
                .size = {82.f, 30.f},
                .onClicked = [](flecs::entity e) {
                    if (auto* ctrl = e.world().try_get_mut<ControlState>()) {
                        ctrl->paused = !ctrl->paused;
                    }
                }
            })
            .set(UITooltip{
                .title = "Pause / Resume Motion",
                .subtitle = "Hotkey: [P]",
                .body = "Freezes dynamic orbiting lights and patrolling obstacles for repeatable frame inspection.",
                .delay = 0.20f
            });

        hud->btnPip = world.entity("PLBtnPip")
            .set(flecs::Parent{rightCluster})
            .set<Transform2D>({.position = {88.f, 0.f}, .positionZ = 2u})
            .add<Transform2DGpu>()
            .set(UIButton{
                .text = "Atlas PiP",
                .fontSize = 11.5f,
                .useStyle = true,
                .variant = UIButtonVariant::Secondary,
                .hotkeyText = "D",
                .hotkeyFontSize = 9.5f,
                .size = {92.f, 30.f},
                .onClicked = [](flecs::entity e) {
                    if (auto* ctrl = e.world().try_get_mut<ControlState>()) {
                        ctrl->debugMode = (ctrl->debugMode == 0u) ? 1u : 0u;
                        applyShadowControlsToEngine(*ctrl);
                    }
                }
            })
            .set(UITooltip{
                .title = "Shadow Atlas PiP Overlay",
                .subtitle = "Hotkey: [D]",
                .body = "Displays the live 2D packed shadow depth atlas in the corner of the viewport.",
                .delay = 0.20f
            });

        hud->btnStats = world.entity("PLBtnStats")
            .set(flecs::Parent{rightCluster})
            .set<Transform2D>({.position = {186.f, 0.f}, .positionZ = 2u})
            .add<Transform2DGpu>()
            .set(UIButton{
                .text = "Stats",
                .fontSize = 11.5f,
                .useStyle = true,
                .variant = UIButtonVariant::Primary,
                .hotkeyText = "H",
                .hotkeyFontSize = 9.5f,
                .selected = true,
                .size = {80.f, 30.f},
                .onClicked = [](flecs::entity e) {
                    if (auto* ctrl = e.world().try_get_mut<ControlState>()) {
                        ctrl->statsCardVisible = !ctrl->statsCardVisible;
                    }
                }
            })
            .set(UITooltip{
                .title = "Toggle Statistics Card",
                .subtitle = "Hotkey: [H] | Hide All: [U]",
                .body = "Collapses or expands the detailed Shadow & GPU Telemetry card.",
                .delay = 0.20f
            });

        // =====================================================================
        // 2. LIVE SHADOW & PERFORMANCE STATISTICS CARD (TopLeft, Glassmorphic)
        // =====================================================================
        constexpr float kCardW = 348.f;
        constexpr float kCardH = 448.f;

        hud->statsCard = world.entity("PLDemoStatsCard")
            .set<Transform2D>({.positionZ = Lu::UI::Layer::HUD + 10u})
            .add<Transform2DGpu>()
            .set(UIAnchor{.preset = UIAnchorPreset::TopLeft, .offset = {14.f, 60.f}, .size = {kCardW, kCardH}})
            .set(UIPanel{
                .size = {kCardW, kCardH},
                .useThemeSurface = true,
                .glass = true,
                .blockPointer = true,
                .title = "SHADOW & GPU TELEMETRY",
                .titleSize = 14.f,
                .titlePadding = {16.f, 12.f}
            });

        hud->cardSubtitleLabel = world.entity("PLStatsSubtitle")
            .set(flecs::Parent{hud->statsCard})
            .set<Transform2D>({.position = {16.f, 32.f}, .positionZ = 3u})
            .add<Transform2DGpu>()
            .set(UILabel{
                .text = "16-Room Hall  •  Theme: Arcane Obsidian",
                .fontSize = 11.f,
                .color = HudColors::muted()
            });

        // --- Row 1: Dual Analytical SDF Radial Gauges (Atlas Util % + Cache Hit %) ---
        constexpr float kGaugeY = 56.f;
        constexpr float kGaugeR = 40.f;

        // Left Gauge: Atlas Utilization
        auto atlasBox = world.entity("PLAtlasGaugeHit")
            .set(flecs::Parent{hud->statsCard})
            .set<Transform2D>({.position = {20.f, kGaugeY}, .positionZ = 4u})
            .add<Transform2DGpu>()
            .set(ClickBox2D{.size = {144.f, 114.f}, .blockPointer = false})
            .set(UITooltip{
                .title = "2D Shadow Atlas Utilization",
                .subtitle = "Skyline Rect Packer",
                .body = "Percentage of the unified 2D shadow atlas occupied by active shadow views this frame. Above 85% or scale < 1.0x indicates atlas pressure.",
                .accentColor = HudColors::cyan(),
                .maxWidth = 270.f,
                .delay = 0.18f
            });

        hud->atlasGauge = world.entity("PLAtlasGauge")
            .set(flecs::Parent{atlasBox})
            .set<Transform2D>({.position = {32.f, 0.f}, .positionZ = 2u})
            .add<Transform2DGpu>()
            .set(UIRadialGauge{
                .mode = UIRadialMode::Ring,
                .value = 0.0f,
                .radius = kGaugeR,
                .thickness = 7.5f,
                .smoothTime = 0.10f,
                .fillColor = HudColors::cyan(),
                .fillEndColor = HudColors::emerald(),
                .formatLabel = [](float v) {
                    char b[32];
                    std::snprintf(b, sizeof(b), "%.0f%%", v * 100.0f);
                    return std::string(b);
                },
                .fontSize = 14.f
            });

        world.entity("PLAtlasCaption")
            .set(flecs::Parent{atlasBox})
            .set<Transform2D>({.position = {72.f, 84.f}, .positionZ = 2u})
            .add<Transform2DGpu>()
            .set(UILabel{
                .text = "ATLAS UTIL",
                .fontSize = 10.5f,
                .color = HudColors::bright(),
                .align = Lu::TextAlign::Center
            });

        hud->atlasSubLabel = world.entity("PLAtlasSubLabel")
            .set(flecs::Parent{atlasBox})
            .set<Transform2D>({.position = {72.f, 99.f}, .positionZ = 2u})
            .add<Transform2DGpu>()
            .set(UILabel{
                .text = "Scale 1.00x",
                .fontSize = 10.f,
                .color = HudColors::muted(),
                .align = Lu::TextAlign::Center
            });

        // Right Gauge: Static Cache Hit %
        auto cacheBox = world.entity("PLCacheGaugeHit")
            .set(flecs::Parent{hud->statsCard})
            .set<Transform2D>({.position = {184.f, kGaugeY}, .positionZ = 4u})
            .add<Transform2DGpu>()
            .set(ClickBox2D{.size = {144.f, 114.f}, .blockPointer = false})
            .set(UITooltip{
                .title = "Static-Light Cache Hit Rate",
                .subtitle = "Cached / (Rendered + Cached)",
                .body = "Percentage of shadow views reused from previous frames without re-rasterizing geometry. Patrolling obstacles automatically invalidate overlapped static lights.",
                .accentColor = HudColors::emerald(),
                .maxWidth = 270.f,
                .delay = 0.18f
            });

        hud->cacheGauge = world.entity("PLCacheGauge")
            .set(flecs::Parent{cacheBox})
            .set<Transform2D>({.position = {32.f, 0.f}, .positionZ = 2u})
            .add<Transform2DGpu>()
            .set(UIRadialGauge{
                .mode = UIRadialMode::Ring,
                .value = 0.0f,
                .radius = kGaugeR,
                .thickness = 7.5f,
                .smoothTime = 0.10f,
                .fillColor = HudColors::emerald(),
                .fillEndColor = HudColors::cyan(),
                .formatLabel = [](float v) {
                    char b[32];
                    std::snprintf(b, sizeof(b), "%.0f%%", v * 100.0f);
                    return std::string(b);
                },
                .fontSize = 14.f
            });

        world.entity("PLCacheCaption")
            .set(flecs::Parent{cacheBox})
            .set<Transform2D>({.position = {72.f, 84.f}, .positionZ = 2u})
            .add<Transform2DGpu>()
            .set(UILabel{
                .text = "CACHE HIT",
                .fontSize = 10.5f,
                .color = HudColors::bright(),
                .align = Lu::TextAlign::Center
            });

        hud->cacheSubLabel = world.entity("PLCacheSubLabel")
            .set(flecs::Parent{cacheBox})
            .set<Transform2D>({.position = {72.f, 99.f}, .positionZ = 2u})
            .add<Transform2DGpu>()
            .set(UILabel{
                .text = "0 cached",
                .fontSize = 10.f,
                .color = HudColors::muted(),
                .align = Lu::TextAlign::Center
            });

        // --- Row 2: Three Smooth-Trail Progress Meters ---
        constexpr float kBarX = 16.f;
        constexpr float kBarW = kCardW - 32.f;

        auto makeMeter = [&](const char* name, float y, const glm::vec4& colStart, const glm::vec4& colEnd,
                             const char* initLabel, const char* tipTitle, const char* tipBody) {
            auto bar = world.entity(name)
                .set(flecs::Parent{hud->statsCard})
                .set<Transform2D>({.position = {kBarX, y}, .positionZ = 4u})
                .add<Transform2DGpu>()
                .set(UIProgressBar{
                    .value = 0.0f,
                    .size = {kBarW, 22.f},
                    .cornerRadius = 5.f,
                    .valueSmoothTime = 0.08f,
                    .trailSmoothTime = 0.40f,
                    .fillColor = colStart,
                    .fillEndColor = colEnd,
                    .segments = 8u,
                    .leadingSpark = 0.45f,
                    .label = initLabel,
                    .fontSize = 11.5f
                })
                .set(ClickBox2D{.size = {kBarW, 22.f}, .blockPointer = false})
                .set(UITooltip{
                    .title = tipTitle,
                    .body = tipBody,
                    .accentColor = colStart,
                    .maxWidth = 265.f,
                    .delay = 0.18f
                });
            return bar;
        };

        hud->barRenderedViews = makeMeter("PLBarRenderedViews", 184.f,
            HudColors::amber(), HudColors::crimson(),
            "Rendered Views: 0",
            "Shadow Views Rendered This Frame",
            "Number of cubemap faces & cascades rasterized into the shadow atlas this frame (normalized against active budget or 256-view scale).");

        hud->barOccludedLights = makeMeter("PLBarOccludedLights", 214.f,
            HudColors::violet(), HudColors::cyan(),
            "Occluded Skipped: 0 (0%)",
            "GPU Light Occlusion Culling",
            "Shadow-casting point lights completely hidden behind walls/pillars and skipped via GPU tile visibility readback.");

        hud->barAtlasScale = makeMeter("PLBarAtlasScale", 244.f,
            HudColors::cyan(), HudColors::emerald(),
            "Atlas Resolution Scale: 1.00x",
            "Iterative Atlas Scale Factor",
            "When too many high-res views compete for atlas space, the packer gracefully halves resolution (1.00x -> 0.50x) so packing never fails.");

        // --- Row 3: Frame-Time History Strip (32 pooled GPU quads) ---
        world.entity("PLHistoryTitle")
            .set(flecs::Parent{hud->statsCard})
            .set<Transform2D>({.position = {16.f, 280.f}, .positionZ = 3u})
            .add<Transform2DGpu>()
            .set(UILabel{
                .text = "FRAME TIME HISTORY",
                .fontSize = 11.f,
                .color = HudColors::bright()
            });

        hud->historyRangeLabel = world.entity("PLHistoryRange")
            .set(flecs::Parent{hud->statsCard})
            .set<Transform2D>({.position = {kCardW - 16.f, 280.f}, .positionZ = 3u})
            .add<Transform2DGpu>()
            .set(UILabel{
                .text = "Min -- / Max -- ms",
                .fontSize = 10.5f,
                .color = HudColors::muted(),
                .align = Lu::TextAlign::Right
            });

        UISurface chartWellSurf{};
        chartWellSurf.fill = Lu::UI::srgb(0.03f, 0.04f, 0.07f, 0.88f);
        chartWellSurf.border = Lu::UI::srgb(0.18f, 0.24f, 0.34f, 0.75f);
        chartWellSurf.cornerRadius = 6.f;
        chartWellSurf.borderWidth = 1.2f;
        chartWellSurf.gradient = -0.10f;
        chartWellSurf.bevelStrength = 0.12f;

        constexpr float kWellW = kCardW - 32.f;
        constexpr float kWellH = 92.f;
        auto chartWell = world.entity("PLHistoryWell")
            .set(flecs::Parent{hud->statsCard})
            .set<Transform2D>({.position = {16.f, 300.f}, .positionZ = 3u})
            .add<Transform2DGpu>()
            .set(UIPanel{
                .size = {kWellW, kWellH},
                .useThemeSurface = false,
                .glass = false,
                .surface = chartWellSurf,
                .shadowOffsetY = 0.f,
                .blockPointer = false
            })
            .set(ClickBox2D{.size = {kWellW, kWellH}, .blockPointer = false})
            .set(UITooltip{
                .title = "Frame Time Sparkline (Last 32 Frames)",
                .subtitle = "Scale: 0 ms - 33.3 ms",
                .body = "Green <= 16.6ms (60+ FPS) | Amber <= 33.3ms (30+ FPS) | Red > 33.3ms.\nHorizontal hairline marks the 16.67ms (60 FPS) budget.",
                .accentColor = HudColors::emerald(),
                .maxWidth = 265.f,
                .delay = 0.18f
            });

        // Create 32 pooled GPU quads + 16.67ms reference hairline inside chartWell
        const flecs::entity quadMesh = Lu::UI::Style::resolveMesh(world, {});
        const flecs::entity crispPipe = Lu::UI::Style::resolveSurfacePipeline(world, {}, 1.0f);
        const flecs::entity glassPipe = Lu::UI::Style::resolveSurfacePipeline(world, {}, 0.5f);

        hud->historyChartTopY = 10.f;
        hud->historyChartHeight = kWellH - 18.f; // 74px usable height
        hud->historyBarStartX = 8.f;
        const float usableW = kWellW - 16.f;
        hud->historyBarStride = usableW / static_cast<float>(TelemetrySnapshot::kHistoryBars);
        hud->historyBarWidth = std::max(4.f, hud->historyBarStride - 2.2f);

        UISurface barSurf{};
        barSurf.cornerRadius = 2.f;
        barSurf.borderWidth = 0.f;
        barSurf.gradient = 0.12f;
        barSurf.bevelStrength = 0.15f;
        const glm::vec4 barParams = Lu::UI::Style::encodeSurfaceParams(barSurf);

        // 16.67ms (50% of 33.33ms scale) hairline reference
        if (quadMesh.id() != 0 && glassPipe.id() != 0) {
            const float refY = hud->historyChartTopY + hud->historyChartHeight * 0.5f;
            auto refT = world.entity("PLHistoryRefLineT")
                .set(flecs::Parent{chartWell})
                .set<Transform2D>({.position = {6.f, refY}, .positionZ = 3u, .scale = {kWellW - 12.f, 1.2f}})
                .add<Transform2DGpu>();
            world.entity("PLHistoryRefLineM")
                .set(flecs::Parent{refT})
                .set(Mesh2D{
                    .mesh = quadMesh,
                    .pipeline = glassPipe,
                    .color = Lu::UI::srgb(0.28f, 0.86f, 0.58f, 0.35f),
                    .params = barParams
                });
        }

        if (quadMesh.id() != 0 && crispPipe.id() != 0) {
            for (uint32_t i = 0u; i < TelemetrySnapshot::kHistoryBars; ++i) {
                const float bx = hud->historyBarStartX + static_cast<float>(i) * hud->historyBarStride;
                const float initH = 4.f;
                const float by = hud->historyChartTopY + hud->historyChartHeight - initH;
                auto bt = world.entity()
                    .set(flecs::Parent{chartWell})
                    .set<Transform2D>({.position = {bx, by}, .positionZ = 5u, .scale = {hud->historyBarWidth, initH}})
                    .add<Transform2DGpu>();
                auto bm = world.entity()
                    .set(flecs::Parent{bt})
                    .set(Mesh2D{
                        .mesh = quadMesh,
                        .pipeline = crispPipe,
                        .color = HudColors::emerald(),
                        .params = barParams
                    });
                hud->historyBarTransforms[i] = bt;
                hud->historyBarMeshes[i] = bm;
            }
        }

        // Footer Controls Hint
        world.entity("PLStatsFooter")
            .set(flecs::Parent{hud->statsCard})
            .set<Transform2D>({.position = {16.f, 404.f}, .positionZ = 3u})
            .add<Transform2DGpu>()
            .set(UILabel{
                .text = "WASD + RMB: Fly  |  1-4: Theme\nH: Stats  |  U: Hide HUD  |  C/T/O/Q/B/D/P",
                .fontSize = 10.5f,
                .color = HudColors::muted(),
                .lineSpacing = 1.25f
            });

        // =====================================================================
        // 3. ZERO-REBUILD LIVE TELEMETRY SYNC SYSTEM
        // =====================================================================
        world.system("PointLightHudSyncSystem")
            .run([hud](flecs::iter& it) {
                flecs::world w = it.world();
                const auto* ctrl = w.try_get<ControlState>();
                const auto* tracker = w.try_get<TelemetryTracker>();
                if (!ctrl || !tracker) return;

                const auto& snap = tracker->latest;

                // 1) Visibility toggling via off-screen anchor offset (zero-rebuild, preserves state)
                if (hud->appliedHudVisible != ctrl->hudVisible ||
                    hud->appliedStatsCardVisible != ctrl->statsCardVisible) {
                    hud->appliedHudVisible = ctrl->hudVisible;
                    hud->appliedStatsCardVisible = ctrl->statsCardVisible;

                    if (hud->topBar.is_alive()) {
                        if (auto* a = hud->topBar.try_get_mut<UIAnchor>()) {
                            a->offset = ctrl->hudVisible ? glm::vec2(0.f, 0.f) : glm::vec2(0.f, -2000.f);
                        }
                    }
                    const bool showCard = ctrl->hudVisible && ctrl->statsCardVisible;
                    if (hud->statsCard.is_alive()) {
                        if (auto* a = hud->statsCard.try_get_mut<UIAnchor>()) {
                            a->offset = showCard ? glm::vec2(14.f, 60.f) : glm::vec2(-2000.f, 60.f);
                        }
                    }
                }

                if (!ctrl->hudVisible) return;

                // 2) Update 32-bar frame-time sparkline every frame (pure GPU quad transform/color mutation)
                if (ctrl->statsCardVisible) {
                    constexpr float kMaxScaleMs = 33.33f;
                    for (uint32_t i = 0u; i < TelemetrySnapshot::kHistoryBars; ++i) {
                        const float ms = (i < snap.historyCount) ? snap.historyMs[i] : 0.0f;
                        const float frac = std::clamp(ms / kMaxScaleMs, 0.0f, 1.0f);
                        const float barH = std::max(2.0f, frac * hud->historyChartHeight);
                        const float barY = hud->historyChartTopY + hud->historyChartHeight - barH;
                        const float barX = hud->historyBarStartX + static_cast<float>(i) * hud->historyBarStride;

                        if (hud->historyBarTransforms[i].is_alive()) {
                            if (auto* t = hud->historyBarTransforms[i].try_get_mut<Transform2D>()) {
                                t->position = {barX, barY};
                                t->scale = {hud->historyBarWidth, barH};
                            }
                        }
                        if (hud->historyBarMeshes[i].is_alive()) {
                            if (auto* m = hud->historyBarMeshes[i].try_get_mut<Mesh2D>()) {
                                const glm::vec4 col = (i < snap.historyCount)
                                    ? HudColors::frameMsTierColor(ms)
                                    : Lu::UI::srgb(0.14f, 0.18f, 0.24f, 0.45f);
                                if (m->color != col) {
                                    m->color = col;
                                    hud->historyBarMeshes[i].add<Mesh2DGpuDirty>();
                                }
                            }
                        }
                    }
                }

                // 3) Sync interactive status pills & action buttons immediately
                auto syncBtn = [](flecs::entity e, const char* txt, bool sel) {
                    if (!e.is_alive()) return;
                    if (auto* b = e.try_get_mut<UIButton>()) {
                        b->selected = sel;
                        if (txt && b->text != txt) b->text = txt;
                    }
                };
                syncBtn(hud->pillCache, nullptr, ctrl->staticCache);
                syncBtn(hud->pill25D, nullptr, ctrl->cull25D);
                syncBtn(hud->pillOcc, nullptr, ctrl->gpuOcclusion);
                syncBtn(hud->pillPcf, pcfShortLabel(ctrl->pcfModeIdx), ctrl->pcfModeIdx == 0u);
                {
                    char bBuf[32];
                    if (ctrl->viewBudget > 0u) std::snprintf(bBuf, sizeof(bBuf), "BUDGET:%u", ctrl->viewBudget);
                    else std::snprintf(bBuf, sizeof(bBuf), "BUDGET:UNL");
                    syncBtn(hud->pillBudget, bBuf, ctrl->viewBudget > 0u);
                }
                syncBtn(hud->btnPause, ctrl->paused ? "Resume" : "Pause", ctrl->paused);
                syncBtn(hud->btnPip, nullptr, ctrl->debugMode != 0u);
                syncBtn(hud->btnStats, nullptr, ctrl->statsCardVisible);

                // 4) Throttle text & gauge readouts to ~12 Hz for crisp legibility
                hud->textRefreshAccum += it.delta_time();
                if (hud->textRefreshAccum < 0.08f) return;
                hud->textRefreshAccum = 0.0f;

                char buf[160];
                const glm::vec4 fpsCol = HudColors::fpsTierColor(snap.smoothedFps);

                if (hud->fpsValueLabel.is_alive()) {
                    if (auto* lbl = hud->fpsValueLabel.try_get_mut<UILabel>()) {
                        std::snprintf(buf, sizeof(buf), "%.0f FPS", snap.smoothedFps);
                        lbl->text = buf;
                        lbl->color = fpsCol;
                    }
                }

                if (hud->topSubMetricsLabel.is_alive()) {
                    if (auto* lbl = hud->topSubMetricsLabel.try_get_mut<UILabel>()) {
                        std::snprintf(buf, sizeof(buf),
                                      "%.1f ms  |  1%% Low %.0f FPS  |  %u Active Lights (%uS / %uD)",
                                      snap.smoothedMs,
                                      snap.onePercentLowFps,
                                      snap.activeShadowLights,
                                      snap.totalStaticLights,
                                      snap.totalDynamicLights);
                        lbl->text = buf;
                    }
                }

                if (!ctrl->statsCardVisible) return;

                if (hud->cardSubtitleLabel.is_alive()) {
                    if (auto* lbl = hud->cardSubtitleLabel.try_get_mut<UILabel>()) {
                        std::snprintf(buf, sizeof(buf), "16-Room Hall  •  Theme: %s", themeName(ctrl->themeIdx));
                        lbl->text = buf;
                    }
                }

                // Gauges
                if (hud->atlasGauge.is_alive()) {
                    if (auto* g = hud->atlasGauge.try_get_mut<UIRadialGauge>()) {
                        g->value = std::clamp(snap.atlasUtilizationPct * 0.01f, 0.0f, 1.0f);
                        const bool highPressure = (snap.atlasUtilizationPct >= 85.0f || snap.iterativeScaleFactor < 0.99f);
                        g->fillColor = highPressure ? HudColors::amber() : HudColors::cyan();
                    }
                }
                if (hud->atlasSubLabel.is_alive()) {
                    if (auto* lbl = hud->atlasSubLabel.try_get_mut<UILabel>()) {
                        std::snprintf(buf, sizeof(buf), "Scale %.2fx", snap.iterativeScaleFactor);
                        lbl->text = buf;
                    }
                }

                if (hud->cacheGauge.is_alive()) {
                    if (auto* g = hud->cacheGauge.try_get_mut<UIRadialGauge>()) {
                        g->value = std::clamp(snap.cacheHitRatePct * 0.01f, 0.0f, 1.0f);
                        g->fillColor = ctrl->staticCache ? HudColors::emerald() : HudColors::muted();
                    }
                }
                if (hud->cacheSubLabel.is_alive()) {
                    if (auto* lbl = hud->cacheSubLabel.try_get_mut<UILabel>()) {
                        std::snprintf(buf, sizeof(buf), "%u cached", snap.cachedViewsSkipped);
                        lbl->text = buf;
                    }
                }

                // Progress meters
                if (hud->barRenderedViews.is_alive()) {
                    if (auto* b = hud->barRenderedViews.try_get_mut<UIProgressBar>()) {
                        const float denom = static_cast<float>(ctrl->viewBudget > 0u ? ctrl->viewBudget : 256u);
                        b->value = std::clamp(static_cast<float>(snap.renderedViewsThisFrame) / std::max(1.0f, denom), 0.0f, 1.0f);
                        if (ctrl->viewBudget > 0u) {
                            std::snprintf(buf, sizeof(buf), "Rendered Views: %u / %u", snap.renderedViewsThisFrame, ctrl->viewBudget);
                        } else {
                            std::snprintf(buf, sizeof(buf), "Rendered Views: %u", snap.renderedViewsThisFrame);
                        }
                        b->label = buf;
                    }
                }

                if (hud->barOccludedLights.is_alive()) {
                    if (auto* b = hud->barOccludedLights.try_get_mut<UIProgressBar>()) {
                        b->value = std::clamp(snap.occlusionCullPct * 0.01f, 0.0f, 1.0f);
                        std::snprintf(buf, sizeof(buf), "Occluded Skipped: %u (%.0f%%)",
                                      snap.occludedLightsSkipped, snap.occlusionCullPct);
                        b->label = buf;
                    }
                }

                if (hud->barAtlasScale.is_alive()) {
                    if (auto* b = hud->barAtlasScale.try_get_mut<UIProgressBar>()) {
                        b->value = std::clamp(snap.iterativeScaleFactor, 0.0f, 1.0f);
                        std::snprintf(buf, sizeof(buf), "Atlas Resolution Scale: %.2fx", snap.iterativeScaleFactor);
                        b->label = buf;
                    }
                }

                if (hud->historyRangeLabel.is_alive()) {
                    if (auto* lbl = hud->historyRangeLabel.try_get_mut<UILabel>()) {
                        std::snprintf(buf, sizeof(buf), "Min %.1f / Max %.1f ms", snap.minMs, snap.maxMs);
                        lbl->text = buf;
                    }
                }
            });
    }
};

} // namespace Shadow2Sec6Demo
