#pragma once

#include "FloraTypes.hpp"
#include "FloraSpecies.hpp"
#include "FloraRocks.hpp"
#include "FloraCliffs.hpp"
#include "FloraPlants.hpp"
#include "FloraGrass.hpp"
#include "FloraLod.hpp"
#include "ProcTex.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

namespace Lu {
namespace Flora {

    // =========================================================================
    // Sub-Phase 8.1: Unified Lu::Flora <-> Lu::ProcTex PBR Vertex & Material Contract
    // =========================================================================
    namespace PbrContract {

        // Standardized Vertex::Mesh channel semantics across all Lu::Flora assets:
        //   * Trees / Shrubs Wood : v.color.rgb = baked vertical/collar AO * bark tint, v.color.a = 1.0
        //                           v.texCoord  = (u around circumference [0..1], v arc-length meters)
        //   * Foliage Cards       : v.color.rgb = canopy radial/height AO * sun tint,   v.color.a = 1.0
        //                           v.texCoord  = (u across [0..1], v = 1.0 at stem -> 0.0 at leaf tip)
        //   * Grass Clumps        : v.color.rgb = root-to-tip AO * blade/thatch tint,   v.color.a = SSS translucency [0.15..1.0]
        //                           v.texCoord  = (u across [0..1] w/ 0.5 = midrib, v = height [0..1])
        //   * Rocks / Cliffs      : v.color.rgb = creviceAO / strata / moss tint (or weathering mask when encodeWeatheringMask=true)
        //                           v.texCoord  = triplanar / spherical UVs
        struct MaterialSpec {
            Lu::ProcTex::PresetId preset{Lu::ProcTex::PresetId::MeadowTurf};
            float roughness{0.86f};
            float metallic{0.0f};
            glm::vec4 tint{1.0f};
            bool twoSided{false};
        };

        // Validates that every vertex in a MeshData obeys the unified PBR contract (finite, unit normal, valid color)
        inline bool verifyMeshContract(const MeshData& mesh) {
            for (const auto& v : mesh.vertices) {
                if (!std::isfinite(v.position.x) || !std::isfinite(v.position.y) || !std::isfinite(v.position.z))
                    return false;
                const float nLen = glm::length(v.normal);
                if (!std::isfinite(nLen) || std::abs(nLen - 1.0f) > 0.03f)
                    return false;
                if (!std::isfinite(v.color.r) || !std::isfinite(v.color.g) || !std::isfinite(v.color.b) || !std::isfinite(v.color.a))
                    return false;
                if (!std::isfinite(v.texCoord.x) || !std::isfinite(v.texCoord.y))
                    return false;
            }
            return true;
        }

    } // namespace PbrContract

    // Default catalog of registered Lu::Flora geometry + Lu::ProcTex PBR materials on a Flecs world
    struct FloraCatalog {
        // ProcTex PBR Materials
        Lu::Component::Material matTerrain{};
        Lu::Component::Material matCliffRock{};
        Lu::Component::Material matBoulder{};
        Lu::Component::Material matPineBark{};
        Lu::Component::Material matPineLeaf{};
        Lu::Component::Material matOakBark{};
        Lu::Component::Material matOakLeaf{};
        Lu::Component::Material matBirchBark{};
        Lu::Component::Material matBirchLeaf{};
        Lu::Component::Material matBushLeaf{};
        Lu::Component::Material matFernLeaf{};
        Lu::Component::Material matBotanicalVertex{};

        // Core Registered Tree & Plant Meshes
        RegisteredFloraLod pine{};
        RegisteredFloraLod oak{};
        RegisteredFloraLod birch{};
        RegisteredFloraLod willow{};
        RegisteredFloraLod alpineSpruce{};
        RegisteredFloraLod coastalPine{};
        RegisteredFloraLod autumnMaple{};
        RegisteredFloraLod deadSnag{};

        RegisteredFloraLod berryBush{};
        RegisteredFloraLod swordFern{};
        RegisteredFloraLod lupine{};
        RegisteredFloraLod poppy{};
        RegisteredFloraLod daisy{};
        RegisteredFloraLod cattails{};
        RegisteredFloraLod waterLilies{};
        RegisteredFloraLod polypores{};
        RegisteredFloraLod toadstools{};
        RegisteredFloraLod mossCushion{};

