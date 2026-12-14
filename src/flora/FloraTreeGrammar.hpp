#pragma once

#include "FloraTypes.hpp"
#include "FloraSplineTube.hpp"
#include "FloraFoliageCards.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace Lu {
namespace Flora {

    enum class CrownEnvelope : uint8_t {
        Conical = 0,     // Pine / Spruce: wide base boughs tapering to pointed spire
        BroadDome,       // Oak: full rounded spreading dome
        SlenderVase,     // Birch: narrow graceful upper crown
        WeepingCascade   // Elder Willow: wide arching crown with drooping boughs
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
        float curlStrength{0.12f};   // Organic 3D gnarl/twist along spine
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

        // Builds an organic curved branch spine starting at `origin` along `startDir`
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
                                             Math::Rng& rng) {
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

            // Per-branch curl axis
            const glm::vec3 curlAxis = glm::normalize(glm::vec3(
                rng.range(-1.0f, 1.0f), rng.range(-0.4f, 0.4f), rng.range(-1.0f, 1.0f)));
            const float curlPhase = rng.range(0.0f, kTwoPi);

            for (int i = 0; i <= segs; ++i) {
                const float t = static_cast<float>(i) / static_cast<float>(segs);
                const float radius = glm::mix(baseRadius, tipRadius, std::pow(t, 0.85f));
                rec.spine.push_back(BranchSpineNode{pos, dir, radius, accumLen, t});

                if (i < segs) {
                    // Gravitropism (+ bends upward, - droops down)
                    glm::vec3 steer = glm::vec3(0.0f, gravitropism * (0.4f + 0.8f * t), 0.0f);

                    // Phototropism (gentle outward push away from trunk center)
                    const glm::vec3 horiz(pos.x, 0.0f, pos.z);
                    const float hLen = glm::length(horiz);
                    if (hLen > 0.05f && std::abs(phototropism) > 1e-4f) {
                        steer += (horiz / hLen) * (phototropism * 0.5f);
                    }

                    // Organic sinusoidal gnarl/curl
                    if (curlStrength > 1e-4f) {
                        const float wave = std::sin(t * kPi * 2.2f + curlPhase);
                        steer += glm::cross(dir, curlAxis) * (curlStrength * wave);
                    }

                    dir = glm::normalize(dir + steer * (1.2f / static_cast<float>(segs)));
                    pos += dir * stepLen;
                    accumLen += stepLen;
                }
            }

            // Recompute smooth central-difference tangents along the spine
            for (size_t i = 0; i < rec.spine.size(); ++i) {
                if (i == 0) {
                    rec.spine[i].tangent = glm::normalize(rec.spine[1].position - rec.spine[0].position);
                } else if (i + 1 == rec.spine.size()) {
                    rec.spine[i].tangent = glm::normalize(rec.spine[i].position - rec.spine[i - 1].position);
                } else {
                    rec.spine[i].tangent = glm::normalize(rec.spine[i + 1].position - rec.spine[i - 1].position);
                }
            }
            rec.totalLength = accumLen;
            return rec;
        }

        // Generates a complete multi-order branching tree with exposed roots, wood mesh, foliage cards,
        // and full branch/skinning metadata for Phase 4.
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

            // ---- 1. Trunk (Level 0) ----
            const float leanYaw = rng.range(0.0f, kTwoPi);
            const glm::vec3 trunkStartDir = glm::normalize(glm::vec3(
                std::cos(leanYaw) * desc.trunkLean, 1.0f, std::sin(leanYaw) * desc.trunkLean));
            const int trunkSegs = std::max(4, static_cast<int>(std::round(desc.trunkSegments * segScale)));
            const int trunkSides = std::max(4, static_cast<int>(std::round(desc.trunkRadialSides * sideScale)));

            BranchRecord trunk = buildBranchSpine(
                glm::vec3(0.0f, -0.15f, 0.0f), // Slight ground sink so slopes never expose bottom gap
                trunkStartDir,
                desc.trunkHeight + 0.15f,
                desc.trunkBaseRadius,
                desc.trunkTipRadius,
                trunkSegs,
                0.22f,
                0.0f,
                desc.trunkCurveAmp,
                -1, 0.0f, 0, rng);

