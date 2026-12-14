#pragma once

#include "FloraTypes.hpp"
#include "FloraSplineTube.hpp"
#include "FloraFoliageCards.hpp"
#include "FloraTreeGrammar.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace Lu {
namespace Flora {
namespace Species {

    // =========================================================================
    // 1. TREE SPECIES DESCRIPTORS & BUILDERS
    // =========================================================================

    inline TreeSpeciesDesc pineTreeDesc() {
        TreeSpeciesDesc d{};
        d.trunkHeight       = 9.8f;
        d.trunkBaseRadius   = 0.34f;
        d.trunkTipRadius    = 0.035f;
        d.trunkLean         = 0.05f;
        d.trunkCurveAmp     = 0.10f;
        d.rootFlareAmp      = 0.50f;
        d.rootButtressCount = 5;
        d.rootButtressAmp   = 0.18f;
        d.exposedRootCount  = 0;
        d.barkNoiseAmp      = 0.06f;
        d.trunkSegments     = 10;
        d.trunkRadialSides  = 9;
        d.maxDepth          = 2;
        d.envelope          = CrownEnvelope::Conical;

        // Level 1: Whorled slightly drooping conifer boughs
        auto& l1 = d.levels[1];
        l1.childCountMin  = 16;
        l1.childCountMax  = 20;
        l1.lengthRatioMin = 0.28f;
        l1.lengthRatioMax = 0.38f;
        l1.radiusRatio    = 0.34f;
        l1.tipRadiusRatio = 0.18f;
        l1.attachStartT   = 0.28f;
        l1.attachEndT     = 0.94f;
        l1.pitchDegMin    = 72.0f;
        l1.pitchDegMax    = 96.0f;
        l1.gravitropism   = -0.22f; // Drooping snow-bearing boughs
        l1.phototropism   = 0.15f;
        l1.curlStrength   = 0.06f;
        l1.spineSegments  = 5;
        l1.radialSides    = 5;
        l1.useWhorls      = true;
        l1.whorlCount     = 6;

        // Level 2: Lateral conifer sub-shoots
        auto& l2 = d.levels[2];
        l2.childCountMin  = 2;
        l2.childCountMax  = 4;
        l2.lengthRatioMin = 0.34f;
        l2.lengthRatioMax = 0.48f;
        l2.radiusRatio    = 0.48f;
        l2.tipRadiusRatio = 0.22f;
        l2.attachStartT   = 0.32f;
        l2.attachEndT     = 0.88f;
        l2.pitchDegMin    = 36.0f;
        l2.pitchDegMax    = 58.0f;
        l2.gravitropism   = 0.08f;
        l2.phototropism   = 0.12f;
        l2.curlStrength   = 0.05f;
        l2.spineSegments  = 3;
        l2.radialSides    = 4;

        d.foliageMinDepth = 1;
        d.cardsPerBranch  = 3;
        d.cardWidth       = 1.10f;
        d.cardLength      = 1.30f;
        d.cardArch        = 0.26f;
        d.cardVFold       = 0.14f;
        d.normalBlendToCrown = 0.55f;
        d.barkBaseColor   = glm::vec4(0.76f, 0.72f, 0.68f, 1.0f);
        d.barkTipColor    = glm::vec4(0.96f, 0.92f, 0.88f, 1.0f);
        d.foliageInnerAo  = glm::vec3(0.42f, 0.48f, 0.44f);
        d.foliageOuterSun = glm::vec3(1.02f, 1.06f, 0.98f);
        d.groundSkirtDepth   = 0.50f;
        d.deadLowerStubCount = 4;
        d.crossSectionOvality = 0.08f;
        d.helicalTwistRad    = 0.25f;
        d.knotCount          = 3;
        d.knotAmp            = 0.08f;
        return d;
    }

