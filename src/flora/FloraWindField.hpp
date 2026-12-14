#pragma once

#include "FloraTypes.hpp"

#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace Lu {
namespace Flora {

    // =========================================================================
    // Phase 6.3: Unified Global Wind Field, Traveling Gust Fronts & Wind Shadows
    // =========================================================================
    enum class WeatherWindPreset : uint8_t {
        DeadCalm = 0,
        SummerBreeze = 1,
        BriskAutumn = 2,
        ThunderstormGale = 3
    };

    // Leeward wind-shadow obstacle (e.g., cliff wall, mesa, building)
    struct WindShadowVolume {
        glm::vec3 center{0.0f};
        glm::vec3 halfExtents{8.0f, 6.0f, 3.0f};
        float shadowLength{18.0f};   // Distance downwind where wind is sheltered
        float minAttenuation{0.15f}; // Minimum wind multiplier directly behind obstacle
    };

    // Coherent traveling gust band sweeping across the world
    struct TravelingGustFront {
        glm::vec2 originXZ{0.0f};
        glm::vec2 directionXZ{0.92f, 0.38f};
        float speed{11.0f};
        float bandWidth{9.0f};
        float peakBoost{0.65f};
        float age{0.0f};
        float lifetime{12.0f};
    };

    // Sub-Phase 7.4: Seasonal stiffness & rustle modulation
    struct SeasonalFloraMod {
        float stiffnessScale{1.0f};   // Winter frozen wood > 1.25, spring supple < 0.85
        float rustleGain{1.0f};       // Dry autumn leaves rustle louder/faster
        float foliageDragScale{1.0f}; // Bare winter trees experience less wind drag

        static SeasonalFloraMod spring() { return {0.85f, 0.90f, 0.90f}; }
        static SeasonalFloraMod summer() { return {1.00f, 1.00f, 1.00f}; }
        static SeasonalFloraMod autumn() { return {1.08f, 1.35f, 0.85f}; }
        static SeasonalFloraMod winter() { return {1.35f, 0.45f, 0.35f}; }
    };

    // Unified ECS/CPU global wind state shared across GrassModule, MultiMesh forests & SkeletonMesh heroes
    struct GlobalWindState {
        glm::vec2 direction{0.92f, 0.38f};
        float strength{0.52f};
        float speed{1.55f};
        float turbulence{0.35f};
        float rainIntensity{0.0f};     // >0 triggers Phase 6.4 raindrop tap impulses
        float macroFreq{0.055f};
        float clock{0.0f};
        WeatherWindPreset preset{WeatherWindPreset::SummerBreeze};
        SeasonalFloraMod seasonal{};

        // Smooth interpolation targets for weather transitions
        float targetStrength{0.52f};
        float targetSpeed{1.55f};
        float targetTurbulence{0.35f};
        float targetRain{0.0f};
        float transitionRate{2.2f};

        std::vector<WindShadowVolume> shadowVolumes{};
        std::vector<TravelingGustFront> gustFronts{};

        void setPreset(WeatherWindPreset p, bool immediate = false) {
            preset = p;
            switch (p) {
                case WeatherWindPreset::DeadCalm:
                    targetStrength   = 0.08f;
                    targetSpeed      = 0.65f;
                    targetTurbulence = 0.08f;
                    targetRain       = 0.00f;
                    break;
                case WeatherWindPreset::SummerBreeze:
                    targetStrength   = 0.48f;
                    targetSpeed      = 1.45f;
                    targetTurbulence = 0.30f;
                    targetRain       = 0.00f;
                    break;
                case WeatherWindPreset::BriskAutumn:
                    targetStrength   = 0.82f;
                    targetSpeed      = 2.05f;
                    targetTurbulence = 0.58f;
                    targetRain       = 0.15f;
                    break;
                case WeatherWindPreset::ThunderstormGale:
                    targetStrength   = 1.28f;
                    targetSpeed      = 2.85f;
                    targetTurbulence = 0.92f;
                    targetRain       = 0.95f;
                    break;
            }
            if (immediate) {
                strength      = targetStrength;
                speed         = targetSpeed;
                turbulence    = targetTurbulence;
                rainIntensity = targetRain;
            }
        }

