#pragma once

#include "FloraTypes.hpp"
#include "FloraSplineTube.hpp"
#include "FloraFoliageCards.hpp"
#include "FloraTreeGrammar.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <vector>

namespace Lu {
namespace Flora {

    // =========================================================================
    // Phase 4.1: Woody Shrubs, Hedges, Brambles & Berry Bushes
    // =========================================================================
    enum class ShrubGrowthMode : uint8_t {
        DomeBush = 0,      // Multi-stem rounded berry/flowering bush
        ArchingBramble,    // Long thorny arching canes (blackberry / wild rose)
        GroundJuniper,     // Low wide-spreading prostrate evergreen shrub
        HedgeRow           // Dense clipped/semi-formal hedgerow bush
    };

    struct ShrubDesc {
        ShrubGrowthMode mode{ShrubGrowthMode::DomeBush};
        int stemCount{8};
        int subBranchesPerStem{2};
        float heightMin{0.85f};
        float heightMax{1.35f};
        float spreadRadius{0.85f};
        float stemBaseRadius{0.036f};
        float stemTipRadius{0.010f};
        float archStrength{0.25f};
        float canopyDensity{1.0f};
        float cardWidth{0.68f};
        float cardLength{0.76f};
        bool hasThorns{false};
        bool hasFruitsOrBlossoms{true};
        int fruitClustersPerStem{2};
        float fruitRadius{0.024f};
        glm::vec3 barkBaseColor{0.34f, 0.26f, 0.18f};
        glm::vec3 barkTipColor{0.48f, 0.40f, 0.26f};
        glm::vec3 foliageInnerColor{0.36f, 0.46f, 0.34f};
        glm::vec3 foliageOuterColor{0.96f, 1.04f, 0.90f};
        glm::vec3 fruitColor{0.78f, 0.14f, 0.22f};
        float windStiffness{0.70f};
    };

    // =========================================================================
    // Phase 4.2: Phyllotactic Rosettes, Ferns & Tropical Broadleaf Plants
    // =========================================================================
    enum class FrondCrossSection : uint8_t {
        RibbedFern = 0,    // V-ribbed arched pinnate fern rachis + central fiddleheads
        LobedMonstera,     // Deeply split tropical broadleaf with fenestrated lobes
        CuppedHosta,       // Broad cupped heart-shaped shade leaf
        RigidAgaveSword,   // Thick rigid succulent sword with terminal spine
        BroadTropical      // Massive ribbed banana / elephant ear paddle leaf
    };

    struct RosetteDesc {
        FrondCrossSection crossSection{FrondCrossSection::RibbedFern};
        int tierCount{2};
        int frondsPerTier{7};
        float frondLengthMin{0.72f};
        float frondLengthMax{1.22f};
        float frondWidthMin{0.24f};
        float frondWidthMax{0.38f};
        float archMin{0.22f};
        float archMax{0.46f};
        float pitchDegMin{24.0f};
        float pitchDegMax{58.0f};
        float vFoldDepth{0.065f};
        float thickness{0.0f};         // > 0 builds watertight 3D fleshy blade (Agave)
        bool hasCentralFiddleheads{false};
        int fiddleheadCount{3};
        bool hasTerminalSpines{false};
        int subdivU{2};
        int subdivV{5};
        glm::vec3 innerColor{0.34f, 0.48f, 0.24f};
        glm::vec3 outerColor{0.86f, 1.02f, 0.72f};
        glm::vec3 spineColor{0.42f, 0.24f, 0.14f};
        float windStiffness{0.75f};
    };

    // =========================================================================
    // Phase 4.3: Surface-Conforming Climbing Vines, Ivy & Hanging Lianas
    // =========================================================================
    struct VineDesc {
        int strandCount{8};
        float maxLength{5.5f};
        float stepLength{0.28f};
        float stemBaseRadius{0.028f};
        float stemTipRadius{0.008f};
        float surfaceOffset{0.032f};
        glm::vec3 startOrigin{0.0f, 0.0f, 0.0f};
        float startSpreadRadius{1.8f};
        glm::vec3 climbDir{0.0f, 1.0f, 0.0f};
        float wanderAmp{0.42f};
        float branchChance{0.22f};
        float leafSize{0.28f};
        int leavesPerStep{2};
        glm::vec3 stemColor{0.30f, 0.28f, 0.20f};
        glm::vec3 leafInnerColor{0.24f, 0.42f, 0.18f};
        glm::vec3 leafOuterColor{0.46f, 0.68f, 0.26f};
        std::function<SurfaceSample(const glm::vec3&)> surfaceQuery{};
    };

    struct HangingVineDesc {
        int strandCount{10};
        float lengthMin{1.8f};
        float lengthMax{4.4f};
        float spanWidth{3.2f};
        float sagAmp{0.16f};
        float stemRadius{0.015f};
        float leafSize{0.24f};
        int leavesPerMeter{5};
        glm::vec3 stemColor{0.28f, 0.34f, 0.18f};
        glm::vec3 leafInnerColor{0.26f, 0.44f, 0.20f};
        glm::vec3 leafOuterColor{0.52f, 0.74f, 0.30f};
    };

    // =========================================================================
    // Phase 4.4: Botanical Inflorescence Engine (Wildflowers)
    // =========================================================================
    enum class InflorescenceType : uint8_t {
        SolitaryCup = 0,   // Poppies, anemones, buttercups
        VerticalSpike,     // Lupine, lavender, foxglove raceme spire
        FlatUmbel,         // Yarrow, Queen Anne's lace flat-topped clusters
        CompositeHead      // Daisies, dandelions, sunflowers (ray petals + disc)
    };

    struct FlowerDesc {
        InflorescenceType type{InflorescenceType::SolitaryCup};
        int stemCount{7};
        float heightMin{0.35f};
        float heightMax{0.62f};
        float spreadRadius{0.18f};
        float stemRadius{0.013f};
        int floretsPerStem{14};
        int petalsPerFlower{6};
        float petalLength{0.075f};
        float petalWidth{0.042f};
        float cupAngle{0.42f};
        int basalLeafCount{5};
        float basalLeafLength{0.18f};
        float basalLeafWidth{0.055f};
        glm::vec3 stemColor{0.20f, 0.42f, 0.12f};
        glm::vec3 leafColor{0.22f, 0.46f, 0.14f};
        glm::vec3 petalColor{0.92f, 0.20f, 0.14f};
        glm::vec3 petalTipColor{1.00f, 0.36f, 0.22f};
        glm::vec3 centerColor{0.16f, 0.12f, 0.10f};
    };

    // =========================================================================
    // Presets
    // =========================================================================
    namespace PlantPresets {

        inline ShrubDesc woodyBerryBush() {
            ShrubDesc d{};
            d.mode = ShrubGrowthMode::DomeBush;
            d.stemCount = 8;
            d.subBranchesPerStem = 2;
            d.heightMin = 0.90f;
            d.heightMax = 1.40f;
            d.spreadRadius = 0.88f;
            d.hasThorns = false;
            d.hasFruitsOrBlossoms = true;
            d.fruitClustersPerStem = 3;
            d.fruitColor = glm::vec3(0.82f, 0.14f, 0.20f);
            return d;
        }

        inline ShrubDesc blackberryBramble() {
            ShrubDesc d{};
            d.mode = ShrubGrowthMode::ArchingBramble;
            d.stemCount = 9;
            d.subBranchesPerStem = 2;
            d.heightMin = 1.15f;
            d.heightMax = 1.75f;
            d.spreadRadius = 1.35f;
            d.stemBaseRadius = 0.026f;
            d.stemTipRadius = 0.008f;
            d.archStrength = 0.72f;
            d.hasThorns = true;
            d.hasFruitsOrBlossoms = true;
            d.fruitClustersPerStem = 3;
            d.fruitRadius = 0.022f;
            d.barkBaseColor = glm::vec3(0.32f, 0.22f, 0.20f);
            d.barkTipColor  = glm::vec3(0.42f, 0.36f, 0.20f);
            d.foliageInnerColor = glm::vec3(0.28f, 0.42f, 0.24f);
            d.foliageOuterColor = glm::vec3(0.76f, 0.92f, 0.62f);
            d.fruitColor = glm::vec3(0.14f, 0.08f, 0.22f); // Dark blackberries
            return d;
        }

        inline ShrubDesc groundJuniper() {
            ShrubDesc d{};
            d.mode = ShrubGrowthMode::GroundJuniper;
            d.stemCount = 10;
            d.subBranchesPerStem = 2;
            d.heightMin = 0.38f;
            d.heightMax = 0.68f;
            d.spreadRadius = 1.45f;
            d.stemBaseRadius = 0.032f;
            d.stemTipRadius = 0.010f;
            d.archStrength = 0.15f;
            d.cardWidth = 0.62f;
            d.cardLength = 0.72f;
            d.hasThorns = false;
            d.hasFruitsOrBlossoms = true;
            d.fruitClustersPerStem = 2;
            d.fruitRadius = 0.018f;
            d.foliageInnerColor = glm::vec3(0.24f, 0.38f, 0.32f);
            d.foliageOuterColor = glm::vec3(0.62f, 0.80f, 0.68f);
            d.fruitColor = glm::vec3(0.36f, 0.52f, 0.76f); // Blue juniper berries
            return d;
        }

        inline ShrubDesc boxwoodHedge() {
            ShrubDesc d{};
            d.mode = ShrubGrowthMode::HedgeRow;
            d.stemCount = 9;
            d.subBranchesPerStem = 3;
            d.heightMin = 1.05f;
            d.heightMax = 1.25f;
            d.spreadRadius = 0.72f;
            d.cardWidth = 0.58f;
            d.cardLength = 0.62f;
            d.hasThorns = false;
            d.hasFruitsOrBlossoms = false;
            d.foliageInnerColor = glm::vec3(0.24f, 0.42f, 0.20f);
            d.foliageOuterColor = glm::vec3(0.68f, 0.88f, 0.48f);
            d.windStiffness = 0.35f;
            return d;
        }

        inline RosetteDesc swordFern() {
            RosetteDesc d{};
            d.crossSection = FrondCrossSection::RibbedFern;
            d.tierCount = 2;
            d.frondsPerTier = 7;
            d.frondLengthMin = 0.75f;
            d.frondLengthMax = 1.28f;
            d.frondWidthMin = 0.22f;
            d.frondWidthMax = 0.32f;
            d.archMin = 0.26f;
            d.archMax = 0.48f;
            d.pitchDegMin = 24.0f;
            d.pitchDegMax = 56.0f;
            d.vFoldDepth = 0.055f;
            d.hasCentralFiddleheads = true;
            d.fiddleheadCount = 3;
            d.subdivU = 2;
            d.subdivV = 6;
            d.innerColor = glm::vec3(0.24f, 0.44f, 0.16f);
            d.outerColor = glm::vec3(0.66f, 0.90f, 0.44f);
            return d;
        }

        inline RosetteDesc brackenFern() {
            RosetteDesc d = swordFern();
            d.tierCount = 2;
            d.frondsPerTier = 5;
            d.frondLengthMin = 0.95f;
            d.frondLengthMax = 1.45f;
            d.frondWidthMin = 0.38f;
            d.frondWidthMax = 0.56f;
            d.archMin = 0.38f;
            d.archMax = 0.62f;
            d.hasCentralFiddleheads = false;
            d.innerColor = glm::vec3(0.32f, 0.46f, 0.18f);
            d.outerColor = glm::vec3(0.76f, 0.86f, 0.38f);
            return d;
        }

        inline RosetteDesc forestHosta() {
            RosetteDesc d{};
            d.crossSection = FrondCrossSection::CuppedHosta;
            d.tierCount = 2;
            d.frondsPerTier = 6;
            d.frondLengthMin = 0.46f;
            d.frondLengthMax = 0.74f;
            d.frondWidthMin = 0.28f;
            d.frondWidthMax = 0.44f;
            d.archMin = 0.20f;
            d.archMax = 0.36f;
            d.pitchDegMin = 28.0f;
            d.pitchDegMax = 58.0f;
            d.vFoldDepth = 0.085f;
            d.subdivU = 4;
            d.subdivV = 5;
            d.innerColor = glm::vec3(0.18f, 0.42f, 0.24f);
            d.outerColor = glm::vec3(0.62f, 0.88f, 0.56f);
            return d;
        }

        inline RosetteDesc tropicalElephantEar() {
            RosetteDesc d{};
            d.crossSection = FrondCrossSection::BroadTropical;
            d.tierCount = 2;
            d.frondsPerTier = 4;
            d.frondLengthMin = 1.15f;
            d.frondLengthMax = 1.85f;
            d.frondWidthMin = 0.64f;
            d.frondWidthMax = 0.98f;
            d.archMin = 0.28f;
            d.archMax = 0.52f;
            d.pitchDegMin = 36.0f;
            d.pitchDegMax = 68.0f;
            d.vFoldDepth = 0.11f;
            d.subdivU = 4;
            d.subdivV = 6;
            d.innerColor = glm::vec3(0.16f, 0.40f, 0.14f);
            d.outerColor = glm::vec3(0.48f, 0.82f, 0.30f);
            return d;
        }

        inline RosetteDesc desertAgave() {
            RosetteDesc d{};
            d.crossSection = FrondCrossSection::RigidAgaveSword;
            d.tierCount = 3;
            d.frondsPerTier = 7;
            d.frondLengthMin = 0.55f;
            d.frondLengthMax = 1.05f;
            d.frondWidthMin = 0.13f;
            d.frondWidthMax = 0.20f;
            d.archMin = 0.06f;
            d.archMax = 0.16f;
            d.pitchDegMin = 18.0f;
            d.pitchDegMax = 72.0f;
            d.vFoldDepth = 0.032f;
            d.thickness = 0.038f;
            d.hasTerminalSpines = true;
            d.subdivU = 2;
            d.subdivV = 5;
            d.innerColor = glm::vec3(0.32f, 0.48f, 0.44f);
            d.outerColor = glm::vec3(0.56f, 0.74f, 0.68f);
            d.spineColor = glm::vec3(0.30f, 0.16f, 0.10f);
            d.windStiffness = 0.12f;
            return d;
        }

    } // namespace PlantPresets

    namespace FlowerPresets {

