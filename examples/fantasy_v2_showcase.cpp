// =============================================================================
// LuEngine Fantasy World v2 — "Half-Through-The-Phases" AAA Showcase (Phases 1-3)
//
// Brings together:
//   * Phase 1 (Lu::ProcTex): Multithreaded procedural PBR texture sets
//     (Albedo sRGB, Scharr Normal UNORM, packed Roughness/AO/Translucency/Height)
//     and alpha-cutout botanical leaf/needle/fern cards.
//   * Phase 2 (Lu::Flora): Parallel-transport bent & branching trees (Pine,
//     Gnarled Oak, Silver Birch, Elder Willow), curved foliage cards, ferns,
//     woody bushes, wildflowers, mushrooms, Voronoi cliff boulders, fallen log,
//     and runic standing stone.
//   * Phase 3 (AAA Atmosphere & VSM Shadows): Physically based Rayleigh+Mie sky
//     sphere, limb-darkened sun disc, animated cirrus & cumulus clouds, unified
//     aerial perspective fog, hemisphere ambient, backlit foliage SSS, and
//     Virtual Shadow Mapping (VSM) with Static/Dynamic dual-cache + PCSS/SMRT.
//
// Controls:
//   WASD + Mouse : Fly Camera (carries GrassTrampler to brush grass/ferns/skeletal bushes!)
//   T / Y        : Scrub Time-of-Day backward / forward (Dawn -> Noon -> Sunset)
//   C            : Toggle automatic Day/Night Sun Cycle
//   G            : Cycle Wind Preset (Calm -> Breezy -> Stormy) across Grass, Skeleton Trees & Forest
//   1 - 5        : VSM Debug Overlays (1=Off, 2=Clipmap, 3=Cache, 4=Grid, 5=Atlas)
//   F            : Cycle VSM Shadow Filter (SMRT -> 16-tap PCF -> 1-tap Hard)
//
// Usage:
//   lu_fantasy_v2_showcase.exe            -> Interactive Vulkan 3D AAA Showcase
//   lu_fantasy_v2_showcase.exe --hd       -> Bake/load 1024x1024 textures
//   lu_fantasy_v2_showcase.exe --headless -> Automated Phase 1-3 sanity check
// =============================================================================

#include "App.hpp"
#include "ProcTex.hpp"
#include "Flora.hpp"
#include "AtmosphereModule.hpp"
#include "WindModule.hpp"
#include "FlyingCamera.hpp"
#include "GrassModule.hpp"
#include "FireVfxModule.hpp"
#include "VirtualShadowPackage.hpp"
#include "component/InputState.hpp"
#include "component/Light.hpp"
#include "component/Material.hpp"
#include "component/Mesh.hpp"
#include "component/MultiMesh.hpp"
#include "component/Static.hpp"
#include "component/Transform.hpp"
#include "component/TransformGpu.hpp"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

namespace Showcase {

    static uint32_t gTextureSize = 512u;

    inline float sampleShowcaseHeight(float x, float z) {
        const float r = std::sqrt(x * x + z * z);
        const float clearing = Lu::Flora::Math::smoothstep(9.0f, 24.0f, r);
        const float hills = std::sin(x * 0.065f) * std::cos(z * 0.055f) * 3.2f
                          + std::sin(x * 0.14f + z * 0.11f) * 0.85f
                          + std::cos(x * 0.03f - z * 0.04f) * 2.1f;
        return hills * clearing;
    }

    inline glm::vec3 sampleShowcaseNormal(float x, float z) {
        constexpr float e = 0.25f;
        const float hx = sampleShowcaseHeight(x + e, z) - sampleShowcaseHeight(x - e, z);
        const float hz = sampleShowcaseHeight(x, z + e) - sampleShowcaseHeight(x, z - e);
        return glm::normalize(glm::vec3(-hx, 2.0f * e, -hz));
    }

    inline Lu::Flora::MeshData buildShowcaseTerrain(float halfExtent = 68.0f, int gridN = 96) {
        Lu::Flora::MeshData out{};
        const int stride = gridN + 1;
        out.vertices.reserve(static_cast<size_t>(stride * stride));

        for (int gz = 0; gz <= gridN; ++gz) {
            const float fz = static_cast<float>(gz) / static_cast<float>(gridN);
            const float wz = (fz * 2.0f - 1.0f) * halfExtent;
            for (int gx = 0; gx <= gridN; ++gx) {
                const float fx = static_cast<float>(gx) / static_cast<float>(gridN);
                const float wx = (fx * 2.0f - 1.0f) * halfExtent;
                const float wy = sampleShowcaseHeight(wx, wz);
                const glm::vec3 n = sampleShowcaseNormal(wx, wz);

                const float r = std::sqrt(wx * wx + wz * wz);
                const float pathMask = 1.0f - Lu::Flora::Math::smoothstep(3.0f, 11.0f, r);
                const float slope = 1.0f - n.y;
                glm::vec3 col = glm::mix(glm::vec3(0.82f, 0.92f, 0.72f), glm::vec3(0.96f, 0.88f, 0.74f), pathMask * 0.55f);
                col = glm::mix(col, glm::vec3(0.68f, 0.66f, 0.62f), Lu::Flora::Math::smoothstep(0.14f, 0.35f, slope));

                out.vertices.push_back(Lu::Vertex::Mesh{
                    {wx, wy, wz}, n, glm::vec4(col, 1.0f), {wx * 0.18f, wz * 0.18f}
                });
            }
        }

        out.indices.reserve(static_cast<size_t>(gridN * gridN) * 6u);
        for (int gz = 0; gz < gridN; ++gz) {
            for (int gx = 0; gx < gridN; ++gx) {
                const uint32_t i00 = static_cast<uint32_t>(gz * stride + gx);
                const uint32_t i10 = i00 + 1u;
                const uint32_t i01 = i00 + static_cast<uint32_t>(stride);
                const uint32_t i11 = i01 + 1u;
                Lu::Flora::Math::emitCwTriIndices(out, i00, i10, i01, {0, 1, 0});
                Lu::Flora::Math::emitCwTriIndices(out, i10, i11, i01, {0, 1, 0});
            }
        }
        return out;
    }