        void cyclePreset(bool immediate = false) {
            setPreset(static_cast<WeatherWindPreset>((static_cast<uint8_t>(preset) + 1u) % 4u), immediate);
        }

        const char* presetName() const {
            switch (preset) {
                case WeatherWindPreset::DeadCalm:         return "DeadCalm";
                case WeatherWindPreset::SummerBreeze:     return "SummerBreeze";
                case WeatherWindPreset::BriskAutumn:      return "BriskAutumn";
                case WeatherWindPreset::ThunderstormGale: return "ThunderstormGale";
            }
            return "SummerBreeze";
        }

        void update(float dt) {
            clock += dt;
            const float alpha = 1.0f - std::exp(-transitionRate * std::max(dt, 0.0f));
            strength      = glm::mix(strength,      targetStrength,   alpha);
            speed         = glm::mix(speed,         targetSpeed,      alpha);
            turbulence    = glm::mix(turbulence,    targetTurbulence, alpha);
            rainIntensity = glm::mix(rainIntensity, targetRain,       alpha);

            for (auto& g : gustFronts) {
                g.age += dt;
            }
            gustFronts.erase(
                std::remove_if(gustFronts.begin(), gustFronts.end(),
                               [](const TravelingGustFront& g) { return g.age >= g.lifetime; }),
                gustFronts.end());
        }
    };

    struct WindSample {
        glm::vec3 velocity{0.0f};
        float gustFactor{0.0f};
        float shadowFactor{1.0f}; // 1.0 = fully exposed, < 1.0 = sheltered behind cliff/obstacle
    };

    // =========================================================================
    // Phase 6.1: Pivot-Baked Hierarchical Branch Metadata (SpeedTree / Pivot Painter)
    // =========================================================================
    struct BranchPivotData {
        glm::vec4 pivotAndPhase{0.0f};  // xyz = attachment pivot in local mesh space, w = deterministic phase
        glm::vec4 axisAndLength{0.0f};  // xyz = normalized branch axis, w = branch total length
        uint32_t parentBranch{0u};
        uint32_t depth{0u};
        float stiffness{1.0f};
        float flutterWeight{0.0f};
    };

    struct FloraPivotData {
        std::vector<BranchPivotData> branchPivots{};
        float boundingHeight{1.0f};
    };

    namespace WindField {

        // Arc-length-preserving Rodrigues rotation around a unit axis
        inline glm::vec3 rodriguesRotate(const glm::vec3& v, const glm::vec3& axis, float angle) {
            const float c = std::cos(angle);
            const float s = std::sin(angle);
            return v * c + glm::cross(axis, v) * s + axis * glm::dot(axis, v) * (1.0f - c);
        }

        // Evaluates leeward wind-shadow attenuation [minAttenuation..1.0] behind obstacles
        inline float evaluateWindShadow(const glm::vec3& worldPos, const GlobalWindState& state) {
            const glm::vec2 wDir = (glm::length(state.direction) > 1e-4f)
                                 ? glm::normalize(state.direction)
                                 : glm::vec2(1.0f, 0.0f);
            const glm::vec2 wPerp(-wDir.y, wDir.x);

            float factor = 1.0f;
            for (const auto& vol : state.shadowVolumes) {
                // Only shelter points below obstacle top + slight wake rise
                if (worldPos.y > vol.center.y + vol.halfExtents.y * 1.15f) continue;

                const glm::vec2 relXZ(worldPos.x - vol.center.x, worldPos.z - vol.center.z);
                const float along = glm::dot(relXZ, wDir);
                const float across = std::abs(glm::dot(relXZ, wPerp));

                // Projected obstacle half-width perpendicular to wind + depth along wind
                const float obsWidth = std::abs(wPerp.x) * vol.halfExtents.x + std::abs(wPerp.y) * vol.halfExtents.z;
                const float obsDepth = std::abs(wDir.x)  * vol.halfExtents.x + std::abs(wDir.y)  * vol.halfExtents.z;

                if (along > -obsDepth * 0.25f && along < obsDepth + vol.shadowLength) {
                    const float wakeDist = std::max(0.0f, along - obsDepth * 0.5f);
                    const float wakeT = std::clamp(wakeDist / std::max(vol.shadowLength, 1.0f), 0.0f, 1.0f);
                    const float lateralFade = 1.0f - Math::smoothstep(obsWidth * 0.65f, obsWidth * 1.25f, across);
                    const float heightFade  = 1.0f - Math::smoothstep(vol.center.y + vol.halfExtents.y * 0.6f,
                                                                       vol.center.y + vol.halfExtents.y * 1.15f,
                                                                       worldPos.y);
                    const float shelter = lateralFade * heightFade * (1.0f - wakeT * wakeT);
                    const float atten = glm::mix(1.0f, vol.minAttenuation, shelter);
                    factor = std::min(factor, atten);
                }
            }
            return factor;
        }