            result.branches.push_back(std::move(trunk));

            {
                SplineTube::TubeSculptParams tp{};
                tp.radialSides = trunkSides;
                tp.capTip = true;
                tp.capBase = false;
                tp.uvVScale = 0.0f; // Auto-scaled by circumference
                tp.rootFlareAmp = desc.rootFlareAmp;
                tp.rootButtressCount = desc.rootButtressCount;
                tp.rootButtressAmp = desc.rootButtressAmp;
                tp.barkNoiseAmp = desc.barkNoiseAmp;
                tp.barkNoiseFreq = 2.6f;
                tp.noiseSeed = seed + 19u;
                tp.baseColor = desc.barkBaseColor;
                tp.tipColor  = desc.barkTipColor;
                tp.branchIndex = 0;
                tp.hierarchyDepth = 0;
                tp.macroWindBase = 0.0f;
                tp.macroWindTip  = 0.35f;
                SplineTube::sweepBranchTube(result.woodMesh, &result.woodSkinHints, result.branches[0].spine, tp);
            }

            // ---- 2. Exposed Spreading Surface Roots (LOD0 & LOD1 on ancient oaks/willows) ----
            if (desc.exposedRootCount > 0 && lod != LodLevel::LOD2) {
                const int rCount = (lod == LodLevel::LOD0) ? desc.exposedRootCount : std::max(2, desc.exposedRootCount / 2);
                for (int r = 0; r < rCount; ++r) {
                    const float yaw = (static_cast<float>(r) / static_cast<float>(rCount)) * kTwoPi + rng.range(-0.3f, 0.3f);
                    const glm::vec3 rOrigin(std::cos(yaw) * desc.trunkBaseRadius * 0.55f,
                                            0.28f + rng.range(0.0f, 0.18f),
                                            std::sin(yaw) * desc.trunkBaseRadius * 0.55f);
                    const glm::vec3 rDir = glm::normalize(glm::vec3(std::cos(yaw), -0.32f, std::sin(yaw)));
                    const float rLen = desc.trunkBaseRadius * rng.range(2.6f, 4.2f);
                    BranchRecord rootBr = buildBranchSpine(
                        rOrigin, rDir, rLen,
                        desc.trunkBaseRadius * 0.42f, desc.trunkBaseRadius * 0.08f,
                        4, -0.45f, 0.25f, 0.14f, 0, 0.05f, 0, rng);

                    SplineTube::TubeSculptParams rp{};
                    rp.radialSides = (lod == LodLevel::LOD0) ? 6 : 4;
                    rp.capTip = true;
                    rp.collarSwellAmp = 0.25f;
                    rp.barkNoiseAmp = desc.barkNoiseAmp * 0.8f;
                    rp.noiseSeed = seed + 71u + static_cast<uint32_t>(r) * 13u;
                    rp.baseColor = desc.barkBaseColor * glm::vec4(0.85f, 0.85f, 0.85f, 1.0f);
                    rp.tipColor  = desc.barkBaseColor * glm::vec4(0.75f, 0.78f, 0.72f, 1.0f);
                    rp.branchIndex = 0; // Anchored to root bone
                    rp.hierarchyDepth = 0;
                    rp.macroWindBase = 0.0f;
                    rp.macroWindTip  = 0.0f;
                    SplineTube::sweepBranchTube(result.woodMesh, &result.woodSkinHints, rootBr.spine, rp);
                }
            }

            // ---- 3. Recursive Multi-Order Branching (Levels 1 .. lodMaxDepth) ----
            // Breadth-first expansion guarantees parentBranch < childBranch index order for Phase 4 skeletons!
            size_t levelStart = 0;
            size_t levelEnd   = 1;