    inline TreeSpeciesDesc oakTreeDesc() {
        TreeSpeciesDesc d{};
        d.trunkHeight       = 5.8f;
        d.trunkBaseRadius   = 0.46f;
        d.trunkTipRadius    = 0.14f;
        d.trunkLean         = 0.10f;
        d.trunkCurveAmp     = 0.24f;
        d.rootFlareAmp      = 0.72f;
        d.rootButtressCount = 6;
        d.rootButtressAmp   = 0.28f;
        d.exposedRootCount  = 5;
        d.barkNoiseAmp      = 0.09f;
        d.trunkSegments     = 10;
        d.trunkRadialSides  = 11;
        d.maxDepth          = 3;
        d.envelope          = CrownEnvelope::BroadDome;

        // Level 1: Thick gnarled primary boughs
        auto& l1 = d.levels[1];
        l1.childCountMin  = 5;
        l1.childCountMax  = 7;
        l1.lengthRatioMin = 0.58f;
        l1.lengthRatioMax = 0.78f;
        l1.radiusRatio    = 0.56f;
        l1.tipRadiusRatio = 0.26f;
        l1.attachStartT   = 0.46f;
        l1.attachEndT     = 0.96f;
        l1.pitchDegMin    = 34.0f;
        l1.pitchDegMax    = 62.0f;
        l1.gravitropism   = 0.26f;
        l1.phototropism   = 0.28f;
        l1.curlStrength   = 0.22f;
        l1.spineSegments  = 6;
        l1.radialSides    = 7;

        // Level 2: Spreading secondary limbs
        auto& l2 = d.levels[2];
        l2.childCountMin  = 3;
        l2.childCountMax  = 4;
        l2.lengthRatioMin = 0.46f;
        l2.lengthRatioMax = 0.62f;
        l2.radiusRatio    = 0.54f;
        l2.tipRadiusRatio = 0.28f;
        l2.attachStartT   = 0.35f;
        l2.attachEndT     = 0.95f;
        l2.pitchDegMin    = 30.0f;
        l2.pitchDegMax    = 58.0f;
        l2.gravitropism   = 0.18f;
        l2.phototropism   = 0.22f;
        l2.curlStrength   = 0.16f;
        l2.spineSegments  = 4;
        l2.radialSides    = 5;

        // Level 3: Fine canopy twigs
        auto& l3 = d.levels[3];
        l3.childCountMin  = 2;
        l3.childCountMax  = 3;
        l3.lengthRatioMin = 0.38f;
        l3.lengthRatioMax = 0.54f;
        l3.radiusRatio    = 0.48f;
        l3.tipRadiusRatio = 0.30f;
        l3.attachStartT   = 0.45f;
        l3.attachEndT     = 0.96f;
        l3.pitchDegMin    = 25.0f;
        l3.pitchDegMax    = 52.0f;
        l3.gravitropism   = 0.12f;
        l3.phototropism   = 0.15f;
        l3.curlStrength   = 0.10f;
        l3.spineSegments  = 3;
        l3.radialSides    = 4;

        d.foliageMinDepth = 2;
        d.cardsPerBranch  = 2;
        d.cardWidth       = 1.25f;
        d.cardLength      = 1.35f;
        d.cardArch        = 0.22f;
        d.cardVFold       = 0.12f;
        d.normalBlendToCrown = 0.68f;
        d.barkBaseColor   = glm::vec4(0.72f, 0.70f, 0.66f, 1.0f);
        d.barkTipColor    = glm::vec4(0.95f, 0.94f, 0.90f, 1.0f);
        d.foliageInnerAo  = glm::vec3(0.45f, 0.50f, 0.42f);
        d.foliageOuterSun = glm::vec3(1.04f, 1.05f, 0.96f);
        d.groundSkirtDepth   = 0.55f;
        d.forkProbability    = 0.48f;
        d.forkMinT           = 0.48f;
        d.forkMaxT           = 0.76f;
        d.forkSpreadDeg      = 32.0f;
        d.pipeModelExponent  = 2.25f;
        d.crossSectionOvality = 0.16f;
        d.helicalTwistRad    = 0.45f;
        d.knotCount          = 3;
        d.knotAmp            = 0.12f;
        d.deadLowerStubCount = 2;
        return d;
    }

    inline TreeSpeciesDesc birchTreeDesc() {
        TreeSpeciesDesc d{};
        d.trunkHeight       = 7.6f;
        d.trunkBaseRadius   = 0.20f;
        d.trunkTipRadius    = 0.03f;
        d.trunkLean         = 0.11f;
        d.trunkCurveAmp     = 0.22f;
        d.rootFlareAmp      = 0.35f;
        d.rootButtressCount = 4;
        d.rootButtressAmp   = 0.14f;
        d.exposedRootCount  = 0;
        d.barkNoiseAmp      = 0.04f;
        d.trunkSegments     = 10;
        d.trunkRadialSides  = 8;
        d.maxDepth          = 2;
        d.envelope          = CrownEnvelope::SlenderVase;

        auto& l1 = d.levels[1];
        l1.childCountMin  = 8;
        l1.childCountMax  = 11;
        l1.lengthRatioMin = 0.32f;
        l1.lengthRatioMax = 0.46f;
        l1.radiusRatio    = 0.42f;
        l1.tipRadiusRatio = 0.16f;
        l1.attachStartT   = 0.42f;
        l1.attachEndT     = 0.96f;
        l1.pitchDegMin    = 26.0f;
        l1.pitchDegMax    = 48.0f;
        l1.gravitropism   = 0.12f;
        l1.phototropism   = 0.18f;
        l1.curlStrength   = 0.14f;
        l1.spineSegments  = 5;
        l1.radialSides    = 5;

        auto& l2 = d.levels[2];
        l2.childCountMin  = 2;
        l2.childCountMax  = 4;
        l2.lengthRatioMin = 0.40f;
        l2.lengthRatioMax = 0.55f;
        l2.radiusRatio    = 0.45f;
        l2.tipRadiusRatio = 0.20f;
        l2.attachStartT   = 0.38f;
        l2.attachEndT     = 0.95f;
        l2.pitchDegMin    = 28.0f;
        l2.pitchDegMax    = 54.0f;
        l2.gravitropism   = -0.24f; // Delicate drooping birch twigs
        l2.phototropism   = 0.10f;
        l2.curlStrength   = 0.10f;
        l2.spineSegments  = 4;
        l2.radialSides    = 4;

        d.foliageMinDepth = 2;
        d.cardsPerBranch  = 2;
        d.cardWidth       = 0.95f;
        d.cardLength      = 1.15f;
        d.cardArch        = 0.30f;
        d.cardVFold       = 0.09f;
        d.normalBlendToCrown = 0.65f;
        d.barkBaseColor   = glm::vec4(0.84f, 0.84f, 0.82f, 1.0f);
        d.barkTipColor    = glm::vec4(1.00f, 1.00f, 0.98f, 1.0f);
        d.foliageInnerAo  = glm::vec3(0.56f, 0.60f, 0.48f);
        d.foliageOuterSun = glm::vec3(1.06f, 1.06f, 0.94f);
        d.groundSkirtDepth = 0.45f;
        d.forkProbability  = 0.35f;
        d.forkSpreadDeg    = 24.0f;
        d.helicalTwistRad  = 0.20f;
        d.knotCount        = 2;
        d.knotAmp          = 0.06f;
        return d;
    }