        // Samples advected 3D curl turbulence + traveling gust fronts + wind-shadow volumes
        inline WindSample sampleWind(const glm::vec3& worldPos, const GlobalWindState& state) {
            const glm::vec2 wDir = (glm::length(state.direction) > 1e-4f)
                                 ? glm::normalize(state.direction)
                                 : glm::vec2(1.0f, 0.0f);
            const glm::vec3 flowPos(
                worldPos.x * state.macroFreq - wDir.x * state.clock * state.speed * 0.42f,
                worldPos.y * state.macroFreq * 0.5f,
                worldPos.z * state.macroFreq - wDir.y * state.clock * state.speed * 0.42f
            );

            // Advected 3D turbulence
            const glm::vec3 turb = Math::fbm3Vec(flowPos, 2, 7717u);
            float gust = 0.5f + 0.5f * turb.x;

            // Traveling gust fronts
            for (const auto& gf : state.gustFronts) {
                const glm::vec2 gDir = (glm::length(gf.directionXZ) > 1e-4f)
                                     ? glm::normalize(gf.directionXZ)
                                     : wDir;
                const glm::vec2 frontCenter = gf.originXZ + gDir * (gf.speed * gf.age);
                const float signedDist = glm::dot(glm::vec2(worldPos.x, worldPos.z) - frontCenter, gDir);
                const float env = std::exp(-(signedDist * signedDist) / std::max(gf.bandWidth * gf.bandWidth, 1.0f));
                const float lifeFade = 1.0f - Math::smoothstep(gf.lifetime * 0.75f, gf.lifetime, gf.age);
                gust += gf.peakBoost * env * lifeFade;
            }

            const float shadow = evaluateWindShadow(worldPos, state);
            const float effStrength = state.strength * state.seasonal.foliageDragScale * shadow;
            const glm::vec3 baseVel(wDir.x, 0.0f, wDir.y);
            const glm::vec3 vel = (baseVel * (0.45f + 0.85f * gust) + turb * (state.turbulence * 0.45f)) * effStrength;

            return WindSample{vel, std::clamp(gust * effStrength, 0.0f, 2.0f), shadow};
        }

        // Bakes hierarchical branch pivots from a FloraBuildResult for Pivot-Painter GPU wind & QA audits
        inline FloraPivotData bakePivotMetadata(const FloraBuildResult& build) {
            FloraPivotData out{};
            out.boundingHeight = std::max(build.bounds.maxPt.y - build.bounds.minPt.y, 1.0f);
            out.branchPivots.reserve(build.branches.size());

            for (size_t i = 0; i < build.branches.size(); ++i) {
                const auto& br = build.branches[i];
                BranchPivotData pd{};
                pd.parentBranch = (br.parentBranch >= 0) ? static_cast<uint32_t>(br.parentBranch) : 0u;
                pd.depth = br.depth;
                const glm::vec3 pivot = br.spine.empty() ? glm::vec3(0.0f) : br.spine.front().position;
                const glm::vec3 tip   = br.spine.empty() ? glm::vec3(0.0f, 1.0f, 0.0f) : br.spine.back().position;
                const glm::vec3 delta = tip - pivot;
                const float len = std::max(glm::length(delta), 0.05f);
                const glm::vec3 axis = delta / len;

                pd.pivotAndPhase = glm::vec4(pivot, static_cast<float>(i) * kGoldenAngleRad);
                pd.axisAndLength = glm::vec4(axis, len);
                // Physical cantilever stiffness scaling: k ~ R^4 / L^3 (clamped for stability)
                const float r = std::max(br.baseRadius, 0.01f);
                pd.stiffness = std::clamp((r * r * r * r) / (len * len * len) * 2500.0f, 0.20f, 4.0f);
                pd.flutterWeight = (br.depth >= 2) ? 1.0f : (br.depth == 1 ? 0.35f : 0.0f);
                out.branchPivots.push_back(pd);
            }
            return out;
        }