        flecs::entity graniteBoulder{};
        flecs::entity basaltColumns{};
        flecs::entity talusScree{};
        flecs::entity fallenLog{};
    };

    // One-call helper wiring Lu::Flora geometry catalog cleanly to Lu::ProcTex PBR materials
    inline FloraCatalog registerDefaultCatalog(flecs::world& world, uint32_t texSize = 512u,
                                               const std::string& nsPrefix = "FloraCat") {
        Lu::Assets::ScopedRootScope scope(world);
        FloraCatalog cat{};

        using Lu::ProcTex::PresetId;
        const std::vector<PresetId> presets = {
            PresetId::MeadowTurf,
            PresetId::HighlandCliffRock,
            PresetId::GraniteBoulderMossy,
            PresetId::PineBarkPlated,
            PresetId::PineNeedleSpray,
            PresetId::OakBarkGnarled,
            PresetId::OakLeafCluster,
            PresetId::BirchBarkPapery,
            PresetId::BirchLeafCluster,
            PresetId::BushFoliageCluster,
            PresetId::FernFrond
        };
        Lu::ProcTex::bakePresetsToDisk(presets, Lu::ProcTex::kDefaultCacheDir, texSize);

        auto mkMat = [&](PresetId id, const std::string& tag, float rough, const glm::vec4& tint = glm::vec4(1.0f)) {
            const auto set = Lu::ProcTex::loadOrSynthesizePreset(
                world, "Tex::" + nsPrefix + "::" + tag, id, Lu::ProcTex::kDefaultCacheDir, texSize);
            return Lu::ProcTex::makeMaterial(set, tint, glm::vec4(0.18f, 0.20f, 0.22f, 1.0f), rough, 0.0f);
        };

        cat.matTerrain   = mkMat(PresetId::MeadowTurf,          "MeadowTurf", 0.90f);
        cat.matCliffRock = mkMat(PresetId::HighlandCliffRock,   "CliffRock",  0.88f);
        cat.matBoulder   = mkMat(PresetId::GraniteBoulderMossy, "Boulder",    0.85f);
        cat.matPineBark  = mkMat(PresetId::PineBarkPlated,      "PineBark",   0.90f);
        cat.matPineLeaf  = mkMat(PresetId::PineNeedleSpray,     "PineLeaf",   0.70f);
        cat.matOakBark   = mkMat(PresetId::OakBarkGnarled,      "OakBark",    0.90f);
        cat.matOakLeaf   = mkMat(PresetId::OakLeafCluster,      "OakLeaf",    0.72f);
        cat.matBirchBark = mkMat(PresetId::BirchBarkPapery,     "BirchBark",  0.84f);
        cat.matBirchLeaf = mkMat(PresetId::BirchLeafCluster,    "BirchLeaf",  0.72f);
        cat.matBushLeaf  = mkMat(PresetId::BushFoliageCluster,  "BushLeaf",   0.74f);
        cat.matFernLeaf  = mkMat(PresetId::FernFrond,           "FernLeaf",   0.72f);
        cat.matBotanicalVertex = Lu::Component::Material{
            .albedo = {1.0f, 1.0f, 1.0f, 1.0f},
            .ambient = {0.20f, 0.22f, 0.20f, 1.0f},
            .roughness = 0.68f,
            .metallic = 0.0f
        };

        // Register Trees
        cat.pine         = registerFloraBuild(world, nsPrefix + "::Pine",         Species::buildPineTree(1001u));
        cat.oak          = registerFloraBuild(world, nsPrefix + "::Oak",          Species::buildOakTree(2003u));
        cat.birch        = registerFloraBuild(world, nsPrefix + "::Birch",        Species::buildBirchTree(3007u));
        cat.willow       = registerFloraBuild(world, nsPrefix + "::Willow",       Species::buildElderWillow(4009u));
        cat.alpineSpruce = registerFloraBuild(world, nsPrefix + "::AlpineSpruce", Species::buildAlpineSpruce(1101u));
        cat.coastalPine  = registerFloraBuild(world, nsPrefix + "::CoastalPine",  Species::buildCoastalPine(1201u));
        cat.autumnMaple  = registerFloraBuild(world, nsPrefix + "::AutumnMaple",  Species::buildAutumnMaple(1501u));
        cat.deadSnag     = registerFloraBuild(world, nsPrefix + "::DeadSnag",     Species::buildDeadSnag(1601u));

        // Register Plants
        cat.berryBush    = registerFloraBuild(world, nsPrefix + "::BerryBush",    Plants::buildShrub(PlantPresets::woodyBerryBush(), 4001u));
        cat.swordFern    = registerFloraBuild(world, nsPrefix + "::SwordFern",    Plants::buildRosette(PlantPresets::swordFern(), 4021u));
        cat.lupine       = registerFloraBuild(world, nsPrefix + "::Lupine",       Plants::buildInflorescence(FlowerPresets::wildLupineSpike(), 4103u));
        cat.poppy        = registerFloraBuild(world, nsPrefix + "::Poppy",        Plants::buildInflorescence(FlowerPresets::wildPoppyCup(), 4104u));
        cat.daisy        = registerFloraBuild(world, nsPrefix + "::Daisy",        Plants::buildInflorescence(FlowerPresets::meadowDaisyComposite(), 4105u));
        cat.cattails     = registerFloraBuild(world, nsPrefix + "::Cattails",     Plants::buildCattailCluster(9, 4102u));
        cat.waterLilies  = registerFloraBuild(world, nsPrefix + "::WaterLilies",  Plants::buildWaterLilyPatch(7, 4105u));
        cat.polypores    = registerFloraBuild(world, nsPrefix + "::Polypores",    Plants::buildShelfPolyporeCluster(6, 4112u));
        cat.toadstools   = registerFloraBuild(world, nsPrefix + "::Toadstools",   Plants::buildToadstoolCluster(5, {0.80f, 0.16f, 0.11f}, 4110u));
        cat.mossCushion  = registerFloraBuild(world, nsPrefix + "::MossCushion",  Plants::buildMossCushion(0.65f, 0.24f, 4115u));

        // Register Stones & Logs
        RockDesc gd{}; gd.type = RockType::GraniteBoulder; gd.scale = {1.35f, 1.05f, 1.25f};
        cat.graniteBoulder = registerRockMesh(world, nsPrefix + "::GraniteBoulder", Rocks::buildGraniteBoulder(gd, 6001u));
        cat.basaltColumns  = registerRockMesh(world, nsPrefix + "::BasaltColumns",  Rocks::buildBasaltColumnCluster({}, 6401u));
        cat.talusScree     = registerRockMesh(world, nsPrefix + "::TalusScree",     Rocks::buildTalusScree(2.0f, 16, RockType::GraniteBoulder, 6801u));
        cat.fallenLog      = registerRockMesh(world, nsPrefix + "::FallenLog",      Rocks::buildFallenLog(6209u, 3.8f, 0.28f));

        // Register 8 Grass Clump Species
        auto regG = [&](const char* name, GrassSpeciesType sp, uint32_t seed) {
            const auto m = Grass::buildSpeciesClump(sp, seed);
            Lu::Assets::registerMeshGeometry(world, nsPrefix + "::Grass::" + name, m.vertices, m.indices);
        };
        regG("MeadowFescue",   GrassSpeciesType::MeadowFescue,      501u);
        regG("WildWheatgrass", GrassSpeciesType::WildWheatgrass,    502u);
        regG("WoodlandSedge",  GrassSpeciesType::WoodlandSedge,     503u);
        regG("Clover",         GrassSpeciesType::CloverGroundcover, 504u);
        regG("MarshReeds",     GrassSpeciesType::MarshReeds,        505u);
        regG("CoastalMarram",  GrassSpeciesType::CoastalMarram,     506u);
        regG("AlpineTussock",  GrassSpeciesType::AlpineTussock,     507u);
        regG("SavannaBunch",   GrassSpeciesType::SavannaBunchgrass, 508u);

        return cat;
    }

