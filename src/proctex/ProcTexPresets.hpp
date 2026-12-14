#pragma once

#include "ProcTexTypes.hpp"
#include "ProcTexNoise.hpp"
#include "ProcTexOps.hpp"
#include "ProcTexBotanical.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>

namespace Lu {
namespace ProcTex {

    enum class PresetId : uint32_t {
        // Terrain Biome Sets (4-layer splat targets)
        MeadowTurf = 0,
        ForestMossLitter,
        DirtTrail,
        HighlandCliffRock,

        // Tree Bark Sets
        PineBarkPlated,
        OakBarkGnarled,
        BirchBarkPapery,

        // Alpha-Tested Botanical Foliage Cards
        OakLeafCluster,
        BirchLeafCluster,
        PineNeedleSpray,
        FernFrond,
        BushFoliageCluster,

        // Stones & Landmarks
        GraniteBoulderMossy,
        WeatheredRuneMonolith,

        Count
    };

    inline const char* presetName(PresetId id) {
        switch (id) {
            case PresetId::MeadowTurf:            return "meadow_turf";
            case PresetId::ForestMossLitter:      return "forest_moss_litter";
            case PresetId::DirtTrail:             return "dirt_trail";
            case PresetId::HighlandCliffRock:     return "highland_cliff_rock";
            case PresetId::PineBarkPlated:        return "pine_bark_plated";
            case PresetId::OakBarkGnarled:        return "oak_bark_gnarled";
            case PresetId::BirchBarkPapery:       return "birch_bark_papery";
            case PresetId::OakLeafCluster:        return "oak_leaf_cluster";
            case PresetId::BirchLeafCluster:      return "birch_leaf_cluster";
            case PresetId::PineNeedleSpray:       return "pine_needle_spray";
            case PresetId::FernFrond:             return "fern_frond";
            case PresetId::BushFoliageCluster:    return "bush_foliage_cluster";
            case PresetId::GraniteBoulderMossy:   return "granite_boulder_mossy";
            case PresetId::WeatheredRuneMonolith: return "weathered_rune_monolith";
            default:                              return "unknown";
        }
    }

    namespace Presets {

        template<typename EvalFn>
        inline PbrMaterialMaps synthesizeTileable(uint32_t size,
                                                  float normalStrength,
                                                  float aoStrength,
                                                  float aoBakeIntoAlbedo,
                                                  EvalFn&& evalPixel) {
            PbrMaterialMaps maps(size, size, /*isTileable=*/true, /*alphaCutout=*/false);
            const float invSize = 1.0f / static_cast<float>(size);

            for (uint32_t y = 0; y < size; ++y) {
                const float v = static_cast<float>(y) * invSize;
                for (uint32_t x = 0; x < size; ++x) {
                    const float u = static_cast<float>(x) * invSize;
                    glm::vec3 col(0.5f);
                    float h = 0.5f;
                    float r = 0.85f;
                    evalPixel(u, v, col, h, r);
                    maps.albedo.at(x, y)    = glm::vec4(glm::clamp(col, glm::vec3(0.0f), glm::vec3(1.0f)), 1.0f);
                    maps.heightMap.at(x, y)    = std::clamp(h, 0.0f, 1.0f);
                    maps.roughness.at(x, y) = std::clamp(r, 0.05f, 0.99f);
                }
            }

            maps.normal = Ops::computeNormalMapScharr(maps.heightMap, normalStrength, /*wrap=*/true);
            maps.ao     = Ops::computeAmbientOcclusion(maps.heightMap, aoStrength, std::max(4, static_cast<int>(size / 96u)), /*wrap=*/true);
            if (aoBakeIntoAlbedo > 0.0f) {
                Ops::bakeAoIntoAlbedo(maps, aoBakeIntoAlbedo);
            }
            return maps;
        }