    inline TreeSpeciesDesc elderWillowDesc() {
        TreeSpeciesDesc d{};
        d.trunkHeight       = 6.4f;
        d.trunkBaseRadius   = 0.52f;
        d.trunkTipRadius    = 0.16f;
        d.trunkLean         = 0.14f;
        d.trunkCurveAmp     = 0.30f;
        d.rootFlareAmp      = 0.80f;
        d.rootButtressCount = 7;
        d.rootButtressAmp   = 0.30f;
        d.exposedRootCount  = 6;
        d.barkNoiseAmp      = 0.10f;
        d.trunkSegments     = 10;
        d.trunkRadialSides  = 11;
        d.maxDepth          = 2;
        d.envelope          = CrownEnvelope::WeepingCascade;

        auto& l1 = d.levels[1];
        l1.childCountMin  = 6;
        l1.childCountMax  = 8;
        l1.lengthRatioMin = 0.62f;
        l1.lengthRatioMax = 0.82f;
        l1.radiusRatio    = 0.52f;
        l1.tipRadiusRatio = 0.22f;
        l1.attachStartT   = 0.52f;
        l1.attachEndT     = 0.97f;
        l1.pitchDegMin    = 36.0f;
        l1.pitchDegMax    = 66.0f;
        l1.gravitropism   = -0.18f; // Arching out then weeping down
        l1.phototropism   = 0.32f;
        l1.curlStrength   = 0.20f;
        l1.spineSegments  = 6;
        l1.radialSides    = 6;

        auto& l2 = d.levels[2];
        l2.childCountMin  = 4;
        l2.childCountMax  = 6;
        l2.lengthRatioMin = 0.45f;
        l2.lengthRatioMax = 0.65f;
        l2.radiusRatio    = 0.38f;
        l2.tipRadiusRatio = 0.18f;
        l2.attachStartT   = 0.35f;
        l2.attachEndT     = 0.98f;
        l2.pitchDegMin    = 40.0f;
        l2.pitchDegMax    = 75.0f;
        l2.gravitropism   = -0.95f; // Cascading willow tendrils!
        l2.phototropism   = 0.05f;
        l2.curlStrength   = 0.08f;
        l2.spineSegments  = 5;
        l2.radialSides    = 4;

        d.foliageMinDepth = 2;
        d.cardsPerBranch  = 3;
        d.cardWidth       = 0.90f;
        d.cardLength      = 1.55f;
        d.cardArch        = 0.42f;
        d.cardVFold       = 0.08f;
        d.normalBlendToCrown = 0.60f;
        d.barkBaseColor   = glm::vec4(0.68f, 0.66f, 0.62f, 1.0f);
        d.barkTipColor    = glm::vec4(0.92f, 0.90f, 0.86f, 1.0f);
        d.foliageInnerAo  = glm::vec3(0.42f, 0.52f, 0.44f);
        d.foliageOuterSun = glm::vec3(0.98f, 1.06f, 0.92f);
        d.groundSkirtDepth    = 0.58f;
        d.forkProbability     = 0.52f;
        d.forkSpreadDeg       = 34.0f;
        d.crossSectionOvality = 0.18f;
        d.helicalTwistRad     = 0.55f;
        d.knotCount           = 4;
        d.knotAmp             = 0.13f;
        d.hangingMossCount    = 8;
        return d;
    }

    // ---- Phase 2.4: 6 New AAA Tree Archetypes ----

    // 5. Alpine Snow-Spruce: Steep conical spire, dead lower stub whorls, heavily drooping boughs
    inline TreeSpeciesDesc alpineSpruceDesc() {
        TreeSpeciesDesc d = pineTreeDesc();
        d.trunkHeight       = 11.4f;
        d.trunkBaseRadius   = 0.36f;
        d.trunkTipRadius    = 0.025f;
        d.trunkLean         = 0.03f;
        d.trunkCurveAmp     = 0.08f;
        d.envelope          = CrownEnvelope::Conical;
        d.levels[1].childCountMin  = 20;
        d.levels[1].childCountMax  = 24;
        d.levels[1].attachStartT   = 0.22f;
        d.levels[1].pitchDegMin    = 82.0f;
        d.levels[1].pitchDegMax    = 108.0f;
        d.levels[1].gravitropism   = -0.45f; // Snow-laden drooping boughs
        d.levels[1].whorlCount     = 8;
        d.deadLowerStubCount       = 6;
        d.foliageInnerAo    = glm::vec3(0.34f, 0.42f, 0.42f);
        d.foliageOuterSun   = glm::vec3(0.90f, 0.98f, 0.96f);
        return d;
    }