        inline FlowerDesc wildPoppyCup() {
            FlowerDesc d{};
            d.type = InflorescenceType::SolitaryCup;
            d.stemCount = 7;
            d.heightMin = 0.36f;
            d.heightMax = 0.60f;
            d.spreadRadius = 0.20f;
            d.petalsPerFlower = 6;
            d.petalLength = 0.095f;
            d.petalWidth = 0.072f;
            d.cupAngle = 0.52f;
            d.petalColor = glm::vec3(0.88f, 0.14f, 0.10f);
            d.petalTipColor = glm::vec3(0.98f, 0.30f, 0.16f);
            d.centerColor = glm::vec3(0.14f, 0.10f, 0.10f);
            return d;
        }

        inline FlowerDesc wildLupineSpike() {
            FlowerDesc d{};
            d.type = InflorescenceType::VerticalSpike;
            d.stemCount = 6;
            d.heightMin = 0.58f;
            d.heightMax = 0.94f;
            d.spreadRadius = 0.22f;
            d.stemRadius = 0.016f;
            d.floretsPerStem = 18;
            d.petalLength = 0.062f;
            d.petalWidth = 0.034f;
            d.petalColor = glm::vec3(0.42f, 0.22f, 0.82f);
            d.petalTipColor = glm::vec3(0.76f, 0.58f, 0.98f);
            d.centerColor = glm::vec3(0.92f, 0.88f, 0.98f);
            return d;
        }

        inline FlowerDesc wildLavenderSpike() {
            FlowerDesc d = wildLupineSpike();
            d.stemCount = 9;
            d.heightMin = 0.42f;
            d.heightMax = 0.68f;
            d.stemRadius = 0.010f;
            d.floretsPerStem = 14;
            d.petalLength = 0.042f;
            d.petalWidth = 0.022f;
            d.stemColor = glm::vec3(0.32f, 0.46f, 0.34f);
            d.leafColor = glm::vec3(0.36f, 0.50f, 0.40f);
            d.petalColor = glm::vec3(0.46f, 0.34f, 0.82f);
            d.petalTipColor = glm::vec3(0.68f, 0.56f, 0.96f);
            return d;
        }

        inline FlowerDesc goldenYarrowUmbel() {
            FlowerDesc d{};
            d.type = InflorescenceType::FlatUmbel;
            d.stemCount = 6;
            d.heightMin = 0.46f;
            d.heightMax = 0.72f;
            d.spreadRadius = 0.22f;
            d.floretsPerStem = 12;
            d.petalLength = 0.036f;
            d.petalWidth = 0.028f;
            d.petalColor = glm::vec3(0.96f, 0.78f, 0.14f);
            d.petalTipColor = glm::vec3(1.00f, 0.90f, 0.34f);
            d.centerColor = glm::vec3(0.72f, 0.48f, 0.08f);
            return d;
        }

        inline FlowerDesc meadowDaisyComposite() {
            FlowerDesc d{};
            d.type = InflorescenceType::CompositeHead;
            d.stemCount = 8;
            d.heightMin = 0.32f;
            d.heightMax = 0.54f;
            d.spreadRadius = 0.22f;
            d.petalsPerFlower = 12;
            d.petalLength = 0.072f;
            d.petalWidth = 0.024f;
            d.cupAngle = 0.18f;
            d.petalColor = glm::vec3(0.96f, 0.96f, 0.92f);
            d.petalTipColor = glm::vec3(1.00f, 1.00f, 0.98f);
            d.centerColor = glm::vec3(0.94f, 0.72f, 0.10f);
            return d;
        }

    } // namespace FlowerPresets

    // =========================================================================
    // Phase 4 Builders (Lu::Flora::Plants)
    // =========================================================================
    namespace Plants {

        namespace Detail {

            inline void buildOrthonormalBasis(const glm::vec3& dir, glm::vec3& right, glm::vec3& up) {
                const glm::vec3 d = glm::normalize(dir);
                const glm::vec3 ref = (std::abs(d.y) < 0.92f) ? glm::vec3(0.0f, 1.0f, 0.0f) : glm::vec3(1.0f, 0.0f, 0.0f);
                right = glm::normalize(glm::cross(ref, d));
                up = glm::normalize(glm::cross(d, right));
            }

            // Appends a watertight closed UV-sphere (berries, flower buds, seed pods)
            inline void appendWatertightSphere(MeshData& out,
                                               std::vector<VertexSkinHint>* hints,
                                               const glm::vec3& center,
                                               const glm::vec3& radii,
                                               int rings,
                                               int sectors,
                                               const glm::vec4& colorBase,
                                               const glm::vec4& colorTop,
                                               const VertexSkinHint& hint) {
                rings = std::max(rings, 3);
                sectors = std::max(sectors, 5);
                const uint32_t base = static_cast<uint32_t>(out.vertices.size());

                // Bottom pole
                out.vertices.push_back({center - glm::vec3(0.0f, radii.y, 0.0f), {0.0f, -1.0f, 0.0f}, colorBase, {0.5f, 0.0f}});
                if (hints) hints->push_back(hint);

                // Intermediate rings
                for (int r = 1; r < rings; ++r) {
                    const float v = static_cast<float>(r) / static_cast<float>(rings);
                    const float phi = -0.5f * kPi + v * kPi;
                    const float cPhi = std::cos(phi);
                    const float sPhi = std::sin(phi);
                    const glm::vec4 col = glm::mix(colorBase, colorTop, v);
                    for (int s = 0; s < sectors; ++s) {
                        const float u = static_cast<float>(s) / static_cast<float>(sectors);
                        const float theta = u * kTwoPi;
                        const glm::vec3 dir(cPhi * std::cos(theta), sPhi, cPhi * std::sin(theta));
                        const glm::vec3 pos = center + dir * radii;
                        const glm::vec3 n = glm::normalize(dir / glm::max(radii, glm::vec3(1e-4f)));
                        out.vertices.push_back({pos, n, col, {u, v}});
                        if (hints) hints->push_back(hint);
                    }
                }

                // Top pole
                const uint32_t topIdx = static_cast<uint32_t>(out.vertices.size());
                out.vertices.push_back({center + glm::vec3(0.0f, radii.y, 0.0f), {0.0f, 1.0f, 0.0f}, colorTop, {0.5f, 1.0f}});
                if (hints) hints->push_back(hint);

                // Bottom fan
                const uint32_t firstRing = base + 1u;
                for (int s = 0; s < sectors; ++s) {
                    const uint32_t i0 = firstRing + static_cast<uint32_t>(s);
                    const uint32_t i1 = firstRing + static_cast<uint32_t>((s + 1) % sectors);
                    Math::emitCwTriIndices(out, base, i0, i1, glm::vec3(0.0f, -1.0f, 0.0f));
                }

                // Middle quads
                for (int r = 0; r < rings - 2; ++r) {
                    const uint32_t r0 = firstRing + static_cast<uint32_t>(r * sectors);
                    const uint32_t r1 = firstRing + static_cast<uint32_t>((r + 1) * sectors);
                    for (int s = 0; s < sectors; ++s) {
                        const uint32_t nextS = static_cast<uint32_t>((s + 1) % sectors);
                        const uint32_t a = r0 + static_cast<uint32_t>(s);
                        const uint32_t b = r0 + nextS;
                        const uint32_t c = r1 + static_cast<uint32_t>(s);
                        const uint32_t d = r1 + nextS;
                        const glm::vec3 hA = (out.vertices[a].position + out.vertices[b].position + out.vertices[c].position) / 3.0f - center;
                        const glm::vec3 hB = (out.vertices[b].position + out.vertices[d].position + out.vertices[c].position) / 3.0f - center;
                        Math::emitCwTriIndices(out, a, b, c, hA);
                        Math::emitCwTriIndices(out, b, d, c, hB);
                    }
                }

                // Top fan
                const uint32_t lastRing = firstRing + static_cast<uint32_t>((rings - 2) * sectors);
                for (int s = 0; s < sectors; ++s) {
                    const uint32_t i0 = lastRing + static_cast<uint32_t>(s);
                    const uint32_t i1 = lastRing + static_cast<uint32_t>((s + 1) % sectors);
                    Math::emitCwTriIndices(out, topIdx, i1, i0, glm::vec3(0.0f, 1.0f, 0.0f));
                }
            }

            // Appends a watertight small thorn cone on a bramble cane
            inline void appendWatertightCone(MeshData& out,
                                             std::vector<VertexSkinHint>* hints,
                                             const glm::vec3& basePos,
                                             const glm::vec3& axisDir,
                                             float baseRadius,
                                             float length,
                                             const glm::vec4& color,
                                             const VertexSkinHint& hint) {
                const glm::vec3 dir = glm::normalize(axisDir);
                glm::vec3 R, U;
                buildOrthonormalBasis(dir, R, U);
                constexpr int sides = 4;
                const uint32_t baseCenter = static_cast<uint32_t>(out.vertices.size());
                out.vertices.push_back({basePos, -dir, color * 0.8f, {0.5f, 0.0f}});
                if (hints) hints->push_back(hint);

                const uint32_t ringStart = static_cast<uint32_t>(out.vertices.size());
                for (int s = 0; s < sides; ++s) {
                    const float a = (static_cast<float>(s) / static_cast<float>(sides)) * kTwoPi;
                    const glm::vec3 radial = std::cos(a) * R + std::sin(a) * U;
                    out.vertices.push_back({basePos + radial * baseRadius, glm::normalize(radial + dir * 0.3f), color, {0.5f, 0.2f}});
                    if (hints) hints->push_back(hint);
                }
                const uint32_t tipIdx = static_cast<uint32_t>(out.vertices.size());
                out.vertices.push_back({basePos + dir * length, dir, color * 1.1f, {0.5f, 1.0f}});
                if (hints) hints->push_back(hint);

                for (int s = 0; s < sides; ++s) {
                    const uint32_t i0 = ringStart + static_cast<uint32_t>(s);
                    const uint32_t i1 = ringStart + static_cast<uint32_t>((s + 1) % sides);
                    const glm::vec3 radHint = (out.vertices[i0].position + out.vertices[i1].position) * 0.5f - basePos + dir * (length * 0.2f);
                    Math::emitCwTriIndices(out, i0, i1, tipIdx, radHint);
                    Math::emitCwTriIndices(out, baseCenter, i1, i0, -dir);
                }
            }

            // Appends a sculpted botanical leaf blade (double-sided or single-sided) with custom profile
            inline void appendSculptedBlade(MeshData& out,
                                            std::vector<VertexSkinHint>* hints,
                                            const glm::vec3& origin,
                                            const glm::vec3& forward,
                                            const glm::vec3& upHint,
                                            float length,
                                            float maxWidth,
                                            float archBend,
                                            float vFoldDepth,
                                            int subdivU,
                                            int subdivV,
                                            const glm::vec3& baseColor,
                                            const glm::vec3& tipColor,
                                            const std::function<float(float)>& widthProfile,
                                            const VertexSkinHint& baseHint,
                                            bool emitBackface = false) {
                const glm::vec3 F = glm::normalize(forward);
                glm::vec3 R = glm::cross(F, upHint);
                if (glm::dot(R, R) < 1e-6f) R = glm::cross(F, glm::vec3(1.0f, 0.0f, 0.0f));
                R = glm::normalize(R);
                const glm::vec3 U = glm::normalize(glm::cross(R, F));

                const int nu = std::max(subdivU, 2);
                const int nv = std::max(subdivV, 2);
                const int cols = nu + 1;

                auto emitSide = [&](bool flip) {
                    const uint32_t base = static_cast<uint32_t>(out.vertices.size());
                    for (int r = 0; r <= nv; ++r) {
                        const float tv = static_cast<float>(r) / static_cast<float>(nv);
                        const float wFrac = std::max(widthProfile(tv), 0.015f);
                        const float halfW = 0.5f * maxWidth * wFrac;
                        const float archY = std::sin(tv * kPi) * (archBend * 0.42f) - (tv * tv) * archBend;

                        for (int c = 0; c <= nu; ++c) {
                            const float tu = static_cast<float>(c) / static_cast<float>(nu);
                            const float lat = (tu - 0.5f) * 2.0f;
                            const float foldY = -std::abs(lat) * vFoldDepth * wFrac;
                            const glm::vec3 pos = origin
                                                + F * (tv * length)
                                                + R * (lat * halfW)
                                                + U * (archY + foldY);
                            glm::vec3 n = glm::normalize(U + R * (lat * 0.35f) - F * (tv * archBend * 0.55f));
                            if (flip) n = -n;
                            glm::vec3 col = glm::mix(baseColor, tipColor, Math::smoothstep(0.05f, 0.95f, tv));
                            col *= (0.90f + 0.12f * (1.0f - std::abs(lat)));
                            if (flip) col *= 0.88f;

                            out.vertices.push_back({pos, n, glm::vec4(col, 1.0f), {tu, 1.0f - tv}});
                            if (hints) {
                                VertexSkinHint h = baseHint;
                                h.arcT = tv;
                                h.flutterWeight = std::clamp(tv * 0.75f + std::abs(lat) * 0.25f, 0.0f, 1.0f);
                                hints->push_back(h);
                            }
                        }
                    }

                    const glm::vec3 fallback = flip ? -U : U;
                    for (int r = 0; r < nv; ++r) {
                        for (int c = 0; c < nu; ++c) {
                            const uint32_t i00 = base + static_cast<uint32_t>(r * cols + c);
                            const uint32_t i10 = i00 + 1u;
                            const uint32_t i01 = base + static_cast<uint32_t>((r + 1) * cols + c);
                            const uint32_t i11 = i01 + 1u;
                            const glm::vec3 hA = out.vertices[i00].normal + out.vertices[i10].normal + out.vertices[i01].normal;
                            const glm::vec3 hB = out.vertices[i10].normal + out.vertices[i11].normal + out.vertices[i01].normal;
                            Math::emitCwTriIndices(out, i00, i10, i01, glm::dot(hA, hA) > 1e-6f ? hA : fallback);
                            Math::emitCwTriIndices(out, i10, i11, i01, glm::dot(hB, hB) > 1e-6f ? hB : fallback);
                        }
                    }
                };

                emitSide(false);
                if (emitBackface) emitSide(true);
            }