        // 1. Meadow Turf (lush layered grass blades over rich loamy soil pockets + clover micro-detail)
        inline PbrMaterialMaps generateMeadowTurf(uint32_t size = 1024u, uint32_t seed = 101u) {
            return synthesizeTileable(size, 14.0f, 0.85f, 0.30f, [seed](float u, float v, glm::vec3& col, float& h, float& r) {
                const glm::vec2 w = Noise::domainWarp(u, v, 4, 4, 3, 0.06f, seed);
                const float macro = Noise::periodicFbm(u + w.x, v + w.y, 4, 4, 4, seed + 11u);
                const float soilClod = Noise::periodicFbm(u, v, 14, 14, 4, seed + 23u);
                const float bladeA = Noise::periodicAnisotropicFibers(u + w.x * 0.3f, v, 56, 20, 3, seed + 37u, 1);
                const float bladeB = Noise::periodicAnisotropicFibers(u - w.x * 0.3f, v, 44, 24, 3, seed + 53u, -1);
                const float blades = std::max(bladeA, bladeB);

                const float soilH = 0.25f + 0.35f * soilClod;
                const float grassH = 0.35f + 0.65f * Noise::smoothstep(0.24f, 0.82f, blades);
                const float turfMask = Noise::smoothstep(0.24f, 0.62f, macro);
                const float blend = Ops::blendByHeight(soilH, grassH, turfMask, 0.14f);

                const glm::vec3 soilCol  = glm::mix(glm::vec3(0.16f, 0.12f, 0.08f), glm::vec3(0.28f, 0.22f, 0.15f), soilClod);
                const glm::vec3 deepTurf = glm::vec3(0.13f, 0.24f, 0.08f);
                const glm::vec3 lushTurf = glm::vec3(0.26f, 0.44f, 0.13f);
                const glm::vec3 dryTip   = glm::vec3(0.46f, 0.54f, 0.20f);

                glm::vec3 grassCol = glm::mix(deepTurf, lushTurf, Noise::smoothstep(0.25f, 0.72f, blades));
                grassCol = glm::mix(grassCol, dryTip, Noise::smoothstep(0.68f, 0.94f, blades) * (0.35f + 0.45f * macro));

                col = glm::mix(soilCol, grassCol, blend);
                h   = glm::mix(soilH, grassH, blend);
                r   = glm::mix(0.92f - 0.08f * soilClod, 0.74f - 0.14f * blades, blend);
            });
        }

        // 2. Forest Moss & Pine-Needle Litter (velvety mossy pillows + scattered fallen needles & humic soil)
        inline PbrMaterialMaps generateForestMossLitter(uint32_t size = 1024u, uint32_t seed = 203u) {
            return synthesizeTileable(size, 15.0f, 0.90f, 0.32f, [seed](float u, float v, glm::vec3& col, float& h, float& r) {
                const glm::vec2 w = Noise::domainWarp(u, v, 4, 4, 3, 0.07f, seed);
                const float mossPatch = Noise::periodicFbm(u + w.x, v + w.y, 4, 4, 4, seed + 17u);
                const float mossFluff = Noise::periodicBillow(u, v, 24, 24, 4, seed + 31u);
                const float needle1 = Noise::periodicAnisotropicFibers(u, v, 64, 16, 2, seed + 47u, 2);
                const float needle2 = Noise::periodicAnisotropicFibers(u, v, 52, 18, 2, seed + 61u, -2);
                const float needles = Noise::smoothstep(0.46f, 0.78f, std::max(needle1, needle2));
                const float humus = Noise::periodicFbm(u, v, 16, 16, 4, seed + 79u);

                const float litterH = 0.22f + 0.30f * humus + 0.32f * needles;
                const float mossH   = 0.42f + 0.52f * mossFluff;
                const float blend   = Ops::blendByHeight(litterH, mossH, Noise::smoothstep(0.32f, 0.70f, mossPatch), 0.15f);

                const glm::vec3 darkHumus(0.11f, 0.08f, 0.055f);
                const glm::vec3 dryNeedle(0.30f, 0.19f, 0.10f);
                const glm::vec3 litterCol = glm::mix(darkHumus, dryNeedle, needles * 0.85f);

                const glm::vec3 deepMoss (0.08f, 0.19f, 0.06f);
                const glm::vec3 lushMoss (0.20f, 0.36f, 0.11f);
                const glm::vec3 mossCol  = glm::mix(deepMoss, lushMoss, Noise::smoothstep(0.20f, 0.85f, mossFluff));

                col = glm::mix(litterCol, mossCol, blend);
                h   = glm::mix(litterH, mossH, blend);
                r   = glm::mix(0.88f - 0.10f * needles, 0.94f - 0.08f * mossFluff, blend);
            });
        }

