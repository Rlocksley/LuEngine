#pragma once

#include "Global.hpp"
#include "ShadowPackage.hpp"
#include "LightPackage.hpp"
#include "UITheme.hpp"
#include "UIThemeModule.hpp"
#include "flecs.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <string>

namespace Shadow2Sec6Demo {

struct DynamicLightAnim {
    glm::vec3 center{0.0f};
    float radiusX{2.6f};
    float radiusZ{2.6f};
    float bobAmp{0.45f};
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

struct ControlState {
    // ShadowStrategy2 pipeline toggles
    bool staticCache{true};
    bool cull25D{true};
    bool gpuOcclusion{true};
    bool shadowLod{true};
    uint32_t pcfModeIdx{0u};     // 0=Adaptive(255), 1=16, 2=8, 3=4, 4=1
    bool budgetCapped{false};    // false=0 (unlimited), true=128 views/frame
    uint32_t viewBudget{0u};     // 0 = unlimited
    uint32_t debugMode{0u};      // 0=Off, 1=Atlas PiP

    // Simulation state
    bool paused{false};
    float animTime{0.0f};
    uint32_t totalStaticLights{224u};
    uint32_t totalDynamicLights{32u};

    // UI / Presentation state
    bool hudVisible{true};
    bool statsCardVisible{true};
    bool consoleTelemetry{true};
    uint32_t themeIdx{0u};       // 0=ArcaneObsidian, 1=ImperialGold, 2=GrimIron, 3=TacticalSlate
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

inline const char* pcfLabel(uint32_t idx) {
    switch (idx) {
        case 0u: return "Adaptive(16->1)";
        case 1u: return "Fixed16";
        case 2u: return "Fixed8";
        case 3u: return "Fixed4";
        default: return "1-tap";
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

} // namespace Shadow2Sec6Demo