            // Appends a watertight 3D fleshy succulent sword blade (Agave / Yucca)
            inline void appendWatertightSword(MeshData& out,
                                              std::vector<VertexSkinHint>* hints,
                                              const glm::vec3& origin,
                                              const glm::vec3& forward,
                                              const glm::vec3& upHint,
                                              float length,
                                              float maxWidth,
                                              float maxThickness,
                                              float archBend,
                                              int subdivV,
                                              const glm::vec3& baseColor,
                                              const glm::vec3& tipColor,
                                              const glm::vec3& spineColor,
                                              const VertexSkinHint& baseHint) {
                const glm::vec3 F = glm::normalize(forward);
                glm::vec3 R = glm::cross(F, upHint);
                if (glm::dot(R, R) < 1e-6f) R = glm::cross(F, glm::vec3(1.0f, 0.0f, 0.0f));
                R = glm::normalize(R);
                const glm::vec3 U = glm::normalize(glm::cross(R, F));

                const int nv = std::max(subdivV, 4);
                // 4-sided diamond cross-section: top-mid, right-edge, bottom-mid, left-edge
                constexpr int sides = 4;
                const uint32_t baseCenter = static_cast<uint32_t>(out.vertices.size());
                out.vertices.push_back({origin, -F, glm::vec4(baseColor * 0.7f, 1.0f), {0.5f, 0.0f}});
                if (hints) hints->push_back(baseHint);

                const uint32_t ringsStart = static_cast<uint32_t>(out.vertices.size());
                for (int r = 0; r < nv; ++r) {
                    const float tv = static_cast<float>(r) / static_cast<float>(nv);
                    const float wFrac = std::pow(1.0f - tv * 0.92f, 0.58f) * (0.78f + 0.32f * std::sin(tv * kPi));
                    const float halfW = 0.5f * maxWidth * std::max(wFrac, 0.06f);
                    const float halfT = 0.5f * maxThickness * std::pow(1.0f - tv * 0.88f, 0.75f);
                    const float archY = std::sin(tv * kPi) * (archBend * 0.35f) - (tv * tv) * archBend;
                    const glm::vec3 c = origin + F * (tv * length) + U * archY;
                    const glm::vec3 col = glm::mix(baseColor, tipColor, tv);

                    const glm::vec3 pts[4] = {
                        c + U * (halfT * 0.55f),     // Concave upper face
                        c + R * halfW + U * (halfT * 0.15f),
                        c - U * halfT,               // Keeled lower spine
                        c - R * halfW + U * (halfT * 0.15f)
                    };
                    const glm::vec3 nrms[4] = {
                        U,
                        glm::normalize(R + U * 0.25f),
                        -U,
                        glm::normalize(-R + U * 0.25f)
                    };
                    for (int s = 0; s < sides; ++s) {
                        out.vertices.push_back({pts[s], nrms[s], glm::vec4(col, 1.0f), {static_cast<float>(s) / 4.0f, tv}});
                        if (hints) {
                            VertexSkinHint h = baseHint;
                            h.arcT = tv;
                            h.flutterWeight = tv * 0.15f;
                            hints->push_back(h);
                        }
                    }
                }

                // Terminal spine apex
                const float tipArchY = -archBend;
                const glm::vec3 tipPos = origin + F * (length * 1.06f) + U * tipArchY;
                const uint32_t tipIdx = static_cast<uint32_t>(out.vertices.size());
                out.vertices.push_back({tipPos, F, glm::vec4(spineColor, 1.0f), {0.5f, 1.0f}});
                if (hints) {
                    VertexSkinHint h = baseHint;
                    h.arcT = 1.0f;
                    hints->push_back(h);
                }

                // Exact topological CW emission (R x U = F; s = 0..3 winds CW around +F)
                // Base cap: (baseCenter, i1, i0) => perimeter edge i1 -> i0
                for (int s = 0; s < sides; ++s) {
                    const uint32_t i0 = ringsStart + static_cast<uint32_t>(s);
                    const uint32_t i1 = ringsStart + static_cast<uint32_t>((s + 1) % sides);
                    out.indices.push_back(baseCenter);
                    out.indices.push_back(i1);
                    out.indices.push_back(i0);
                }
                // Side quads: (a, b, c) & (b, d, c) => bottom edge a->b, top edge d->c
                for (int r = 0; r < nv - 1; ++r) {
                    const uint32_t r0 = ringsStart + static_cast<uint32_t>(r * sides);
                    const uint32_t r1 = ringsStart + static_cast<uint32_t>((r + 1) * sides);
                    for (int s = 0; s < sides; ++s) {
                        const uint32_t ns = static_cast<uint32_t>((s + 1) % sides);
                        const uint32_t a = r0 + static_cast<uint32_t>(s);
                        const uint32_t b = r0 + ns;
                        const uint32_t c = r1 + static_cast<uint32_t>(s);
                        const uint32_t d = r1 + ns;
                        out.indices.push_back(a); out.indices.push_back(b); out.indices.push_back(c);
                        out.indices.push_back(b); out.indices.push_back(d); out.indices.push_back(c);
                    }
                }
                // Tip pyramid: (i0, i1, tipIdx) => perimeter edge i0 -> i1
                const uint32_t lastR = ringsStart + static_cast<uint32_t>((nv - 1) * sides);
                for (int s = 0; s < sides; ++s) {
                    const uint32_t i0 = lastR + static_cast<uint32_t>(s);
                    const uint32_t i1 = lastR + static_cast<uint32_t>((s + 1) % sides);
                    out.indices.push_back(i0);
                    out.indices.push_back(i1);
                    out.indices.push_back(tipIdx);
                }
            }

            // Appends a cupped petal quad-pair for flowers
            inline void appendFlowerPetal(MeshData& out,
                                          std::vector<VertexSkinHint>* hints,
                                          const glm::vec3& basePos,
                                          const glm::vec3& dir,
                                          const glm::vec3& up,
                                          float length,
                                          float width,
                                          const glm::vec3& baseCol,
                                          const glm::vec3& tipCol,
                                          const VertexSkinHint& hint) {
                const glm::vec3 F = glm::normalize(dir);
                glm::vec3 R = glm::cross(up, F);
                if (glm::dot(R, R) < 1e-6f) R = glm::cross(glm::vec3(1.0f, 0.0f, 0.0f), F);
                R = glm::normalize(R);
                const glm::vec3 N = glm::normalize(glm::cross(F, R));

                const glm::vec3 p0 = basePos;
                const glm::vec3 p1 = basePos + F * (length * 0.52f) - R * (width * 0.5f) + N * (length * 0.08f);
                const glm::vec3 p2 = basePos + F * (length * 0.52f) + R * (width * 0.5f) + N * (length * 0.08f);
                const glm::vec3 p3 = basePos + F * length + N * (length * 0.16f);

                const glm::vec4 c0(baseCol, 1.0f);
                const glm::vec4 c1(glm::mix(baseCol, tipCol, 0.55f), 1.0f);
                const glm::vec4 c3(tipCol, 1.0f);

                Math::appendOrientedTri(out, p0, N, c0, {0.5f, 0.0f}, p1, N, c1, {0.0f, 0.5f}, p2, N, c1, {1.0f, 0.5f}, N);
                Math::appendOrientedTri(out, p1, N, c1, {0.0f, 0.5f}, p3, N, c3, {0.5f, 1.0f}, p2, N, c1, {1.0f, 0.5f}, N);
                if (hints) {
                    for (int k = 0; k < 6; ++k) hints->push_back(hint);
                }
            }

        } // namespace Detail

        // =====================================================================
        // Sub-Phase 4.1: Woody Shrubs, Hedges, Brambles & Berry Bushes
        // =====================================================================
        inline FloraBuildResult buildShrub(const ShrubDesc& desc, uint32_t seed = 4001u,
                                           LodLevel lod = LodLevel::LOD0, bool emitBackface = false) {
            FloraBuildResult result{};
            Math::Rng rng(seed);

            const int stemCount = (lod == LodLevel::LOD0) ? desc.stemCount
                                : (lod == LodLevel::LOD1 ? std::max(4, desc.stemCount * 2 / 3)
                                                         : std::max(3, desc.stemCount / 2));
            const int sides = (lod == LodLevel::LOD0) ? 5 : 4;
            const int segs  = (lod == LodLevel::LOD0) ? 5 : 4;

            // Root anchor branch at index 0
            BranchRecord rootRec{};
            rootRec.parentBranch = -1;
            rootRec.depth = 0;
            rootRec.spine = {
                BranchSpineNode{{0.0f, -0.06f, 0.0f}, {0.0f, 1.0f, 0.0f}, desc.stemBaseRadius * 1.4f, 0.0f, 0.0f},
                BranchSpineNode{{0.0f,  0.08f, 0.0f}, {0.0f, 1.0f, 0.0f}, desc.stemBaseRadius * 1.1f, 0.14f, 1.0f}
            };
            result.branches.push_back(rootRec);

            const float crownH = 0.5f * (desc.heightMin + desc.heightMax);
            const glm::vec3 crownCenter(0.0f, (desc.mode == ShrubGrowthMode::GroundJuniper) ? crownH * 0.45f : crownH * 0.55f, 0.0f);

            for (int s = 0; s < stemCount; ++s) {
                const float yaw = static_cast<float>(s) * kGoldenAngleRad + rng.range(-0.28f, 0.28f);
                float spread = rng.range(0.42f, 0.88f);
                float grav = -0.18f;
                float photo = 0.22f;

                if (desc.mode == ShrubGrowthMode::ArchingBramble) {
                    spread = rng.range(0.55f, 1.05f);
                    grav = -0.68f * desc.archStrength;
                    photo = 0.10f;
                } else if (desc.mode == ShrubGrowthMode::GroundJuniper) {
                    spread = rng.range(1.35f, 2.20f);
                    grav = 0.08f;
                    photo = 0.28f;
                } else if (desc.mode == ShrubGrowthMode::HedgeRow) {
                    spread = rng.range(0.28f, 0.62f);
                    grav = 0.12f;
                    photo = 0.35f;
                }

                const glm::vec3 startDir = glm::normalize(glm::vec3(std::cos(yaw) * spread, 1.0f, std::sin(yaw) * spread));
                const float len = rng.range(desc.heightMin, desc.heightMax)
                                * ((desc.mode == ShrubGrowthMode::GroundJuniper) ? 1.35f : 1.0f);
                const glm::vec3 basePos(std::cos(yaw) * 0.045f, -0.05f, std::sin(yaw) * 0.045f);

                BranchRecord stem = TreeGrammar::buildBranchSpine(
                    basePos, startDir, len, desc.stemBaseRadius, desc.stemTipRadius,
                    segs, grav, photo, 0.18f, 0, 0.5f, 1, rng);
                const int32_t bIdx = static_cast<int32_t>(result.branches.size());
                result.branches.push_back(std::move(stem));

                SplineTube::TubeSculptParams tp{};
                tp.radialSides = sides;
                tp.capBase = true;
                tp.capTip = true;
                tp.adaptiveSubdiv = false;
                tp.baseColor = glm::vec4(desc.barkBaseColor, 1.0f);
                tp.tipColor  = glm::vec4(desc.barkTipColor, 1.0f);
                tp.branchIndex = bIdx;
                tp.hierarchyDepth = 1;
                tp.macroWindBase = 0.0f;
                tp.macroWindTip  = desc.windStiffness;
                SplineTube::sweepBranchTube(result.woodMesh, &result.woodSkinHints, result.branches[bIdx].spine, tp);

                // Optional bramble thorns along arching cane
                if (desc.hasThorns && lod == LodLevel::LOD0) {
                    for (int th = 0; th < 4; ++th) {
                        const float tt = 0.22f + 0.18f * static_cast<float>(th);
                        glm::vec3 p, tan;
                        float rad = 0.015f;
                        TreeGrammar::sampleBranchSpine(result.branches[bIdx], tt, p, tan, rad);
                        glm::vec3 rA, rB;
                        Detail::buildOrthonormalBasis(tan, rA, rB);
                        const float a = static_cast<float>(th) * 2.1f + yaw;
                        const glm::vec3 outDir = glm::normalize(std::cos(a) * rA + std::sin(a) * rB - tan * 0.35f);
                        Detail::appendWatertightCone(
                            result.woodMesh, &result.woodSkinHints,
                            p + outDir * (rad * 0.7f), outDir, 0.008f, 0.032f,
                            glm::vec4(desc.barkBaseColor * 0.85f, 1.0f),
                            VertexSkinHint{bIdx, tt, 1, desc.windStiffness * tt, 0.0f});
                    }
                }

                // Sub-branches for fuller woody interior
                const int subCount = (lod == LodLevel::LOD2) ? 0 : desc.subBranchesPerStem;
                for (int sb = 0; sb < subCount; ++sb) {
                    const float at = rng.range(0.38f, 0.76f);
                    glm::vec3 p, tan;
                    float rad = 0.02f;
                    TreeGrammar::sampleBranchSpine(result.branches[bIdx], at, p, tan, rad);
                    glm::vec3 rA, rB;
                    Detail::buildOrthonormalBasis(tan, rA, rB);
                    const float sa = (sb % 2 == 0 ? 1.0f : -1.0f) * rng.range(0.8f, 1.6f);
                    const glm::vec3 sDir = glm::normalize(tan * 0.65f + (std::cos(sa) * rA + std::sin(sa) * rB) * 0.65f + glm::vec3(0.0f, 0.25f, 0.0f));
                    BranchRecord sub = TreeGrammar::buildBranchSpine(
                        p - sDir * (rad * 0.3f), sDir, len * rng.range(0.35f, 0.52f),
                        rad * 0.68f, desc.stemTipRadius * 0.75f, 3, grav * 0.5f, 0.15f, 0.14f, bIdx, at, 2, rng);
                    const int32_t sbIdx = static_cast<int32_t>(result.branches.size());
                    result.branches.push_back(std::move(sub));

                    tp.radialSides = 4;
                    tp.branchIndex = sbIdx;
                    tp.hierarchyDepth = 2;
                    tp.macroWindBase = desc.windStiffness * at;
                    tp.macroWindTip  = desc.windStiffness;
                    SplineTube::sweepBranchTube(result.woodMesh, &result.woodSkinHints, result.branches[sbIdx].spine, tp);
                }

                // Foliage clusters along stem
                const int clusters = (lod == LodLevel::LOD2) ? 1 : std::max(2, static_cast<int>(std::round(2.0f * desc.canopyDensity)));
                const int cardsPer = (lod == LodLevel::LOD0) ? 3 : 2;
                for (int k = 0; k < clusters; ++k) {
                    const float t = (clusters == 1) ? 0.82f : (0.42f + 0.54f * static_cast<float>(k) / static_cast<float>(clusters - 1));
                    glm::vec3 pos, tan;
                    float rad = 0.02f;
                    TreeGrammar::sampleBranchSpine(result.branches[bIdx], t, pos, tan, rad);

                    FoliageCards::CardParams cp{};
                    cp.width  = desc.cardWidth * ((lod == LodLevel::LOD2) ? 1.25f : 1.0f);
                    cp.length = desc.cardLength * ((lod == LodLevel::LOD2) ? 1.25f : 1.0f);
                    cp.archBend = 0.20f;
                    cp.vFoldDepth = 0.09f;
                    cp.subdivU = (lod == LodLevel::LOD2) ? 1 : 2;
                    cp.subdivV = (lod == LodLevel::LOD0) ? 2 : 1;
                    cp.emitBackface = emitBackface;
                    cp.normalBlendToCrown = 0.70f;
                    cp.crownCenter = crownCenter;
                    cp.crownRadius = std::max(desc.spreadRadius, 0.75f);
                    cp.innerAoColor  = desc.foliageInnerColor;
                    cp.outerSunColor = desc.foliageOuterColor;
                    cp.branchIndex = bIdx;
                    cp.attachArcT = t;
                    cp.hierarchyDepth = 2;
                    cp.macroWind = desc.windStiffness;

                    FoliageCards::appendFoliageCluster(
                        result.foliageMesh, &result.foliageSkinHints, pos, tan, cardsPer, cp, rng);
                }

                // Optional watertight berries / blossoms clustered near outer nodes
                if (desc.hasFruitsOrBlossoms && lod != LodLevel::LOD2) {
                    for (int fc = 0; fc < desc.fruitClustersPerStem; ++fc) {
                        const float ft = rng.range(0.55f, 0.94f);
                        glm::vec3 pos, tan;
                        float rad = 0.015f;
                        TreeGrammar::sampleBranchSpine(result.branches[bIdx], ft, pos, tan, rad);
                        const glm::vec3 offset(rng.range(-0.12f, 0.12f), rng.range(-0.06f, 0.10f), rng.range(-0.12f, 0.12f));
                        const int berries = 3;
                        for (int b = 0; b < berries; ++b) {
                            const float ba = static_cast<float>(b) * (kTwoPi / 3.0f);
                            const glm::vec3 bPos = pos + offset + glm::vec3(std::cos(ba), -0.35f, std::sin(ba)) * (desc.fruitRadius * 1.35f);
                            Detail::appendWatertightSphere(
                                result.woodMesh, &result.woodSkinHints,
                                bPos, glm::vec3(desc.fruitRadius), 4, 6,
                                glm::vec4(desc.fruitColor * 0.75f, 1.0f),
                                glm::vec4(desc.fruitColor * 1.15f, 1.0f),
                                VertexSkinHint{bIdx, ft, 2, desc.windStiffness * ft, 0.25f});
                        }
                    }
                }
            }

            result.computeBounds();
            return result;
        }