        // 3. Dirt Trail (packed earthy soil, damp pockets, embedded Worley pebbles & fine grit)
        inline PbrMaterialMaps generateDirtTrail(uint32_t size = 1024u, uint32_t seed = 307u) {
            return synthesizeTileable(size, 15.0f, 0.85f, 0.30f, [seed](float u, float v, glm::vec3& col, float& h, float& r) {
                const glm::vec2 w = Noise::domainWarp(u, v, 4, 4, 3, 0.05f, seed);
                const float macro = Noise::periodicFbm(u + w.x, v + w.y, 4, 4, 4, seed + 13u);
                const float grain = Noise::periodicFbm(u, v, 24, 24, 4, seed + 29u);
                const auto  peb   = Noise::periodicWorley(u + w.x * 0.25f, v + w.y * 0.25f, 18, 18, seed + 43u, 0.9f);
                const float pebMask = (peb.cellId > 0.62f) ? (1.0f - Noise::smoothstep(0.14f, 0.36f, peb.f1)) : 0.0f;
                const float pebH = pebMask * (0.55f + 0.35f * (1.0f - peb.f1 * 2.0f));

                const float dirtH = 0.30f + 0.35f * macro + 0.25f * grain;
                h = std::clamp(std::max(dirtH, pebH), 0.0f, 1.0f);

                const glm::vec3 dampSoil (0.17f, 0.12f, 0.08f);
                const glm::vec3 dryClay  (0.38f, 0.29f, 0.20f);
                const glm::vec3 pebbleCol = glm::mix(glm::vec3(0.32f, 0.31f, 0.29f), glm::vec3(0.56f, 0.54f, 0.50f), peb.cellId);

                col = glm::mix(dampSoil, dryClay, Noise::smoothstep(0.22f, 0.78f, macro * 0.65f + grain * 0.35f));
                col = glm::mix(col, pebbleCol, pebMask * 0.88f);
                r   = glm::mix(0.84f + 0.10f * macro - 0.08f * grain, 0.68f, pebMask);
            });
        }

        // 4. Highland Cliff Rock (layered sedimentary/granite strata + Voronoi fracture planes + crevice moss)
        inline PbrMaterialMaps generateHighlandCliffRock(uint32_t size = 1024u, uint32_t seed = 409u) {
            return synthesizeTileable(size, 22.0f, 1.00f, 0.35f, [seed](float u, float v, glm::vec3& col, float& h, float& r) {
                const glm::vec2 w = Noise::domainWarp(u, v, 4, 4, 3, 0.08f, seed);
                const auto voro   = Noise::periodicWorley(u + w.x, v + w.y, 6, 8, seed + 19u, 0.88f);
                const float strata = Noise::terrace(Noise::periodicFbm(u + w.x * 0.6f, v + w.y * 0.4f, 4, 12, 4, seed + 37u), 6, 0.55f);
                const float ridge  = Noise::periodicRidged(u + w.x * 0.4f, v + w.y * 0.4f, 8, 8, 4, seed + 59u, 1.8f);
                const float grit   = Noise::periodicFbm(u, v, 32, 32, 3, seed + 73u);

                const float crack = Noise::smoothstep(0.03f, 0.16f, voro.edge);
                const float rockH = std::clamp((0.40f * strata + 0.32f * ridge + 0.18f * grit + 0.10f * voro.cellId) * (0.25f + 0.75f * crack), 0.0f, 1.0f);

                const float mossNoise = Noise::periodicFbm(u, v, 6, 6, 3, seed + 97u);
                const float creviceMoss = Noise::smoothstep(0.55f, 0.80f, mossNoise + (1.0f - crack) * 0.35f) * (1.0f - Noise::smoothstep(0.45f, 0.75f, rockH));

                const glm::vec3 darkSlate (0.14f, 0.15f, 0.16f);
                const glm::vec3 midGranite(0.36f, 0.35f, 0.33f);
                const glm::vec3 paleQuartz(0.58f, 0.56f, 0.52f);
                const glm::vec3 lichenMoss(0.16f, 0.27f, 0.11f);

                col = glm::mix(darkSlate, midGranite, Noise::smoothstep(0.15f, 0.62f, rockH));
                col = glm::mix(col, paleQuartz, Noise::smoothstep(0.64f, 0.94f, rockH) * 0.75f);
                col = glm::mix(col, lichenMoss, creviceMoss * 0.65f);
                h   = rockH;
                r   = glm::mix(0.86f - 0.18f * grit, 0.94f, creviceMoss);
            });
        }