        // CPU mirror of flora_wind_pivot.glsl (4-tier arc-length-preserving Rodrigues rotation + normal rotation)
        // Used for deterministic QA verification of collar attachment & unit-length rotated normals at gale wind.
        inline void evaluatePivotWindVertex(glm::vec3& localPos,
                                            glm::vec3& localNormal,
                                            const VertexSkinHint& hint,
                                            const FloraPivotData& pivots,
                                            const GlobalWindState& wind,
                                            float timeSec) {
            const glm::vec2 wDir = (glm::length(wind.direction) > 1e-4f)
                                 ? glm::normalize(wind.direction)
                                 : glm::vec2(0.92f, 0.38f);
            const glm::vec3 bendAxis = glm::normalize(glm::vec3(-wDir.y, 0.0f, wDir.x));
            const glm::vec3 crossAxis = glm::normalize(glm::vec3(wDir.x, 0.0f, wDir.y));

            const float hNorm = std::clamp(localPos.y / std::max(pivots.boundingHeight, 1.0f), 0.0f, 1.5f);
            if (hNorm <= 0.01f) return;

            const float stiff = std::max(wind.seasonal.stiffnessScale, 0.25f);
            const float wStr = wind.strength * wind.seasonal.foliageDragScale / stiff;

            // Tier 4: Torsional leaf flutter around local stem axis
            if (hint.flutterWeight > 0.01f) {
                const float flutAngle = std::sin(timeSec * (5.5f + 2.5f * wind.speed) + localPos.x * 4.1f + localPos.z * 3.7f)
                                      * 0.14f * hint.flutterWeight * std::min(wStr, 1.4f) * wind.seasonal.rustleGain;
                localNormal = glm::normalize(rodriguesRotate(localNormal, crossAxis, flutAngle));
            }

            // Tier 2/3: Branch-pivot Rodrigues rotation (preserves collar attachment at pivot!)
            if (hint.branchIndex > 0 && hint.branchIndex < static_cast<int32_t>(pivots.branchPivots.size())) {
                const auto& bp = pivots.branchPivots[static_cast<size_t>(hint.branchIndex)];
                const glm::vec3 pivot(bp.pivotAndPhase.x, bp.pivotAndPhase.y, bp.pivotAndPhase.z);
                const float phase = bp.pivotAndPhase.w;
                const glm::vec3 rel = localPos - pivot;
                const float relDist = glm::length(rel);
                if (relDist > 1e-4f) {
                    const float bAngle = std::sin(timeSec * (2.2f * wind.speed) + phase)
                                       * 0.12f * std::min(wStr, 1.4f) / std::max(bp.stiffness, 0.35f)
                                       * std::clamp(hint.arcT, 0.0f, 1.0f);
                    localPos    = pivot + rodriguesRotate(rel, bendAxis, bAngle);
                    localNormal = glm::normalize(rodriguesRotate(localNormal, bendAxis, bAngle));
                }
            }

            // Tier 1: Trunk cantilever Rodrigues rotation around root base (0, 0, 0)
            const float trunkAngle = std::clamp(wStr * 0.16f * std::pow(hNorm, 1.35f)
                                   * (0.65f + 0.35f * std::sin(timeSec * 1.25f * wind.speed)), -0.35f, 0.42f);
            localPos    = rodriguesRotate(localPos, bendAxis, trunkAngle);
            localNormal = glm::normalize(rodriguesRotate(localNormal, bendAxis, trunkAngle));
        }

    } // namespace WindField

} // namespace Flora
} // namespace Lu
