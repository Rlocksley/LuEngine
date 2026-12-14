#pragma once

#include "ProcTex.hpp"
#include "component/Material.hpp"
#include "flecs.h"

#include <string>
#include <vector>

namespace Fantasy {
namespace Textures {

    constexpr uint32_t kDefaultTexSize = 512u;

    struct MaterialPalette {
        Lu::ProcTex::RegisteredPbrSet meadowTurf{};
        Lu::ProcTex::RegisteredPbrSet forestMoss{};
        Lu::ProcTex::RegisteredPbrSet dirtTrail{};
        Lu::ProcTex::RegisteredPbrSet cliffRock{};
        Lu::ProcTex::RegisteredPbrSet pineBark{};
        Lu::ProcTex::RegisteredPbrSet oakBark{};
        Lu::ProcTex::RegisteredPbrSet birchBark{};
        Lu::ProcTex::RegisteredPbrSet oakLeaf{};
        Lu::ProcTex::RegisteredPbrSet birchLeaf{};
        Lu::ProcTex::RegisteredPbrSet pineNeedle{};
        Lu::ProcTex::RegisteredPbrSet fernFrond{};
        Lu::ProcTex::RegisteredPbrSet bushLeaf{};
        Lu::ProcTex::RegisteredPbrSet boulderStone{};
        Lu::ProcTex::RegisteredPbrSet runeStone{};

        Lu::Component::Material terrain{};
        Lu::Component::Material pineBarkMat{};
        Lu::Component::Material pineLeafMat{};
        Lu::Component::Material oakBarkMat{};
        Lu::Component::Material oakLeafMat{};
        Lu::Component::Material birchBarkMat{};
        Lu::Component::Material birchLeafMat{};
        Lu::Component::Material bushMat{};
        Lu::Component::Material fernMat{};
        Lu::Component::Material wildflowerMat{};
        Lu::Component::Material mushroomMat{};
        Lu::Component::Material stoneMat{};
        Lu::Component::Material standingStoneMat{};
    };

    inline std::vector<Lu::ProcTex::PresetId> allFantasyPresets() {
        using Lu::ProcTex::PresetId;
        return {
            PresetId::MeadowTurf,
            PresetId::ForestMossLitter,
            PresetId::DirtTrail,
            PresetId::HighlandCliffRock,
            PresetId::PineBarkPlated,
            PresetId::OakBarkGnarled,
            PresetId::BirchBarkPapery,
            PresetId::OakLeafCluster,
            PresetId::BirchLeafCluster,
            PresetId::PineNeedleSpray,
            PresetId::FernFrond,
            PresetId::BushFoliageCluster,
            PresetId::GraniteBoulderMossy,
            PresetId::WeatheredRuneMonolith
        };
    }

    inline bool ensureGeneratedTexturesOnDisk(uint32_t size = kDefaultTexSize) {
        return Lu::ProcTex::bakePresetsToDisk(allFantasyPresets(), Lu::ProcTex::kDefaultCacheDir, size);
    }