        // 5. Pine Bark Plated (deeply fissured reddish-brown scaly conifer plates)
        inline PbrMaterialMaps generatePineBarkPlated(uint32_t size = 1024u, uint32_t seed = 509u) {
            return synthesizeTileable(size, 24.0f, 1.05f, 0.35f, [seed](float u, float v, glm::vec3& col, float& h, float& r) {
                const glm::vec2 w = Noise::domainWarp(u, v, 4, 2, 3, 0.05f, seed);
                const auto plates = Noise::periodicWorley(u + w.x, v + w.y * 0.5f, 14, 5, seed + 17u, 0.85f);
                const float furrow = Noise::periodicRidged(u + w.x * 0.8f, v, 18, 4, 4, seed + 31u, 1.7f);
                const float fiber  = Noise::periodicAnisotropicFibers(u, v, 40, 10, 3, seed + 53u, 0);

                const float plateMask = Noise::smoothstep(0.04f, 0.22f, plates.edge);
                h = std::clamp(plateMask * (0.45f + 0.35f * furrow + 0.20f * fiber), 0.0f, 1.0f);

                const glm::vec3 deepFissure(0.05f, 0.025f, 0.015f);
                const glm::vec3 redBark    (0.27f, 0.14f, 0.08f);
                const glm::vec3 warmPlate  (0.45f, 0.25f, 0.14f);

                col = glm::mix(deepFissure, redBark, Noise::smoothstep(0.12f, 0.58f, h));
                col = glm::mix(col, warmPlate, Noise::smoothstep(0.58f, 0.92f, h) * (0.6f + 0.4f * plates.cellId));
                r   = std::clamp(0.94f - 0.18f * h, 0.68f, 0.98f);
            });
        }

        // 6. Oak Bark Gnarled (heavy braided vertical ridges + lichen/moss in deep cavities)
        inline PbrMaterialMaps generateOakBarkGnarled(uint32_t size = 1024u, uint32_t seed = 613u) {
            return synthesizeTileable(size, 26.0f, 1.10f, 0.38f, [seed](float u, float v, glm::vec3& col, float& h, float& r) {
                const glm::vec2 w = Noise::domainWarp(u, v, 5, 3, 3, 0.07f, seed);
                const float ridgeA = Noise::periodicRidged(u + w.x, v + w.y * 0.35f, 16, 4, 4, seed + 19u, 2.0f);
                const float ridgeB = Noise::periodicRidged(u - w.x * 0.5f, v, 28, 8, 3, seed + 41u, 1.6f);
                const float fine   = Noise::periodicAnisotropicFibers(u, v, 48, 12, 3, seed + 67u, 0);

                h = std::clamp(0.58f * ridgeA + 0.24f * ridgeB + 0.18f * fine, 0.0f, 1.0f);

                const glm::vec3 deepCrevice(0.045f, 0.038f, 0.030f);
                const glm::vec3 midOak     (0.24f, 0.19f, 0.14f);
                const glm::vec3 dryRidge   (0.39f, 0.33f, 0.25f);
                const glm::vec3 barkMoss   (0.14f, 0.25f, 0.09f);

                col = glm::mix(deepCrevice, midOak, Noise::smoothstep(0.14f, 0.60f, h));
                col = glm::mix(col, dryRidge, Noise::smoothstep(0.62f, 0.92f, h));

                const float mossMask = Noise::smoothstep(0.52f, 0.74f, Noise::periodicFbm(u, v, 5, 5, 3, seed + 89u))
                                     * (1.0f - Noise::smoothstep(0.40f, 0.72f, h) * 0.6f);
                col = glm::mix(col, barkMoss, mossMask * 0.55f);
                r   = std::clamp(0.95f - 0.15f * h, 0.72f, 0.98f);
            });
        }