    // =========================================================================
    // Sub-Phase 8.2: Ecological Biome Composition & Placement Grammar
    // =========================================================================
    enum class BiomeAssetKind : uint8_t {
        // Trees
        AlpineSpruce = 0,
        CoastalPine,
        Pine,
        Oak,
        Birch,
        ElderWillow,
        AutumnMaple,
        DeadSnag,
        // Rocks & Logs
        GraniteBoulder,
        TalusScree,
        FallenLog,
        // Understory & Guild Plants
        BerryBush,
        SwordFern,
        Lupine,
        Poppy,
        Daisy,
        Cattails,
        ShelfPolypores,
        Toadstools,
        MossCushion
    };

    enum class EcologicalGuildKind : uint8_t {
        None = 0,
        NurseLog,
        BoulderOutcrop,
        GroveClearing,
        CliffTalusRim
    };

    struct BiomePlacement {
        BiomeAssetKind kind{BiomeAssetKind::Pine};
        EcologicalGuildKind guild{EcologicalGuildKind::None};
        glm::vec3 position{0.0f};
        float yawRad{0.0f};
        float scale{1.0f};
        float footprintRadius{0.5f}; // Collision clearance radius for overlap-free relaxation
        bool isSolidObstacle{false}; // True for trunks, boulders & cliffs (never allowed to overlap each other)
    };