        // =====================================================================
        // Sub-Phase 4.2: Rosettes, Ferns & Tropical Broadleaf Plants
        // =====================================================================
        inline FloraBuildResult buildRosette(const RosetteDesc& desc, uint32_t seed = 4020u,
                                             LodLevel lod = LodLevel::LOD0, bool emitBackface = false) {
            FloraBuildResult result{};
            Math::Rng rng(seed);

            BranchRecord root{};
            root.parentBranch = -1;
            root.depth = 0;
            root.spine = {
                BranchSpineNode{{0.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, 0.05f, 0.0f, 0.0f},
                BranchSpineNode{{0.0f, 0.25f, 0.0f}, {0.0f, 1.0f, 0.0f}, 0.03f, 0.25f, 1.0f}
            };
            result.branches.push_back(root);

            const int tiers = std::max(1, desc.tierCount);
            const int perTier = (lod == LodLevel::LOD0) ? desc.frondsPerTier
                              : (lod == LodLevel::LOD1 ? std::max(4, desc.frondsPerTier * 2 / 3)
                                                       : std::max(3, desc.frondsPerTier / 2));

            // Species-specific leaf width profile
            auto widthProfile = [&](float tv) -> float {
                const float ct = std::clamp(tv, 0.0f, 1.0f);
                switch (desc.crossSection) {
                    case FrondCrossSection::RibbedFern:
                        return std::max(0.0f, std::sin(std::pow(ct, 0.78f) * kPi)) * (1.0f - 0.15f * ct);
                    case FrondCrossSection::LobedMonstera: {
                        const float env = std::max(0.0f, std::sin(std::pow(ct, 0.72f) * kPi));
                        const float notch = 0.68f + 0.32f * std::cos(ct * kTwoPi * 3.5f);
                        return env * notch;
                    }
                    case FrondCrossSection::CuppedHosta:
                        return std::pow(std::max(0.0f, std::sin(std::pow(ct, 0.65f) * kPi)), 0.75f);
                    case FrondCrossSection::BroadTropical:
                        return std::pow(std::max(0.0f, std::sin(std::pow(ct, 0.60f) * kPi)), 0.65f) * (0.85f + 0.15f * ct);
                    case FrondCrossSection::RigidAgaveSword:
                        return std::pow(std::max(0.0f, 1.0f - ct), 0.55f);
                }
                return std::max(0.0f, std::sin(ct * kPi));
            };

            int frondIdx = 0;
            for (int tier = 0; tier < tiers; ++tier) {
                const float tierFrac = (tiers == 1) ? 0.5f : static_cast<float>(tier) / static_cast<float>(tiers - 1);
                for (int i = 0; i < perTier; ++i) {
                    const float yaw = static_cast<float>(frondIdx++) * kGoldenAngleRad + rng.range(-0.18f, 0.18f);
                    const float pitchDeg = glm::mix(desc.pitchDegMax, desc.pitchDegMin, tierFrac) + rng.range(-6.0f, 6.0f);
                    const float pitchRad = glm::radians(pitchDeg);

                    const glm::vec3 fwd = glm::normalize(glm::vec3(
                        std::cos(yaw) * std::cos(pitchRad),
                        std::sin(pitchRad),
                        std::sin(yaw) * std::cos(pitchRad)
                    ));
                    const float len = glm::mix(desc.frondLengthMin, desc.frondLengthMax, 0.25f + 0.75f * tierFrac)
                                    * rng.range(0.88f, 1.12f);
                    const float wid = glm::mix(desc.frondWidthMin, desc.frondWidthMax, 0.35f + 0.65f * tierFrac)
                                    * rng.range(0.90f, 1.10f);
                    const float arch = glm::mix(desc.archMin, desc.archMax, tierFrac) * rng.range(0.85f, 1.15f);
                    const glm::vec3 origin(std::cos(yaw) * (0.03f + 0.04f * tierFrac), 0.02f, std::sin(yaw) * (0.03f + 0.04f * tierFrac));

                    VertexSkinHint hint{0, 0.5f, 1, desc.windStiffness, 0.5f};

                    if (desc.crossSection == FrondCrossSection::RigidAgaveSword && desc.thickness > 0.001f) {
                        // Watertight 3D fleshy agave sword into woodMesh (opaque solid)
                        Detail::appendWatertightSword(
                            result.woodMesh, &result.woodSkinHints,
                            origin, fwd, glm::vec3(0.0f, 1.0f, 0.0f),
                            len, wid, desc.thickness, arch,
                            (lod == LodLevel::LOD0) ? desc.subdivV : 3,
                            desc.innerColor, desc.outerColor, desc.spineColor, hint);
                    } else {
                        // Sculpted botanical frond/broadleaf into foliageMesh
                        Detail::appendSculptedBlade(
                            result.foliageMesh, &result.foliageSkinHints,
                            origin, fwd, glm::vec3(0.0f, 1.0f, 0.0f),
                            len, wid, arch, desc.vFoldDepth,
                            (lod == LodLevel::LOD0) ? desc.subdivU : 2,
                            (lod == LodLevel::LOD0) ? desc.subdivV : 3,
                            desc.innerColor, desc.outerColor, widthProfile, hint, emitBackface);
                    }
                }
            }

            // Central unfurling spiral fiddleheads for ferns (watertight curled shoots!)
            if (desc.hasCentralFiddleheads && lod != LodLevel::LOD2) {
                for (int f = 0; f < desc.fiddleheadCount; ++f) {
                    const float yaw = static_cast<float>(f) * (kTwoPi / static_cast<float>(std::max(desc.fiddleheadCount, 1)))
                                    + rng.range(-0.3f, 0.3f);
                    const glm::vec3 radial(std::cos(yaw), 0.0f, std::sin(yaw));
                    const float stemH = rng.range(0.24f, 0.38f);
                    BranchRecord fh{};
                    fh.parentBranch = 0;
                    fh.depth = 1;
                    constexpr int pts = 10;
                    float arc = 0.0f;
                    for (int k = 0; k < pts; ++k) {
                        const float t = static_cast<float>(k) / static_cast<float>(pts - 1);
                        glm::vec3 p{};
                        if (t < 0.55f) {
                            const float st = t / 0.55f;
                            p = radial * (0.03f + 0.04f * st) + glm::vec3(0.0f, st * stemH, 0.0f);
                        } else {
                            // Unfurling spiral coil at the top
                            const float ct = (t - 0.55f) / 0.45f;
                            const float coilA = ct * kTwoPi * 0.95f;
                            const float coilR = 0.048f * (1.0f - 0.55f * ct);
                            const glm::vec3 coilCenter = radial * 0.115f + glm::vec3(0.0f, stemH + 0.01f, 0.0f);
                            p = coilCenter - radial * (std::cos(coilA) * coilR) + glm::vec3(0.0f, std::sin(coilA) * coilR, 0.0f);
                        }
                        if (k > 0) arc += glm::length(p - fh.spine.back().position);
                        fh.spine.push_back(BranchSpineNode{p, {0.0f, 1.0f, 0.0f}, glm::mix(0.016f, 0.007f, t), arc, t});
                    }
                    for (size_t k = 0; k < fh.spine.size(); ++k) {
                        const glm::vec3 a = fh.spine[k > 0 ? k - 1 : 0].position;
                        const glm::vec3 b = fh.spine[k + 1 < fh.spine.size() ? k + 1 : k].position;
                        const glm::vec3 d = b - a;
                        fh.spine[k].tangent = (glm::length(d) > 1e-5f) ? glm::normalize(d) : glm::vec3(0.0f, 1.0f, 0.0f);
                    }
                    const int32_t bIdx = static_cast<int32_t>(result.branches.size());
                    result.branches.push_back(std::move(fh));

                    SplineTube::TubeSculptParams tp{};
                    tp.radialSides = 5;
                    tp.capBase = true;
                    tp.capTip = true;
                    tp.adaptiveSubdiv = false;
                    tp.baseColor = glm::vec4(desc.innerColor * 0.85f, 1.0f);
                    tp.tipColor  = glm::vec4(desc.outerColor * 1.05f, 1.0f);
                    tp.branchIndex = bIdx;
                    tp.hierarchyDepth = 1;
                    tp.macroWindTip = 0.35f;
                    SplineTube::sweepBranchTube(result.woodMesh, &result.woodSkinHints, result.branches[bIdx].spine, tp);
                }
            }

            result.computeBounds();
            return result;
        }

        // =====================================================================
        // Sub-Phase 4.3: Surface-Conforming Climbing Vines & Hanging Lianas
        // =====================================================================
        inline FloraBuildResult buildClimbingVine(const VineDesc& desc, uint32_t seed = 4101u,
                                                  LodLevel lod = LodLevel::LOD0, bool emitBackface = false) {
            FloraBuildResult result{};
            Math::Rng rng(seed);

            const int strands = (lod == LodLevel::LOD0) ? desc.strandCount
                              : std::max(3, desc.strandCount / 2);
            const float stepLen = std::max(desc.stepLength, 0.12f);
            const int maxSteps = std::max(4, static_cast<int>(std::ceil(desc.maxLength / stepLen)));
            const glm::vec3 climbDir = (glm::length(desc.climbDir) > 1e-5f)
                                     ? glm::normalize(desc.climbDir)
                                     : glm::vec3(0.0f, 1.0f, 0.0f);

            auto sampleSurf = [&](const glm::vec3& p) -> SurfaceSample {
                if (desc.surfaceQuery) {
                    SurfaceSample s = desc.surfaceQuery(p);
                    if (glm::length(s.normal) < 1e-4f) s.normal = glm::vec3(0.0f, 0.0f, 1.0f);
                    else s.normal = glm::normalize(s.normal);
                    return s;
                }
                // Default fallback vertical wall at z = 0 facing +Z
                return SurfaceSample{{p.x, p.y, 0.0f}, {0.0f, 0.0f, 1.0f}, std::abs(p.z)};
            };

            auto growTendril = [&](const glm::vec3& startPos, const glm::vec3& initDir,
                                   float lenBudget, float baseRad, int parentIdx, uint8_t depth) {
                const int steps = std::max(3, static_cast<int>(std::ceil(lenBudget / stepLen)));
                BranchRecord rec{};
                rec.parentBranch = parentIdx;
                rec.depth = depth;

                SurfaceSample s0 = sampleSurf(startPos);
                glm::vec3 currPos = s0.position + s0.normal * desc.surfaceOffset;
                glm::vec3 walkPos = currPos;
                glm::vec3 currDir = initDir - s0.normal * glm::dot(initDir, s0.normal);
                if (glm::length(currDir) < 1e-4f) currDir = climbDir;
                currDir = glm::normalize(currDir);

                std::vector<glm::vec3> surfNormals;
                surfNormals.reserve(static_cast<size_t>(steps + 1));

                float arc = 0.0f;
                rec.spine.push_back(BranchSpineNode{currPos, currDir, baseRad, 0.0f, 0.0f});
                surfNormals.push_back(s0.normal);

                for (int st = 1; st <= steps; ++st) {
                    const float t = static_cast<float>(st) / static_cast<float>(steps);
                    const glm::vec3 wander = Math::fbm3Vec(walkPos * 0.65f, 2, seed + static_cast<uint32_t>(st) * 19u) * desc.wanderAmp;
                    const glm::vec3 stepDir = glm::normalize(currDir + climbDir * 0.45f + wander);
                    walkPos += stepDir * stepLen;

                    SurfaceSample s = sampleSurf(walkPos);
                    const glm::vec3 projected = s.position + s.normal * desc.surfaceOffset;
                    // Smoothly pull walkPos toward queried surface so coarse vertex meshes never trap the vine
                    const glm::vec3 nextPos = glm::mix(walkPos, projected, 0.65f);
                    walkPos = nextPos;

                    const glm::vec3 delta = nextPos - currPos;
                    const float segDist = glm::length(delta);
                    if (segDist < 1e-3f) continue;

                    currDir = delta / segDist;
                    arc += segDist;
                    currPos = nextPos;
                    const float rad = glm::mix(baseRad, desc.stemTipRadius, t);
                    rec.spine.push_back(BranchSpineNode{currPos, currDir, rad, arc, t});
                    surfNormals.push_back(s.normal);
                }

                if (rec.spine.size() < 2) return;
                rec.totalLength = arc;
                rec.baseRadius = baseRad;
                const int32_t bIdx = static_cast<int32_t>(result.branches.size());
                result.branches.push_back(std::move(rec));

                SplineTube::TubeSculptParams tp{};
                tp.radialSides = (lod == LodLevel::LOD0) ? 5 : 4;
                tp.capBase = true;
                tp.capTip = true;
                tp.adaptiveSubdiv = false;
                tp.baseColor = glm::vec4(desc.stemColor * 0.85f, 1.0f);
                tp.tipColor  = glm::vec4(desc.stemColor * 1.15f, 1.0f);
                tp.branchIndex = bIdx;
                tp.hierarchyDepth = depth;
                tp.macroWindBase = 0.02f;
                tp.macroWindTip  = 0.14f; // Clinging vines barely sway; leaves flutter
                SplineTube::sweepBranchTube(result.woodMesh, &result.woodSkinHints, result.branches[bIdx].spine, tp);

                // Spawn outward-oriented heart-shaped ivy leaves along tendril nodes
                const auto& sp = result.branches[bIdx].spine;
                const int leafStep = (lod == LodLevel::LOD0) ? 1 : 2;
                auto ivyProfile = [](float tv) -> float {
                    return std::pow(std::max(0.0f, std::sin(std::pow(std::clamp(tv, 0.0f, 1.0f), 0.58f) * kPi)), 0.72f);
                };

                for (size_t k = 1; k < sp.size(); k += static_cast<size_t>(leafStep)) {
                    const glm::vec3& p = sp[k].position;
                    const glm::vec3& tan = sp[k].tangent;
                    const glm::vec3& sN = surfNormals[k];
                    glm::vec3 side = glm::cross(sN, tan);
                    if (glm::dot(side, side) < 1e-6f) side = glm::vec3(1.0f, 0.0f, 0.0f);
                    side = glm::normalize(side);

                    for (int li = 0; li < desc.leavesPerStep; ++li) {
                        const float sign = (li % 2 == 0) ? 1.0f : -1.0f;
                        const glm::vec3 leafFwd = glm::normalize(
                            side * (sign * rng.range(0.55f, 0.95f))
                            + tan * rng.range(-0.25f, 0.45f)
                            + sN * rng.range(0.28f, 0.55f));
                        const float sz = desc.leafSize * rng.range(0.75f, 1.25f) * (1.0f - 0.30f * sp[k].normalizedT);
                        Detail::appendSculptedBlade(
                            result.foliageMesh, &result.foliageSkinHints,
                            p + sN * 0.015f, leafFwd, sN,
                            sz, sz * 0.88f, sz * 0.18f, sz * 0.08f,
                            2, 2, desc.leafInnerColor, desc.leafOuterColor, ivyProfile,
                            VertexSkinHint{bIdx, sp[k].normalizedT, 2, 0.10f, 0.65f}, emitBackface);
                    }
                }
            };

            for (int i = 0; i < strands; ++i) {
                const float frac = (strands == 1) ? 0.0f : (static_cast<float>(i) / static_cast<float>(strands - 1) - 0.5f) * 2.0f;
                const glm::vec3 startP = desc.startOrigin
                                       + glm::vec3(frac * desc.startSpreadRadius + rng.range(-0.25f, 0.25f),
                                                   rng.range(-0.2f, 0.2f),
                                                   rng.range(-0.25f, 0.25f));
                const glm::vec3 dir = glm::normalize(climbDir + glm::vec3(rng.range(-0.35f, 0.35f), 0.0f, rng.range(-0.35f, 0.35f)));
                const float len = desc.maxLength * rng.range(0.68f, 1.08f);
                growTendril(startP, dir, len, desc.stemBaseRadius, -1, 0);

                // Lateral secondary runner branching off primary strand
                if (!result.branches.empty() && rng.nextFloat() < desc.branchChance + 0.35f) {
                    const int32_t parentId = static_cast<int32_t>(result.branches.size()) - 1;
                    const auto& pSpine = result.branches[parentId].spine;
                    if (pSpine.size() >= 3) {
                        const size_t midIdx = pSpine.size() / 2;
                        const glm::vec3 sideDir = glm::normalize(pSpine[midIdx].tangent + glm::vec3(rng.range(-0.8f, 0.8f), 0.25f, rng.range(-0.8f, 0.8f)));
                        growTendril(pSpine[midIdx].position, sideDir, len * 0.52f, desc.stemBaseRadius * 0.68f, parentId, 1);
                    }
                }
            }

            result.computeBounds();
            return result;
        }

        inline FloraBuildResult buildHangingVine(const HangingVineDesc& desc, uint32_t seed = 4102u,
                                                 LodLevel lod = LodLevel::LOD0, bool emitBackface = false) {
            FloraBuildResult result{};
            Math::Rng rng(seed);

            const int strands = (lod == LodLevel::LOD0) ? desc.strandCount : std::max(4, desc.strandCount / 2);
            auto leafProfile = [](float tv) -> float {
                return std::sin(std::pow(tv, 0.65f) * kPi);
            };

            for (int i = 0; i < strands; ++i) {
                const float frac = (strands == 1) ? 0.0f : (static_cast<float>(i) / static_cast<float>(strands - 1) - 0.5f) * 2.0f;
                const float len = rng.range(desc.lengthMin, desc.lengthMax);
                const int segs = std::max(5, static_cast<int>(std::ceil(len * 2.4f)));
                const glm::vec3 anchor(frac * desc.spanWidth * 0.5f + rng.range(-0.14f, 0.14f), 0.0f, rng.range(-0.18f, 0.18f));
                const float swayPhase = rng.range(0.0f, kTwoPi);

                BranchRecord rec{};
                rec.parentBranch = -1;
                rec.depth = 0;
                float arc = 0.0f;
                for (int k = 0; k <= segs; ++k) {
                    const float t = static_cast<float>(k) / static_cast<float>(segs);
                    const float swayX = std::sin(t * 4.5f + swayPhase) * desc.sagAmp * t;
                    const float swayZ = std::cos(t * 3.8f + swayPhase * 1.3f) * desc.sagAmp * t;
                    const glm::vec3 p = anchor + glm::vec3(swayX, -t * len, swayZ);
                    if (k > 0) arc += glm::length(p - rec.spine.back().position);
                    rec.spine.push_back(BranchSpineNode{p, {0.0f, -1.0f, 0.0f}, glm::mix(desc.stemRadius, desc.stemRadius * 0.45f, t), arc, t});
                }
                for (size_t k = 0; k < rec.spine.size(); ++k) {
                    const glm::vec3 a = rec.spine[k > 0 ? k - 1 : 0].position;
                    const glm::vec3 b = rec.spine[k + 1 < rec.spine.size() ? k + 1 : k].position;
                    const glm::vec3 d = b - a;
                    rec.spine[k].tangent = (glm::length(d) > 1e-5f) ? glm::normalize(d) : glm::vec3(0.0f, -1.0f, 0.0f);
                }
                const int32_t bIdx = static_cast<int32_t>(result.branches.size());
                result.branches.push_back(std::move(rec));

                SplineTube::TubeSculptParams tp{};
                tp.radialSides = 4;
                tp.capBase = true;
                tp.capTip = true;
                tp.adaptiveSubdiv = false;
                tp.baseColor = glm::vec4(desc.stemColor, 1.0f);
                tp.tipColor  = glm::vec4(desc.stemColor * 1.2f, 1.0f);
                tp.branchIndex = bIdx;
                tp.hierarchyDepth = 1;
                tp.macroWindBase = 0.0f;  // Pinned at cliff overhang / bough
                tp.macroWindTip  = 1.0f;  // Full pendulum swing at bottom tip
                SplineTube::sweepBranchTube(result.woodMesh, &result.woodSkinHints, result.branches[bIdx].spine, tp);

                const int leafCount = std::max(3, static_cast<int>(len * static_cast<float>(desc.leavesPerMeter)));
                for (int l = 0; l < leafCount; ++l) {
                    const float t = (static_cast<float>(l) + 0.5f) / static_cast<float>(leafCount);
                    glm::vec3 pos, tan;
                    float rad = 0.01f;
                    TreeGrammar::sampleBranchSpine(result.branches[bIdx], t, pos, tan, rad);
                    const float la = static_cast<float>(l) * kGoldenAngleRad + swayPhase;
                    const glm::vec3 lFwd = glm::normalize(glm::vec3(std::cos(la) * 0.72f, -0.68f, std::sin(la) * 0.72f));
                    const float sz = desc.leafSize * rng.range(0.75f, 1.18f);
                    Detail::appendSculptedBlade(
                        result.foliageMesh, &result.foliageSkinHints,
                        pos, lFwd, glm::vec3(std::cos(la), 0.35f, std::sin(la)),
                        sz, sz * 0.68f, sz * 0.15f, sz * 0.05f,
                        2, 2, desc.leafInnerColor, desc.leafOuterColor, leafProfile,
                        VertexSkinHint{bIdx, t, 2, t, 0.85f}, emitBackface);
                }
            }

            result.computeBounds();
            return result;
        }

        // =====================================================================
        // Sub-Phase 4.4A: Botanical Inflorescence Engine (Wildflowers)
        // =====================================================================
        inline FloraBuildResult buildInflorescence(const FlowerDesc& desc, uint32_t seed = 4103u,
                                                   LodLevel lod = LodLevel::LOD0) {
            FloraBuildResult result{};
            Math::Rng rng(seed);

            const int stemCount = (lod == LodLevel::LOD0) ? desc.stemCount
                                : std::max(3, desc.stemCount * 2 / 3);

            // Basal leaf rosette around flower stems
            auto leafProf = [](float tv) { return std::sin(std::pow(tv, 0.65f) * kPi); };
            for (int bl = 0; bl < desc.basalLeafCount; ++bl) {
                const float yaw = static_cast<float>(bl) * kGoldenAngleRad + rng.range(-0.2f, 0.2f);
                const glm::vec3 fwd = glm::normalize(glm::vec3(std::cos(yaw) * 0.85f, 0.45f, std::sin(yaw) * 0.85f));
                Detail::appendSculptedBlade(
                    result.woodMesh, &result.woodSkinHints,
                    glm::vec3(std::cos(yaw) * 0.02f, 0.01f, std::sin(yaw) * 0.02f),
                    fwd, glm::vec3(0.0f, 1.0f, 0.0f),
                    desc.basalLeafLength * rng.range(0.85f, 1.15f),
                    desc.basalLeafWidth, desc.basalLeafLength * 0.25f, 0.015f,
                    2, 3, desc.leafColor * 0.78f, desc.leafColor * 1.15f, leafProf,
                    VertexSkinHint{0, 0.2f, 0, 0.35f, 0.4f}, true);
            }

            for (int i = 0; i < stemCount; ++i) {
                const float yaw = static_cast<float>(i) * kGoldenAngleRad + rng.range(-0.35f, 0.35f);
                const float r = rng.range(0.02f, desc.spreadRadius);
                const glm::vec3 basePos(std::cos(yaw) * r, -0.02f, std::sin(yaw) * r);
                const float h = rng.range(desc.heightMin, desc.heightMax);
                const glm::vec3 dir = glm::normalize(glm::vec3(std::cos(yaw) * 0.22f, 1.0f, std::sin(yaw) * 0.22f));

                BranchRecord stem = TreeGrammar::buildBranchSpine(
                    basePos, dir, h, desc.stemRadius, desc.stemRadius * 0.55f,
                    4, -0.14f, 0.22f, 0.08f, -1, 0.0f, 0, rng);
                const int32_t bIdx = static_cast<int32_t>(result.branches.size());
                result.branches.push_back(std::move(stem));

                SplineTube::TubeSculptParams sp{};
                sp.radialSides = 4;
                sp.capBase = true;
                sp.capTip = true;
                sp.adaptiveSubdiv = false;
                sp.baseColor = glm::vec4(desc.stemColor * 0.80f, 1.0f);
                sp.tipColor  = glm::vec4(desc.stemColor * 1.20f, 1.0f);
                sp.branchIndex = bIdx;
                sp.hierarchyDepth = 0;
                sp.macroWindBase = 0.0f;
                sp.macroWindTip  = 0.85f;
                SplineTube::sweepBranchTube(result.woodMesh, &result.woodSkinHints, result.branches[bIdx].spine, sp);

                const auto& tip = result.branches[bIdx].spine.back();
                glm::vec3 rA, rB;
                Detail::buildOrthonormalBasis(tip.tangent, rA, rB);
                const glm::vec3 up = glm::normalize(tip.tangent);
                const VertexSkinHint tipHint{bIdx, 1.0f, 1, 0.88f, 0.65f};

                if (desc.type == InflorescenceType::SolitaryCup || desc.type == InflorescenceType::CompositeHead) {
                    // Central disc / stamen dome
                    const float discR = (desc.type == InflorescenceType::CompositeHead) ? desc.petalLength * 0.42f : desc.petalLength * 0.24f;
                    Detail::appendWatertightSphere(
                        result.woodMesh, &result.woodSkinHints,
                        tip.position + up * (discR * 0.4f),
                        glm::vec3(discR, discR * 0.55f, discR), 3, 6,
                        glm::vec4(desc.centerColor * 0.85f, 1.0f),
                        glm::vec4(desc.centerColor * 1.15f, 1.0f), tipHint);

                    const int petals = (lod == LodLevel::LOD0) ? desc.petalsPerFlower : std::max(5, desc.petalsPerFlower * 2 / 3);
                    for (int p = 0; p < petals; ++p) {
                        const float pa = (static_cast<float>(p) / static_cast<float>(petals)) * kTwoPi + rng.range(-0.08f, 0.08f);
                        const glm::vec3 radDir = std::cos(pa) * rA + std::sin(pa) * rB;
                        const glm::vec3 pDir = glm::normalize(radDir + up * desc.cupAngle);
                        Detail::appendFlowerPetal(
                            result.woodMesh, &result.woodSkinHints,
                            tip.position + radDir * (discR * 0.55f), pDir, up,
                            desc.petalLength * rng.range(0.90f, 1.10f),
                            desc.petalWidth, desc.petalColor, desc.petalTipColor, tipHint);
                    }
                } else if (desc.type == InflorescenceType::VerticalSpike) {
                    // Spiral raceme of florets along the top 48% of the stem (Lupine / Lavender)
                    const int florets = (lod == LodLevel::LOD0) ? desc.floretsPerStem : std::max(6, desc.floretsPerStem / 2);
                    for (int f = 0; f < florets; ++f) {
                        const float frac = static_cast<float>(f) / static_cast<float>(std::max(florets - 1, 1));
                        const float st = 0.50f + 0.49f * frac;
                        glm::vec3 pos, tan;
                        float rad = 0.01f;
                        TreeGrammar::sampleBranchSpine(result.branches[bIdx], st, pos, tan, rad);
                        glm::vec3 fA, fB;
                        Detail::buildOrthonormalBasis(tan, fA, fB);
                        const float fa = static_cast<float>(f) * kGoldenAngleRad;
                        const glm::vec3 outDir = glm::normalize(std::cos(fa) * fA + std::sin(fa) * fB + tan * 0.35f);
                        const float taper = 1.0f - 0.55f * frac; // Budding smaller florets near spire apex
                        const glm::vec3 colBase = glm::mix(desc.petalColor, desc.petalTipColor, frac * 0.65f);
                        Detail::appendFlowerPetal(
                            result.woodMesh, &result.woodSkinHints,
                            pos + outDir * (rad * 0.6f), outDir, tan,
                            desc.petalLength * taper, desc.petalWidth * taper,
                            colBase, desc.petalTipColor,
                            VertexSkinHint{bIdx, st, 1, 0.85f * st, 0.55f});
                    }
                } else if (desc.type == InflorescenceType::FlatUmbel) {
                    // Flat-topped umbrella of clustered florets (Yarrow)
                    const int florets = (lod == LodLevel::LOD0) ? desc.floretsPerStem : std::max(6, desc.floretsPerStem / 2);
                    for (int f = 0; f < florets; ++f) {
                        const float fa = static_cast<float>(f) * kGoldenAngleRad;
                        const float fr = desc.petalLength * 2.4f * std::sqrt((static_cast<float>(f) + 0.5f) / static_cast<float>(florets));
                        const glm::vec3 fPos = tip.position + (std::cos(fa) * rA + std::sin(fa) * rB) * fr + up * (0.015f * (1.0f - fr * 3.0f));
                        Detail::appendWatertightSphere(
                            result.woodMesh, &result.woodSkinHints,
                            fPos, glm::vec3(desc.petalWidth * 0.82f, desc.petalWidth * 0.48f, desc.petalWidth * 0.82f),
                            3, 5,
                            glm::vec4(desc.petalColor, 1.0f),
                            glm::vec4(desc.petalTipColor, 1.0f), tipHint);
                    }
                }
            }

            result.computeBounds();
            return result;
        }

        // =====================================================================
        // Sub-Phase 4.4B: Wetland & Aquatic Flora (Cattails, Water Lilies, Kelp)
        // =====================================================================
        inline FloraBuildResult buildCattailCluster(int stalkCount = 9, uint32_t seed = 4102u,
                                                    LodLevel lod = LodLevel::LOD0) {
            FloraBuildResult result{};
            Math::Rng rng(seed);
            const int count = (lod == LodLevel::LOD0) ? stalkCount : std::max(4, stalkCount * 2 / 3);

            auto bladeProf = [](float tv) -> float {
                return std::pow(1.0f - tv * 0.92f, 0.55f);
            };

            for (int i = 0; i < count; ++i) {
                const float yaw = static_cast<float>(i) * kGoldenAngleRad + rng.range(-0.3f, 0.3f);
                const float r = rng.range(0.03f, 0.32f);
                const glm::vec3 base(std::cos(yaw) * r, -0.06f, std::sin(yaw) * r);
                const float h = rng.range(1.35f, 2.05f);
                const glm::vec3 dir = glm::normalize(glm::vec3(std::cos(yaw) * 0.14f, 1.0f, std::sin(yaw) * 0.14f));

                BranchRecord stalk = TreeGrammar::buildBranchSpine(
                    base, dir, h, 0.018f, 0.011f, 5, -0.06f, 0.12f, 0.05f, -1, 0.0f, 0, rng);
                const int32_t bIdx = static_cast<int32_t>(result.branches.size());
                result.branches.push_back(std::move(stalk));

                SplineTube::TubeSculptParams sp{};
                sp.radialSides = 5;
                sp.capBase = true;
                sp.capTip = true;
                sp.adaptiveSubdiv = false;
                sp.baseColor = glm::vec4(0.18f, 0.38f, 0.12f, 1.0f);
                sp.tipColor  = glm::vec4(0.32f, 0.54f, 0.18f, 1.0f);
                sp.branchIndex = bIdx;
                sp.hierarchyDepth = 0;
                sp.macroWindTip = 0.72f;
                SplineTube::sweepBranchTube(result.woodMesh, &result.woodSkinHints, result.branches[bIdx].spine, sp);

                // Velvety dark-brown cylindrical cattail spike on ~70% of stalks
                if (i % 3 != 2) {
                    glm::vec3 sStart, sEnd, tanA, tanB;
                    float rad = 0.015f;
                    TreeGrammar::sampleBranchSpine(result.branches[bIdx], 0.72f, sStart, tanA, rad);
                    TreeGrammar::sampleBranchSpine(result.branches[bIdx], 0.88f, sEnd, tanB, rad);
                    std::vector<BranchSpineNode> spikeSpine = {
                        {sStart, tanA, 0.026f, 0.0f, 0.0f},
                        {glm::mix(sStart, sEnd, 0.20f), tanA, 0.036f, 0.05f, 0.20f},
                        {glm::mix(sStart, sEnd, 0.80f), tanB, 0.036f, 0.20f, 0.80f},
                        {sEnd, tanB, 0.022f, 0.25f, 1.0f}
                    };
                    SplineTube::TubeSculptParams cp = sp;
                    cp.radialSides = 7;
                    cp.baseColor = glm::vec4(0.28f, 0.15f, 0.07f, 1.0f);
                    cp.tipColor  = glm::vec4(0.36f, 0.20f, 0.10f, 1.0f);
                    cp.macroWindBase = 0.55f;
                    cp.macroWindTip  = 0.70f;
                    SplineTube::sweepBranchTube(result.woodMesh, &result.woodSkinHints, spikeSpine, cp);
                }

                // 2 tall sheathing sword-like marsh blades per stalk
                for (int b = 0; b < 2; ++b) {
                    const float ba = yaw + (b == 0 ? 0.6f : -0.6f) + rng.range(-0.25f, 0.25f);
                    const glm::vec3 bFwd = glm::normalize(glm::vec3(std::cos(ba) * 0.34f, 1.0f, std::sin(ba) * 0.34f));
                    Detail::appendSculptedBlade(
                        result.foliageMesh, &result.foliageSkinHints,
                        base + glm::vec3(0.0f, 0.04f, 0.0f), bFwd, glm::vec3(std::cos(ba), 0.2f, std::sin(ba)),
                        h * rng.range(0.68f, 0.92f), 0.048f, h * 0.24f, 0.012f,
                        2, 5, glm::vec3(0.16f, 0.36f, 0.12f), glm::vec3(0.42f, 0.62f, 0.20f),
                        bladeProf, VertexSkinHint{bIdx, 0.5f, 1, 0.80f, 0.6f}, true);
                }
            }

            result.computeBounds();
            return result;
        }

        inline FloraBuildResult buildWaterLilyPatch(int padCount = 7, uint32_t seed = 4105u,
                                                    LodLevel lod = LodLevel::LOD0) {
            FloraBuildResult result{};
            Math::Rng rng(seed);
            const int count = (lod == LodLevel::LOD0) ? padCount : std::max(4, padCount * 2 / 3);
            const int segs = (lod == LodLevel::LOD0) ? 16 : 10;

            BranchRecord root{};
            root.parentBranch = -1;
            root.spine = {
                BranchSpineNode{{0.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, 0.05f, 0.0f, 0.0f},
                BranchSpineNode{{0.0f, 0.05f, 0.0f}, {0.0f, 1.0f, 0.0f}, 0.05f, 0.05f, 1.0f}
            };
            result.branches.push_back(root);

            for (int p = 0; p < count; ++p) {
                const float angle = static_cast<float>(p) * kGoldenAngleRad + rng.range(-0.3f, 0.3f);
                const float dist = (p == 0) ? 0.0f : rng.range(0.28f, 0.92f);
                const float padR = rng.range(0.18f, 0.32f);
                const float notchYaw = rng.range(0.0f, kTwoPi);
                const glm::vec3 center(std::cos(angle) * dist, 0.012f + 0.004f * static_cast<float>(p % 3), std::sin(angle) * dist);

                const glm::vec4 cCenter(0.16f, 0.42f, 0.14f, 1.0f);
                const glm::vec4 cRim   (0.28f, 0.56f, 0.20f, 1.0f);
                const float notchHalf = 0.26f; // Classic V-notch cutout in lily pad

                for (int s = 0; s < segs; ++s) {
                    const float f0 = static_cast<float>(s) / static_cast<float>(segs);
                    const float f1 = static_cast<float>(s + 1) / static_cast<float>(segs);
                    const float a0 = notchYaw + notchHalf + f0 * (kTwoPi - 2.0f * notchHalf);
                    const float a1 = notchYaw + notchHalf + f1 * (kTwoPi - 2.0f * notchHalf);
                    const glm::vec3 rim0 = center + glm::vec3(std::cos(a0) * padR, 0.008f, std::sin(a0) * padR);
                    const glm::vec3 rim1 = center + glm::vec3(std::cos(a1) * padR, 0.008f, std::sin(a1) * padR);
                    const glm::vec3 nUp(0.0f, 1.0f, 0.0f);
                    Math::appendOrientedTri(result.woodMesh, center, nUp, cCenter, {0.5f, 0.5f},
                                            rim0, nUp, cRim, {0.5f + 0.5f * std::cos(a0), 0.5f + 0.5f * std::sin(a0)},
                                            rim1, nUp, cRim, {0.5f + 0.5f * std::cos(a1), 0.5f + 0.5f * std::sin(a1)}, nUp);
                    for (int k = 0; k < 3; ++k) result.woodSkinHints.push_back(VertexSkinHint{0, 0.2f, 0, 0.08f, 0.0f});
                }

                // Multi-ring lotus blossom on ~40% of pads
                if (p == 0 || (p % 3 == 1)) {
                    const glm::vec3 bBase = center + glm::vec3(0.0f, 0.015f, 0.0f);
                    const glm::vec3 bCol = (p % 2 == 0) ? glm::vec3(0.96f, 0.72f, 0.84f) : glm::vec3(0.98f, 0.96f, 0.92f);
                    const glm::vec3 bTip = glm::vec3(1.0f, 0.94f, 0.98f);
                    Detail::appendWatertightSphere(
                        result.woodMesh, &result.woodSkinHints,
                        bBase + glm::vec3(0.0f, 0.022f, 0.0f), glm::vec3(0.028f, 0.022f, 0.028f),
                        3, 6, glm::vec4(0.94f, 0.74f, 0.12f, 1.0f), glm::vec4(1.0f, 0.88f, 0.24f, 1.0f),
                        VertexSkinHint{0, 0.5f, 1, 0.12f, 0.2f});

                    for (int ring = 0; ring < 2; ++ring) {
                        const int pCount = (ring == 0) ? 8 : 6;
                        const float pLen = (ring == 0) ? 0.11f : 0.085f;
                        const float pUp  = (ring == 0) ? 0.35f : 0.82f;
                        for (int k = 0; k < pCount; ++k) {
                            const float pa = (static_cast<float>(k) / static_cast<float>(pCount)) * kTwoPi + ring * 0.4f;
                            const glm::vec3 pDir = glm::normalize(glm::vec3(std::cos(pa), pUp, std::sin(pa)));
                            Detail::appendFlowerPetal(
                                result.woodMesh, &result.woodSkinHints,
                                bBase, pDir, glm::vec3(0.0f, 1.0f, 0.0f),
                                pLen, pLen * 0.44f, bCol, bTip,
                                VertexSkinHint{0, 0.6f, 1, 0.12f, 0.3f});
                        }
                    }
                }
            }

            result.computeBounds();
            return result;
        }

        inline FloraBuildResult buildKelpCluster(int ribbonCount = 6, float height = 2.6f,
                                                 uint32_t seed = 4108u, LodLevel lod = LodLevel::LOD0) {
            FloraBuildResult result{};
            Math::Rng rng(seed);
            const int count = (lod == LodLevel::LOD0) ? ribbonCount : std::max(3, ribbonCount / 2);
            const int segs = (lod == LodLevel::LOD0) ? 10 : 6;

            BranchRecord root{};
            root.parentBranch = -1;
            root.spine = {
                BranchSpineNode{{0.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, 0.04f, 0.0f, 0.0f},
                BranchSpineNode{{0.0f, height, 0.0f}, {0.0f, 1.0f, 0.0f}, 0.02f, height, 1.0f}
            };
            result.branches.push_back(root);

            for (int i = 0; i < count; ++i) {
                const float yaw = static_cast<float>(i) * kGoldenAngleRad + rng.range(-0.3f, 0.3f);
                const float r = rng.range(0.02f, 0.22f);
                const float h = height * rng.range(0.68f, 1.12f);
                const float maxW = rng.range(0.10f, 0.16f);
                const float phase = rng.range(0.0f, kTwoPi);
                const glm::vec3 origin(std::cos(yaw) * r, 0.0f, std::sin(yaw) * r);
                const glm::vec3 right(std::cos(yaw), 0.0f, std::sin(yaw));
                const glm::vec3 fwd(-std::sin(yaw), 0.0f, std::cos(yaw));

                const uint32_t base = static_cast<uint32_t>(result.foliageMesh.vertices.size());
                for (int k = 0; k <= segs; ++k) {
                    const float tv = static_cast<float>(k) / static_cast<float>(segs);
                    const float wave = std::sin(tv * 7.5f + phase) * (0.14f * tv);
                    const float twist = tv * 2.2f + phase;
                    const float w = maxW * std::sin(std::pow(tv, 0.65f) * kPi + 0.15f);
                    const glm::vec3 center = origin + glm::vec3(0.0f, tv * h, 0.0f) + fwd * wave;
                    const glm::vec3 sideDir = right * std::cos(twist) + fwd * std::sin(twist);
                    const glm::vec3 n = glm::normalize(glm::cross(sideDir, glm::vec3(0.0f, 1.0f, 0.0f)));
                    const glm::vec4 col(glm::mix(glm::vec3(0.10f, 0.26f, 0.14f), glm::vec3(0.32f, 0.56f, 0.22f), tv), 1.0f);

                    result.foliageMesh.vertices.push_back({center - sideDir * (w * 0.5f), n, col, {0.0f, tv}});
                    result.foliageMesh.vertices.push_back({center + sideDir * (w * 0.5f), n, col, {1.0f, tv}});
                    result.foliageSkinHints.push_back(VertexSkinHint{0, tv, 1, tv, tv});
                    result.foliageSkinHints.push_back(VertexSkinHint{0, tv, 1, tv, tv});
                }
                for (int k = 0; k < segs; ++k) {
                    const uint32_t r0 = base + static_cast<uint32_t>(k * 2);
                    const uint32_t r1 = base + static_cast<uint32_t>((k + 1) * 2);
                    const glm::vec3 n = result.foliageMesh.vertices[r0].normal;
                    Math::emitCwTriIndices(result.foliageMesh, r0, r0 + 1u, r1, n);
                    Math::emitCwTriIndices(result.foliageMesh, r0 + 1u, r1 + 1u, r1, n);
                }
            }

            result.computeBounds();
            return result;
        }

        // =====================================================================
        // Sub-Phase 4.4C: Fungi & Forest Floor Detritus
        // =====================================================================
        inline FloraBuildResult buildToadstoolCluster(int count = 5,
                                                      const glm::vec3& capColor = glm::vec3(0.76f, 0.16f, 0.11f),
                                                      uint32_t seed = 4110u,
                                                      LodLevel lod = LodLevel::LOD0) {
            FloraBuildResult result{};
            Math::Rng rng(seed);
            const int n = (lod == LodLevel::LOD0) ? count : std::max(2, count * 2 / 3);
            const int capSides = (lod == LodLevel::LOD0) ? 10 : 7;

            for (int i = 0; i < n; ++i) {
                const float yaw = static_cast<float>(i) * kGoldenAngleRad + rng.range(-0.4f, 0.4f);
                const float dist = (i == 0) ? 0.0f : rng.range(0.08f, 0.24f);
                const float sc = (i == 0) ? 1.0f : rng.range(0.52f, 0.88f);
                const glm::vec3 basePos(std::cos(yaw) * dist, -0.02f, std::sin(yaw) * dist);
                const glm::vec3 dir = glm::normalize(glm::vec3(std::cos(yaw) * 0.24f, 1.0f, std::sin(yaw) * 0.24f));

                BranchRecord stem = TreeGrammar::buildBranchSpine(
                    basePos, dir, 0.26f * sc, 0.036f * sc, 0.022f * sc, 4, 0.30f, 0.0f, 0.12f, -1, 0.0f, 0, rng);
                const int32_t bIdx = static_cast<int32_t>(result.branches.size());
                result.branches.push_back(std::move(stem));

                SplineTube::TubeSculptParams sp{};
                sp.radialSides = (lod == LodLevel::LOD0) ? 7 : 5;
                sp.capBase = true;
                sp.capTip = true;
                sp.adaptiveSubdiv = false;
                sp.rootFlareAmp = 0.22f;
                sp.baseColor = glm::vec4(0.78f, 0.72f, 0.62f, 1.0f);
                sp.tipColor  = glm::vec4(0.92f, 0.88f, 0.78f, 1.0f);
                sp.branchIndex = bIdx;
                SplineTube::sweepBranchTube(result.woodMesh, &result.woodSkinHints, result.branches[bIdx].spine, sp);

                // Watertight closed domed cap with recessed underside gills
                const auto& tip = result.branches[bIdx].spine.back();
                const glm::vec3 up = glm::normalize(tip.tangent);
                glm::vec3 rA, rB;
                Detail::buildOrthonormalBasis(up, rA, rB);

                const float capR = 0.145f * sc;
                const float capH = 0.105f * sc;
                const uint32_t apexIdx = static_cast<uint32_t>(result.woodMesh.vertices.size());
                const VertexSkinHint hint{bIdx, 1.0f, 0, 0.08f, 0.0f};
                result.woodMesh.vertices.push_back({tip.position + up * capH, up, glm::vec4(capColor * 1.12f, 1.0f), {0.5f, 0.5f}});
                result.woodSkinHints.push_back(hint);

                const uint32_t midRing = static_cast<uint32_t>(result.woodMesh.vertices.size());
                for (int s = 0; s < capSides; ++s) {
                    const float a = (static_cast<float>(s) / static_cast<float>(capSides)) * kTwoPi;
                    const glm::vec3 d = std::cos(a) * rA + std::sin(a) * rB;
                    result.woodMesh.vertices.push_back({
                        tip.position + d * (capR * 0.68f) + up * (capH * 0.62f),
                        glm::normalize(d * 0.6f + up * 0.8f),
                        glm::vec4(capColor, 1.0f), {0.5f + 0.3f * std::cos(a), 0.5f + 0.3f * std::sin(a)}});
                    result.woodSkinHints.push_back(hint);
                }

                const uint32_t rimRing = static_cast<uint32_t>(result.woodMesh.vertices.size());
                for (int s = 0; s < capSides; ++s) {
                    const float a = (static_cast<float>(s) / static_cast<float>(capSides)) * kTwoPi;
                    const glm::vec3 d = std::cos(a) * rA + std::sin(a) * rB;
                    result.woodMesh.vertices.push_back({
                        tip.position + d * capR - up * (capH * 0.08f),
                        glm::normalize(d * 0.90f + up * 0.30f),
                        glm::vec4(capColor * 0.82f, 1.0f), {0.5f + 0.5f * std::cos(a), 0.5f + 0.5f * std::sin(a)}});
                    result.woodSkinHints.push_back(hint);
                }

                const uint32_t gillCenter = static_cast<uint32_t>(result.woodMesh.vertices.size());
                result.woodMesh.vertices.push_back({tip.position - up * (capH * 0.02f), -up, glm::vec4(0.84f, 0.78f, 0.66f, 1.0f), {0.5f, 0.5f}});
                result.woodSkinHints.push_back(hint);

                for (int s = 0; s < capSides; ++s) {
                    const uint32_t ns = static_cast<uint32_t>((s + 1) % capSides);
                    const uint32_t m0 = midRing + static_cast<uint32_t>(s);
                    const uint32_t m1 = midRing + ns;
                    const uint32_t r0 = rimRing + static_cast<uint32_t>(s);
                    const uint32_t r1 = rimRing + ns;
                    Math::emitCwTriIndices(result.woodMesh, apexIdx, m0, m1, up);
                    const glm::vec3 hA = (result.woodMesh.vertices[m0].normal + result.woodMesh.vertices[r0].normal + result.woodMesh.vertices[r1].normal);
                    const glm::vec3 hB = (result.woodMesh.vertices[m0].normal + result.woodMesh.vertices[r1].normal + result.woodMesh.vertices[m1].normal);
                    Math::emitCwTriIndices(result.woodMesh, m0, r0, r1, hA);
                    Math::emitCwTriIndices(result.woodMesh, m0, r1, m1, hB);
                    Math::emitCwTriIndices(result.woodMesh, gillCenter, r1, r0, -up);
                }
            }

            result.computeBounds();
            return result;
        }

        // Tiered bracket / shelf polypores (extends along +Z from bark at z = 0)
        inline FloraBuildResult buildShelfPolyporeCluster(int shelfCount = 6, uint32_t seed = 4112u,
                                                          LodLevel lod = LodLevel::LOD0) {
            FloraBuildResult result{};
            Math::Rng rng(seed);
            const int count = (lod == LodLevel::LOD0) ? shelfCount : std::max(3, shelfCount / 2);
            const int arcSegs = (lod == LodLevel::LOD0) ? 10 : 7;

            BranchRecord root{};
            root.parentBranch = -1;
            root.spine = {
                BranchSpineNode{{0.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, 0.05f, 0.0f, 0.0f},
                BranchSpineNode{{0.0f, 0.4f, 0.0f}, {0.0f, 1.0f, 0.0f}, 0.05f, 0.4f, 1.0f}
            };
            result.branches.push_back(root);

            for (int i = 0; i < count; ++i) {
                const float frac = static_cast<float>(i) / static_cast<float>(std::max(count - 1, 1));
                const float xOff = rng.range(-0.22f, 0.22f);
                const float yOff = frac * 0.42f + rng.range(-0.04f, 0.04f);
                const float rad  = rng.range(0.11f, 0.24f) * (1.15f - 0.35f * frac);
                const float thick = rad * 0.24f;
                const glm::vec3 base(xOff, yOff, -0.02f);

                // Watertight fan-shaped shelf bracket
                const uint32_t topHub = static_cast<uint32_t>(result.woodMesh.vertices.size());
                const VertexSkinHint hint{0, frac, 0, 0.02f, 0.0f};
                result.woodMesh.vertices.push_back({base + glm::vec3(0.0f, thick * 0.55f, 0.0f), {0.0f, 1.0f, 0.0f}, {0.42f, 0.24f, 0.12f, 1.0f}, {0.5f, 0.0f}});
                result.woodSkinHints.push_back(hint);

                const uint32_t botHub = static_cast<uint32_t>(result.woodMesh.vertices.size());
                result.woodMesh.vertices.push_back({base - glm::vec3(0.0f, thick * 0.45f, 0.0f), {0.0f, -1.0f, 0.0f}, {0.86f, 0.80f, 0.66f, 1.0f}, {0.5f, 0.0f}});
                result.woodSkinHints.push_back(hint);

                const uint32_t rimStart = static_cast<uint32_t>(result.woodMesh.vertices.size());
                for (int s = 0; s <= arcSegs; ++s) {
                    const float f = static_cast<float>(s) / static_cast<float>(arcSegs);
                    const float a = -0.48f * kPi + f * 0.96f * kPi; // Semicircle projecting along +Z
                    const float ripple = 1.0f + 0.08f * std::sin(f * kPi * 5.0f + static_cast<float>(i));
                    const float rLocal = rad * ripple;
                    const glm::vec3 rimPt = base + glm::vec3(std::sin(a) * rLocal, 0.015f * std::sin(f * kPi), std::cos(a) * rLocal);
                    const glm::vec3 rimN = glm::normalize(glm::vec3(std::sin(a), 0.35f, std::cos(a)));
                    const glm::vec4 rimCol(0.84f, 0.62f, 0.32f, 1.0f); // Pale outer growth band
                    result.woodMesh.vertices.push_back({rimPt, rimN, rimCol, {f, 1.0f}});
                    result.woodSkinHints.push_back(hint);
                }

                for (int s = 0; s < arcSegs; ++s) {
                    const uint32_t r0 = rimStart + static_cast<uint32_t>(s);
                    const uint32_t r1 = rimStart + static_cast<uint32_t>(s + 1);
                    Math::emitCwTriIndices(result.woodMesh, topHub, r0, r1, {0.0f, 1.0f, 0.0f});
                    Math::emitCwTriIndices(result.woodMesh, botHub, r1, r0, {0.0f, -1.0f, 0.0f});
                }
                // Close back edge at z = -0.02 so bracket is 100% watertight
                const uint32_t firstRim = rimStart;
                const uint32_t lastRim  = rimStart + static_cast<uint32_t>(arcSegs);
                Math::emitCwTriIndices(result.woodMesh, topHub, botHub, firstRim, {0.0f, 0.0f, -1.0f});
                Math::emitCwTriIndices(result.woodMesh, topHub, lastRim, botHub, {0.0f, 0.0f, -1.0f});
            }

            result.computeBounds();
            return result;
        }

        // Watertight organic mossy cushion mound
        inline FloraBuildResult buildMossCushion(float radius = 0.65f, float height = 0.24f,
                                                 uint32_t seed = 4115u, LodLevel lod = LodLevel::LOD0) {
            FloraBuildResult result{};
            const int rings = (lod == LodLevel::LOD0) ? 6 : 4;
            const int sectors = (lod == LodLevel::LOD0) ? 14 : 9;

            BranchRecord root{};
            root.parentBranch = -1;
            root.spine = {
                BranchSpineNode{{0.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, radius, 0.0f, 0.0f},
                BranchSpineNode{{0.0f, height, 0.0f}, {0.0f, 1.0f, 0.0f}, radius * 0.5f, height, 1.0f}
            };
            result.branches.push_back(root);

            const VertexSkinHint hint{0, 0.0f, 0, 0.0f, 0.0f};
            const uint32_t botIdx = static_cast<uint32_t>(result.woodMesh.vertices.size());
            result.woodMesh.vertices.push_back({{0.0f, -0.04f, 0.0f}, {0.0f, -1.0f, 0.0f}, {0.14f, 0.26f, 0.09f, 1.0f}, {0.5f, 0.5f}});
            result.woodSkinHints.push_back(hint);

            const uint32_t firstRing = static_cast<uint32_t>(result.woodMesh.vertices.size());
            for (int r = 1; r < rings; ++r) {
                const float v = static_cast<float>(r) / static_cast<float>(rings);
                const float phi = v * 0.5f * kPi;
                const float radScale = std::cos(phi);
                const float yBase = std::sin(phi) * height;
                for (int s = 0; s < sectors; ++s) {
                    const float u = static_cast<float>(s) / static_cast<float>(sectors);
                    const float theta = u * kTwoPi;
                    const glm::vec3 dir(std::cos(theta) * radScale, std::sin(phi), std::sin(theta) * radScale);
                    const float lump = 1.0f + 0.18f * Math::fbm3(dir * 2.8f, 3, seed);
                    const glm::vec3 p(std::cos(theta) * radScale * radius * lump,
                                      (r == 1 ? -0.03f : yBase * lump),
                                      std::sin(theta) * radScale * radius * lump);
                    const glm::vec3 n = glm::normalize(glm::vec3(p.x / std::max(radius, 0.1f), std::max(0.25f, p.y / std::max(height, 0.05f)), p.z / std::max(radius, 0.1f)));
                    const glm::vec3 col = glm::mix(glm::vec3(0.16f, 0.30f, 0.10f), glm::vec3(0.42f, 0.64f, 0.18f), Math::smoothstep(0.0f, 1.0f, v));
                    result.woodMesh.vertices.push_back({p, n, glm::vec4(col, 1.0f), {u, v}});
                    result.woodSkinHints.push_back(hint);
                }
            }

            const uint32_t topIdx = static_cast<uint32_t>(result.woodMesh.vertices.size());
            const float topLump = 1.0f + 0.12f * Math::fbm3(glm::vec3(0.0f, 2.8f, 0.0f), 3, seed);
            result.woodMesh.vertices.push_back({{0.0f, height * topLump, 0.0f}, {0.0f, 1.0f, 0.0f}, {0.46f, 0.68f, 0.20f, 1.0f}, {0.5f, 1.0f}});
            result.woodSkinHints.push_back(hint);

            for (int s = 0; s < sectors; ++s) {
                const uint32_t i0 = firstRing + static_cast<uint32_t>(s);
                const uint32_t i1 = firstRing + static_cast<uint32_t>((s + 1) % sectors);
                Math::emitCwTriIndices(result.woodMesh, botIdx, i0, i1, {0.0f, -1.0f, 0.0f});
            }
            for (int r = 0; r < rings - 2; ++r) {
                const uint32_t r0 = firstRing + static_cast<uint32_t>(r * sectors);
                const uint32_t r1 = firstRing + static_cast<uint32_t>((r + 1) * sectors);
                for (int s = 0; s < sectors; ++s) {
                    const uint32_t ns = static_cast<uint32_t>((s + 1) % sectors);
                    const uint32_t a = r0 + static_cast<uint32_t>(s), b = r0 + ns;
                    const uint32_t c = r1 + static_cast<uint32_t>(s), d = r1 + ns;
                    const glm::vec3 hA = result.woodMesh.vertices[a].normal + result.woodMesh.vertices[b].normal + result.woodMesh.vertices[c].normal;
                    const glm::vec3 hB = result.woodMesh.vertices[b].normal + result.woodMesh.vertices[d].normal + result.woodMesh.vertices[c].normal;
                    Math::emitCwTriIndices(result.woodMesh, a, b, c, hA);
                    Math::emitCwTriIndices(result.woodMesh, b, d, c, hB);
                }
            }
            const uint32_t lastRing = firstRing + static_cast<uint32_t>((rings - 2) * sectors);
            for (int s = 0; s < sectors; ++s) {
                const uint32_t i0 = lastRing + static_cast<uint32_t>(s);
                const uint32_t i1 = lastRing + static_cast<uint32_t>((s + 1) % sectors);
                Math::emitCwTriIndices(result.woodMesh, topIdx, i1, i0, {0.0f, 1.0f, 0.0f});
            }

            result.computeBounds();
            return result;
        }

        // =====================================================================
        // Sub-Phase 4.4D: Arid & Desert Plants (Saguaro, Prickly Pear, Sagebrush)
        // =====================================================================
        inline FloraBuildResult buildSaguaroCactus(float height = 3.8f, int armCount = 3,
                                                   uint32_t seed = 4120u, LodLevel lod = LodLevel::LOD0) {
            FloraBuildResult result{};
            Math::Rng rng(seed);
            const int sides = (lod == LodLevel::LOD0) ? 14 : 10;

            // Main fluted columnar trunk
            BranchRecord trunk{};
            trunk.parentBranch = -1;
            trunk.depth = 0;
            constexpr int tSegs = 9;
            float arc = 0.0f;
            for (int k = 0; k <= tSegs; ++k) {
                const float t = static_cast<float>(k) / static_cast<float>(tSegs);
                const float y = -0.18f + t * (height + 0.18f);
                const float r = 0.24f * (0.88f + 0.18f * std::sin(t * kPi)) * (t > 0.90f ? (1.0f - (t - 0.90f) * 3.5f) : 1.0f);
                const glm::vec3 p(std::sin(t * 2.2f) * 0.04f, y, std::cos(t * 1.9f) * 0.03f);
                if (k > 0) arc += glm::length(p - trunk.spine.back().position);
                trunk.spine.push_back(BranchSpineNode{p, {0.0f, 1.0f, 0.0f}, std::max(r, 0.09f), arc, t});
            }
            trunk.totalLength = arc;
            trunk.baseRadius = 0.24f;
            result.branches.push_back(std::move(trunk));

            SplineTube::TubeSculptParams tp{};
            tp.radialSides = sides;
            tp.capBase = true;
            tp.capTip = true;
            tp.adaptiveSubdiv = false;
            tp.rootButtressCount = (lod == LodLevel::LOD0) ? 10 : 7; // Cactus vertical pleats/ribs!
            tp.rootButtressAmp = 0.14f;
            tp.baseColor = glm::vec4(0.24f, 0.42f, 0.20f, 1.0f);
            tp.tipColor  = glm::vec4(0.36f, 0.56f, 0.26f, 1.0f);
            tp.branchIndex = 0;
            tp.hierarchyDepth = 0;
            tp.macroWindTip = 0.06f;
            SplineTube::sweepBranchTube(result.woodMesh, &result.woodSkinHints, result.branches[0].spine, tp);

            // Curved upward-turning Saguaro arms
            for (int a = 0; a < armCount; ++a) {
                const float attachT = glm::mix(0.36f, 0.62f, static_cast<float>(a) / static_cast<float>(std::max(armCount, 1)))
                                    + rng.range(-0.04f, 0.04f);
                glm::vec3 attachP, attachTan;
                float parentR = 0.22f;
                TreeGrammar::sampleBranchSpine(result.branches[0], attachT, attachP, attachTan, parentR);
                const float yaw = static_cast<float>(a) * kGoldenAngleRad + rng.range(-0.4f, 0.4f);
                const glm::vec3 outDir(std::cos(yaw), 0.0f, std::sin(yaw));
                const float outReach = rng.range(0.55f, 0.85f);
                const float upLen = rng.range(0.95f, 1.65f);

                BranchRecord arm{};
                arm.parentBranch = 0;
                arm.parentAttachT = attachT;
                arm.depth = 1;
                constexpr int aSegs = 8;
                float aArc = 0.0f;
                for (int k = 0; k <= aSegs; ++k) {
                    const float t = static_cast<float>(k) / static_cast<float>(aSegs);
                    glm::vec3 p{};
                    if (t < 0.40f) {
                        // Elbow curving smoothly outward then upward
                        const float et = t / 0.40f;
                        const float ang = et * 0.5f * kPi;
                        p = attachP + outDir * (std::sin(ang) * outReach) + glm::vec3(0.0f, (1.0f - std::cos(ang)) * (outReach * 0.65f), 0.0f);
                    } else {
                        const float ut = (t - 0.40f) / 0.60f;
                        p = attachP + outDir * outReach + glm::vec3(0.0f, outReach * 0.65f + ut * upLen, 0.0f);
                    }
                    const float r = 0.165f * (t < 0.15f ? 0.78f : (t > 0.88f ? 0.70f : 1.0f));
                    if (k > 0) aArc += glm::length(p - arm.spine.back().position);
                    arm.spine.push_back(BranchSpineNode{p, {0.0f, 1.0f, 0.0f}, r, aArc, t});
                }
                for (size_t k = 0; k < arm.spine.size(); ++k) {
                    const glm::vec3 pA = arm.spine[k > 0 ? k - 1 : 0].position;
                    const glm::vec3 pB = arm.spine[k + 1 < arm.spine.size() ? k + 1 : k].position;
                    const glm::vec3 d = pB - pA;
                    arm.spine[k].tangent = (glm::length(d) > 1e-5f) ? glm::normalize(d) : glm::vec3(0.0f, 1.0f, 0.0f);
                }
                const int32_t bIdx = static_cast<int32_t>(result.branches.size());
                result.branches.push_back(std::move(arm));

                SplineTube::TubeSculptParams ap = tp;
                ap.radialSides = std::max(8, sides - 2);
                ap.branchIndex = bIdx;
                ap.hierarchyDepth = 1;
                SplineTube::sweepBranchTube(result.woodMesh, &result.woodSkinHints, result.branches[bIdx].spine, ap);
            }

            result.computeBounds();
            return result;
        }

        // Segmented Prickly Pear cactus (watertight flattened cladode pads + desert blossoms)
        inline FloraBuildResult buildPricklyPear(int padCount = 9, uint32_t seed = 4122u,
                                                 LodLevel lod = LodLevel::LOD0) {
            FloraBuildResult result{};
            Math::Rng rng(seed);
            const int targetPads = (lod == LodLevel::LOD0) ? padCount : std::max(4, padCount * 2 / 3);

            BranchRecord root{};
            root.parentBranch = -1;
            root.spine = {
                BranchSpineNode{{0.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, 0.08f, 0.0f, 0.0f},
                BranchSpineNode{{0.0f, 0.5f, 0.0f}, {0.0f, 1.0f, 0.0f}, 0.06f, 0.5f, 1.0f}
            };
            result.branches.push_back(root);

            struct PadNode {
                glm::vec3 topCenter;
                float yaw;
                int depth;
            };
            std::vector<PadNode> frontier;

            auto emitPad = [&](const glm::vec3& basePos, float yaw, float tilt, float h, float w, float thick, int depth) {
                const glm::vec3 upDir = glm::normalize(glm::vec3(std::cos(yaw) * std::sin(tilt), std::cos(tilt), std::sin(yaw) * std::sin(tilt)));
                const glm::vec3 center = basePos + upDir * (h * 0.48f);
                const glm::vec3 radii(w * 0.5f, h * 0.52f, thick * 0.5f);

                // Build rotated obovate cladode pad via watertight sphere deformed in local pad space
                const uint32_t startV = static_cast<uint32_t>(result.woodMesh.vertices.size());
                Detail::appendWatertightSphere(
                    result.woodMesh, &result.woodSkinHints,
                    glm::vec3(0.0f), radii, 5, 8,
                    glm::vec4(0.24f, 0.44f, 0.22f, 1.0f),
                    glm::vec4(0.40f, 0.62f, 0.30f, 1.0f),
                    VertexSkinHint{0, std::min(1.0f, depth * 0.35f), static_cast<uint8_t>(std::min(depth, 2)), 0.08f, 0.0f});

                const glm::vec3 side(-std::sin(yaw), 0.0f, std::cos(yaw));
                const glm::vec3 fwd = glm::normalize(glm::cross(upDir, side));
                const glm::vec3 orthoSide = glm::normalize(glm::cross(fwd, upDir));
                for (uint32_t vi = startV; vi < result.woodMesh.vertices.size(); ++vi) {
                    const glm::vec3 lp = result.woodMesh.vertices[vi].position;
                    const glm::vec3 ln = result.woodMesh.vertices[vi].normal;
                    result.woodMesh.vertices[vi].position = center + orthoSide * lp.x + upDir * lp.y + fwd * lp.z;
                    result.woodMesh.vertices[vi].normal   = glm::normalize(orthoSide * ln.x + upDir * ln.y + fwd * ln.z);
                }

                const glm::vec3 topPt = basePos + upDir * (h * 0.90f);
                frontier.push_back({topPt, yaw, depth});

                // Occasional yellow/coral desert blossom on top rim of outer pads
                if (depth >= 2 && rng.nextFloat() < 0.55f) {
                    Detail::appendWatertightSphere(
                        result.woodMesh, &result.woodSkinHints,
                        topPt + upDir * 0.03f, glm::vec3(0.038f, 0.032f, 0.038f), 3, 6,
                        glm::vec4(0.92f, 0.56f, 0.12f, 1.0f),
                        glm::vec4(1.00f, 0.84f, 0.22f, 1.0f),
                        VertexSkinHint{0, 1.0f, 2, 0.12f, 0.1f});
                }
            };

            // Base pad anchored in soil
            emitPad({0.0f, -0.04f, 0.0f}, rng.range(0.0f, kTwoPi), 0.10f, 0.38f, 0.28f, 0.065f, 0);

            int placed = 1;
            size_t cursor = 0;
            while (placed < targetPads && cursor < frontier.size()) {
                const PadNode parent = frontier[cursor++];
                const int children = rng.rangeInt(1, 2);
                for (int c = 0; c < children && placed < targetPads; ++c) {
                    const float cYaw = parent.yaw + (c == 0 ? 1.0f : -1.0f) * rng.range(0.45f, 1.35f);
                    const float tilt = rng.range(0.22f, 0.62f);
                    const float sc = rng.range(0.75f, 0.96f);
                    emitPad(parent.topCenter, cYaw, tilt, 0.32f * sc, 0.24f * sc, 0.055f * sc, parent.depth + 1);
                    ++placed;
                }
            }

            result.computeBounds();
            return result;
        }

        // Silvery-green gnarled arid sagebrush shrub
        inline FloraBuildResult buildSagebrush(uint32_t seed = 4125u, LodLevel lod = LodLevel::LOD0,
                                               bool emitBackface = false) {
            ShrubDesc d{};
            d.mode = ShrubGrowthMode::DomeBush;
            d.stemCount = 7;
            d.subBranchesPerStem = 2;
            d.heightMin = 0.65f;
            d.heightMax = 1.05f;
            d.spreadRadius = 0.95f;
            d.stemBaseRadius = 0.032f;
            d.stemTipRadius = 0.009f;
            d.cardWidth = 0.56f;
            d.cardLength = 0.62f;
            d.hasThorns = false;
            d.hasFruitsOrBlossoms = false;
            d.barkBaseColor = glm::vec3(0.42f, 0.38f, 0.34f);
            d.barkTipColor  = glm::vec3(0.56f, 0.52f, 0.46f);
            d.foliageInnerColor = glm::vec3(0.40f, 0.48f, 0.40f);
            d.foliageOuterColor = glm::vec3(0.72f, 0.80f, 0.68f);
            d.windStiffness = 0.45f;
            return buildShrub(d, seed, lod, emitBackface);
        }

    } // namespace Plants

} // namespace Flora
} // namespace Lu