        // 7. Birch Bark Papery (pale cream horizontal peeling bands + crisp dark lenticels)
        inline PbrMaterialMaps generateBirchBarkPapery(uint32_t size = 1024u, uint32_t seed = 719u) {
            return synthesizeTileable(size, 18.0f, 0.85f, 0.25f, [seed](float u, float v, glm::vec3& col, float& h, float& r) {
                const float peelWarp = (Noise::periodicFbm(u, v, 4, 8, 3, seed) - 0.5f) * 0.04f;
                const float paper    = Noise::periodicFbm(u, v + peelWarp, 6, 16, 4, seed + 23u);
                const float lenticelNoise = Noise::periodicFbm(u, v + peelWarp * 0.5f, 4, 42, 3, seed + 47u);
                const float lenticel = Noise::smoothstep(0.61f, 0.69f, lenticelNoise);
                const float knot     = Noise::smoothstep(0.76f, 0.86f, Noise::periodicFbm(u, v, 4, 6, 3, seed + 71u));

                h = std::clamp(0.76f + 0.18f * paper - 0.58f * lenticel - 0.35f * knot, 0.0f, 1.0f);

                const glm::vec3 creamPaper(0.84f, 0.81f, 0.74f);
                const glm::vec3 warmUnder (0.58f, 0.44f, 0.30f);
                const glm::vec3 darkLent  (0.06f, 0.055f, 0.05f);

                col = glm::mix(creamPaper * (0.85f + 0.18f * paper), warmUnder, Noise::smoothstep(0.55f, 0.72f, paper) * 0.35f);
                col = glm::mix(col, darkLent, std::clamp(lenticel + knot * 0.85f, 0.0f, 1.0f));
                r   = std::clamp(0.58f + 0.32f * lenticel + 0.12f * knot, 0.50f, 0.96f);
            });
        }

        // 8. Granite Boulder Mossy (crystalline mineral speckle, beveled fractures, lush moss caps)
        inline PbrMaterialMaps generateGraniteBoulderMossy(uint32_t size = 1024u, uint32_t seed = 821u) {
            return synthesizeTileable(size, 20.0f, 0.95f, 0.32f, [seed](float u, float v, glm::vec3& col, float& h, float& r) {
                const glm::vec2 w = Noise::domainWarp(u, v, 4, 4, 3, 0.06f, seed);
                const auto frac   = Noise::periodicWorley(u + w.x, v + w.y, 7, 7, seed + 19u, 0.9f);
                const float macro = Noise::periodicFbm(u + w.x, v + w.y, 6, 6, 4, seed + 37u);
                const float speck = Noise::periodicFbm(u, v, 44, 44, 3, seed + 59u);
                const float crack = Noise::smoothstep(0.04f, 0.20f, frac.edge);

                const float rockH = std::clamp((0.46f * macro + 0.26f * speck + 0.28f * crack), 0.0f, 1.0f);
                const float mossP = Noise::smoothstep(0.52f, 0.72f, Noise::periodicFbm(u, v, 5, 5, 3, seed + 83u));
                const float mossH = 0.55f + 0.38f * Noise::periodicBillow(u, v, 24, 24, 3, seed + 97u);
                const float blend = Ops::blendByHeight(rockH, mossH, mossP * 0.75f, 0.14f);

                const glm::vec3 darkRock (0.16f, 0.16f, 0.17f);
                const glm::vec3 midRock  (0.42f, 0.41f, 0.39f);
                const glm::vec3 micaLight(0.68f, 0.67f, 0.63f);
                const glm::vec3 mossCol  (0.15f, 0.30f, 0.11f);

                glm::vec3 stone = glm::mix(darkRock, midRock, Noise::smoothstep(0.18f, 0.65f, rockH));
                stone = glm::mix(stone, micaLight, Noise::smoothstep(0.68f, 0.94f, speck) * 0.55f);

                col = glm::mix(stone, mossCol, blend);
                h   = glm::mix(rockH, mossH, blend);
                r   = glm::mix(0.84f - 0.20f * speck, 0.93f, blend);
            });
        }

