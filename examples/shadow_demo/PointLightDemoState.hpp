#pragma once

#include "Global.hpp"
#include "ShadowPackage.hpp"
#include "LightPackage.hpp"
#include "UITheme.hpp"
#include "UIThemeModule.hpp"
#include "UIToastStack.hpp"
#include "UIToastStackModule.hpp"
#include "flecs.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <string>

namespace Shadow2Sec6Demo {

struct DynamicLightAnim {
    glm::vec3 center{0.0f};
    float radiusX{2.0f};
    float radiusZ{2.0f};
    float bobAmp{0.40f};
    float speed{0.9f};
    float phase{0.0f};
};

struct PatrolObstacle {
    glm::vec3 startPos{0.0f};
    glm::vec3 axis{1.0f, 0.0f, 0.0f};
    float travel{6.0f};
    float speed{0.7f};
    float phase{0.0f};
    float rotSpeed{0.8f};
};

struct PointLightNode {
    uint32_t index{0u};          // 0..255 grid index
    uint32_t activationRank{0u}; // spatially interleaved 0..255 priority for active-count slider
    glm::vec3 homePos{0.0f};
    glm::vec3 baseColor{1.0f};
    float baseIntensity{11.5f};
    float baseRadius{12.5f};
    bool defaultDynamic{false};
    bool currentlyDynamic{false};
    flecs::entity lightEntity{};
    flecs::entity bulbEntity{};
};

struct ControlState {
    // ShadowStrategy2 pipeline toggles
    bool staticCache{true};
    bool cull25D{true};
    bool gpuOcclusion{true};
    bool shadowLod{true};
    uint32_t pcfModeIdx{0u};     // 0=Adaptive(255), 1=16, 2=8, 3=4, 4=1
    bool budgetCapped{false};    // true when viewBudget > 0
    uint32_t viewBudget{0u};     // 0 = unlimited, or 32/64/96/128/192/256
    uint32_t debugMode{0u};      // 0=Off, 1=Atlas PiP

    // Scene & lighting configuration (Section 2)
    uint32_t activePointLights{256u}; // 16..256 (step 16)
    float intensityScale{1.0f};       // 0.25..2.50
    float radiusScale{1.0f};          // 0.50..1.75
    float animSpeed{1.0f};            // 0.0..3.0
    bool patrolObstaclesActive{true};
    bool moonlightEnabled{true};
    flecs::entity moonLightEntity{};

    // Simulation state
    bool paused{false};
    float animTime{0.0f};
    float obstacleTime{0.0f};
    uint32_t totalStaticLights{224u};
    uint32_t totalDynamicLights{32u};

    // UI / Presentation state
    bool hudVisible{true};
    bool statsCardVisible{true};
    bool drawerOpen{false};
    bool consoleTelemetry{true};
    uint32_t themeIdx{0u};       // 0=ArcaneObsidian, 1=ImperialGold, 2=GrimIron, 3=TacticalSlate
    flecs::entity toastStackEntity{};

    // Dirty flags for zero-rebuild synchronization
    bool sceneConfigDirty{false};
    bool uiSyncDirty{true};
};

struct TelemetrySnapshot {
    // Frame timing
    float instantFps{0.0f};
    float smoothedFps{0.0f};
    float frameTimeMs{0.0f};
    float smoothedMs{0.0f};
    float onePercentLowFps{0.0f};
    float minMs{0.0f};
    float maxMs{0.0f};

    // Raw ShadowPackage stats
    uint32_t activeShadowLights{0u};
    uint32_t occludedLightsSkipped{0u};
    uint32_t renderedViewsThisFrame{0u};
    uint32_t cachedViewsSkipped{0u};
    float atlasUtilizationPct{0.0f};
    float iterativeScaleFactor{1.0f};

    // Derived metrics
    float cacheHitRatePct{0.0f};
    float occlusionCullPct{0.0f};
    uint32_t totalStaticLights{0u};
    uint32_t totalDynamicLights{0u};