    // 6. Wind-Swept Coastal Pine (Scots / Monterey): Bare gnarled trunk, asymmetric wind-flagged flat crown
    inline TreeSpeciesDesc coastalPineDesc() {
        TreeSpeciesDesc d = pineTreeDesc();
        d.trunkHeight       = 7.8f;
        d.trunkBaseRadius   = 0.32f;
        d.trunkTipRadius    = 0.08f;
        d.trunkLean         = 0.24f;
        d.trunkCurveAmp     = 0.34f;
        d.exposedRootCount  = 4;
        d.envelope          = CrownEnvelope::FlatUmbrella;
        d.windFlagDir       = glm::vec2(0.88f, 0.47f);
        d.windFlagStrength  = 0.65f;
        d.forkProbability   = 0.42f;
        d.forkMinT          = 0.58f;
        d.forkMaxT          = 0.84f;
        d.forkSpreadDeg     = 36.0f;
        d.levels[1].useWhorls      = false;
        d.levels[1].childCountMin  = 6;
        d.levels[1].childCountMax  = 9;
        d.levels[1].attachStartT   = 0.56f;
        d.levels[1].attachEndT     = 0.96f;
        d.levels[1].lengthRatioMin = 0.42f;
        d.levels[1].lengthRatioMax = 0.58f;
        d.levels[1].pitchDegMin    = 46.0f;
        d.levels[1].pitchDegMax    = 74.0f;
        d.levels[1].gravitropism   = 0.14f;
        d.levels[1].curlStrength   = 0.26f;
        d.deadLowerStubCount       = 5;
        d.barkBaseColor     = glm::vec4(0.68f, 0.52f, 0.42f, 1.0f);
        d.barkTipColor      = glm::vec4(0.90f, 0.72f, 0.56f, 1.0f);
        return d;
    }

    // 7. Ancient Redwood / Sequoia: Massive deeply fluted buttressed column, high canopy start
    inline TreeSpeciesDesc ancientRedwoodDesc() {
        TreeSpeciesDesc d = pineTreeDesc();
        d.trunkHeight       = 19.5f;
        d.trunkBaseRadius   = 1.05f;
        d.trunkTipRadius    = 0.12f;
        d.trunkLean         = 0.02f;
        d.trunkCurveAmp     = 0.06f;
        d.rootFlareAmp      = 0.85f;
        d.rootButtressCount = 8;
        d.rootButtressAmp   = 0.32f;
        d.exposedRootCount  = 6;
        d.barkNoiseAmp      = 0.11f;
        d.trunkSegments     = 14;
        d.trunkRadialSides  = 14;
        d.groundSkirtDepth  = 0.95f;
        d.envelope          = CrownEnvelope::ColumnarSpire;
        d.levels[1].childCountMin  = 18;
        d.levels[1].childCountMax  = 22;
        d.levels[1].attachStartT   = 0.52f; // Towering bare lower cathedral trunk
        d.levels[1].attachEndT     = 0.97f;
        d.levels[1].lengthRatioMin = 0.18f;
        d.levels[1].lengthRatioMax = 0.26f;
        d.levels[1].radiusRatio    = 0.26f;
        d.levels[1].gravitropism   = -0.18f;
        d.deadLowerStubCount       = 6;
        d.cardWidth         = 1.45f;
        d.cardLength        = 1.65f;
        d.barkBaseColor     = glm::vec4(0.58f, 0.34f, 0.26f, 1.0f);
        d.barkTipColor      = glm::vec4(0.76f, 0.48f, 0.36f, 1.0f);
        return d;
    }

    // 8. Multi-Stem Silver Birch Clump: 3 diverging curved white-bark trunks sharing a root mound
    inline TreeSpeciesDesc multiStemBirchDesc() {
        TreeSpeciesDesc d = birchTreeDesc();
        d.multiStemCount    = 3;
        d.trunkHeight       = 7.2f;
        d.trunkBaseRadius   = 0.17f;
        d.trunkLean         = 0.22f;
        d.trunkCurveAmp     = 0.26f;
        d.levels[1].childCountMin = 5;
        d.levels[1].childCountMax = 7;
        d.forkProbability   = 0.32f;
        return d;
    }

    // 9. Autumn Maple / Cherry Blossom: Sympodial vase-like forking with tiered cloud-like pads
    inline TreeSpeciesDesc autumnMapleDesc() {
        TreeSpeciesDesc d = oakTreeDesc();
        d.trunkHeight       = 5.4f;
        d.trunkBaseRadius   = 0.34f;
        d.trunkTipRadius    = 0.10f;
        d.rootFlareAmp      = 0.58f;
        d.exposedRootCount  = 4;
        d.envelope          = CrownEnvelope::SlenderVase;
        d.forkProbability   = 0.62f;
        d.forkMinT          = 0.38f;
        d.forkMaxT          = 0.72f;
        d.forkSpreadDeg     = 34.0f;
        d.levels[1].childCountMin  = 4;
        d.levels[1].childCountMax  = 6;
        d.levels[1].attachStartT   = 0.38f;
        d.levels[1].gravitropism   = 0.20f;
        d.levels[1].phototropism   = 0.32f;
        d.foliageInnerAo    = glm::vec3(0.52f, 0.20f, 0.12f); // Warm crimson/amber shadow
        d.foliageOuterSun   = glm::vec3(1.06f, 0.56f, 0.18f); // Sunlit autumn gold-red
        return d;
    }