        // 9. Weathered Rune Monolith (carved geometric recessed runic grooves + ancient mossy basalt)
        inline PbrMaterialMaps generateWeatheredRuneMonolith(uint32_t size = 1024u, uint32_t seed = 929u) {
            return synthesizeTileable(size, 22.0f, 1.00f, 0.32f, [seed](float u, float v, glm::vec3& col, float& h, float& r) {
                const glm::vec2 w = Noise::domainWarp(u, v, 4, 4, 3, 0.04f, seed);
                const float stoneBase = Noise::periodicFbm(u + w.x, v + w.y, 6, 8, 4, seed + 17u);
                const float chisel    = Noise::periodicFbm(u, v, 32, 32, 3, seed + 41u);

                // Periodic carved runic horizontal borders & angular glyph channels
                const float bandA = 1.0f - Noise::smoothstep(0.012f, 0.028f, std::abs(std::fmod(v * 4.0f + 0.5f, 1.0f) - 0.5f));
                const float gx = std::fmod(u * 8.0f, 1.0f) - 0.5f;
                const float gy = std::fmod(v * 4.0f, 1.0f) - 0.5f;
                const float diamond = 1.0f - Noise::smoothstep(0.015f, 0.032f, std::abs((std::abs(gx) + std::abs(gy)) - 0.28f));
                const float vertBar = (std::abs(gy) < 0.26f) ? (1.0f - Noise::smoothstep(0.012f, 0.026f, std::abs(gx))) : 0.0f;
                const float weather = Noise::smoothstep(0.28f, 0.65f, stoneBase);
                const float runeGroove = std::clamp(std::max({bandA * 0.7f, diamond, vertBar}), 0.0f, 1.0f) * weather;

                h = std::clamp(0.55f + 0.28f * stoneBase + 0.14f * chisel - 0.52f * runeGroove, 0.0f, 1.0f);

                const glm::vec3 basaltDark(0.13f, 0.14f, 0.16f);
                const glm::vec3 basaltMid (0.32f, 0.34f, 0.37f);
                const glm::vec3 runeTint  (0.18f, 0.42f, 0.48f);
                const glm::vec3 lichen    (0.16f, 0.28f, 0.14f);

                col = glm::mix(basaltDark, basaltMid, Noise::smoothstep(0.22f, 0.78f, stoneBase * 0.7f + chisel * 0.3f));
                col = glm::mix(col, runeTint, runeGroove * 0.75f);
                const float mossMask = Noise::smoothstep(0.60f, 0.78f, Noise::periodicFbm(u, v, 5, 5, 3, seed + 79u));
                col = glm::mix(col, lichen, mossMask * 0.45f * (1.0f - runeGroove));
                r   = std::clamp(0.82f - 0.14f * chisel - 0.20f * runeGroove, 0.45f, 0.96f);
            });
        }

        // Unified dispatcher by PresetId
        inline PbrMaterialMaps generatePreset(PresetId id, uint32_t size = 1024u, uint32_t seedOffset = 0u) {
            switch (id) {
                case PresetId::MeadowTurf:            return generateMeadowTurf(size, 101u + seedOffset);
                case PresetId::ForestMossLitter:      return generateForestMossLitter(size, 203u + seedOffset);
                case PresetId::DirtTrail:             return generateDirtTrail(size, 307u + seedOffset);
                case PresetId::HighlandCliffRock:     return generateHighlandCliffRock(size, 409u + seedOffset);
                case PresetId::PineBarkPlated:        return generatePineBarkPlated(size, 509u + seedOffset);
                case PresetId::OakBarkGnarled:        return generateOakBarkGnarled(size, 613u + seedOffset);
                case PresetId::BirchBarkPapery:       return generateBirchBarkPapery(size, 719u + seedOffset);
                case PresetId::OakLeafCluster:        return Botanical::generateOakLeafCluster(size, 1001u + seedOffset);
                case PresetId::BirchLeafCluster:      return Botanical::generateBirchLeafCluster(size, 2003u + seedOffset);
                case PresetId::PineNeedleSpray:       return Botanical::generatePineNeedleSpray(size, 3007u + seedOffset);
                case PresetId::FernFrond:             return Botanical::generateFernFrond(size, 4009u + seedOffset);
                case PresetId::BushFoliageCluster:    return Botanical::generateBushFoliageCluster(size, 5011u + seedOffset);
                case PresetId::GraniteBoulderMossy:   return generateGraniteBoulderMossy(size, 821u + seedOffset);
                case PresetId::WeatheredRuneMonolith: return generateWeatheredRuneMonolith(size, 929u + seedOffset);
                default:                              return PbrMaterialMaps(size, size);
            }
        }

    } // namespace Presets
} // namespace ProcTex
} // namespace Lu
