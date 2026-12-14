#pragma once

#include "FloraTypes.hpp"
#include "FloraSplineTube.hpp"
#include "FloraFoliageCards.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <vector>

namespace Lu {
namespace Flora {

    enum class CrownEnvelope : uint8_t {
        Conical = 0,     // Pine / Spruce: wide base boughs tapering to pointed spire
        BroadDome,       // Oak: full rounded spreading dome
        SlenderVase,     // Birch: narrow graceful upper crown
        WeepingCascade,  // Elder Willow: wide arching crown with drooping boughs
        FlatUmbrella,    // Coastal Pine / Savanna Acacia: wind-flagged flat upper canopy
        ColumnarSpire    // Ancient Redwood / Cypress: tall narrow high-crown column
    };

    struct BranchLevelSpec {
        int childCountMin{4};
        int childCountMax{6};
        float lengthRatioMin{0.42f};
        float lengthRatioMax{0.58f};
        float radiusRatio{0.52f};
        float tipRadiusRatio{0.18f};
        float attachStartT{0.35f};
        float attachEndT{0.96f};
        float pitchDegMin{35.0f};    // Angle away from parent tangent
        float pitchDegMax{62.0f};
        float gravitropism{0.15f};   // + bends upward toward sky, - droops downward
        float phototropism{0.18f};   // Outward reach away from trunk axis
        float curlStrength{0.12f};   // Organic 3D fBm gnarl/twist along spine
        int spineSegments{6};
        int radialSides{6};
        bool useWhorls{false};       // Conifer-style clustered horizontal rings
        int whorlCount{5};
    };

    struct TreeSpeciesDesc {
        float trunkHeight{7.0f};
        float trunkBaseRadius{0.32f};
        float trunkTipRadius{0.05f};
        float trunkLean{0.08f};
        float trunkCurveAmp{0.18f};
        float rootFlareAmp{0.55f};
        int rootButtressCount{5};
        float rootButtressAmp{0.22f};
        int exposedRootCount{0};
        float barkNoiseAmp{0.07f};
        int trunkSegments{10};
        int trunkRadialSides{10};
        int maxDepth{2};             // 0=trunk, 1=boughs, 2=limbs, 3=twigs
        CrownEnvelope envelope{CrownEnvelope::BroadDome};
        std::array<BranchLevelSpec, 4> levels{};

        // Phase 1: Watertight topology, collar projection & botanical cross-section sculpting
        CollarMode collarMode{CollarMode::ProjectedSkirtWelded};
        bool enforceWatertightCaps{true};
        float groundSkirtDepth{0.48f};       // Deep ground sink so steep slopes never expose bottom gap
        bool adaptiveRingSubdiv{true};       // Extra rings in root-flare, collar, and sharp-bend zones
        bool exposedRootsAlignToFlutes{true};// Roots emerge cleanly from buttress flute ridges
        float crossSectionOvality{0.12f};    // Compression-wood vertical ovality on horizontal boughs
        float helicalTwistRad{0.30f};        // Subtle spiral bark grain along trunk/boughs
        int knotCount{2};                    // Localized bark burls/knots on trunk
        float knotAmp{0.09f};

        // Phase 2: Pipe-model forking, space colonization, multi-stem & deadwood/moss details
        float pipeModelExponent{2.25f};      // Da Vinci area-preserving taper: R_p^n = sum(R_c^n)
        float forkProbability{0.0f};         // Dichotomous Y-split probability on trunk/boughs
        float forkMinT{0.46f};
        float forkMaxT{0.78f};
        float forkSpreadDeg{28.0f};
        int splineNoiseOctaves{3};           // Multi-octave 3D fBm curvature (replaces single-sine)
        GrowthSolver growthSolver{GrowthSolver::HybridSpaceColonization};
        float selfAvoidanceRadius{0.38f};    // Sibling branch repulsion radius
        glm::vec2 windFlagDir{0.0f, 0.0f};   // Prevailing wind XZ direction
        float windFlagStrength{0.0f};        // Coastal/alpine flagging bend
        int multiStemCount{1};               // >1 for multi-stemmed clumps (e.g., Silver Birch)
        int deadLowerStubCount{0};           // Shed lower deadwood stubs beneath living crown
        int hangingMossCount{0};             // Hanging moss/lichen drapery curtains under boughs
        bool emitFoliage{true};              // False for Dead Snag / leafless winter trees
        glm::ivec2 foliageAtlasTiles{1, 1};  // Multi-variant UV tiles (1x1 = full UV sheet)
        std::function<float(float, float)> terrainHeightSampler{}; // Optional terrain Y(x,z) for roots

        // Foliage card parameters
        int foliageMinDepth{1};
        int cardsPerBranch{3};
        float cardWidth{0.95f};
        float cardLength{1.15f};
        float cardArch{0.24f};
        float cardVFold{0.11f};
        float normalBlendToCrown{0.62f};
        bool emitFoliageBackface{false};
        glm::vec4 barkBaseColor{0.76f, 0.74f, 0.72f, 1.0f};
        glm::vec4 barkTipColor{0.98f, 0.96f, 0.94f, 1.0f};
        glm::vec3 foliageInnerAo{0.46f, 0.50f, 0.44f};
        glm::vec3 foliageOuterSun{1.02f, 1.04f, 0.98f};
    };

    namespace TreeGrammar {