    struct BiomeObstacleZone {
        glm::vec2 centerXZ{0.0f};
        float radius{4.0f};
    };

    struct BiomeDesc {
        glm::vec2 minXZ{-42.0f, -42.0f};
        glm::vec2 maxXZ{ 42.0f,  42.0f};
        float waterLevelY{-0.25f};
        float alpineAltitudeY{4.5f};      // Above this Y: Alpine Spruce & highland rocks
        float cliffSlopeDeg{38.0f};       // Slopes > 38 deg repel trees, attract talus/cliffs
        int targetTreeCount{52};
        int targetBoulderCount{22};
        int nurseLogGuildCount{3};
        int boulderGuildCount{4};
        int wildflowerPatchCount{18};
        float minTreeSpacing{4.2f};
        float minBoulderSpacing{3.4f};
        std::vector<BiomeObstacleZone> cliffFootprints{}; // Explicit cliff exclusions (zero cliff-clipping!)
        std::function<float(float, float)> heightSampler{};
        std::function<float(float, float)> moistureSampler{}; // [0..1] (1 = riparian/pond edge)
    };

    struct BiomeCompositionResult {
        std::vector<BiomePlacement> placements{};
        std::vector<glm::vec3> canopyCenters{}; // Tree crown centers for shade-loving understory clustering
        uint32_t seed{0u};
        uint32_t illegalOverlapCount{0u};
    };

    namespace Biome {

        inline float estimateSlopeDeg(const BiomeDesc& desc, float x, float z) {
            if (!desc.heightSampler) return 0.0f;
            constexpr float e = 0.5f;
            const float dx = (desc.heightSampler(x + e, z) - desc.heightSampler(x - e, z)) / (2.0f * e);
            const float dz = (desc.heightSampler(x, z + e) - desc.heightSampler(x, z - e)) / (2.0f * e);
            const float grad = std::sqrt(dx * dx + dz * dz);
            return glm::degrees(std::atan(grad));
        }

        inline bool isInsideCliffFootprint(const BiomeDesc& desc, const glm::vec2& xz, float padRadius) {
            for (const auto& cf : desc.cliffFootprints) {
                const glm::vec2 d = xz - cf.centerXZ;
                const float r = cf.radius + padRadius;
                if (glm::dot(d, d) < r * r) return true;
            }
            return false;
        }

        // Audits zero illegal trunk-inside-boulder, trunk-inside-trunk, or cliff-clipping overlaps
        inline uint32_t auditZeroIllegalOverlaps(const BiomeCompositionResult& res, const BiomeDesc& desc) {
            uint32_t violations = 0u;
            for (size_t i = 0; i < res.placements.size(); ++i) {
                const auto& a = res.placements[i];
                if (!a.isSolidObstacle) continue;
                const glm::vec2 aXZ(a.position.x, a.position.z);
                if (isInsideCliffFootprint(desc, aXZ, a.footprintRadius * 0.85f)) {
                    ++violations;
                }
                for (size_t j = i + 1; j < res.placements.size(); ++j) {
                    const auto& b = res.placements[j];
                    if (!b.isSolidObstacle) continue;
                    const glm::vec2 d(a.position.x - b.position.x, a.position.z - b.position.z);
                    const float minDist = (a.footprintRadius + b.footprintRadius) * 0.92f;
                    if (glm::dot(d, d) < minDist * minDist) {
                        ++violations;
                    }
                }
            }
            return violations;
        }