    // Frame-time history strip (oldest -> newest)
    static constexpr uint32_t kHistoryBars = 32u;
    std::array<float, kHistoryBars> historyMs{};
    uint32_t historyCount{0u};
};

inline std::string findUiFont() {
    for (const auto& path : {
             "C:/Windows/Fonts/segoeui.ttf",
             "C:/Windows/Fonts/arial.ttf",
             "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
             "/usr/share/fonts/TTF/DejaVuSans.ttf"}) {
        if (std::filesystem::exists(path)) return path;
    }
    return {};
}

inline constexpr std::array<uint32_t, 7> kBudgetSteps = {0u, 32u, 64u, 96u, 128u, 192u, 256u};

inline uint32_t budgetStepToViews(uint32_t stepIdx) {
    if (stepIdx >= kBudgetSteps.size()) return 0u;
    return kBudgetSteps[stepIdx];
}

inline uint32_t viewsToBudgetStep(uint32_t views) {
    for (uint32_t i = 0u; i < kBudgetSteps.size(); ++i) {
        if (kBudgetSteps[i] == views) return i;
    }
    return (views == 0u) ? 0u : 4u; // fallback to 128
}

// Computes a spatially interleaved rank in [0..255] for a 16x16 grid cell (gx, gz)
// so any active prefix [0..N) remains evenly spread across all 16 rooms.
inline uint32_t computeInterleavedLightRank(uint32_t gx, uint32_t gz) {
    auto rev4 = [](uint32_t v) -> uint32_t {
        uint32_t r = 0u;
        for (uint32_t b = 0u; b < 4u; ++b) {
            r = (r << 1u) | ((v >> b) & 1u);
        }
        return r;
    };
    const uint32_t rx = rev4(gx & 15u);
    const uint32_t rz = rev4(gz & 15u);
    // Interleave bits of rx and rz (Morton code of bit-reversed coords)
    uint32_t rank = 0u;
    for (uint32_t b = 0u; b < 4u; ++b) {
        rank |= ((rx >> b) & 1u) << (2u * b);
        rank |= ((rz >> b) & 1u) << (2u * b + 1u);
    }
    return rank;
}

inline const char* pcfLabel(uint32_t idx) {
    switch (idx) {
        case 0u: return "Adaptive (16->1)";
        case 1u: return "Fixed 16-tap";
        case 2u: return "Fixed 8-tap";
        case 3u: return "Fixed 4-tap";
        default: return "1-tap Hard";
    }
}

inline const char* pcfShortLabel(uint32_t idx) {
    switch (idx) {
        case 0u: return "PCF:AUTO";
        case 1u: return "PCF:16";
        case 2u: return "PCF:8";
        case 3u: return "PCF:4";
        default: return "PCF:1";
    }
}

inline uint32_t pcfTapValue(uint32_t idx) {
    switch (idx) {
        case 0u: return 255u;
        case 1u: return 16u;
        case 2u: return 8u;
        case 3u: return 4u;
        default: return 1u;
    }
}

inline const char* themeName(uint32_t idx) {
    switch (idx % 4u) {
        case 0u: return "Arcane Obsidian";
        case 1u: return "Imperial Gold";
        case 2u: return "Grim Iron";
        default: return "Tactical Slate";
    }
}

inline void applyThemeByIndex(flecs::world& world, uint32_t idx) {
    switch (idx % 4u) {
        case 0u: Lu::UI::setTheme(world, Lu::UI::Themes::ArcaneObsidian()); break;
        case 1u: Lu::UI::setTheme(world, Lu::UI::Themes::ImperialGold());   break;
        case 2u: Lu::UI::setTheme(world, Lu::UI::Themes::GrimIron());       break;
        default: Lu::UI::setTheme(world, Lu::UI::Themes::TacticalSlate());  break;
    }
}

inline void applyShadowControlsToEngine(const ControlState& ctrl) {
    Lu::Core::SetShadowStaticCachingEnabled(ctrl.staticCache);
    Lu::Core::SetLightCull25DEnabled(ctrl.cull25D);
    Lu::Core::SetShadowGpuOcclusionEnabled(ctrl.gpuOcclusion);
    Lu::Core::SetShadowLodEnabled(ctrl.shadowLod);
    Lu::Core::SetShadowPcfTapOverride(pcfTapValue(ctrl.pcfModeIdx));
    Lu::Core::SetShadowViewBudget(ctrl.viewBudget);
    Lu::Core::SetShadowDebugMode(ctrl.debugMode);
}

inline void pushDemoToast(flecs::world& world,
                          const std::string& title,
                          const std::string& body,
                          Lu::Component::UIToastSeverity severity = Lu::Component::UIToastSeverity::Info) {
    const auto* ctrl = world.try_get<ControlState>();
    if (!ctrl || !ctrl->toastStackEntity.is_alive()) return;
    Lu::UI::pushToast(ctrl->toastStackEntity, Lu::Component::UIToastDef{
        .style = Lu::Component::UIToastStyle::Banner,
        .severity = severity,
        .title = title,
        .body = body,
        .iconKind = Lu::UI::IconKind::Gear,
        .duration = 2.6f,
        .dismissOnClick = true
    });
}

inline void resetControlStateToDefaults(flecs::world& world, ControlState& ctrl) {
    ctrl.staticCache = true;
    ctrl.cull25D = true;
    ctrl.gpuOcclusion = true;
    ctrl.shadowLod = true;
    ctrl.pcfModeIdx = 0u;
    ctrl.budgetCapped = false;
    ctrl.viewBudget = 0u;
    ctrl.debugMode = 0u;

    ctrl.activePointLights = 256u;
    ctrl.intensityScale = 1.0f;
    ctrl.radiusScale = 1.0f;
    ctrl.animSpeed = 1.0f;
    ctrl.patrolObstaclesActive = true;
    ctrl.moonlightEnabled = true;
    ctrl.paused = false;

    ctrl.statsCardVisible = true;
    ctrl.consoleTelemetry = true;
    ctrl.themeIdx = 0u;

    applyShadowControlsToEngine(ctrl);
    applyThemeByIndex(world, ctrl.themeIdx);
    ctrl.sceneConfigDirty = true;
    ctrl.uiSyncDirty = true;
    pushDemoToast(world, "Defaults Restored", "All shadow pipeline, light, and display settings reset.",
                  Lu::Component::UIToastSeverity::Success);
}

} // namespace Shadow2Sec6Demo