        inline float evaluateCrownEnvelope(CrownEnvelope env, float t) {
            const float ct = std::clamp(t, 0.0f, 1.0f);
            switch (env) {
                case CrownEnvelope::Conical:
                    return std::clamp(1.12f - 0.92f * ct, 0.16f, 1.15f);
                case CrownEnvelope::BroadDome:
                    return 0.55f + 0.55f * std::sin(ct * kPi);
                case CrownEnvelope::SlenderVase:
                    return 0.45f + 0.60f * std::sin(std::pow(ct, 0.75f) * kPi);
                case CrownEnvelope::WeepingCascade:
                    return 0.75f + 0.40f * std::sin(ct * kPi * 0.85f);
                case CrownEnvelope::FlatUmbrella:
                    return 0.35f + 0.85f * Math::smoothstep(0.45f, 0.92f, ct);
                case CrownEnvelope::ColumnarSpire:
                    return std::clamp(0.48f + 0.25f * std::sin(ct * kPi), 0.22f, 0.78f);
            }
            return 1.0f;
        }

        // Samples position & tangent along a parent branch at normalized parameter t in [0, 1]
        inline void sampleBranchSpine(const BranchRecord& br, float t,
                                      glm::vec3& outPos, glm::vec3& outTangent, float& outRadius) {
            if (br.spine.empty()) {
                outPos = glm::vec3(0.0f);
                outTangent = glm::vec3(0.0f, 1.0f, 0.0f);
                outRadius = br.baseRadius;
                return;
            }
            const float ft = std::clamp(t, 0.0f, 1.0f) * static_cast<float>(br.spine.size() - 1);
            const size_t i0 = std::min(static_cast<size_t>(std::floor(ft)), br.spine.size() - 1);
            const size_t i1 = std::min(i0 + 1, br.spine.size() - 1);
            const float a = ft - static_cast<float>(i0);
            outPos     = glm::mix(br.spine[i0].position, br.spine[i1].position, a);
            outTangent = glm::normalize(glm::mix(br.spine[i0].tangent, br.spine[i1].tangent, a));
            outRadius  = glm::mix(br.spine[i0].radius, br.spine[i1].radius, a);
        }

        // Phase 2.2: Crown attraction cloud for Hybrid Space Colonization & sibling self-avoidance
        struct GrowthGuidance {
            std::vector<glm::vec3> attractors{};
            std::vector<uint8_t> attractorClaimed{};
            std::vector<glm::vec3> siblingNodes{};
            float attractionRadius{2.6f};
            float killRadius{0.85f};
            float selfAvoidanceRadius{0.38f};
            glm::vec2 windFlagDir{0.0f, 0.0f};
            float windFlagStrength{0.0f};
            int noiseOctaves{3};
            uint32_t noiseSeed{777u};
        };

        // Builds an organic curved branch spine starting at `origin` along `startDir`
        // with multi-octave 3D fBm curvature, optional space-colonization attraction,
        // sibling self-avoidance, and prevailing-wind flagging.
        inline BranchRecord buildBranchSpine(const glm::vec3& origin,
                                             const glm::vec3& startDir,
                                             float length,
                                             float baseRadius,
                                             float tipRadius,
                                             int segments,
                                             float gravitropism,
                                             float phototropism,
                                             float curlStrength,
                                             int32_t parentIdx,
                                             float parentAttachT,
                                             uint8_t depth,
                                             Math::Rng& rng,
                                             GrowthGuidance* guidance = nullptr) {
            BranchRecord rec{};
            rec.parentBranch = parentIdx;
            rec.parentAttachT = parentAttachT;
            rec.depth = depth;
            rec.totalLength = length;
            rec.baseRadius = baseRadius;

            const int segs = std::max(segments, 2);
            rec.spine.reserve(static_cast<size_t>(segs) + 1u);

            glm::vec3 pos = origin;
            glm::vec3 dir = glm::normalize(startDir);
            const float stepLen = length / static_cast<float>(segs);
            float accumLen = 0.0f;

            const uint32_t branchNoiseSeed = rng.nextU32();
            const int octaves = guidance ? std::clamp(guidance->noiseOctaves, 1, 4) : 3;
            const float noiseFreq = (depth == 0) ? 0.55f : (0.95f + 0.45f * static_cast<float>(depth));

            for (int i = 0; i <= segs; ++i) {
                const float t = static_cast<float>(i) / static_cast<float>(segs);
                const float radius = glm::mix(baseRadius, tipRadius, std::pow(t, 0.85f));
                rec.spine.push_back(BranchSpineNode{pos, dir, radius, accumLen, t});

                if (i < segs) {
                    // 1. Gravitropism (+ bends upward, - droops down) + subtle weight sag on long limbs
                    glm::vec3 steer = glm::vec3(0.0f, gravitropism * (0.35f + 0.85f * t), 0.0f);

                    // 2. Phototropism (gentle outward reach away from trunk center)
                    const glm::vec3 horiz(pos.x, 0.0f, pos.z);
                    const float hLen = glm::length(horiz);
                    if (hLen > 0.05f && std::abs(phototropism) > 1e-4f) {
                        steer += (horiz / hLen) * (phototropism * 0.55f);
                    }

                    // 3. Multi-octave 3D fBm organic gnarl/meander (Phase 1.4)
                    if (curlStrength > 1e-4f) {
                        const glm::vec3 samplePt = pos * noiseFreq + glm::vec3(0.0f, t * 2.1f, 0.0f);
                        glm::vec3 fbm = Math::fbm3Vec(samplePt, octaves, branchNoiseSeed);
                        // Remove component parallel to current dir so fBm curves laterally
                        fbm -= dir * glm::dot(fbm, dir);
                        steer += fbm * (curlStrength * 1.45f);
                    }

                    // 4. Prevailing-wind flagging (Phase 2.2)
                    if (guidance && guidance->windFlagStrength > 1e-4f && glm::length(guidance->windFlagDir) > 1e-4f) {
                        const glm::vec2 wd = glm::normalize(guidance->windFlagDir);
                        const float hFactor = (depth == 0) ? (t * t) : (0.4f + 0.6f * t);
                        steer += glm::vec3(wd.x, 0.0f, wd.y) * (guidance->windFlagStrength * hFactor * 0.85f);
                    }

                    // 5. Hybrid Space Colonization: attract toward open canopy points & repel siblings
                    if (guidance && depth >= 1) {
                        if (!guidance->attractors.empty()) {
                            glm::vec3 attractSum(0.0f);
                            int attractHits = 0;
                            const float rAtt2 = guidance->attractionRadius * guidance->attractionRadius;
                            const float rKill2 = guidance->killRadius * guidance->killRadius;
                            for (size_t a = 0; a < guidance->attractors.size(); ++a) {
                                if (guidance->attractorClaimed[a]) continue;
                                const glm::vec3 diff = guidance->attractors[a] - pos;
                                const float d2 = glm::dot(diff, diff);
                                if (d2 < rKill2) {
                                    guidance->attractorClaimed[a] = 1u;
                                } else if (d2 < rAtt2 && d2 > 1e-5f) {
                                    const glm::vec3 toAtt = diff / std::sqrt(d2);
                                    if (glm::dot(toAtt, dir) > -0.15f) {
                                        attractSum += toAtt;
                                        ++attractHits;
                                    }
                                }
                            }
                            if (attractHits > 0) {
                                steer += glm::normalize(attractSum) * 0.42f;
                            }
                        }

                        if (guidance->selfAvoidanceRadius > 1e-3f && !guidance->siblingNodes.empty() && i >= 1) {
                            const float rAvoid2 = guidance->selfAvoidanceRadius * guidance->selfAvoidanceRadius;
                            glm::vec3 repel(0.0f);
                            for (const auto& sib : guidance->siblingNodes) {
                                const glm::vec3 diff = pos - sib;
                                const float d2 = glm::dot(diff, diff);
                                if (d2 > 1e-5f && d2 < rAvoid2) {
                                    const float d = std::sqrt(d2);
                                    repel += (diff / d) * (1.0f - d / guidance->selfAvoidanceRadius);
                                }
                            }
                            if (glm::dot(repel, repel) > 1e-6f) {
                                steer += glm::normalize(repel) * 0.55f;
                            }
                        }
                    }

                    dir = glm::normalize(dir + steer * (1.35f / static_cast<float>(segs)));
                    pos += dir * stepLen;
                    accumLen += stepLen;
                }
            }

            // Recompute smooth central-difference tangents along the spine
            for (size_t i = 0; i < rec.spine.size(); ++i) {
                glm::vec3 d;
                if (i == 0)                        d = rec.spine[1].position - rec.spine[0].position;
                else if (i + 1 == rec.spine.size()) d = rec.spine[i].position - rec.spine[i - 1].position;
                else                               d = rec.spine[i + 1].position - rec.spine[i - 1].position;
                const float l = glm::length(d);
                if (l > 1e-6f) rec.spine[i].tangent = d / l;
            }
            rec.totalLength = accumLen;
            return rec;
        }