    struct HalfThroughShowcaseModule {
        explicit HalfThroughShowcaseModule(flecs::world& world) {
            Lu::Assets::ScopedRootScope rootScope(world);
            world.import<Lu::Module::FlyingCamera>();
            world.import<Lu::Module::Atmosphere>();
            world.import<Lu::Module::Grass>();
            world.import<Lu::Module::Wind>();
            world.import<Lu::Module::FireVfx>();

            printf("\n=== LuEngine Fantasy v2 Showcase (Phases 1-4: ProcTex + Flora + Atmosphere + VSM + Living Wind) ===\n");
            printf("  WASD + Mouse : Fly Camera (fly near hero bushes/grass to brush them!)\n");
            printf("  T / Y        : Scrub Time-of-Day (Dawn -> Golden Hour -> Noon -> Sunset -> Night)\n");
            printf("  C            : Toggle Automatic Day/Night Cycle\n");
            printf("  G            : Cycle Wind Preset (Calm -> Breezy -> Stormy)\n");
            printf("  1 - 5        : VSM Debug Overlay (1=Off, 2=Clipmaps, 3=Cache, 4=Grid, 5=Atlas)\n");
            printf("  F            : Cycle VSM Filter (SMRT Contact-Hardening -> 16-tap PCF -> 1-tap)\n\n");

            // ---- 1. Pipelines (Phases 3 & 4: AAA PBR + Foliage SSS + Skeleton Flora + GPU Tree Wind) ----
            const flecs::entity opaqueAtmoPipe = Lu::Assets::registerMeshPipe(world, Lu::GraphicsPipelineConfig{
                .name = "MeshPipe::ShowcaseOpaqueAtmo",
                .capacity = 2048,
                .vertexShader = "shader/mesh_basic.vert.spv",
                .fragmentShader = "shader/mesh_pbr_atmo.frag.spv"
            });

            const flecs::entity foliageAtmoPipe = Lu::Assets::registerMeshPipe(world, Lu::GraphicsPipelineConfig{
                .name = "MeshPipe::ShowcaseFoliageAtmo",
                .capacity = 2048,
                .vertexShader = "shader/mesh_basic.vert.spv",
                .fragmentShader = "shader/mesh_pbr_atmo.frag.spv",
                .cullMode = VK_CULL_MODE_NONE,
                .vsmCullMode = VK_CULL_MODE_NONE
            });

            const flecs::entity skelWoodPipe = Lu::Assets::registerSkeletonPipe(world, Lu::GraphicsPipelineConfig{
                .name = "SkeletonPipe::ShowcaseFloraWood",
                .capacity = 1024,
                .vertexShader = "shader/skeleton_basic.vert.spv",
                .fragmentShader = "shader/skeleton_pbr_atmo.frag.spv"
            });

            const flecs::entity skelFoliagePipe = Lu::Assets::registerSkeletonPipe(world, Lu::GraphicsPipelineConfig{
                .name = "SkeletonPipe::ShowcaseFloraFoliage",
                .capacity = 1024,
                .vertexShader = "shader/skeleton_basic.vert.spv",
                .fragmentShader = "shader/skeleton_pbr_atmo.frag.spv",
                .cullMode = VK_CULL_MODE_NONE,
                .vsmCullMode = VK_CULL_MODE_NONE
            });

            const flecs::entity mmOpaquePipe = Lu::Assets::registerMultiMeshPipe(world, Lu::GraphicsPipelineConfig{
                .name = "MultiMeshPipe::ShowcaseOpaquePbr",
                .capacity = 256,
                .vertexShader = "shader/multi_mesh_basic.vert.spv",
                .fragmentShader = "shader/multi_mesh_pbr_foliage.frag.spv"
            });

            const flecs::entity mmWindWoodPipe = Lu::Assets::registerMultiMeshPipe(world, Lu::GraphicsPipelineConfig{
                .name = "MultiMeshPipe::ShowcaseWindWoodPbr",
                .capacity = 256,
                .vertexShader = "shader/multi_mesh_tree_wind.vert.spv",
                .fragmentShader = "shader/multi_mesh_pbr_foliage.frag.spv",
                .vsmVertexShader = "shader/vsm_multimesh_tree_wind.vert.spv"
            });

            const flecs::entity mmWindFoliagePipe = Lu::Assets::registerMultiMeshPipe(world, Lu::GraphicsPipelineConfig{
                .name = "MultiMeshPipe::ShowcaseWindFoliagePbr",
                .capacity = 256,
                .vertexShader = "shader/multi_mesh_tree_wind.vert.spv",
                .fragmentShader = "shader/multi_mesh_pbr_foliage.frag.spv",
                .cullMode = VK_CULL_MODE_NONE,
                .vsmVertexShader = "shader/vsm_multimesh_tree_wind.vert.spv",
                .vsmCullMode = VK_CULL_MODE_NONE
            });

            // ---- 2. Phase 1: Bake & Register Procedural PBR Texture Palette ----
            using Lu::ProcTex::PresetId;
            const std::vector<PresetId> neededPresets = {
                PresetId::MeadowTurf,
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
            Lu::ProcTex::bakePresetsToDisk(neededPresets, Lu::ProcTex::kDefaultCacheDir, gTextureSize);

            auto regMat = [&](PresetId id, const std::string& tag, const glm::vec4& tint = glm::vec4(1.0f), float rough = 0.85f) {
                const auto set = Lu::ProcTex::loadOrSynthesizePreset(world, "Tex::Showcase::" + tag, id, Lu::ProcTex::kDefaultCacheDir, gTextureSize);
                return Lu::ProcTex::makeMaterial(set, tint, glm::vec4(0.16f, 0.18f, 0.20f, 1.0f), rough, 0.0f);
            };

            const auto matTerrain   = regMat(PresetId::MeadowTurf,            "MeadowTurf",  {1.0f, 1.0f, 1.0f, 1.0f}, 0.88f);
            const auto matPineBark  = regMat(PresetId::PineBarkPlated,        "PineBark",    {1.0f, 1.0f, 1.0f, 1.0f}, 0.90f);
            const auto matOakBark   = regMat(PresetId::OakBarkGnarled,        "OakBark",     {1.0f, 1.0f, 1.0f, 1.0f}, 0.90f);
            const auto matBirchBark = regMat(PresetId::BirchBarkPapery,       "BirchBark",   {1.0f, 1.0f, 1.0f, 1.0f}, 0.76f);
            const auto matOakLeaf   = regMat(PresetId::OakLeafCluster,        "OakLeaf",     {1.0f, 1.0f, 1.0f, 1.0f}, 0.68f);
            const auto matBirchLeaf = regMat(PresetId::BirchLeafCluster,      "BirchLeaf",   {1.0f, 1.0f, 1.0f, 1.0f}, 0.65f);
            const auto matPineLeaf  = regMat(PresetId::PineNeedleSpray,       "PineNeedle",  {1.0f, 1.0f, 1.0f, 1.0f}, 0.70f);
            const auto matFern      = regMat(PresetId::FernFrond,             "FernFrond",   {1.0f, 1.0f, 1.0f, 1.0f}, 0.64f);
            const auto matBush      = regMat(PresetId::BushFoliageCluster,    "BushLeaf",    {1.0f, 1.0f, 1.0f, 1.0f}, 0.72f);
            const auto matBoulder   = regMat(PresetId::GraniteBoulderMossy,   "Boulder",     {1.0f, 1.0f, 1.0f, 1.0f}, 0.84f);
            const auto matRune      = regMat(PresetId::WeatheredRuneMonolith, "RuneStone",   {1.0f, 1.0f, 1.0f, 1.0f}, 0.80f);
            const Lu::Component::Material matFlower{.albedo = {1.0f, 1.0f, 1.0f, 1.0f}, .ambient = {0.2f, 0.2f, 0.2f, 1.0f}, .roughness = 0.60f};
            const Lu::Component::Material matMush  {.albedo = {1.0f, 1.0f, 1.0f, 1.0f}, .ambient = {0.2f, 0.2f, 0.2f, 1.0f}, .roughness = 0.58f};

            // ---- 3. Terrain Mesh (Static for VSM Static Page Caching!) ----
            {
                const auto terrainData = buildShowcaseTerrain(68.0f, 96);
                const flecs::entity terrainMesh = Lu::Assets::registerMeshGeometry(
                    world, "Mesh::ShowcaseTerrain", terrainData.vertices, terrainData.indices);
                const auto tEnt = world.entity("ShowcaseTerrain")
                    .add<Lu::Component::Static>()
                    .set(Lu::Component::Transform{glm::vec3(0.0f), glm::vec3(0.0f), glm::vec3(1.0f)})
                    .add<Lu::Component::TransformGpu>();
                world.entity("ShowcaseTerrain_Mesh")
                    .child_of(tEnt)
                    .set(Lu::Component::Mesh{.mesh = terrainMesh, .pipeline = opaqueAtmoPipe})
                    .set(matTerrain);
            }

            // ---- 4. Phase 2: Register Procedural Flora & Rock Geometries ----
            const auto pineBuild   = Lu::Flora::Species::buildPineTree(1001u, Lu::Flora::LodLevel::LOD0);
            const auto oakBuild    = Lu::Flora::Species::buildOakTree(2003u, Lu::Flora::LodLevel::LOD0);
            const auto birchBuild  = Lu::Flora::Species::buildBirchTree(3007u, Lu::Flora::LodLevel::LOD0);
            const auto willowBuild = Lu::Flora::Species::buildElderWillow(4009u, Lu::Flora::LodLevel::LOD0);
            const auto fernBuild   = Lu::Flora::Species::buildFernRosette(5101u, Lu::Flora::LodLevel::LOD0);
            const auto bushBuild   = Lu::Flora::Species::buildWoodyBush(5203u, Lu::Flora::LodLevel::LOD0);
            const auto flwGold     = Lu::Flora::Species::buildWildflowerCluster(5309u, {0.98f, 0.80f, 0.16f}, {0.55f, 0.26f, 0.05f});
            const auto flwLav      = Lu::Flora::Species::buildWildflowerCluster(5321u, {0.72f, 0.48f, 0.96f}, {0.35f, 0.20f, 0.50f});
            const auto mushRed     = Lu::Flora::Species::buildMushroomCluster(5413u, {0.78f, 0.15f, 0.10f});

            const auto regPine   = Lu::Flora::registerFloraBuild(world, "Flora::PineA",   pineBuild);
            const auto regOak    = Lu::Flora::registerFloraBuild(world, "Flora::OakA",    oakBuild);
            const auto regBirch  = Lu::Flora::registerFloraBuild(world, "Flora::BirchA",  birchBuild);
            const auto regWillow = Lu::Flora::registerFloraBuild(world, "Flora::WillowA", willowBuild);
            const auto regFern   = Lu::Flora::registerFloraBuild(world, "Flora::FernA",   fernBuild);
            const auto regBush   = Lu::Flora::registerFloraBuild(world, "Flora::BushA",   bushBuild);
            const auto regFlwG   = Lu::Flora::registerFloraBuild(world, "Flora::FlwGold", flwGold);
            const auto regFlwL   = Lu::Flora::registerFloraBuild(world, "Flora::FlwLav",  flwLav);
            const auto regMush   = Lu::Flora::registerFloraBuild(world, "Flora::MushRed", mushRed);

            const auto boulderMeshA = Lu::Flora::registerRockMesh(world, "Flora::BoulderA", Lu::Flora::Rocks::buildCliffBoulder(6001u, {1.6f, 1.1f, 1.4f}));
            const auto boulderMeshB = Lu::Flora::registerRockMesh(world, "Flora::BoulderB", Lu::Flora::Rocks::buildCliffBoulder(6047u, {1.2f, 0.85f, 1.1f}));
            const auto fallenLogMesh = Lu::Flora::registerRockMesh(world, "Flora::FallenLog", Lu::Flora::Rocks::buildFallenLog(6209u, 4.2f, 0.30f));
            const auto runeStoneMesh = Lu::Flora::registerRockMesh(world, "Flora::RuneStone", Lu::Flora::Rocks::buildRuneStandingStone(6311u, 4.4f));

            // ---- 5. Phase 4: Procedural SkeletonMesh Hero Grove (Swaying in Wind + VSM Dynamic Shadows!) ----
            const auto skelOakPrefab = Lu::Flora::SkeletonBuilder::registerProceduralFloraSkeleton(
                world, Lu::Flora::SkeletonBuilder::buildFloraSkeleton("HeroOakSkel", oakBuild, 4, 32),
                matOakBark, matOakLeaf, skelWoodPipe, skelFoliagePipe, "HeroOakWindGraph");
            const auto skelPinePrefab = Lu::Flora::SkeletonBuilder::registerProceduralFloraSkeleton(
                world, Lu::Flora::SkeletonBuilder::buildFloraSkeleton("HeroPineSkel", pineBuild, 4, 38),
                matPineBark, matPineLeaf, skelWoodPipe, skelFoliagePipe, "HeroPineWindGraph");
            const auto skelBirchPrefab = Lu::Flora::SkeletonBuilder::registerProceduralFloraSkeleton(
                world, Lu::Flora::SkeletonBuilder::buildFloraSkeleton("HeroBirchSkel", birchBuild, 4, 28),
                matBirchBark, matBirchLeaf, skelWoodPipe, skelFoliagePipe, "HeroBirchWindGraph");
            const auto skelWillowPrefab = Lu::Flora::SkeletonBuilder::registerProceduralFloraSkeleton(
                world, Lu::Flora::SkeletonBuilder::buildFloraSkeleton("HeroWillowSkel", willowBuild, 4, 28),
                matOakBark, matBirchLeaf, skelWoodPipe, skelFoliagePipe, "HeroWillowWindGraph");
            const auto skelBushPrefab = Lu::Flora::SkeletonBuilder::registerProceduralFloraSkeleton(
                world, Lu::Flora::SkeletonBuilder::buildFloraSkeleton("HeroBushSkel", bushBuild, 2, 20),
                matOakBark, matBush, skelWoodPipe, skelFoliagePipe, "HeroBushWindGraph");

            auto spawnHeroSkeletonFlora = [&](const std::string& name, flecs::entity prefab,
                                              const std::string& graphName,
                                              float x, float z, float yaw, float scale, float brushR) {
                const float y = sampleShowcaseHeight(x, z);
                Lu::Component::Transform t{};
                t.position = {x, y, z};
                t.rotation = glm::angleAxis(yaw, glm::vec3(0, 1, 0));
                t.scale = glm::vec3(scale);

                auto sm = Lu::Component::AnimationStateMachine::create(graphName);
                const Lu::Core::ParamId windParam = sm.findParam("windIntensity");
                const Lu::Core::StateId brushSt   = sm.findState("BrushImpact");

                world.entity(name.c_str())
                    .is_a(prefab)
                    .set(t)
                    .set(sm)
                    .set(Lu::Component::WindSkeletonTreeTag{
                        .windIntensityParam = windParam,
                        .brushImpactState = brushSt,
                        .brushRadius = brushR
                    });
            };

            auto spawnHeroFlora = [&](const std::string& name, const Lu::Flora::RegisteredFloraLod& reg,
                                      float x, float z, float yaw, float scale,
                                      const Lu::Component::Material& woodMat,
                                      const Lu::Component::Material& leafMat) {
                const float y = sampleShowcaseHeight(x, z);
                Lu::Component::Transform t{};
                t.position = {x, y, z};
                t.rotation = glm::angleAxis(yaw, glm::vec3(0, 1, 0));
                t.scale = glm::vec3(scale);
                const auto root = world.entity(name.c_str())
                    .add<Lu::Component::Static>()
                    .set(t)
                    .add<Lu::Component::TransformGpu>();
                if (reg.woodMesh.is_valid()) {
                    world.entity((name + "_Wood").c_str())
                        .child_of(root)
                        .set(Lu::Component::Mesh{.mesh = reg.woodMesh, .pipeline = opaqueAtmoPipe})
                        .set(woodMat);
                }
                if (reg.foliageMesh.is_valid()) {
                    world.entity((name + "_Foliage").c_str())
                        .child_of(root)
                        .set(Lu::Component::Mesh{.mesh = reg.foliageMesh, .pipeline = foliageAtmoPipe})
                        .set(leafMat);
                }
            };

            auto spawnHeroRock = [&](const std::string& name, flecs::entity mesh,
                                     float x, float z, float yaw, float scale,
                                     const Lu::Component::Material& mat, float yBias = 0.0f) {
                const float y = sampleShowcaseHeight(x, z) + yBias;
                Lu::Component::Transform t{};
                t.position = {x, y, z};
                t.rotation = glm::angleAxis(yaw, glm::vec3(0, 1, 0));
                t.scale = glm::vec3(scale);
                const auto root = world.entity(name.c_str())
                    .add<Lu::Component::Static>()
                    .set(t)
                    .add<Lu::Component::TransformGpu>();
                world.entity((name + "_Mesh").c_str())
                    .child_of(root)
                    .set(Lu::Component::Mesh{.mesh = mesh, .pipeline = opaqueAtmoPipe})
                    .set(mat);
            };

            // Four hero procedural SkeletonMesh trees + two interactive SkeletonMesh bushes framing the clearing
            spawnHeroSkeletonFlora("HeroOak",    skelOakPrefab,    "HeroOakWindGraph",    -9.5f, -6.0f, 0.5f, 1.05f, 2.2f);
            spawnHeroSkeletonFlora("HeroPine",   skelPinePrefab,   "HeroPineWindGraph",    9.5f, -7.5f, 1.4f, 1.00f, 2.2f);
            spawnHeroSkeletonFlora("HeroBirch",  skelBirchPrefab,  "HeroBirchWindGraph",  10.0f,  5.5f, 2.2f, 1.05f, 1.8f);
            spawnHeroSkeletonFlora("HeroWillow", skelWillowPrefab, "HeroWillowWindGraph", -9.8f,  6.5f, 0.9f, 1.00f, 2.5f);

            spawnHeroSkeletonFlora("HeroBushA",  skelBushPrefab,   "HeroBushWindGraph",   -7.2f, -4.4f, 0.4f, 1.05f, 1.5f);
            spawnHeroSkeletonFlora("HeroBushB",  skelBushPrefab,   "HeroBushWindGraph",    7.4f, -4.6f, 2.0f, 0.95f, 1.5f);

            // Hero boulders, runic monolith, fallen log, mushrooms, ferns & flowers
            spawnHeroRock("HeroRuneMonolith", runeStoneMesh, 0.0f, -12.5f, 0.15f, 1.05f, matRune);
            spawnHeroRock("HeroBoulderA",     boulderMeshA,  5.8f,  -9.5f, 0.70f, 1.15f, matBoulder, -0.10f);
            spawnHeroRock("HeroBoulderB",     boulderMeshB, -6.5f,  -9.8f, 2.10f, 1.00f, matBoulder, -0.08f);
            spawnHeroRock("HeroFallenLog",    fallenLogMesh,-6.2f,   3.2f, 0.65f, 1.00f, matOakBark);

            spawnHeroFlora("HeroFernA",   regFern, -7.6f, -2.8f, 0.7f, 1.15f, matOakBark, matFern);
            spawnHeroFlora("HeroFernB",   regFern,  6.8f, -6.2f, 2.3f, 1.10f, matOakBark, matFern);
            spawnHeroFlora("HeroFernC",   regFern, -4.8f,  4.4f, 1.5f, 1.15f, matOakBark, matFern);
            spawnHeroFlora("HeroFlwGold", regFlwG,  4.4f,  2.6f, 0.5f, 1.25f, matFlower,  matFlower);
            spawnHeroFlora("HeroFlwLav",  regFlwL,  5.2f,  1.2f, 1.8f, 1.25f, matFlower,  matFlower);
            spawnHeroFlora("HeroMush",    regMush, -5.0f,  2.6f, 0.3f, 1.30f, matMush,    matMush);

            // ---- 6. Instanced MultiMesh Outer Forest Ring (Phase 2 + Phase 3 + Phase 4 GPU Wind) ----
            {
                const auto staticRocksRoot = world.entity("ShowcaseStaticRocksRoot")
                    .add<Lu::Component::Static>()
                    .set(Lu::Component::Transform{glm::vec3(0.0f), glm::vec3(0.0f), glm::vec3(1.0f)})
                    .add<Lu::Component::TransformGpu>();

                const auto windForestRoot = world.entity("ShowcaseWindForestRoot")
                    .set(Lu::Component::Transform{glm::vec3(0.0f), glm::vec3(0.0f), glm::vec3(1.0f)})
                    .add<Lu::Component::TransformGpu>();

                std::vector<Lu::Component::MultiMeshInstance> pineTrunks, pineLeaves;
                std::vector<Lu::Component::MultiMeshInstance> oakTrunks,  oakLeaves;
                std::vector<Lu::Component::MultiMeshInstance> birchTrunks, birchLeaves;
                std::vector<Lu::Component::MultiMeshInstance> boulders, ferns;

                Lu::Flora::Math::Rng rng(7777u);
                for (int i = 0; i < 42; ++i) {
                    const float a = static_cast<float>(i) * Lu::Flora::kGoldenAngleRad + rng.range(-0.15f, 0.15f);
                    const float rad = rng.range(16.0f, 54.0f);
                    const float x = std::cos(a) * rad;
                    const float z = std::sin(a) * rad;
                    const float y = sampleShowcaseHeight(x, z);

                    Lu::Component::Transform tr{};
                    tr.position = {x, y, z};
                    tr.rotation = glm::angleAxis(rng.range(0.0f, Lu::Flora::kTwoPi), glm::vec3(0, 1, 0));
                    tr.scale = glm::vec3(rng.range(0.85f, 1.25f));

                    const int sp = i % 3;
                    if (sp == 0) {
                        pineTrunks.push_back({tr, matPineBark});
                        pineLeaves.push_back({tr, matPineLeaf});
                    } else if (sp == 1) {
                        oakTrunks.push_back({tr, matOakBark});
                        oakLeaves.push_back({tr, matOakLeaf});
                    } else {
                        birchTrunks.push_back({tr, matBirchBark});
                        birchLeaves.push_back({tr, matBirchLeaf});
                    }
                }

                for (int i = 0; i < 24; ++i) {
                    const float a = static_cast<float>(i) * Lu::Flora::kGoldenAngleRad;
                    const float rad = rng.range(14.0f, 52.0f);
                    const float x = std::cos(a) * rad;
                    const float z = std::sin(a) * rad;
                    Lu::Component::Transform tr{};
                    tr.position = {x, sampleShowcaseHeight(x, z) - 0.12f, z};
                    tr.rotation = glm::angleAxis(rng.range(0.0f, Lu::Flora::kTwoPi), glm::vec3(0, 1, 0));
                    tr.scale = glm::vec3(rng.range(0.8f, 1.6f));
                    boulders.push_back({tr, matBoulder});
                }

                for (int i = 0; i < 65; ++i) {
                    const float a = static_cast<float>(i) * Lu::Flora::kGoldenAngleRad;
                    const float rad = rng.range(10.0f, 44.0f);
                    const float x = std::cos(a) * rad;
                    const float z = std::sin(a) * rad;
                    Lu::Component::Transform tr{};
                    tr.position = {x, sampleShowcaseHeight(x, z), z};
                    tr.rotation = glm::angleAxis(rng.range(0.0f, Lu::Flora::kTwoPi), glm::vec3(0, 1, 0));
                    tr.scale = glm::vec3(rng.range(0.85f, 1.35f));
                    ferns.push_back({tr, matFern});
                }

                auto spawnMM = [&](const char* name, flecs::entity parentRoot, flecs::entity mesh, flecs::entity pipe,
                                   std::vector<Lu::Component::MultiMeshInstance> insts,
                                   const Lu::Component::WindMultiMeshTag* windTag = nullptr) {
                    if (insts.empty() || !mesh.is_valid()) return;
                    auto e = world.entity(name)
                        .child_of(parentRoot)
                        .set(Lu::Component::MultiMesh(mesh, flecs::entity::null(), pipe, std::move(insts),
                                                      glm::vec4(0.0f, 4.0f, 0.0f, 75.0f)));
                    if (windTag) {
                        e.set(Lu::Component::MultiMeshParams{})
                         .set(*windTag);
                    }
                };

                const Lu::Component::WindMultiMeshTag treeWoodWind   {.branchAmp = 0.05f, .flutterAmp = 0.0f,  .heightNorm = 8.0f, .trampleStrength = 0.0f};
                const Lu::Component::WindMultiMeshTag treeLeafWind   {.branchAmp = 0.08f, .flutterAmp = 0.05f, .heightNorm = 8.0f, .trampleStrength = 0.0f};
                const Lu::Component::WindMultiMeshTag fernWind       {.branchAmp = 0.06f, .flutterAmp = 0.04f, .heightNorm = 1.2f, .trampleStrength = 1.25f};

                spawnMM("MM_PineTrunks",  windForestRoot,  regPine.woodMesh,    mmWindWoodPipe,    std::move(pineTrunks),  &treeWoodWind);
                spawnMM("MM_PineLeaves",  windForestRoot,  regPine.foliageMesh, mmWindFoliagePipe, std::move(pineLeaves),  &treeLeafWind);
                spawnMM("MM_OakTrunks",   windForestRoot,  regOak.woodMesh,     mmWindWoodPipe,    std::move(oakTrunks),   &treeWoodWind);
                spawnMM("MM_OakLeaves",   windForestRoot,  regOak.foliageMesh,  mmWindFoliagePipe, std::move(oakLeaves),   &treeLeafWind);
                spawnMM("MM_BirchTrunks", windForestRoot,  regBirch.woodMesh,   mmWindWoodPipe,    std::move(birchTrunks), &treeWoodWind);
                spawnMM("MM_BirchLeaves", windForestRoot,  regBirch.foliageMesh,mmWindFoliagePipe, std::move(birchLeaves), &treeLeafWind);
                spawnMM("MM_Boulders",    staticRocksRoot, boulderMeshA,        mmOpaquePipe,      std::move(boulders),    nullptr);
                spawnMM("MM_Ferns",       windForestRoot,  regFern.foliageMesh, mmWindFoliagePipe, std::move(ferns),       &fernWind);
            }

            // ---- 7. Central Clearing Campfire + Swaying Meadow Grass ----
            world.entity("ShowcaseCampfire")
                .set(Lu::Component::Transform{{0.0f, sampleShowcaseHeight(0.0f, 0.0f), 0.0f}, {0, 0, 0}, {1, 1, 1}})
                .add<Lu::Component::TransformGpu>()
                .set(Lu::Component::FireEmitter{
                    .preset = Lu::FirePreset::Campfire,
                    .scale = 1.05f,
                    .intensity = 1.35f,
                    .smokeCount = 48,
                    .sparkCount = 44,
                    .enablePointLight = true,
                    .seed = 0.7f
                });

            world.entity("ShowcaseMeadowGrass")
                .set(Lu::Component::Transform{{0.0f, 0.0f, 0.0f}, {0, 0, 0}, {1, 1, 1}})
                .add<Lu::Component::TransformGpu>()
                .set(Lu::Component::GrassField{
                    .size = glm::vec2(52.0f, 52.0f),
                    .chunkSize = 13.0f,
                    .bladesPerChunk = 3000,
                    .thinStartDist = 14.0f,
                    .maxDrawDist = 64.0f,
                    .heightSampler = [](float x, float z) { return sampleShowcaseHeight(x, z); },
                    .exclusionMask = [](float x, float z) { return (x * x + z * z) < (3.2f * 3.2f); }
                });

            // ---- 8. Flying Camera & Sky-Sphere Follow ----
            const flecs::entity camEnt = world.entity("ShowcaseCamera")
                .set(Lu::Component::FlyingCamera{
                    .position = glm::vec3(0.0f, 4.8f, 16.5f),
                    .angle = Lu::Component::FlyingCamera::lookAt(
                        glm::vec3(0.0f, 4.8f, 16.5f),
                        glm::vec3(0.0f, 2.2f, -2.0f)),
                    .speed = 14.0f,
                    .rotationSpeed = 0.004f,
                    .fov = glm::radians(58.0f),
                    .nearClip = 0.1f,
                    .farClip = 550.0f
                })
                .add<Lu::Component::Transform>()
                .set(Lu::Component::GrassTrampler{.radius = 1.85f, .strength = 1.35f});

            world.system<Lu::Component::Transform>("ShowcaseSkyFollowCam")
                .with<Lu::Component::AtmosphereSkyDomeTag>()
                .kind(flecs::OnUpdate)
                .each([camEnt](flecs::iter& it, size_t i, Lu::Component::Transform& skyT) {
                    if (camEnt.is_alive()) {
                        const auto& camT = camEnt.get<Lu::Component::Transform>();
                        skyT.position = camT.position;
                        it.entity(i).modified<Lu::Component::Transform>();
                    }
                });

            // ---- 9. Interactive Time-of-Day & VSM Debug Controls ----
            auto filterMode = std::make_shared<uint32_t>(2u);
            world.system<const Lu::Component::InputState>("ShowcaseHotkeys")
                .kind(flecs::OnUpdate)
                .each([filterMode](flecs::iter& it, size_t, const Lu::Component::InputState& input) {
                    using Lu::KeyCode;
                    auto& atmo = it.world().get_mut<Lu::Component::AtmosphereState>();
                    const float dt = it.delta_time();

                    if (input.isKeyDown(KeyCode::keyT)) {
                        atmo.timeOfDayHours = std::fmod(atmo.timeOfDayHours - 3.5f * dt + 24.0f, 24.0f);
                    }
                    if (input.isKeyDown(KeyCode::keyY)) {
                        atmo.timeOfDayHours = std::fmod(atmo.timeOfDayHours + 3.5f * dt, 24.0f);
                    }
                    if (input.wasKeyPressedThisFrame(KeyCode::keyC)) {
                        atmo.autoCycle = !atmo.autoCycle;
                        printf("[Atmosphere] Auto Day/Night Cycle: %s (Time=%.2fh)\n",
                               atmo.autoCycle ? "ON" : "OFF", atmo.timeOfDayHours);
                    }
                    if (input.wasKeyPressedThisFrame(KeyCode::keyG)) {
                        auto& ws = it.world().get_mut<Lu::Component::WindState>();
                        ws.cyclePreset();
                        printf("[Wind] Preset: %s (strength=%.2f, speed=%.2f)\n",
                               ws.presetName(), ws.strength, ws.speed);
                    }
                    if (input.wasKeyPressedThisFrame(KeyCode::key1)) Lu::Core::SetVsmDebugMode(Lu::Core::VsmDebugMode::Off);
                    if (input.wasKeyPressedThisFrame(KeyCode::key2)) Lu::Core::SetVsmDebugMode(Lu::Core::VsmDebugMode::ClipmapHeatmap);
                    if (input.wasKeyPressedThisFrame(KeyCode::key3)) Lu::Core::SetVsmDebugMode(Lu::Core::VsmDebugMode::CacheStatus);
                    if (input.wasKeyPressedThisFrame(KeyCode::key4)) Lu::Core::SetVsmDebugMode(Lu::Core::VsmDebugMode::PageGrid);
                    if (input.wasKeyPressedThisFrame(KeyCode::key5)) Lu::Core::SetVsmDebugMode(Lu::Core::VsmDebugMode::AtlasInspector);
                    if (input.wasKeyPressedThisFrame(KeyCode::keyF)) {
                        *filterMode = (*filterMode + 2u) % 3u;
                        Lu::Core::SetVsmFilterMode(*filterMode);
                        const char* names[3] = {"1-Tap Hard", "16-Tap PCF", "SMRT Contact-Hardening"};
                        printf("[VSM] Filter Mode: %s\n", names[*filterMode]);
                    }
                });
        }
    };