            for (int depth = 1; depth <= lodMaxDepth; ++depth) {
                const auto& spec = desc.levels[static_cast<size_t>(depth)];
                const size_t nextStart = result.branches.size();

                for (size_t parentIdx = levelStart; parentIdx < levelEnd; ++parentIdx) {
                    const BranchRecord parentCopy = result.branches[parentIdx]; // Copy since vector grows
                    const int count = rng.rangeInt(spec.childCountMin, spec.childCountMax);
                    const int effectiveCount = (lod == LodLevel::LOD2) ? std::max(3, count / 2) : count;

                    float azimuth = rng.range(0.0f, kTwoPi);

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
                        attachT = std::clamp(attachT, 0.12f, 0.98f);

                        glm::vec3 attachPos, parentTan;
                        float parentRad = 0.1f;
                        sampleBranchSpine(parentCopy, attachT, attachPos, parentTan, parentRad);

                        // Build orthonormal basis around parent tangent
                        const glm::vec3 ref = (std::abs(parentTan.y) < 0.90f) ? glm::vec3(0, 1, 0) : glm::vec3(1, 0, 0);
                        const glm::vec3 bU = glm::normalize(glm::cross(ref, parentTan));
                        const glm::vec3 bV = glm::normalize(glm::cross(parentTan, bU));

                        azimuth += kGoldenAngleRad + rng.range(-0.22f, 0.22f);
                        const float pitch = glm::radians(rng.range(spec.pitchDegMin, spec.pitchDegMax));
                        const glm::vec3 radialDir = std::cos(azimuth) * bU + std::sin(azimuth) * bV;
                        const glm::vec3 childDir = glm::normalize(parentTan * std::cos(pitch) + radialDir * std::sin(pitch));

                        const float envMul = (depth == 1) ? evaluateCrownEnvelope(desc.envelope, attachT) : 1.0f;
                        const float childLen = parentCopy.totalLength * rng.range(spec.lengthRatioMin, spec.lengthRatioMax) * envMul;
                        const float childBaseR = std::max(parentRad * spec.radiusRatio, 0.012f);
                        const float childTipR  = std::max(childBaseR * spec.tipRadiusRatio, 0.006f);

                        const int segs  = std::max(2, static_cast<int>(std::round(spec.spineSegments * segScale)));
                        const int sides = std::max(3, static_cast<int>(std::round(spec.radialSides * sideScale)));

                        BranchRecord child = buildBranchSpine(
                            attachPos - childDir * (parentRad * 0.20f), // Tuck slightly into parent for seamless collar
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
                            rng);

                        const int32_t childIdx = static_cast<int32_t>(result.branches.size());
                        result.branches.push_back(std::move(child));

                        SplineTube::TubeSculptParams bp{};
                        bp.radialSides = sides;
                        bp.capTip = true;
                        bp.collarSwellAmp = 0.28f;
                        bp.barkNoiseAmp = desc.barkNoiseAmp * (depth == 1 ? 0.65f : 0.35f);
                        bp.noiseSeed = seed + static_cast<uint32_t>(childIdx) * 37u;
                        bp.baseColor = glm::mix(desc.barkBaseColor, desc.barkTipColor, 0.25f * static_cast<float>(depth));
                        bp.tipColor  = desc.barkTipColor;
                        bp.branchIndex = childIdx;
                        bp.hierarchyDepth = static_cast<uint8_t>(depth);
                        bp.macroWindBase = std::min(1.0f, 0.25f * static_cast<float>(depth));
                        bp.macroWindTip  = std::min(1.0f, 0.35f + 0.25f * static_cast<float>(depth));

                        SplineTube::sweepBranchTube(result.woodMesh, &result.woodSkinHints,
                                                    result.branches.back().spine, bp);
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

                    FoliageCards::appendFoliageCluster(
                        result.foliageMesh, &result.foliageSkinHints,
                        pos, tan, cardsPerCluster, cp, rng);
                }
            }

            // Crown apex cap cluster on trunk tip so conifers/birches have a lush silhouette peak
            if (!result.branches.empty() && !result.branches[0].spine.empty()) {
                const auto& tip = result.branches[0].spine.back();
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
                cp.branchIndex = 0;
                cp.attachArcT = 1.0f;
                cp.hierarchyDepth = 1;
                cp.macroWind = 0.85f;
                FoliageCards::appendFoliageCluster(
                    result.foliageMesh, &result.foliageSkinHints,
                    tip.position, tip.tangent, (lod == LodLevel::LOD2) ? 2 : 3, cp, rng);
            }

            result.computeBounds();
            return result;
        }

    } // namespace TreeGrammar
} // namespace Flora
} // namespace Lu