    // 10. Dead Snag / Lightning-Struck Ancient Tree: Bare gnarled skeleton, zero foliage
    inline TreeSpeciesDesc deadSnagDesc() {
        TreeSpeciesDesc d = oakTreeDesc();
        d.trunkHeight       = 6.2f;
        d.trunkBaseRadius   = 0.44f;
        d.trunkTipRadius    = 0.16f;
        d.trunkCurveAmp     = 0.30f;
        d.maxDepth          = 2;
        d.forkProbability   = 0.55f;
        d.forkSpreadDeg     = 38.0f;
        d.levels[1].childCountMin  = 3;
        d.levels[1].childCountMax  = 5;
        d.levels[1].lengthRatioMin = 0.32f;
        d.levels[1].lengthRatioMax = 0.48f;
        d.levels[1].tipRadiusRatio = 0.32f; // Blunt broken limb tips
        d.levels[2].childCountMin  = 1;
        d.levels[2].childCountMax  = 3;
        d.deadLowerStubCount       = 5;
        d.emitFoliage              = false;
        d.barkBaseColor     = glm::vec4(0.52f, 0.50f, 0.47f, 1.0f);
        d.barkTipColor      = glm::vec4(0.76f, 0.74f, 0.70f, 1.0f);
        return d;
    }

    inline FloraBuildResult buildPineTree(uint32_t seed = 1001u, LodLevel lod = LodLevel::LOD0) {
        return TreeGrammar::buildTree(pineTreeDesc(), seed, lod);
    }
    inline FloraBuildResult buildOakTree(uint32_t seed = 2003u, LodLevel lod = LodLevel::LOD0) {
        return TreeGrammar::buildTree(oakTreeDesc(), seed, lod);
    }
    inline FloraBuildResult buildBirchTree(uint32_t seed = 3007u, LodLevel lod = LodLevel::LOD0) {
        return TreeGrammar::buildTree(birchTreeDesc(), seed, lod);
    }
    inline FloraBuildResult buildElderWillow(uint32_t seed = 4009u, LodLevel lod = LodLevel::LOD0) {
        return TreeGrammar::buildTree(elderWillowDesc(), seed, lod);
    }
    inline FloraBuildResult buildAlpineSpruce(uint32_t seed = 4101u, LodLevel lod = LodLevel::LOD0) {
        return TreeGrammar::buildTree(alpineSpruceDesc(), seed, lod);
    }
    inline FloraBuildResult buildCoastalPine(uint32_t seed = 4201u, LodLevel lod = LodLevel::LOD0) {
        return TreeGrammar::buildTree(coastalPineDesc(), seed, lod);
    }
    inline FloraBuildResult buildAncientRedwood(uint32_t seed = 4301u, LodLevel lod = LodLevel::LOD0) {
        return TreeGrammar::buildTree(ancientRedwoodDesc(), seed, lod);
    }
    inline FloraBuildResult buildMultiStemBirch(uint32_t seed = 4401u, LodLevel lod = LodLevel::LOD0) {
        return TreeGrammar::buildTree(multiStemBirchDesc(), seed, lod);
    }
    inline FloraBuildResult buildAutumnMaple(uint32_t seed = 4501u, LodLevel lod = LodLevel::LOD0) {
        return TreeGrammar::buildTree(autumnMapleDesc(), seed, lod);
    }
    inline FloraBuildResult buildDeadSnag(uint32_t seed = 4601u, LodLevel lod = LodLevel::LOD0) {
        return TreeGrammar::buildTree(deadSnagDesc(), seed, lod);
    }

    // =========================================================================
    // 2. REALISTIC UNDERSTORY PLANTS
    // =========================================================================