    inline MaterialPalette registerFantasyMaterialPalette(flecs::world& world, uint32_t size = kDefaultTexSize) {
        ensureGeneratedTexturesOnDisk(size);

        using Lu::ProcTex::PresetId;
        auto load = [&](PresetId id, const std::string& tag) {
            return Lu::ProcTex::loadOrSynthesizePreset(
                world, "Tex::FantasyV2::" + tag, id, Lu::ProcTex::kDefaultCacheDir, size);
        };

        MaterialPalette p{};
        p.meadowTurf   = load(PresetId::MeadowTurf,            "MeadowTurf");
        p.forestMoss   = load(PresetId::ForestMossLitter,      "ForestMoss");
        p.dirtTrail    = load(PresetId::DirtTrail,             "DirtTrail");
        p.cliffRock    = load(PresetId::HighlandCliffRock,     "CliffRock");
        p.pineBark     = load(PresetId::PineBarkPlated,        "PineBark");
        p.oakBark      = load(PresetId::OakBarkGnarled,        "OakBark");
        p.birchBark    = load(PresetId::BirchBarkPapery,       "BirchBark");
        p.oakLeaf      = load(PresetId::OakLeafCluster,        "OakLeaf");
        p.birchLeaf    = load(PresetId::BirchLeafCluster,      "BirchLeaf");
        p.pineNeedle   = load(PresetId::PineNeedleSpray,       "PineNeedle");
        p.fernFrond    = load(PresetId::FernFrond,             "FernFrond");
        p.bushLeaf     = load(PresetId::BushFoliageCluster,    "BushLeaf");
        p.boulderStone = load(PresetId::GraniteBoulderMossy,   "BoulderStone");
        p.runeStone    = load(PresetId::WeatheredRuneMonolith, "RuneStone");

        // 4-Layer Biome Splat Terrain Material (consumed by shader/terrain_splat_pbr.frag)
        //   textures[0]=Meadow, [1]=Moss, [2]=Dirt, [3]=CliffRock, [4]=Detail Normal
        p.terrain = Lu::Component::Material{
            .albedo    = {1.0f, 1.0f, 1.0f, 1.0f},
            .ambient   = {0.18f, 0.20f, 0.22f, 1.0f},
            .roughness = 0.88f,
            .metallic  = 0.0f
        };
        p.terrain.textures[0] = p.meadowTurf.albedo;
        p.terrain.textures[1] = p.forestMoss.albedo;
        p.terrain.textures[2] = p.dirtTrail.albedo;
        p.terrain.textures[3] = p.cliffRock.albedo;
        p.terrain.textures[4] = p.cliffRock.normal;

        p.pineBarkMat      = Lu::ProcTex::makeMaterial(p.pineBark,     {1.00f, 1.00f, 1.00f, 1.0f}, {0.14f, 0.13f, 0.11f, 1.0f}, 0.90f);
        p.pineLeafMat      = Lu::ProcTex::makeMaterial(p.pineNeedle,   {1.02f, 1.06f, 1.00f, 1.0f}, {0.12f, 0.16f, 0.12f, 1.0f}, 0.72f);
        p.oakBarkMat       = Lu::ProcTex::makeMaterial(p.oakBark,      {1.00f, 1.00f, 1.00f, 1.0f}, {0.14f, 0.13f, 0.11f, 1.0f}, 0.90f);
        p.oakLeafMat       = Lu::ProcTex::makeMaterial(p.oakLeaf,      {1.00f, 1.02f, 0.98f, 1.0f}, {0.13f, 0.18f, 0.10f, 1.0f}, 0.68f);
        p.birchBarkMat     = Lu::ProcTex::makeMaterial(p.birchBark,    {1.00f, 1.00f, 1.00f, 1.0f}, {0.20f, 0.20f, 0.18f, 1.0f}, 0.76f);
        p.birchLeafMat     = Lu::ProcTex::makeMaterial(p.birchLeaf,    {1.02f, 1.04f, 0.96f, 1.0f}, {0.16f, 0.20f, 0.12f, 1.0f}, 0.66f);
        p.bushMat          = Lu::ProcTex::makeMaterial(p.bushLeaf,     {1.00f, 1.02f, 0.98f, 1.0f}, {0.12f, 0.18f, 0.10f, 1.0f}, 0.74f);
        p.fernMat          = Lu::ProcTex::makeMaterial(p.fernFrond,    {1.00f, 1.04f, 0.96f, 1.0f}, {0.14f, 0.20f, 0.12f, 1.0f}, 0.66f);
        p.wildflowerMat    = Lu::Component::Material{.albedo = {1.0f, 1.0f, 1.0f, 1.0f}, .ambient = {0.22f, 0.22f, 0.22f, 1.0f}, .roughness = 0.62f};
        p.mushroomMat      = Lu::Component::Material{.albedo = {1.0f, 1.0f, 1.0f, 1.0f}, .ambient = {0.20f, 0.18f, 0.16f, 1.0f}, .roughness = 0.58f};
        p.stoneMat         = Lu::ProcTex::makeMaterial(p.boulderStone, {1.02f, 1.02f, 1.02f, 1.0f}, {0.18f, 0.18f, 0.20f, 1.0f}, 0.84f);
        p.standingStoneMat = Lu::ProcTex::makeMaterial(p.runeStone,    {1.00f, 1.02f, 1.06f, 1.0f}, {0.18f, 0.19f, 0.22f, 1.0f}, 0.80f);
        return p;
    }

} // namespace Textures
} // namespace Fantasy