        // Deterministic Ecological Scatter & Guild Composition Engine
        inline BiomeCompositionResult composeBiome(const BiomeDesc& desc, uint32_t seed = 9001u) {
            BiomeCompositionResult out{};
            out.seed = seed;
            Math::Rng rng(seed);

            auto sampleY = [&](float x, float z) {
                return desc.heightSampler ? desc.heightSampler(x, z) : 0.0f;
            };
            auto sampleMoist = [&](float x, float z) {
                if (desc.moistureSampler) return std::clamp(desc.moistureSampler(x, z), 0.0f, 1.0f);
                const float y = sampleY(x, z);
                return 1.0f - Math::smoothstep(desc.waterLevelY + 0.1f, desc.waterLevelY + 2.5f, y);
            };

            auto collidesSolid = [&](const glm::vec2& xz, float radius) -> bool {
                if (isInsideCliffFootprint(desc, xz, radius)) return true;
                for (const auto& p : out.placements) {
                    if (!p.isSolidObstacle) continue;
                    const glm::vec2 d(xz.x - p.position.x, xz.y - p.position.z);
                    const float minD = radius + p.footprintRadius;
                    if (glm::dot(d, d) < minD * minD) return true;
                }
                return false;
            };

            // ---- 1. Ecological Guild A: Nurse Logs (fallen log + polypores + toadstools + fern ring + moss) ----
            int nursePlaced = 0;
            for (int attempt = 0; attempt < desc.nurseLogGuildCount * 30 && nursePlaced < desc.nurseLogGuildCount; ++attempt) {
                const float x = rng.range(desc.minXZ.x * 0.72f, desc.maxXZ.x * 0.72f);
                const float z = rng.range(desc.minXZ.y * 0.72f, desc.maxXZ.y * 0.72f);
                const float y = sampleY(x, z);
                const float slope = estimateSlopeDeg(desc, x, z);
                if (y < desc.waterLevelY + 0.35f || y > desc.alpineAltitudeY - 0.5f || slope > 18.0f) continue;
                if (collidesSolid({x, z}, 2.4f)) continue;

                const float yaw = rng.range(0.0f, kTwoPi);
                out.placements.push_back({BiomeAssetKind::FallenLog, EcologicalGuildKind::NurseLog, {x, y + 0.16f, z}, yaw, 1.0f, 1.85f, true});
                out.placements.push_back({BiomeAssetKind::ShelfPolypores, EcologicalGuildKind::NurseLog, {x + std::cos(yaw) * 0.4f, y + 0.24f, z + std::sin(yaw) * 0.4f}, yaw, 1.15f, 0.25f, false});
                out.placements.push_back({BiomeAssetKind::Toadstools, EcologicalGuildKind::NurseLog, {x - std::sin(yaw) * 0.85f, y, z + std::cos(yaw) * 0.85f}, yaw + 0.5f, 1.25f, 0.25f, false});
                out.placements.push_back({BiomeAssetKind::MossCushion, EcologicalGuildKind::NurseLog, {x + std::sin(yaw) * 0.90f, y, z - std::cos(yaw) * 0.90f}, yaw, 1.10f, 0.45f, false});
                for (int f = 0; f < 3; ++f) {
                    const float fa = yaw + static_cast<float>(f) * 2.1f + 0.4f;
                    const float fx = x + std::cos(fa) * 1.45f;
                    const float fz = z + std::sin(fa) * 1.45f;
                    out.placements.push_back({BiomeAssetKind::SwordFern, EcologicalGuildKind::NurseLog, {fx, sampleY(fx, fz), fz}, fa, rng.range(0.9f, 1.2f), 0.35f, false});
                }
                ++nursePlaced;
            }

            // ---- 2. Ecological Guild B: Boulder Outcrops (granite + talus scree + ferns + moss) ----
            int boulderGuilds = 0;
            for (int attempt = 0; attempt < desc.boulderGuildCount * 30 && boulderGuilds < desc.boulderGuildCount; ++attempt) {
                const float x = rng.range(desc.minXZ.x * 0.82f, desc.maxXZ.x * 0.82f);
                const float z = rng.range(desc.minXZ.y * 0.82f, desc.maxXZ.y * 0.82f);
                const float y = sampleY(x, z);
                if (y < desc.waterLevelY + 0.10f) continue;
                if (collidesSolid({x, z}, 2.2f)) continue;

                const float yaw = rng.range(0.0f, kTwoPi);
                const float sc = rng.range(0.90f, 1.35f);
                out.placements.push_back({BiomeAssetKind::GraniteBoulder, EcologicalGuildKind::BoulderOutcrop, {x, y - 0.12f, z}, yaw, sc, 1.55f * sc, true});
                out.placements.push_back({BiomeAssetKind::TalusScree, EcologicalGuildKind::BoulderOutcrop, {x + std::cos(yaw) * 1.4f, sampleY(x + std::cos(yaw) * 1.4f, z + std::sin(yaw) * 1.4f), z + std::sin(yaw) * 1.4f}, yaw + 1.1f, 0.85f, 0.6f, false});
                out.placements.push_back({BiomeAssetKind::SwordFern, EcologicalGuildKind::BoulderOutcrop, {x - std::cos(yaw) * 1.3f, sampleY(x - std::cos(yaw) * 1.3f, z - std::sin(yaw) * 1.3f), z - std::sin(yaw) * 1.3f}, yaw, 1.1f, 0.35f, false});
                ++boulderGuilds;
            }

            // ---- 3. Poisson-Disk Altitude/Moisture/Slope-Driven Forest Placement ----
            int treesPlaced = 0;
            const int maxTreeAttempts = desc.targetTreeCount * 28;
            for (int attempt = 0; attempt < maxTreeAttempts && treesPlaced < desc.targetTreeCount; ++attempt) {
                const float x = rng.range(desc.minXZ.x, desc.maxXZ.x);
                const float z = rng.range(desc.minXZ.y, desc.maxXZ.y);
                const float y = sampleY(x, z);
                const float slope = estimateSlopeDeg(desc, x, z);
                const float moist = sampleMoist(x, z);

                if (y < desc.waterLevelY + 0.22f) continue;
                if (slope > desc.cliffSlopeDeg) continue;

                // Keep a natural sunlit meadow clearing near the center (r < 9m)
                const float centerR = std::sqrt(x * x + z * z);
                if (centerR < 8.5f && rng.nextFloat() < 0.88f) continue;

                const float treeRadius = desc.minTreeSpacing * 0.5f;
                if (collidesSolid({x, z}, treeRadius)) continue;

                BiomeAssetKind kind = BiomeAssetKind::Pine;
                if (y >= desc.alpineAltitudeY) {
                    kind = (rng.nextFloat() < 0.72f) ? BiomeAssetKind::AlpineSpruce : BiomeAssetKind::CoastalPine;
                } else if (moist > 0.68f) {
                    kind = (rng.nextFloat() < 0.62f) ? BiomeAssetKind::ElderWillow : BiomeAssetKind::Birch;
                } else if (slope > 22.0f) {
                    kind = (rng.nextFloat() < 0.70f) ? BiomeAssetKind::CoastalPine : BiomeAssetKind::DeadSnag;
                } else {
                    const float roll = rng.nextFloat();
                    if (roll < 0.30f)      kind = BiomeAssetKind::Oak;
                    else if (roll < 0.55f) kind = BiomeAssetKind::Pine;
                    else if (roll < 0.74f) kind = BiomeAssetKind::Birch;
                    else if (roll < 0.90f) kind = BiomeAssetKind::AutumnMaple;
                    else                   kind = BiomeAssetKind::DeadSnag;
                }

                const float sc = rng.range(0.84f, 1.18f);
                out.placements.push_back({kind, EcologicalGuildKind::GroveClearing, {x, y, z}, rng.range(0.0f, kTwoPi), sc, treeRadius, true});
                out.canopyCenters.push_back({x, y + 4.0f * sc, z});
                ++treesPlaced;

                // Shade-loving understory ferns & berry bushes nestled under tree canopy drip-line
                if (kind != BiomeAssetKind::DeadSnag && rng.nextFloat() < 0.65f) {
                    const float ua = rng.range(0.0f, kTwoPi);
                    const float ur = rng.range(1.8f, 3.4f);
                    const float ux = x + std::cos(ua) * ur;
                    const float uz = z + std::sin(ua) * ur;
                    const float uy = sampleY(ux, uz);
                    if (uy > desc.waterLevelY + 0.15f && !isInsideCliffFootprint(desc, {ux, uz}, 0.5f)) {
                        const BiomeAssetKind uKind = (rng.nextFloat() < 0.58f) ? BiomeAssetKind::SwordFern : BiomeAssetKind::BerryBush;
                        out.placements.push_back({uKind, EcologicalGuildKind::GroveClearing, {ux, uy, uz}, rng.range(0.0f, kTwoPi), rng.range(0.85f, 1.2f), 0.45f, false});
                    }
                }
            }

            // ---- 4. Scattered Highland & Slope Boulders ----
            int bouldersPlaced = 0;
            for (int attempt = 0; attempt < desc.targetBoulderCount * 24 && bouldersPlaced < desc.targetBoulderCount; ++attempt) {
                const float x = rng.range(desc.minXZ.x, desc.maxXZ.x);
                const float z = rng.range(desc.minXZ.y, desc.maxXZ.y);
                const float y = sampleY(x, z);
                if (y < desc.waterLevelY - 0.15f) continue;
                const float bRad = desc.minBoulderSpacing * 0.45f;
                if (collidesSolid({x, z}, bRad)) continue;

                const float sc = rng.range(0.75f, 1.30f);
                out.placements.push_back({BiomeAssetKind::GraniteBoulder, EcologicalGuildKind::None, {x, y - 0.10f, z}, rng.range(0.0f, kTwoPi), sc, bRad, true});
                ++bouldersPlaced;
            }

            // ---- 5. Sunlit Clearing Wildflowers & Riparian Cattails ----
            int flowersPlaced = 0;
            for (int attempt = 0; attempt < desc.wildflowerPatchCount * 20 && flowersPlaced < desc.wildflowerPatchCount; ++attempt) {
                const float x = rng.range(desc.minXZ.x * 0.65f, desc.maxXZ.x * 0.65f);
                const float z = rng.range(desc.minXZ.y * 0.65f, desc.maxXZ.y * 0.65f);
                const float y = sampleY(x, z);
                const float moist = sampleMoist(x, z);
                if (y < desc.waterLevelY + 0.05f || y > desc.alpineAltitudeY) continue;
                if (isInsideCliffFootprint(desc, {x, z}, 1.0f)) continue;

                // Prefer sunlit spots outside deep tree trunks
                bool underTrunk = false;
                for (const auto& cc : out.canopyCenters) {
                    const glm::vec2 d(x - cc.x, z - cc.z);
                    if (glm::dot(d, d) < 4.5f) { underTrunk = true; break; }
                }
                if (underTrunk) continue;

                BiomeAssetKind fk = BiomeAssetKind::Lupine;
                if (moist > 0.72f) {
                    fk = BiomeAssetKind::Cattails;
                } else {
                    const int pick = rng.rangeInt(0, 2);
                    fk = (pick == 0) ? BiomeAssetKind::Lupine : (pick == 1 ? BiomeAssetKind::Poppy : BiomeAssetKind::Daisy);
                }
                out.placements.push_back({fk, EcologicalGuildKind::None, {x, y, z}, rng.range(0.0f, kTwoPi), rng.range(0.95f, 1.35f), 0.35f, false});
                ++flowersPlaced;
            }

            out.illegalOverlapCount = auditZeroIllegalOverlaps(out, desc);
            return out;
        }

    } // namespace Biome

} // namespace Flora
} // namespace Lu