        // Generates a complete multi-order branching tree with watertight collars, pipe-model forking,
        // hybrid space colonization, slope-safe root flares, wood mesh, foliage cards, and skinning metadata.
        inline FloraBuildResult buildTree(const TreeSpeciesDesc& desc, uint32_t seed, LodLevel lod = LodLevel::LOD0) {
            FloraBuildResult result{};
            Math::Rng rng(seed);

            const int lodMaxDepth = (lod == LodLevel::LOD0)
                ? desc.maxDepth
                : (lod == LodLevel::LOD1 ? std::max(1, desc.maxDepth - 1) : std::min(desc.maxDepth, 1));
            const float sideScale = (lod == LodLevel::LOD0) ? 1.0f : (lod == LodLevel::LOD1 ? 0.70f : 0.45f);
            const float segScale  = (lod == LodLevel::LOD0) ? 1.0f : (lod == LodLevel::LOD1 ? 0.72f : 0.50f);
            const float cardSizeMul  = (lod == LodLevel::LOD0) ? 1.0f : (lod == LodLevel::LOD1 ? 1.24f : 1.62f);
            const float cardCountMul = (lod == LodLevel::LOD0) ? 1.0f : (lod == LodLevel::LOD1 ? 0.60f : 0.35f);
            const int cardSubdivU = (lod == LodLevel::LOD2) ? 1 : 2;
            const int cardSubdivV = (lod == LodLevel::LOD0) ? 2 : 1;

            // Prepare Phase 2.2 GrowthGuidance (attraction cloud + wind flagging + self-avoidance)
            GrowthGuidance guidance{};
            guidance.noiseOctaves        = desc.splineNoiseOctaves;
            guidance.noiseSeed           = seed + 409u;
            guidance.windFlagDir         = desc.windFlagDir;
            guidance.windFlagStrength    = desc.windFlagStrength;
            guidance.selfAvoidanceRadius = desc.selfAvoidanceRadius;
            guidance.attractionRadius    = std::max(desc.trunkHeight * 0.36f, 1.8f);
            guidance.killRadius          = std::max(desc.trunkHeight * 0.11f, 0.55f);

            if (desc.growthSolver == GrowthSolver::HybridSpaceColonization && lod != LodLevel::LOD2) {
                const int attCount = (lod == LodLevel::LOD0) ? 64 : 32;
                guidance.attractors.reserve(static_cast<size_t>(attCount));
                guidance.attractorClaimed.assign(static_cast<size_t>(attCount), 0u);
                const float crownMinY = desc.trunkHeight * 0.35f;
                const float crownMaxY = desc.trunkHeight * 1.18f;
                const float maxSpread = desc.trunkHeight * 0.55f;
                for (int a = 0; a < attCount; ++a) {
                    const float ty = rng.range(0.05f, 0.98f);
                    const float y  = glm::mix(crownMinY, crownMaxY, ty);
                    const float envR = evaluateCrownEnvelope(desc.envelope, ty) * maxSpread;
                    const float r  = std::sqrt(rng.range(0.15f, 1.0f)) * envR;
                    const float az = rng.range(0.0f, kTwoPi);
                    glm::vec3 pt(std::cos(az) * r, y, std::sin(az) * r);
                    if (desc.windFlagStrength > 0.01f && glm::length(desc.windFlagDir) > 1e-4f) {
                        const glm::vec2 wd = glm::normalize(desc.windFlagDir);
                        pt.x += wd.x * desc.windFlagStrength * ty * maxSpread * 0.45f;
                        pt.z += wd.y * desc.windFlagStrength * ty * maxSpread * 0.45f;
                    }
                    guidance.attractors.push_back(pt);
                }
            }

            // ---- 1. Trunk(s) (Level 0) ----
            const int stemCount = std::clamp(desc.multiStemCount, 1, 5);
            const float buttressPhase = rng.range(0.0f, kTwoPi);
            const int trunkSegs = std::max(5, static_cast<int>(std::round(desc.trunkSegments * segScale)));
            const int trunkSides = std::max(5, static_cast<int>(std::round(desc.trunkRadialSides * sideScale)));
            const float skirtDepth = std::max(desc.groundSkirtDepth, 0.20f);

            // Track each branch's radial side count so children can compute parent's inscribed polygon radius
            std::vector<int> branchSides;

            for (int st = 0; st < stemCount; ++st) {
                const float stemYaw = (stemCount == 1)
                    ? rng.range(0.0f, kTwoPi)
                    : ((static_cast<float>(st) / static_cast<float>(stemCount)) * kTwoPi + rng.range(-0.28f, 0.28f));
                const float stemLean = (stemCount == 1)
                    ? desc.trunkLean
                    : std::max(desc.trunkLean, 0.18f + rng.range(0.0f, 0.14f));
                const float stemScale = (st == 0) ? 1.0f : rng.range(0.76f, 0.94f);
                const glm::vec3 stemOrigin = (stemCount == 1)
                    ? glm::vec3(0.0f, -skirtDepth, 0.0f)
                    : glm::vec3(std::cos(stemYaw) * desc.trunkBaseRadius * 0.55f,
                                -skirtDepth,
                                std::sin(stemYaw) * desc.trunkBaseRadius * 0.55f);
                const glm::vec3 trunkStartDir = glm::normalize(glm::vec3(
                    std::cos(stemYaw) * stemLean, 1.0f, std::sin(stemYaw) * stemLean));

                BranchRecord trunk = buildBranchSpine(
                    stemOrigin,
                    trunkStartDir,
                    desc.trunkHeight * stemScale + skirtDepth,
                    desc.trunkBaseRadius * stemScale,
                    desc.trunkTipRadius * stemScale,
                    trunkSegs,
                    0.22f,
                    0.0f,
                    desc.trunkCurveAmp,
                    -1, 0.0f, 0, rng, &guidance);

                const int32_t trunkIdx = static_cast<int32_t>(result.branches.size());
                result.branches.push_back(std::move(trunk));
                branchSides.push_back(trunkSides);

                SplineTube::TubeSculptParams tp{};
                tp.radialSides         = trunkSides;
                tp.capTip              = true;
                tp.capBase             = desc.enforceWatertightCaps; // Phase 1.3: watertight base cap
                tp.adaptiveSubdiv      = desc.adaptiveRingSubdiv && (lod != LodLevel::LOD2);
                tp.uvVScale            = 0.0f;
                tp.rootFlareAmp        = desc.rootFlareAmp;
                tp.rootButtressCount   = desc.rootButtressCount;
                tp.rootButtressAmp     = desc.rootButtressAmp;
                tp.rootButtressPhase   = buttressPhase;
                tp.barkNoiseAmp        = desc.barkNoiseAmp;
                tp.barkNoiseFreq       = 2.6f;
                tp.noiseSeed           = seed + 19u + static_cast<uint32_t>(st) * 53u;
                tp.crossSectionOvality = desc.crossSectionOvality * 0.35f;
                tp.helicalTwistRad     = desc.helicalTwistRad;
                tp.knotCount           = (lod == LodLevel::LOD0) ? desc.knotCount : 0;
                tp.knotAmp             = desc.knotAmp;
                tp.baseColor           = desc.barkBaseColor;
                tp.tipColor            = desc.barkTipColor;
                tp.branchIndex         = trunkIdx;
                tp.hierarchyDepth      = 0;
                tp.macroWindBase       = 0.0f;
                tp.macroWindTip        = 0.35f;
                SplineTube::sweepBranchTube(result.woodMesh, &result.woodSkinHints, result.branches[trunkIdx].spine, tp);
            }

            // ---- 2. Exposed Spreading Surface Roots (Phase 1.3: Core-anchored & Flute-aligned) ----
            if (desc.exposedRootCount > 0 && lod != LodLevel::LOD2 && !result.branches.empty()) {
                const int rCount = (lod == LodLevel::LOD0) ? desc.exposedRootCount : std::max(2, desc.exposedRootCount / 2);
                const int fluteCnt = std::max(desc.rootButtressCount, 1);
                for (int r = 0; r < rCount; ++r) {
                    const float yaw = desc.exposedRootsAlignToFlutes
                        ? (buttressPhase + (static_cast<float>(r) / static_cast<float>(fluteCnt)) * kTwoPi + rng.range(-0.10f, 0.10f))
                        : ((static_cast<float>(r) / static_cast<float>(rCount)) * kTwoPi + rng.range(-0.30f, 0.30f));

                    // Start inside trunk core centerline so base ring can NEVER poke out through concave flutes
                    const float startY = 0.24f + rng.range(0.0f, 0.16f);
                    const glm::vec3 rOrigin(0.0f, startY, 0.0f);
                    const glm::vec3 rDir = glm::normalize(glm::vec3(std::cos(yaw), -0.22f, std::sin(yaw)));
                    const float rLen = desc.trunkBaseRadius * rng.range(2.8f, 4.4f);

                    BranchRecord rootBr = buildBranchSpine(
                        rOrigin, rDir, rLen,
                        desc.trunkBaseRadius * 0.44f, desc.trunkBaseRadius * 0.07f,
                        5, -0.42f, 0.25f, 0.12f, 0, 0.04f, 0, rng);

                    // Conform outer root spine nodes to terrain slope (or plunge safely below y = 0)
                    for (size_t k = 1; k < rootBr.spine.size(); ++k) {
                        const float rt = rootBr.spine[k].normalizedT;
                        const float groundY = desc.terrainHeightSampler
                            ? desc.terrainHeightSampler(rootBr.spine[k].position.x, rootBr.spine[k].position.z)
                            : 0.0f;
                        const float targetY = groundY + glm::mix(startY * 0.65f, -0.32f, std::pow(rt, 1.35f));
                        rootBr.spine[k].position.y = std::min(rootBr.spine[k].position.y, targetY);
                    }
                    // Refresh tangents after slope conformation
                    for (size_t k = 0; k < rootBr.spine.size(); ++k) {
                        glm::vec3 d = (k == 0) ? (rootBr.spine[1].position - rootBr.spine[0].position)
                                    : (k + 1 == rootBr.spine.size() ? (rootBr.spine[k].position - rootBr.spine[k - 1].position)
                                                                    : (rootBr.spine[k + 1].position - rootBr.spine[k - 1].position));
                        if (glm::length(d) > 1e-6f) rootBr.spine[k].tangent = glm::normalize(d);
                    }

                    SplineTube::TubeSculptParams rp{};
                    rp.radialSides           = (lod == LodLevel::LOD0) ? 6 : 4;
                    rp.capTip                = true;
                    rp.capBase               = desc.enforceWatertightCaps;
                    rp.adaptiveSubdiv        = (lod == LodLevel::LOD0);
                    rp.collarSwellAmp        = 0.18f;
                    rp.hasParentCollar       = (desc.collarMode != CollarMode::None);
                    rp.parentAxis            = glm::vec3(0.0f, 1.0f, 0.0f);
                    rp.parentCenter          = rOrigin;
                    rp.parentInscribedRadius = desc.trunkBaseRadius * std::cos(kPi / static_cast<float>(trunkSides));
                    rp.collarNormalBlend     = 0.55f;
                    rp.barkNoiseAmp          = desc.barkNoiseAmp * 0.8f;
                    rp.noiseSeed             = seed + 71u + static_cast<uint32_t>(r) * 13u;
                    rp.baseColor             = desc.barkBaseColor * glm::vec4(0.85f, 0.85f, 0.85f, 1.0f);
                    rp.tipColor              = desc.barkBaseColor * glm::vec4(0.75f, 0.78f, 0.72f, 1.0f);
                    rp.branchIndex           = 0;
                    rp.hierarchyDepth        = 0;
                    rp.macroWindBase         = 0.0f;
                    rp.macroWindTip          = 0.0f;
                    SplineTube::sweepBranchTube(result.woodMesh, &result.woodSkinHints, rootBr.spine, rp);
                }
            }

            // ---- 2b. Dead Lower Shed Stubs (Phase 2.3) ----
            if (desc.deadLowerStubCount > 0 && lod == LodLevel::LOD0 && !result.branches.empty()) {
                const auto& mainTrunk = result.branches[0];
                const float parentInscribedScale = std::cos(kPi / static_cast<float>(trunkSides));
                for (int ds = 0; ds < desc.deadLowerStubCount; ++ds) {
                    const float attachT = glm::mix(0.18f, 0.36f, static_cast<float>(ds) / static_cast<float>(std::max(desc.deadLowerStubCount, 1)))
                                        + rng.range(-0.03f, 0.03f);
                    glm::vec3 pPos, pTan;
                    float pRad = 0.2f;
                    sampleBranchSpine(mainTrunk, attachT, pPos, pTan, pRad);
                    const float yaw = static_cast<float>(ds) * kGoldenAngleRad + rng.range(-0.35f, 0.35f);
                    const glm::vec3 stubDir = glm::normalize(glm::vec3(std::cos(yaw), rng.range(-0.35f, 0.15f), std::sin(yaw)));
                    const float stubLen = pRad * rng.range(1.6f, 3.0f);
                    const float stubR = std::min(pRad * rng.range(0.22f, 0.34f), pRad * parentInscribedScale * 0.65f);

                    BranchRecord stub = buildBranchSpine(
                        pPos, stubDir, stubLen, stubR, stubR * 0.45f, 3, -0.15f, 0.0f, 0.18f, 0, attachT, 1, rng);

                    SplineTube::TubeSculptParams sp{};
                    sp.radialSides           = 5;
                    sp.capTip                = true;
                    sp.capBase               = desc.enforceWatertightCaps;
                    sp.adaptiveSubdiv        = false;
                    sp.collarSwellAmp        = 0.22f;
                    sp.hasParentCollar       = (desc.collarMode != CollarMode::None);
                    sp.parentAxis            = pTan;
                    sp.parentCenter          = pPos;
                    sp.parentInscribedRadius = pRad * parentInscribedScale;
                    sp.collarNormalBlend     = 0.60f;
                    sp.barkNoiseAmp          = desc.barkNoiseAmp * 0.9f;
                    sp.noiseSeed             = seed + 307u + static_cast<uint32_t>(ds) * 19u;
                    sp.baseColor             = desc.barkBaseColor * glm::vec4(0.75f, 0.72f, 0.68f, 1.0f);
                    sp.tipColor              = desc.barkBaseColor * glm::vec4(0.55f, 0.52f, 0.48f, 1.0f);
                    sp.branchIndex           = 0;
                    sp.hierarchyDepth        = 1;
                    sp.macroWindBase         = 0.0f;
                    sp.macroWindTip          = 0.08f;
                    SplineTube::sweepBranchTube(result.woodMesh, &result.woodSkinHints, stub.spine, sp);
                }
            }

            // ---- 3. Recursive Multi-Order Branching + Pipe-Model Forking (Levels 1 .. lodMaxDepth) ----
            // Breadth-first expansion guarantees parentBranch < childBranch index order for Phase 4 skeletons!
            size_t levelStart = 0;
            size_t levelEnd   = result.branches.size();
            const float pipeExp = std::clamp(desc.pipeModelExponent, 1.8f, 3.0f);

            for (int depth = 1; depth <= lodMaxDepth; ++depth) {
                const auto& spec = desc.levels[static_cast<size_t>(depth)];
                const size_t nextStart = result.branches.size();

                for (size_t parentIdx = levelStart; parentIdx < levelEnd; ++parentIdx) {
                    const BranchRecord parentCopy = result.branches[parentIdx]; // Copy since vector grows
                    const int parentSideCount = branchSides[parentIdx];
                    const float parentInscribedMul = std::cos(kPi / static_cast<float>(std::max(parentSideCount, 3)));

                    const int count = rng.rangeInt(spec.childCountMin, spec.childCountMax);
                    const int effectiveCount = (lod == LodLevel::LOD2) ? std::max(3, count / 2) : count;

                    float azimuth = rng.range(0.0f, kTwoPi);

                    // Helper to emit a single child branch with Phase 1 watertight collar + Phase 2 pipe model
                    auto emitChildBranch = [&](float attachT, const glm::vec3& childDir, float childLen,
                                               float rawChildBaseR, float tipRatio) {
                        glm::vec3 attachPos, parentTan;
                        float parentRad = 0.1f;
                        sampleBranchSpine(parentCopy, attachT, attachPos, parentTan, parentRad);

                        const float parentInscribedR = parentRad * parentInscribedMul;
                        // Clamp child base radius safely inside parent's polygonal cross-section
                        const float maxSafeBaseR = std::max(parentInscribedR * 0.88f, 0.012f);
                        const float childBaseR = std::clamp(rawChildBaseR, 0.012f, maxSafeBaseR);
                        const float childTipR  = std::max(childBaseR * tipRatio, 0.006f);

                        const int segs  = std::max(2, static_cast<int>(std::round(spec.spineSegments * segScale)));
                        const int sides = std::max(3, static_cast<int>(std::round(spec.radialSides * sideScale)));

                        // Phase 1.2: Start cleanly ON the parent centerline (never behind opposite wall!)
                        // so Ring 0 is guaranteed to be contained inside parentInscribedR while Ring 1
                        // emerges seamlessly through the parent surface.
                        const glm::vec3 safeOrigin = (desc.collarMode != CollarMode::None)
                            ? attachPos
                            : (attachPos - childDir * (parentRad * 0.12f));

                        BranchRecord child = buildBranchSpine(
                            safeOrigin,
                            childDir,
                            childLen,
                            childBaseR,
                            childTipR,
                            segs,
                            spec.gravitropism,
                            spec.phototropism,
                            spec.curlStrength,
                            static_cast<int32_t>(parentIdx),
                            attachT,
                            static_cast<uint8_t>(depth),
                            rng,
                            &guidance);

                        // Register mid/tip points for sibling self-avoidance (Phase 2.2)
                        if (desc.growthSolver == GrowthSolver::HybridSpaceColonization && child.spine.size() >= 2) {
                            guidance.siblingNodes.push_back(child.spine[child.spine.size() / 2].position);
                            guidance.siblingNodes.push_back(child.spine.back().position);
                        }

                        const int32_t childIdx = static_cast<int32_t>(result.branches.size());
                        result.branches.push_back(std::move(child));
                        branchSides.push_back(sides);

                        SplineTube::TubeSculptParams bp{};
                        bp.radialSides           = sides;
                        bp.capTip                = true;
                        bp.capBase               = desc.enforceWatertightCaps;
                        bp.adaptiveSubdiv        = desc.adaptiveRingSubdiv && (depth == 1) && (lod == LodLevel::LOD0);
                        bp.collarSwellAmp        = (desc.collarMode != CollarMode::None) ? 0.24f : 0.16f;
                        bp.hasParentCollar       = (desc.collarMode != CollarMode::None);
                        bp.parentAxis            = parentTan;
                        bp.parentCenter          = attachPos;
                        bp.parentInscribedRadius = parentInscribedR;
                        bp.collarElongation      = (desc.collarMode == CollarMode::ProjectedSkirtWelded) ? 0.34f : 0.20f;
                        bp.collarNormalBlend     = (desc.collarMode == CollarMode::ProjectedSkirtWelded) ? 0.65f : 0.45f;
                        bp.crossSectionOvality   = desc.crossSectionOvality * (depth == 1 ? 1.0f : 0.45f);
                        bp.helicalTwistRad       = desc.helicalTwistRad * 0.5f;
                        bp.barkNoiseAmp          = desc.barkNoiseAmp * (depth == 1 ? 0.65f : 0.35f);
                        bp.noiseSeed             = seed + static_cast<uint32_t>(childIdx) * 37u;
                        bp.baseColor             = glm::mix(desc.barkBaseColor, desc.barkTipColor, 0.25f * static_cast<float>(depth));
                        bp.tipColor              = desc.barkTipColor;
                        bp.branchIndex           = childIdx;
                        bp.hierarchyDepth        = static_cast<uint8_t>(depth);
                        bp.macroWindBase         = std::min(1.0f, 0.25f * static_cast<float>(depth));
                        bp.macroWindTip          = std::min(1.0f, 0.35f + 0.25f * static_cast<float>(depth));

                        SplineTube::sweepBranchTube(result.woodMesh, &result.woodSkinHints,
                                                    result.branches.back().spine, bp);
                    };

                    // Phase 2.1: Dichotomous / Sympodial Forking at upper parent crown (Da Vinci Pipe Model)
                    if (desc.forkProbability > 0.01f && depth <= 2 && rng.nextFloat() < desc.forkProbability) {
                        const float forkT = rng.range(desc.forkMinT, desc.forkMaxT);
                        glm::vec3 fPos, fTan;
                        float fRad = 0.1f;
                        sampleBranchSpine(parentCopy, forkT, fPos, fTan, fRad);

                        const glm::vec3 ref = (std::abs(fTan.y) < 0.90f) ? glm::vec3(0, 1, 0) : glm::vec3(1, 0, 0);
                        const glm::vec3 bU = glm::normalize(glm::cross(ref, fTan));
                        const glm::vec3 bV = glm::normalize(glm::cross(fTan, bU));
                        const float forkAz = rng.range(0.0f, kTwoPi);
                        const glm::vec3 forkPlane = std::cos(forkAz) * bU + std::sin(forkAz) * bV;
                        const float spreadRad = glm::radians(desc.forkSpreadDeg * rng.range(0.85f, 1.18f));

                        // Da Vinci Pipe Model: R_p^n = R_1^n + R_2^n
                        const float splitAlpha = rng.range(0.42f, 0.58f);
                        const float rFork1 = fRad * std::pow(splitAlpha, 1.0f / pipeExp);
                        const float rFork2 = fRad * std::pow(1.0f - splitAlpha, 1.0f / pipeExp);
                        const float forkLenBase = parentCopy.totalLength * rng.range(spec.lengthRatioMin, spec.lengthRatioMax) * 1.12f;

                        const glm::vec3 dir1 = glm::normalize(fTan * std::cos(spreadRad) + forkPlane * std::sin(spreadRad));
                        const glm::vec3 dir2 = glm::normalize(fTan * std::cos(spreadRad) - forkPlane * std::sin(spreadRad));
                        emitChildBranch(forkT, dir1, forkLenBase * rng.range(0.92f, 1.08f), rFork1, spec.tipRadiusRatio);
                        emitChildBranch(forkT, dir2, forkLenBase * rng.range(0.88f, 1.04f), rFork2, spec.tipRadiusRatio);
                    }

                    // Regular lateral / whorled child branches with Pipe-Model radius scaling
                    const float pipeBudgetScale = std::pow(1.0f / std::max(static_cast<float>(effectiveCount) * 0.45f, 1.0f), 1.0f / pipeExp);

                    for (int c = 0; c < effectiveCount; ++c) {
                        float attachT = 0.5f;
                        if (spec.useWhorls && spec.whorlCount > 0) {
                            const int whorlIdx = (c * spec.whorlCount) / std::max(effectiveCount, 1);
                            const float wf = static_cast<float>(whorlIdx) / static_cast<float>(std::max(spec.whorlCount - 1, 1));
                            attachT = glm::mix(spec.attachStartT, spec.attachEndT, wf) + rng.range(-0.025f, 0.025f);
                        } else {
                            const float cf = (effectiveCount > 1)
                                ? (static_cast<float>(c) / static_cast<float>(effectiveCount - 1))
                                : 0.5f;
                            attachT = glm::mix(spec.attachStartT, spec.attachEndT, cf) + rng.range(-0.04f, 0.04f);
                        }
                        attachT = std::clamp(attachT, 0.14f, 0.96f);

                        glm::vec3 attachPos, parentTan;
                        float parentRad = 0.1f;
                        sampleBranchSpine(parentCopy, attachT, attachPos, parentTan, parentRad);

                        const glm::vec3 ref = (std::abs(parentTan.y) < 0.90f) ? glm::vec3(0, 1, 0) : glm::vec3(1, 0, 0);
                        const glm::vec3 bU = glm::normalize(glm::cross(ref, parentTan));
                        const glm::vec3 bV = glm::normalize(glm::cross(parentTan, bU));

                        azimuth += kGoldenAngleRad + rng.range(-0.22f, 0.22f);
                        const float pitch = glm::radians(rng.range(spec.pitchDegMin, spec.pitchDegMax));
                        const glm::vec3 radialDir = std::cos(azimuth) * bU + std::sin(azimuth) * bV;
                        const glm::vec3 childDir = glm::normalize(parentTan * std::cos(pitch) + radialDir * std::sin(pitch));

                        const float envMul = (depth == 1) ? evaluateCrownEnvelope(desc.envelope, attachT) : 1.0f;
                        const float childLen = parentCopy.totalLength * rng.range(spec.lengthRatioMin, spec.lengthRatioMax) * envMul;
                        const float pipeRadius = parentRad * std::min(spec.radiusRatio, std::max(spec.radiusRatio * 0.85f, pipeBudgetScale));

                        emitChildBranch(attachT, childDir, childLen, pipeRadius, spec.tipRadiusRatio);
                    }
                }

                levelStart = nextStart;
                levelEnd   = result.branches.size();
                if (levelStart == levelEnd) break;
            }

            // ---- 4. Compute Crown Center & Radius for Foliage AO & Normal Blending ----
            glm::vec3 crownCenter(0.0f, desc.trunkHeight * 0.68f, 0.0f);
            float crownRadius = std::max(desc.trunkHeight * 0.38f, 1.5f);
            {
                glm::vec3 sum(0.0f);
                int cnt = 0;
                for (const auto& br : result.branches) {
                    if (br.depth >= 1 && !br.spine.empty()) {
                        sum += br.spine.back().position;
                        ++cnt;
                    }
                }
                if (cnt > 0) {
                    crownCenter = sum / static_cast<float>(cnt);
                    float maxD = 1.0f;
                    for (const auto& br : result.branches) {
                        if (br.depth >= 1 && !br.spine.empty()) {
                            maxD = std::max(maxD, glm::length(br.spine.back().position - crownCenter));
                        }
                    }
                    crownRadius = std::max(maxD * 1.15f, 1.2f);
                }
            }

            // ---- 5. Mount Layered Alpha-Tested Foliage Cards onto Outer Limbs & Twigs ----
            if (desc.emitFoliage) {
                const int effectiveMinFoliageDepth = std::min(desc.foliageMinDepth, lodMaxDepth);
                for (size_t bIdx = 0; bIdx < result.branches.size(); ++bIdx) {
                    const auto& br = result.branches[bIdx];
                    if (static_cast<int>(br.depth) < effectiveMinFoliageDepth) continue;

                    const int clustersOnBranch = std::max(1, static_cast<int>(std::round(desc.cardsPerBranch * cardCountMul)));
                    const int cardsPerCluster  = (lod == LodLevel::LOD0) ? 3 : 2;

                    for (int k = 0; k < clustersOnBranch; ++k) {
                        const float t = (clustersOnBranch == 1)
                            ? 0.92f
                            : glm::mix(0.38f, 1.0f, static_cast<float>(k) / static_cast<float>(clustersOnBranch - 1));
                        glm::vec3 pos, tan;
                        float rad = 0.02f;
                        sampleBranchSpine(br, t, pos, tan, rad);

                        FoliageCards::CardParams cp{};
                        cp.width = desc.cardWidth * cardSizeMul;
                        cp.length = desc.cardLength * cardSizeMul;
                        cp.archBend = desc.cardArch;
                        cp.vFoldDepth = desc.cardVFold;
                        cp.subdivU = cardSubdivU;
                        cp.subdivV = cardSubdivV;
                        cp.emitBackface = desc.emitFoliageBackface;
                        cp.normalBlendToCrown = desc.normalBlendToCrown;
                        cp.crownCenter = crownCenter;
                        cp.crownRadius = crownRadius;
                        cp.innerAoColor = desc.foliageInnerAo;
                        cp.outerSunColor = desc.foliageOuterSun;
                        cp.branchIndex = static_cast<int32_t>(bIdx);
                        cp.attachArcT = t;
                        cp.hierarchyDepth = br.depth;
                        cp.macroWind = std::min(1.0f, 0.45f + 0.22f * static_cast<float>(br.depth));
                        cp.atlasTiles = desc.foliageAtlasTiles;

                        FoliageCards::appendFoliageCluster(
                            result.foliageMesh, &result.foliageSkinHints,
                            pos, tan, cardsPerCluster, cp, rng);
                    }
                }

                // Crown apex cap cluster on trunk tip(s) so conifers/birches have a lush silhouette peak
                for (int st = 0; st < stemCount && st < static_cast<int>(result.branches.size()); ++st) {
                    if (result.branches[st].spine.empty()) continue;
                    const auto& tip = result.branches[st].spine.back();
                    FoliageCards::CardParams cp{};
                    cp.width = desc.cardWidth * cardSizeMul * 0.85f;
                    cp.length = desc.cardLength * cardSizeMul * 0.90f;
                    cp.archBend = desc.cardArch * 0.7f;
                    cp.vFoldDepth = desc.cardVFold;
                    cp.subdivU = cardSubdivU;
                    cp.subdivV = cardSubdivV;
                    cp.emitBackface = desc.emitFoliageBackface;
                    cp.normalBlendToCrown = desc.normalBlendToCrown;
                    cp.crownCenter = crownCenter;
                    cp.crownRadius = crownRadius;
                    cp.innerAoColor = desc.foliageInnerAo;
                    cp.outerSunColor = desc.foliageOuterSun;
                    cp.branchIndex = st;
                    cp.attachArcT = 1.0f;
                    cp.hierarchyDepth = 1;
                    cp.macroWind = 0.85f;
                    cp.atlasTiles = desc.foliageAtlasTiles;
                    FoliageCards::appendFoliageCluster(
                        result.foliageMesh, &result.foliageSkinHints,
                        tip.position, tip.tangent, (lod == LodLevel::LOD2) ? 2 : 3, cp, rng);
                }

                // Phase 2.3: Optional Hanging Moss / Lichen Drapery under primary boughs
                if (desc.hangingMossCount > 0 && lod == LodLevel::LOD0) {
                    int placed = 0;
                    for (size_t bIdx = 1; bIdx < result.branches.size() && placed < desc.hangingMossCount; ++bIdx) {
                        const auto& br = result.branches[bIdx];
                        if (br.depth != 1 || br.spine.size() < 2) continue;
                        const float t = rng.range(0.35f, 0.82f);
                        glm::vec3 pos, tan;
                        float rad = 0.05f;
                        sampleBranchSpine(br, t, pos, tan, rad);

                        FoliageCards::CardParams mp{};
                        mp.emitBackface = desc.emitFoliageBackface;
                        mp.crownCenter  = crownCenter;
                        mp.crownRadius  = crownRadius;
                        mp.innerAoColor = desc.foliageInnerAo * glm::vec3(0.85f, 0.92f, 0.78f);
                        mp.outerSunColor = desc.foliageOuterSun * glm::vec3(0.88f, 0.94f, 0.80f);
                        mp.branchIndex  = static_cast<int32_t>(bIdx);
                        mp.attachArcT   = t;
                        mp.hierarchyDepth = br.depth;
                        mp.macroWind    = 0.78f;
                        mp.atlasTiles   = desc.foliageAtlasTiles;
                        FoliageCards::appendHangingDrapeCard(
                            result.foliageMesh, &result.foliageSkinHints,
                            pos - glm::vec3(0.0f, rad * 0.7f, 0.0f),
                            rng.range(0.28f, 0.45f), rng.range(0.75f, 1.35f), mp, rng);
                        ++placed;
                    }
                }
            }

            result.computeBounds();
            return result;
        }

    } // namespace TreeGrammar
} // namespace Flora
} // namespace Lu