    // Arching Fern Rosette (7-11 curved, V-ribbed botanical fern_frond cards radiating from crown)
    inline FloraBuildResult buildFernRosette(uint32_t seed = 5101u, LodLevel lod = LodLevel::LOD0,
                                             bool emitBackface = false) {
        FloraBuildResult result{};
        Math::Rng rng(seed);

        const int frondCount = (lod == LodLevel::LOD0) ? 10 : (lod == LodLevel::LOD1 ? 7 : 5);
        const int subdivV    = (lod == LodLevel::LOD0) ? 4 : (lod == LodLevel::LOD1 ? 3 : 2);
        const int subdivU    = (lod == LodLevel::LOD2) ? 1 : 2;

        // Central root crown branch record for Phase 4 skeleton/wind binding
        BranchRecord crownBr{};
        crownBr.parentBranch = -1;
        crownBr.depth = 0;
        crownBr.spine = {
            BranchSpineNode{{0.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, 0.08f, 0.0f, 0.0f},
            BranchSpineNode{{0.0f, 0.25f, 0.0f}, {0.0f, 1.0f, 0.0f}, 0.05f, 0.25f, 1.0f}
        };
        result.branches.push_back(crownBr);

        for (int i = 0; i < frondCount; ++i) {
            const bool innerTier = (i >= frondCount / 2);
            const float yaw = static_cast<float>(i) * kGoldenAngleRad + rng.range(-0.18f, 0.18f);
            const float pitchUp = innerTier ? rng.range(0.55f, 0.78f) : rng.range(0.24f, 0.44f);
            const glm::vec3 fwd = glm::normalize(glm::vec3(std::cos(yaw), pitchUp, std::sin(yaw)));

            FoliageCards::CardParams cp{};
            cp.width  = innerTier ? rng.range(0.32f, 0.42f) : rng.range(0.42f, 0.56f);
            cp.length = innerTier ? rng.range(0.68f, 0.88f) : rng.range(0.92f, 1.24f);
            cp.archBend   = innerTier ? 0.26f : 0.42f;
            cp.vFoldDepth = 0.07f;
            cp.subdivU = subdivU;
            cp.subdivV = subdivV;
            cp.emitBackface = emitBackface;
            cp.normalBlendToCrown = 0.35f;
            cp.crownCenter = glm::vec3(0.0f, 0.18f, 0.0f);
            cp.crownRadius = 1.0f;
            cp.innerAoColor  = glm::vec3(0.42f, 0.50f, 0.38f);
            cp.outerSunColor = glm::vec3(0.98f, 1.06f, 0.92f);
            cp.branchIndex = 0;
            cp.attachArcT = 0.8f;
            cp.hierarchyDepth = 1;
            cp.macroWind = 0.75f;

            const glm::vec3 origin(std::cos(yaw) * 0.04f, 0.03f, std::sin(yaw) * 0.04f);
            FoliageCards::appendCurvedCard(result.foliageMesh, &result.foliageSkinHints,
                                           origin, fwd, glm::vec3(0.0f, 1.0f, 0.0f), cp);
        }

        result.computeBounds();
        return result;
    }

    // Woody Branching Shrub / Berry Bush (multi-stem bent-cylinder skeleton + layered bush_foliage_cluster cards)
    inline FloraBuildResult buildWoodyBush(uint32_t seed = 5203u, LodLevel lod = LodLevel::LOD0,
                                           bool emitBackface = false) {
        FloraBuildResult result{};
        Math::Rng rng(seed);

        const int stemCount = (lod == LodLevel::LOD0) ? 7 : (lod == LodLevel::LOD1 ? 5 : 3);
        const int sides     = (lod == LodLevel::LOD0) ? 5 : 4;
        const int segs      = (lod == LodLevel::LOD0) ? 4 : 3;

        // Shared root node at index 0
        BranchRecord rootRec{};
        rootRec.parentBranch = -1;
        rootRec.depth = 0;
        rootRec.spine = {
            BranchSpineNode{{0.0f, -0.05f, 0.0f}, {0.0f, 1.0f, 0.0f}, 0.08f, 0.0f, 0.0f},
            BranchSpineNode{{0.0f,  0.10f, 0.0f}, {0.0f, 1.0f, 0.0f}, 0.06f, 0.15f, 1.0f}
        };
        result.branches.push_back(rootRec);

        const glm::vec3 crownCenter(0.0f, 0.62f, 0.0f);

        for (int s = 0; s < stemCount; ++s) {
            const float yaw = static_cast<float>(s) * kGoldenAngleRad + rng.range(-0.25f, 0.25f);
            const float spread = rng.range(0.45f, 0.92f);
            const glm::vec3 startDir = glm::normalize(glm::vec3(std::cos(yaw) * spread, 1.0f, std::sin(yaw) * spread));
            const float len = rng.range(0.85f, 1.35f);

            BranchRecord stem = TreeGrammar::buildBranchSpine(
                glm::vec3(std::cos(yaw) * 0.05f, -0.04f, std::sin(yaw) * 0.05f),
                startDir, len, 0.042f, 0.012f, segs, -0.15f, 0.25f, 0.16f, 0, 0.5f, 1, rng);
            const int32_t bIdx = static_cast<int32_t>(result.branches.size());
            result.branches.push_back(std::move(stem));

            SplineTube::TubeSculptParams tp{};
            tp.radialSides = sides;
            tp.capTip = true;
            tp.baseColor = glm::vec4(0.32f, 0.25f, 0.18f, 1.0f);
            tp.tipColor  = glm::vec4(0.44f, 0.38f, 0.24f, 1.0f);
            tp.branchIndex = bIdx;
            tp.hierarchyDepth = 1;
            tp.macroWindBase = 0.0f;
            tp.macroWindTip  = 0.65f;
            SplineTube::sweepBranchTube(result.woodMesh, &result.woodSkinHints, result.branches.back().spine, tp);

            // Attach 2 clusters of bush foliage cards per woody stem
            const int clusters = (lod == LodLevel::LOD2) ? 1 : 2;
            const int cardsPer = (lod == LodLevel::LOD0) ? 3 : 2;
            for (int k = 0; k < clusters; ++k) {
                const float t = (clusters == 1) ? 0.85f : (0.50f + 0.45f * static_cast<float>(k));
                glm::vec3 pos, tan;
                float rad = 0.02f;
                TreeGrammar::sampleBranchSpine(result.branches.back(), t, pos, tan, rad);

                FoliageCards::CardParams cp{};
                cp.width  = (lod == LodLevel::LOD2) ? 0.92f : 0.72f;
                cp.length = (lod == LodLevel::LOD2) ? 0.98f : 0.78f;
                cp.archBend = 0.20f;
                cp.vFoldDepth = 0.09f;
                cp.subdivU = (lod == LodLevel::LOD2) ? 1 : 2;
                cp.subdivV = (lod == LodLevel::LOD0) ? 2 : 1;
                cp.emitBackface = emitBackface;
                cp.normalBlendToCrown = 0.70f;
                cp.crownCenter = crownCenter;
                cp.crownRadius = 0.95f;
                cp.innerAoColor  = glm::vec3(0.40f, 0.48f, 0.38f);
                cp.outerSunColor = glm::vec3(1.00f, 1.05f, 0.95f);
                cp.branchIndex = bIdx;
                cp.attachArcT = t;
                cp.hierarchyDepth = 2;
                cp.macroWind = 0.72f;

                FoliageCards::appendFoliageCluster(
                    result.foliageMesh, &result.foliageSkinHints, pos, tan, cardsPer, cp, rng);
            }
        }

        result.computeBounds();
        return result;
    }

    // Wildflower Bouquet (curved stems + basal leaves + multi-petal cupped blossoms)
    inline FloraBuildResult buildWildflowerCluster(uint32_t seed = 5309u,
                                                   const glm::vec3& petalColor = glm::vec3(0.98f, 0.80f, 0.18f),
                                                   const glm::vec3& centerColor = glm::vec3(0.55f, 0.28f, 0.06f),
                                                   LodLevel lod = LodLevel::LOD0) {
        FloraBuildResult result{};
        Math::Rng rng(seed);

        const int stemCount  = (lod == LodLevel::LOD0) ? 7 : (lod == LodLevel::LOD1 ? 5 : 3);
        const int petalCount = (lod == LodLevel::LOD0) ? 6 : 5;

        for (int i = 0; i < stemCount; ++i) {
            const float yaw = static_cast<float>(i) * kGoldenAngleRad + rng.range(-0.3f, 0.3f);
            const float baseR = rng.range(0.02f, 0.14f);
            const glm::vec3 basePos(std::cos(yaw) * baseR, -0.02f, std::sin(yaw) * baseR);
            const float h = rng.range(0.32f, 0.56f);
            const glm::vec3 dir = glm::normalize(glm::vec3(std::cos(yaw) * 0.26f, 1.0f, std::sin(yaw) * 0.26f));

            BranchRecord stem = TreeGrammar::buildBranchSpine(
                basePos, dir, h, 0.014f, 0.007f, 3, -0.18f, 0.22f, 0.10f, -1, 0.0f, 0, rng);
            const int32_t bIdx = static_cast<int32_t>(result.branches.size());
            result.branches.push_back(std::move(stem));

            SplineTube::TubeSculptParams sp{};
            sp.radialSides = 4;
            sp.capTip = false;
            sp.baseColor = glm::vec4(0.16f, 0.34f, 0.10f, 1.0f);
            sp.tipColor  = glm::vec4(0.28f, 0.52f, 0.15f, 1.0f);
            sp.branchIndex = bIdx;
            sp.hierarchyDepth = 0;
            sp.macroWindBase = 0.0f;
            sp.macroWindTip  = 0.85f;
            SplineTube::sweepBranchTube(result.woodMesh, &result.woodSkinHints, result.branches.back().spine, sp);

            // Cupped flower head at stem tip
            const auto& tip = result.branches.back().spine.back();
            const glm::vec3 up = glm::normalize(tip.tangent);
            const glm::vec3 ref = (std::abs(up.y) < 0.9f) ? glm::vec3(0, 1, 0) : glm::vec3(1, 0, 0);
            const glm::vec3 rA = glm::normalize(glm::cross(ref, up));
            const glm::vec3 rB = glm::normalize(glm::cross(up, rA));

            const float petalLen = rng.range(0.065f, 0.095f);
            const float petalW   = petalLen * 0.48f;
            for (int p = 0; p < petalCount; ++p) {
                const float pa = (static_cast<float>(p) / static_cast<float>(petalCount)) * kTwoPi;
                const glm::vec3 pDir = glm::normalize(std::cos(pa) * rA + std::sin(pa) * rB + up * 0.35f);
                const glm::vec3 pSide = glm::normalize(glm::cross(up, pDir));

                const glm::vec3 v0 = tip.position;
                const glm::vec3 v1 = tip.position + pDir * (petalLen * 0.55f) - pSide * (petalW * 0.5f);
                const glm::vec3 v2 = tip.position + pDir * (petalLen * 0.55f) + pSide * (petalW * 0.5f);
                const glm::vec3 v3 = tip.position + pDir * petalLen + up * (petalLen * 0.12f);

                const glm::vec4 cBase(centerColor, 1.0f);
                const glm::vec4 cTip (petalColor,  1.0f);
                Math::appendOrientedTri(result.woodMesh, v0, up, cBase, {0.5f, 0.0f}, v1, up, cTip, {0.0f, 0.5f}, v2, up, cTip, {1.0f, 0.5f}, up);
                Math::appendOrientedTri(result.woodMesh, v1, up, cTip,  {0.0f, 0.5f}, v3, up, cTip, {0.5f, 1.0f}, v2, up, cTip, {1.0f, 0.5f}, up);
                for (int k = 0; k < 6; ++k) {
                    result.woodSkinHints.push_back(VertexSkinHint{bIdx, 1.0f, 1, 0.85f, 0.6f});
                }
            }
        }

        result.computeBounds();
        return result;
    }

    // Forest Mushroom Cluster (curved tapered stems + domed caps with underside gills)
    inline FloraBuildResult buildMushroomCluster(uint32_t seed = 5413u,
                                                 const glm::vec3& capColor = glm::vec3(0.76f, 0.16f, 0.11f),
                                                 LodLevel lod = LodLevel::LOD0) {
        FloraBuildResult result{};
        Math::Rng rng(seed);

        const int count = (lod == LodLevel::LOD0) ? 4 : (lod == LodLevel::LOD1 ? 3 : 2);
        const int capSides = (lod == LodLevel::LOD0) ? 10 : 7;

        for (int i = 0; i < count; ++i) {
            const float yaw = static_cast<float>(i) * kGoldenAngleRad + rng.range(-0.4f, 0.4f);
            const float dist = (i == 0) ? 0.0f : rng.range(0.08f, 0.22f);
            const float scale = (i == 0) ? 1.0f : rng.range(0.55f, 0.85f);
            const glm::vec3 basePos(std::cos(yaw) * dist, -0.02f, std::sin(yaw) * dist);
            const glm::vec3 dir = glm::normalize(glm::vec3(std::cos(yaw) * 0.24f, 1.0f, std::sin(yaw) * 0.24f));

            BranchRecord stem = TreeGrammar::buildBranchSpine(
                basePos, dir, 0.24f * scale, 0.036f * scale, 0.022f * scale, 4, 0.35f, 0.0f, 0.14f, -1, 0.0f, 0, rng);
            const int32_t bIdx = static_cast<int32_t>(result.branches.size());
            result.branches.push_back(std::move(stem));

            SplineTube::TubeSculptParams sp{};
            sp.radialSides = (lod == LodLevel::LOD0) ? 7 : 5;
            sp.capTip = false;
            sp.rootFlareAmp = 0.25f;
            sp.baseColor = glm::vec4(0.78f, 0.72f, 0.62f, 1.0f);
            sp.tipColor  = glm::vec4(0.92f, 0.88f, 0.78f, 1.0f);
            sp.branchIndex = bIdx;
            sp.hierarchyDepth = 0;
            SplineTube::sweepBranchTube(result.woodMesh, &result.woodSkinHints, result.branches.back().spine, sp);

            // Domed cap + underside gills at tip
            const auto& tip = result.branches.back().spine.back();
            const glm::vec3 up = glm::normalize(tip.tangent);
            const glm::vec3 ref = (std::abs(up.y) < 0.9f) ? glm::vec3(0, 1, 0) : glm::vec3(1, 0, 0);
            const glm::vec3 rA = glm::normalize(glm::cross(ref, up));
            const glm::vec3 rB = glm::normalize(glm::cross(up, rA));

            const float capR = 0.135f * scale;
            const float capH = 0.095f * scale;
            const glm::vec3 apex = tip.position + up * capH;
            const glm::vec4 cApex(capColor * 1.10f, 1.0f);
            const glm::vec4 cMid (capColor, 1.0f);
            const glm::vec4 cRim (capColor * 0.82f, 1.0f);
            const glm::vec4 cGill(0.84f, 0.78f, 0.66f, 1.0f);

            for (int s = 0; s < capSides; ++s) {
                const float a0 = (static_cast<float>(s) / static_cast<float>(capSides)) * kTwoPi;
                const float a1 = (static_cast<float>(s + 1) / static_cast<float>(capSides)) * kTwoPi;
                const glm::vec3 d0 = std::cos(a0) * rA + std::sin(a0) * rB;
                const glm::vec3 d1 = std::cos(a1) * rA + std::sin(a1) * rB;

                const glm::vec3 mid0 = tip.position + d0 * (capR * 0.68f) + up * (capH * 0.62f);
                const glm::vec3 mid1 = tip.position + d1 * (capR * 0.68f) + up * (capH * 0.62f);
                const glm::vec3 rim0 = tip.position + d0 * capR - up * (capH * 0.08f);
                const glm::vec3 rim1 = tip.position + d1 * capR - up * (capH * 0.08f);

                const glm::vec3 nMid0 = glm::normalize(d0 * 0.6f + up * 0.8f);
                const glm::vec3 nMid1 = glm::normalize(d1 * 0.6f + up * 0.8f);
                const glm::vec3 nRim0 = glm::normalize(d0 * 0.92f + up * 0.35f);
                const glm::vec3 nRim1 = glm::normalize(d1 * 0.92f + up * 0.35f);

                // Upper dome
                Math::appendOrientedTri(result.woodMesh, apex, up, cApex, {0.5f, 0.5f}, mid0, nMid0, cMid, {0.3f, 0.3f}, mid1, nMid1, cMid, {0.7f, 0.3f}, up);
                Math::appendOrientedTri(result.woodMesh, mid0, nMid0, cMid, {0.3f, 0.3f}, rim0, nRim0, cRim, {0.0f, 0.0f}, rim1, nRim1, cRim, {1.0f, 0.0f}, nMid0 + nRim0);
                Math::appendOrientedTri(result.woodMesh, mid0, nMid0, cMid, {0.3f, 0.3f}, rim1, nRim1, cRim, {1.0f, 0.0f}, mid1, nMid1, cMid, {0.7f, 0.3f}, nMid1 + nRim1);
                // Underside gills
                Math::appendOrientedTri(result.woodMesh, tip.position, -up, cGill, {0.5f, 0.5f}, rim1, -up, cGill, {1.0f, 0.0f}, rim0, -up, cGill, {0.0f, 0.0f}, -up);

                for (int k = 0; k < 12; ++k) {
                    result.woodSkinHints.push_back(VertexSkinHint{bIdx, 1.0f, 0, 0.1f, 0.0f});
                }
            }
        }

        result.computeBounds();
        return result;
    }

} // namespace Species
} // namespace Flora
} // namespace Lu
