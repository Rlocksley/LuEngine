#pragma once

#include "PointLightDemoState.hpp"
#include "ShadowPackage.hpp"
#include "flecs.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <iomanip>
#include <iostream>

namespace Shadow2Sec6Demo {

struct TelemetryTracker {
    static constexpr uint32_t kWindowSize = 120u;

    std::array<float, kWindowSize> ringMs{};
    uint32_t writeIdx{0u};
    uint32_t sampleCount{0u};
    float emaMs{16.67f};
    bool emaInit{false};

    float consoleTimer{0.0f};
    uint32_t consoleFrames{0u};

    TelemetrySnapshot latest{};

    void recordFrame(float dtSec, const Lu::Core::ShadowStats& st,
                     uint32_t staticLights, uint32_t dynamicLights) {
        const float clampedDt = std::clamp(dtSec, 0.0001f, 0.5f);
        const float ms = clampedDt * 1000.0f;

        ringMs[writeIdx] = ms;
        writeIdx = (writeIdx + 1u) % kWindowSize;
        if (sampleCount < kWindowSize) {
            ++sampleCount;
        }

        if (!emaInit) {
            emaMs = ms;
            emaInit = true;
        } else {
            // Exponential smoothing with ~0.25s time constant
            const float alpha = 1.0f - std::exp(-clampedDt / 0.25f);
            emaMs += (ms - emaMs) * alpha;
        }

        // Compute min, max, and 1% low (99th percentile frame time) over rolling window
        std::array<float, kWindowSize> sorted{};
        for (uint32_t i = 0u; i < sampleCount; ++i) {
            sorted[i] = ringMs[i];
        }
        std::sort(sorted.begin(), sorted.begin() + sampleCount);

        const float minMs = (sampleCount > 0u) ? sorted[0] : ms;
        const float maxMs = (sampleCount > 0u) ? sorted[sampleCount - 1u] : ms;
        const uint32_t p99Idx = (sampleCount > 1u)
            ? std::min(sampleCount - 1u, static_cast<uint32_t>(std::ceil(static_cast<float>(sampleCount) * 0.99f)) - 1u)
            : 0u;
        const float p99Ms = (sampleCount > 0u) ? sorted[p99Idx] : ms;

        latest.frameTimeMs = ms;
        latest.smoothedMs = emaMs;
        latest.instantFps = (ms > 1e-3f) ? (1000.0f / ms) : 0.0f;
        latest.smoothedFps = (emaMs > 1e-3f) ? (1000.0f / emaMs) : 0.0f;
        latest.onePercentLowFps = (p99Ms > 1e-3f) ? (1000.0f / p99Ms) : 0.0f;
        latest.minMs = minMs;
        latest.maxMs = maxMs;

        latest.activeShadowLights = st.activeShadowLights;
        latest.occludedLightsSkipped = st.occludedLightsSkipped;
        latest.renderedViewsThisFrame = st.renderedViewsThisFrame;
        latest.cachedViewsSkipped = st.cachedViewsSkipped;
        latest.atlasUtilizationPct = st.atlasUtilizationPct;
        latest.iterativeScaleFactor = st.iterativeScaleFactor;

        const uint32_t totalViews = st.renderedViewsThisFrame + st.cachedViewsSkipped;
        latest.cacheHitRatePct = (totalViews > 0u)
            ? (100.0f * static_cast<float>(st.cachedViewsSkipped) / static_cast<float>(totalViews))
            : 0.0f;

        const uint32_t totalConsideredLights = st.activeShadowLights + st.occludedLightsSkipped;
        latest.occlusionCullPct = (totalConsideredLights > 0u)
            ? (100.0f * static_cast<float>(st.occludedLightsSkipped) / static_cast<float>(totalConsideredLights))
            : 0.0f;

        latest.totalStaticLights = staticLights;
        latest.totalDynamicLights = dynamicLights;

        // Populate oldest->newest 32-bar history strip
        const uint32_t bars = std::min(sampleCount, TelemetrySnapshot::kHistoryBars);
        latest.historyCount = bars;
        const uint32_t startOffset = (writeIdx + kWindowSize - bars) % kWindowSize;
        for (uint32_t i = 0u; i < bars; ++i) {
            latest.historyMs[i] = ringMs[(startOffset + i) % kWindowSize];
        }
        for (uint32_t i = bars; i < TelemetrySnapshot::kHistoryBars; ++i) {
            latest.historyMs[i] = 0.0f;
        }
    }
};

struct PointLightTelemetryModule {
    explicit PointLightTelemetryModule(flecs::world& world) {
        world.component<TelemetryTracker>();
        world.set<TelemetryTracker>({});

        world.system("PointLightTelemetryTick")
            .run([](flecs::iter& it) {
                flecs::world w = it.world();
                auto* ctrl = w.try_get_mut<ControlState>();
                auto* tracker = w.try_get_mut<TelemetryTracker>();
                if (!ctrl || !tracker) return;

                const float dt = it.delta_time();
                if (!ctrl->paused) {
                    const float scaledDt = dt * ctrl->animSpeed;
                    ctrl->animTime += scaledDt;
                    if (ctrl->patrolObstaclesActive) {
                        ctrl->obstacleTime += scaledDt;
                    }
                }

                const auto st = Lu::Core::GetLatestShadowStats();
                tracker->recordFrame(dt, st, ctrl->totalStaticLights, ctrl->totalDynamicLights);

                tracker->consoleFrames++;
                tracker->consoleTimer += dt;
                if (tracker->consoleTimer >= 1.0f) {
                    if (ctrl->consoleTelemetry) {
                        const auto& snap = tracker->latest;
                        const float avgFps = static_cast<float>(tracker->consoleFrames) / tracker->consoleTimer;
                        const float avgMs = (avgFps > 1e-3f) ? (1000.0f / avgFps) : 0.0f;
                        std::cout << std::fixed << std::setprecision(1)
                                  << "[Sec6 256-Point Benchmark] "
                                  << avgFps << " FPS (" << avgMs << " ms, 1% Low " << snap.onePercentLowFps << ") | "
                                  << "Active=" << st.activeShadowLights
                                  << " Occluded=" << st.occludedLightsSkipped
                                  << " RenderedViews=" << st.renderedViewsThisFrame
                                  << " CachedSkipped=" << st.cachedViewsSkipped
                                  << " (" << snap.cacheHitRatePct << "% hit)"
                                  << " Atlas=" << st.atlasUtilizationPct << "%"
                                  << " Scale=" << std::setprecision(2) << st.iterativeScaleFactor
                                  << " | [Cache=" << (ctrl->staticCache ? "ON" : "OFF")
                                  << " 2.5D=" << (ctrl->cull25D ? "ON" : "OFF")
                                  << " Occ=" << (ctrl->gpuOcclusion ? "ON" : "OFF")
                                  << " PCF=" << pcfLabel(ctrl->pcfModeIdx)
                                  << " Budget=" << (ctrl->viewBudget > 0u ? std::to_string(ctrl->viewBudget) : std::string("Unl"))
                                  << "]\n";
                    }
                    tracker->consoleTimer = 0.0f;
                    tracker->consoleFrames = 0u;
                }
            });
    }
};

} // namespace Shadow2Sec6Demo