    int runHeadlessSanity() {
        std::cout << "=== Fantasy v2 Half-Through Showcase (Phases 1-3) Headless Check ===\n";
        glm::vec3 dir, col;
        float intensity = 0.0f;
        Lu::Module::Atmosphere::evaluateSunFromTimeOfDay(16.8f, 38.0f, dir, col, intensity);
        if (dir.y <= 0.05f || intensity <= 1.0f) {
            std::cerr << "[FAIL] Golden-hour sun evaluation invalid\n";
            return 1;
        }
        std::cout << "  [Atmosphere] Golden Hour sunDir=(" << dir.x << ", " << dir.y << ", " << dir.z
                  << ") intensity=" << intensity << "\n";

        std::vector<Lu::Vertex::Mesh> skyV;
        std::vector<uint32_t> skyI;
        Lu::Module::Atmosphere::buildSkySphereMesh(skyV, skyI, 420.0f);
        if (skyV.empty() || skyI.empty()) {
            std::cerr << "[FAIL] Sky sphere geometry empty\n";
            return 1;
        }
        std::cout << "  [SkySphere] verts=" << skyV.size() << " tris=" << (skyI.size() / 3u) << "\n";

        const auto terrain = buildShowcaseTerrain(68.0f, 64);
        if (terrain.empty()) {
            std::cerr << "[FAIL] Showcase terrain empty\n";
            return 1;
        }
        std::cout << "  [Terrain] verts=" << terrain.vertices.size() << " tris=" << terrain.triangleCount() << "\n";
        std::cout << "[PASS] Fantasy v2 Half-Through Showcase headless check succeeded!\n";
        return 0;
    }

} // namespace Showcase

int main(int argc, char** argv) {
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--headless") == 0) {
            return Showcase::runHeadlessSanity();
        }
        if (std::strcmp(argv[i], "--hd") == 0) {
            Showcase::gTextureSize = 1024u;
        }
    }

    Lu::App("LuEngine Fantasy v2 — Half-Through Showcase (Phases 1-3: ProcTex + Flora + Atmosphere + VSM)",
            false, 1600, 1000)
        .threads(4)
        .importModule<Showcase::HalfThroughShowcaseModule>()
        .run();

    return 0;
}
