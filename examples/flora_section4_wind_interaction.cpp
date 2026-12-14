// =============================================================================
// LuEngine FloraStrategy.md — Section IV Visual Showcase (Phases 6–7)
//   "Living Flora Animation & World Interaction:
//    Pivot-Baked 4-Tier GPU Wind, Analytic Normal Rotation, Traveling Gusts,
//    Leeward Wind Shadows, Persistent Viscoelastic Trampling & Radial Shockwaves"
//
// Exhibits:
//   * Center Meadow   : Tall Wild Wheatgrass + Meadow Fescue + Lupines & Ferns
//                       with an orbiting glowing Trampler Orb + Fly-Camera leaving
//                       persistent viscoelastic trails (`PersistentBendMap`).
//   * Hero Grove      : Skeletal Hero Ancient Oak & Elder Willow (`SkeletonMesh`)
//                       side-by-side with a Pivot-Baked Instanced Forest (`MultiMesh`)
//                       in 1:1 VSM shadow lockstep.
//   * Wind-Shadow Wall: Phase 3 Sandstone Cliff with a leeward `WindShadowVolume`
//                       sheltering trees behind the cliff while exposed ridge trees
//                       whip violently during `ThunderstormGale`.
//
// Controls:
//   WASD + Mouse : Fly Camera (also acts as GrassTrampler!)
//   G            : Cycle Weather (`DeadCalm -> SummerBreeze -> BriskAutumn -> ThunderstormGale`)
//   Space        : Trigger Radial Shockwave Blast (`FloraImpulseEvent`)
//   1            : Preset — Storm & Trample Playground Overview
//   2            : Preset — Orbiting Orb & Persistent Viscoelastic Trail Close-Up
//   3            : Preset — Skeletal Hero Oak/Willow & Pivot-Wind Forest
//   4            : Preset — Cliff Leeward Wind-Shadow Comparison
//   T / Y / C    : Scrub Time-of-Day / Toggle Automatic Day-Night Cycle
//
// Usage:
//   lu_flora_section4_wind_interaction.exe            -> Interactive Vulkan 3D Showcase
//   lu_flora_section4_wind_interaction.exe --hd       -> 1024x1024 ProcTex materials
//   lu_flora_section4_wind_interaction.exe --headless -> Automated headless sanity check
// =============================================================================

#include "App.hpp"
#include "ProcTex.hpp"
#include "Flora.hpp"
#include "AtmosphereModule.hpp"
#include "FlyingCamera.hpp"
#include "GrassModule.hpp"
#include "WindModule.hpp"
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
#include <string>
#include <vector>

namespace Section4Showcase {

    static uint32_t gTextureSize = 512u;

    inline float sampleTerrainHeight(float x, float z) {
        const float gentle = std::sin(x * 0.06f) * std::cos(z * 0.06f) * 0.25f;
        const float r = std::sqrt(x * x + z * z);
        const float rim = Lu::Flora::Math::smoothstep(34.0f, 60.0f, r) * 2.4f;
        return gentle + rim;
    }

    inline glm::vec3 sampleTerrainNormal(float x, float z) {
        constexpr float e = 0.25f;
        const float hx = sampleTerrainHeight(x + e, z) - sampleTerrainHeight(x - e, z);
        const float hz = sampleTerrainHeight(x, z + e) - sampleTerrainHeight(x, z - e);
        return glm::normalize(glm::vec3(-hx, 2.0f * e, -hz));
    }

    inline Lu::Flora::MeshData buildPlaygroundTerrain(float halfExtent = 64.0f, int gridN = 96) {
        Lu::Flora::MeshData out{};
        const int stride = gridN + 1;
        out.vertices.reserve(static_cast<size_t>(stride * stride));
        for (int gz = 0; gz <= gridN; ++gz) {
            const float wz = (static_cast<float>(gz) / static_cast<float>(gridN) * 2.0f - 1.0f) * halfExtent;
            for (int gx = 0; gx <= gridN; ++gx) {
                const float wx = (static_cast<float>(gx) / static_cast<float>(gridN) * 2.0f - 1.0f) * halfExtent;
                const float wy = sampleTerrainHeight(wx, wz);
                const glm::vec3 n = sampleTerrainNormal(wx, wz);
                out.vertices.push_back({{wx, wy, wz}, n, {0.66f, 0.80f, 0.52f, 1.0f}, {wx * 0.16f, wz * 0.16f}});
            }
        }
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

    inline Lu::Flora::MeshData buildOrbMesh(float radius = 0.65f) {
        Lu::Flora::MeshData m{};
        Lu::Flora::Plants::Detail::appendWatertightSphere(
            m, nullptr, glm::vec3(0.0f), glm::vec3(radius), 8, 14,
            glm::vec4(0.28f, 0.72f, 1.0f, 1.0f), glm::vec4(0.88f, 0.96f, 1.0f, 1.0f), {});
        return m;
    }

    // World singleton holding Section IV's unified GlobalWindState, PersistentBendMap & FloraImpulseEvent
    struct PlaygroundSimState {
        Lu::Flora::GlobalWindState wind{};
        Lu::Flora::PersistentBendMap bendMap{256u, 64.0f, 4.2f};
        Lu::Flora::FloraImpulseEvent shockwave{};
        float orbAngle{0.0f};
        std::vector<glm::vec3> orbTrailHistory{};
        float trailRecordAccum{0.0f};
    };

    struct Section4WindInteractionModule {
        explicit Section4WindInteractionModule(flecs::world& world) {
            Lu::Assets::ScopedRootScope rootScope(world);
            world.import<Lu::Module::FlyingCamera>();
            world.import<Lu::Module::Atmosphere>();
            world.import<Lu::Module::Grass>();
            world.import<Lu::Module::Wind>();

            printf("\n=== LuEngine FloraStrategy Section IV Visual Showcase (Phases 6-7: Living Wind & Interaction) ===\n");
            printf("  Exhibits: Pivot-Baked GPU Wind + VSM Lockstep, Skeletal Hero Trees, Persistent Trails, Shockwaves\n");
            printf("  WASD + Mouse : Fly Camera (tramples grass when flying low)\n");
            printf("  G            : Cycle Weather (DeadCalm -> SummerBreeze -> BriskAutumn -> ThunderstormGale)\n");
            printf("  Space        : Trigger Radial Shockwave Blast!\n");
            printf("  1-4          : Camera Presets (Overview / Trail / Hero Trees / Cliff Wind-Shadow)\n");
            printf("  T / Y / C    : Scrub Time-of-Day / Toggle Auto Day-Night Cycle\n\n");

            // Initialize unified wind state with a leeward WindShadowVolume behind the cliff at (-16, 0, -4)
            PlaygroundSimState simInit{};
            simInit.wind.direction = glm::normalize(glm::vec2(0.95f, 0.30f));
            simInit.wind.setPreset(Lu::Flora::WeatherWindPreset::BriskAutumn, true);
            simInit.wind.shadowVolumes.push_back(Lu::Flora::WindShadowVolume{
                .center = {-16.0f, 4.5f, -4.0f},
                .halfExtents = {3.6f, 5.2f, 9.5f},
                .shadowLength = 20.0f,
                .minAttenuation = 0.14f
            });
            world.set<PlaygroundSimState>(std::move(simInit));

            // ---- 1. Pipelines ----
            const flecs::entity opaqueAtmoPipe = Lu::Assets::registerMeshPipe(world, Lu::GraphicsPipelineConfig{
                .name = "MeshPipe::Sec4OpaqueAtmo",
                .capacity = 2048,
                .vertexShader = "shader/mesh_basic.vert.spv",
                .fragmentShader = "shader/mesh_pbr_atmo.frag.spv"
            });

            const flecs::entity cliffTriplanarPipe = Lu::Assets::registerMeshPipe(world, Lu::GraphicsPipelineConfig{
                .name = "MeshPipe::Sec4CliffTriplanar",
                .capacity = 256,
                .vertexShader = "shader/mesh_basic.vert.spv",
                .fragmentShader = "shader/mesh_cliff_triplanar.frag.spv"
            });

            const flecs::entity windWoodPipe = Lu::Assets::registerMultiMeshPipe(world, Lu::GraphicsPipelineConfig{
                .name = "MultiMeshPipe::Sec4PivotWindWood",
                .capacity = 2048,
                .vertexShader = "shader/multi_mesh_tree_wind.vert.spv",
                .fragmentShader = "shader/multi_mesh_pbr_foliage.frag.spv",
                .vsmVertexShader = "shader/vsm_multimesh_tree_wind.vert.spv"
            });

            const flecs::entity windFoliagePipe = Lu::Assets::registerMultiMeshPipe(world, Lu::GraphicsPipelineConfig{
                .name = "MultiMeshPipe::Sec4PivotWindFoliage",
                .capacity = 2048,
                .vertexShader = "shader/multi_mesh_tree_wind.vert.spv",
                .fragmentShader = "shader/multi_mesh_pbr_foliage.frag.spv",
                .cullMode = VK_CULL_MODE_NONE,
                .vsmVertexShader = "shader/vsm_multimesh_tree_wind.vert.spv",
                .vsmCullMode = VK_CULL_MODE_NONE
            });

            const flecs::entity skelWoodPipe = Lu::Assets::registerSkeletonPipe(world, Lu::GraphicsPipelineConfig{
                .name = "SkelPipe::Sec4Wood",
                .capacity = 512,
                .vertexShader = "shader/skeleton_basic.vert.spv",
                .fragmentShader = "shader/skeleton_pbr_atmo.frag.spv"
            });

            const flecs::entity skelFoliagePipe = Lu::Assets::registerSkeletonPipe(world, Lu::GraphicsPipelineConfig{
                .name = "SkelPipe::Sec4Foliage",
                .capacity = 512,
                .vertexShader = "shader/skeleton_basic.vert.spv",
                .fragmentShader = "shader/skeleton_pbr_atmo.frag.spv",
                .cullMode = VK_CULL_MODE_NONE,
                .vsmCullMode = VK_CULL_MODE_NONE
            });

            // ---- 2. Procedural PBR Materials ----
            using Lu::ProcTex::PresetId;
            const std::vector<PresetId> neededPresets = {
                PresetId::MeadowTurf,
                PresetId::HighlandCliffRock,
                PresetId::OakBarkGnarled,
                PresetId::OakLeafCluster,
                PresetId::PineBarkPlated,
                PresetId::PineNeedleSpray,
                PresetId::BirchBarkPapery,
                PresetId::BirchLeafCluster
            };
            Lu::ProcTex::bakePresetsToDisk(neededPresets, Lu::ProcTex::kDefaultCacheDir, gTextureSize);

            auto regMat = [&](PresetId id, const std::string& tag, float rough = 0.86f) {
                const auto set = Lu::ProcTex::loadOrSynthesizePreset(world, "Tex::Sec4::" + tag, id, Lu::ProcTex::kDefaultCacheDir, gTextureSize);
                return Lu::ProcTex::makeMaterial(set, glm::vec4(1.0f), glm::vec4(0.18f, 0.20f, 0.22f, 1.0f), rough, 0.0f);
            };

            const auto matTerrain   = regMat(PresetId::MeadowTurf,        "MeadowTurf", 0.90f);
            const auto matCliffRock = regMat(PresetId::HighlandCliffRock, "CliffRock",  0.88f);
            const auto matOakBark   = regMat(PresetId::OakBarkGnarled,    "OakBark",    0.90f);
            const auto matOakLeaf   = regMat(PresetId::OakLeafCluster,    "OakLeaf",    0.72f);
            const auto matPineBark  = regMat(PresetId::PineBarkPlated,    "PineBark",   0.90f);
            const auto matPineLeaf  = regMat(PresetId::PineNeedleSpray,   "PineLeaf",   0.70f);
            const auto matBirchBark = regMat(PresetId::BirchBarkPapery,   "BirchBark",  0.84f);
            const auto matBirchLeaf = regMat(PresetId::BirchLeafCluster,  "BirchLeaf",  0.72f);

            const Lu::Component::Material matOrb{
                .albedo = {0.32f, 0.78f, 1.0f, 1.0f},
                .ambient = {0.25f, 0.45f, 0.65f, 1.0f},
                .emission = {0.20f, 0.58f, 0.95f, 1.0f},
                .roughness = 0.15f,
                .metallic = 0.25f
            };

            // ---- 3. Terrain & Wind-Shadow Cliff Wall ----
            {
                const auto terrain = buildPlaygroundTerrain(64.0f, 96);
                const flecs::entity tMesh = Lu::Assets::registerMeshGeometry(
                    world, "Mesh::Sec4Terrain", terrain.vertices, terrain.indices);
                const auto tEnt = world.entity("Sec4Terrain").add<Lu::Component::Static>()
                    .set(Lu::Component::Transform{glm::vec3(0.0f), glm::vec3(0.0f), glm::vec3(1.0f)})
                    .add<Lu::Component::TransformGpu>();
                world.entity("Sec4Terrain_Mesh").child_of(tEnt)
                    .set(Lu::Component::Mesh{.mesh = tMesh, .pipeline = opaqueAtmoPipe})
                    .set(matTerrain);

                // Wind-blocking Cliff Wall on the west side (-16, y, -4), oriented along Z to block +X wind
                Lu::Flora::CliffDesc cd{};
                cd.geology = Lu::Flora::CliffGeology::StratifiedSandstone;
                cd.ridgeSpline = { {0.0f, 0.0f, -9.0f}, {0.8f, 0.3f, -2.0f}, {0.4f, 0.2f, 4.0f}, {-0.5f, 0.0f, 9.5f} };
                cd.wallHeight = 10.5f;
                cd.wallThickness = 5.4f;
                cd.overhangDepth = 1.6f;
                cd.voxelResolution = 0.65f;
                const auto cliff = Lu::Flora::Cliffs::buildCliffWall(cd, 8801u);
                const flecs::entity cGeo = Lu::Flora::registerRockMesh(world, "Sec4::WindShadowCliff", cliff.mesh);
                const auto cEnt = world.entity("Sec4_WindShadowCliff").add<Lu::Component::Static>()
                    .set(Lu::Component::Transform{{-16.0f, sampleTerrainHeight(-16.0f, -4.0f), -4.0f}, glm::vec3(0.0f), glm::vec3(1.0f)})
                    .add<Lu::Component::TransformGpu>();
                world.entity("Sec4_WindShadowCliff::Mesh").child_of(cEnt).add<Lu::Component::Static>()
                    .set(Lu::Component::Mesh{.mesh = cGeo, .pipeline = cliffTriplanarPipe})
                    .set(matCliffRock);
            }

            // ---- 4. Tall Multi-Species Meadow (Wheatgrass + Fescue + Clover) ----
            {
                const auto fescueM = Lu::Flora::Grass::buildClump(Lu::Flora::Grass::meadowFescueDesc(), 501u);
                const auto wheatM  = Lu::Flora::Grass::buildClump(Lu::Flora::Grass::wildWheatDesc(),    502u);
                const auto cloverM = Lu::Flora::Grass::buildClump(Lu::Flora::Grass::cloverPatchDesc(),  503u);
                Lu::Assets::registerMeshGeometry(world, "Mesh::Sec4Grass_Fescue", fescueM.vertices, fescueM.indices);
                Lu::Assets::registerMeshGeometry(world, "Mesh::Sec4Grass_Wheat",  wheatM.vertices,  wheatM.indices);
                Lu::Assets::registerMeshGeometry(world, "Mesh::Sec4Grass_Clover", cloverM.vertices, cloverM.indices);

                Lu::Component::GrassField field{};
                field.size = {40.0f, 36.0f};
                field.chunkSize = 8.0f;
                field.bladesPerChunk = 1350;
                field.thinStartDist = 16.0f;
                field.maxDrawDist = 66.0f;
                field.windStrength = 0.80f;
                field.windSpeed = 1.95f;
                field.dewWetness = 0.26f;
                field.sssStrength = 0.72f;
                field.heightSampler = [](float x, float z) { return sampleTerrainHeight(x, z); };
                field.exclusionMask = [](float x, float z) {
                    return (x > -20.0f && x < -12.0f && z > -14.0f && z < 6.0f); // Clear cliff footprint
                };

                Lu::Component::GrassSpeciesLayer fescue{};
                fescue.meshName = "Mesh::Sec4Grass_Fescue";
                fescue.weight = 0.45f;
                fescue.heightMin = 0.50f; fescue.heightMax = 0.92f;

                Lu::Component::GrassSpeciesLayer wheat{};
                wheat.meshName = "Mesh::Sec4Grass_Wheat";
                wheat.weight = 0.40f;
                wheat.heightMin = 0.85f; wheat.heightMax = 1.42f;
                wheat.lushColor = {0.98f, 0.94f, 0.70f};
                wheat.dryColor  = {1.04f, 0.88f, 0.56f};

                Lu::Component::GrassSpeciesLayer clover{};
                clover.meshName = "Mesh::Sec4Grass_Clover";
                clover.weight = 0.15f;
                clover.heightMin = 0.35f; clover.heightMax = 0.58f;

                field.speciesLayers = {fescue, wheat, clover};

                world.entity("Sec4_StormMeadow")
                    .set(Lu::Component::Transform{glm::vec3(0.0f), glm::vec3(0.0f), glm::vec3(1.0f)})
                    .add<Lu::Component::TransformGpu>()
                    .set(field);
            }

            // ---- 5. Pivot-Baked Instanced Forest (Exposed vs Leeward Wind-Shadowed) ----
            {
                const auto pine = Lu::Flora::Species::buildPineTree(1001u, Lu::Flora::LodLevel::LOD0);
                const auto regPine = Lu::Flora::registerFloraBuild(world, "Sec4::Pine", pine);

                auto spawnTreeBatch = [&](const std::string& batchName,
                                          const std::vector<glm::vec3>& positions,
                                          float windShadowFactor) {
                    std::vector<Lu::Component::MultiMeshInstance> woodInsts, leafInsts;
                    for (size_t i = 0; i < positions.size(); ++i) {
                        Lu::Component::Transform t{};
                        t.position = positions[i];
                        t.rotation = glm::angleAxis(static_cast<float>(i) * 1.37f, glm::vec3(0.0f, 1.0f, 0.0f));
                        t.scale    = glm::vec3(0.88f + 0.24f * static_cast<float>(i % 3) * 0.5f);
                        woodInsts.push_back({t, matPineBark});
                        leafInsts.push_back({t, matPineLeaf});
                    }
                    const auto root = world.entity(batchName.c_str())
                        .set(Lu::Component::Transform{glm::vec3(0.0f), glm::vec3(0.0f), glm::vec3(1.0f)})
                        .add<Lu::Component::TransformGpu>();

                    world.entity((batchName + "::Wood").c_str()).child_of(root)
                        .set(Lu::Component::MultiMesh{regPine.woodMesh, flecs::entity::null(), windWoodPipe, woodInsts, glm::vec4(0.0f, 5.0f, 0.0f, 45.0f)})
                        .set(Lu::Component::MultiMeshParams{})
                        .set(Lu::Component::WindMultiMeshTag{
                            .branchAmp = 0.10f, .flutterAmp = 0.0f, .heightNorm = 8.5f,
                            .trampleStrength = 0.0f, .windShadowFactor = windShadowFactor
                        });

                    world.entity((batchName + "::Foliage").c_str()).child_of(root)
                        .set(Lu::Component::MultiMesh{regPine.foliageMesh, flecs::entity::null(), windFoliagePipe, leafInsts, glm::vec4(0.0f, 5.0f, 0.0f, 45.0f)})
                        .set(Lu::Component::MultiMeshParams{})
                        .set(Lu::Component::WindMultiMeshTag{
                            .branchAmp = 0.10f, .flutterAmp = 0.055f, .heightNorm = 8.5f,
                            .trampleStrength = 0.0f, .windShadowFactor = windShadowFactor
                        });
                };

                // Exposed wind-swept pines on north & east ridges (full wind!)
                std::vector<glm::vec3> exposedPos = {
                    { 14.0f, sampleTerrainHeight( 14.0f, -12.0f), -12.0f},
                    { 19.0f, sampleTerrainHeight( 19.0f,  -6.0f),  -6.0f},
                    { 17.5f, sampleTerrainHeight( 17.5f,   3.0f),   3.0f},
                    {  8.5f, sampleTerrainHeight(  8.5f, -16.0f), -16.0f},
                    { -2.0f, sampleTerrainHeight( -2.0f, -17.0f), -17.0f},
                    {-23.0f, sampleTerrainHeight(-23.0f,  -8.0f),  -8.0f}, // Windward of cliff (full wind!)
                    {-24.0f, sampleTerrainHeight(-24.0f,   1.0f),   1.0f}
                };
                spawnTreeBatch("Sec4_ExposedPineForest", exposedPos, 1.0f);

                // Sheltered pines in the leeward wind-shadow directly behind the cliff (+X of cliff)
                std::vector<glm::vec3> shelteredPos = {
                    { -9.5f, sampleTerrainHeight( -9.5f, -6.5f), -6.5f},
                    { -8.8f, sampleTerrainHeight( -8.8f, -1.5f), -1.5f},
                    {-10.2f, sampleTerrainHeight(-10.2f,  2.5f),  2.5f}
                };
                spawnTreeBatch("Sec4_ShelteredPineGrove", shelteredPos, 0.18f);
            }

            // ---- 6. Skeletal Hero Ancient Oak & Elder Willow (with AnimationStateMachine) ----
            {
                const auto oakBuild = Lu::Flora::Species::buildOakTree(2003u, Lu::Flora::LodLevel::LOD0);
                const auto oakSkel  = Lu::Flora::SkeletonBuilder::buildFloraSkeleton("Sec4HeroOak", oakBuild, 4, 48);
                const flecs::entity oakPrefab = Lu::Flora::SkeletonBuilder::registerProceduralFloraSkeleton(
                    world, oakSkel, matOakBark, matOakLeaf, skelWoodPipe, skelFoliagePipe, "Sec4HeroOakWindGraph");

                const auto willowBuild = Lu::Flora::Species::buildElderWillow(4009u, Lu::Flora::LodLevel::LOD0);
                const auto willowSkel  = Lu::Flora::SkeletonBuilder::buildFloraSkeleton("Sec4HeroWillow", willowBuild, 4, 48);
                const flecs::entity willowPrefab = Lu::Flora::SkeletonBuilder::registerProceduralFloraSkeleton(
                    world, willowSkel, matBirchBark, matBirchLeaf, skelWoodPipe, skelFoliagePipe, "Sec4HeroWillowWindGraph");

                auto spawnHero = [&](const char* name, flecs::entity prefab, const char* graphName, const glm::vec3& pos) {
                    const auto& lib = Lu::Core::GetAnimationLibrary(world);
                    const auto graphId = lib.findGraph(graphName);
                    const auto& graph = lib.graph(graphId);
                    Lu::Component::AnimationStateMachine asmComp{};
                    asmComp.graph = graphId;
                    const auto windParam = graph.findParam("windIntensity");
                    const auto impactSt  = graph.findState("BrushImpact");
                    world.entity(name)
                        .is_a(prefab)
                        .set(Lu::Component::Transform{pos, glm::vec3(0.0f), glm::vec3(1.0f)})
                        .set(asmComp)
                        .set(Lu::Component::WindSkeletonTreeTag{
                            .windIntensityParam = windParam,
                            .brushImpactState = impactSt,
                            .brushRadius = 2.2f
                        });
                };

                spawnHero("Hero_SkeletalOak",    oakPrefab,    "Sec4HeroOakWindGraph",    { 6.0f, sampleTerrainHeight( 6.0f, -6.5f), -6.5f});
                spawnHero("Hero_SkeletalWillow", willowPrefab, "Sec4HeroWillowWindGraph", {12.5f, sampleTerrainHeight(12.5f,  0.5f),  0.5f});
            }

            // ---- 7. Orbiting Glowing Trampler Orb + Persistent Trailing Wake Nodes ----
            const flecs::entity orbMesh = Lu::Assets::registerMeshGeometry(
                world, "Mesh::Sec4TramplerOrb", buildOrbMesh(0.55f).vertices, buildOrbMesh(0.55f).indices);
            const auto orbEnt = world.entity("Sec4_TramplerOrb")
                .set(Lu::Component::Transform{{0.0f, 0.7f, 4.0f}, glm::vec3(0.0f), glm::vec3(1.0f)})
                .add<Lu::Component::TransformGpu>()
                .set(Lu::Component::GrassTrampler{.radius = 1.85f, .strength = 1.45f});
            world.entity("Sec4_TramplerOrb::Mesh").child_of(orbEnt)
                .set(Lu::Component::Mesh{.mesh = orbMesh, .pipeline = opaqueAtmoPipe})
                .set(matOrb);

            // 2 trailing viscoelastic wake GrassTramplers following behind the orb to visualize persistent trail recovery!
            const auto wakeEnt1 = world.entity("Sec4_OrbWake1")
                .set(Lu::Component::Transform{{0.0f, 0.5f, 4.0f}, glm::vec3(0.0f), glm::vec3(1.0f)})
                .set(Lu::Component::GrassTrampler{.radius = 1.55f, .strength = 1.05f});
            const auto wakeEnt2 = world.entity("Sec4_OrbWake2")
                .set(Lu::Component::Transform{{0.0f, 0.5f, 4.0f}, glm::vec3(0.0f), glm::vec3(1.0f)})
                .set(Lu::Component::GrassTrampler{.radius = 1.25f, .strength = 0.72f});

            // ---- 8. Sun, Flying Camera & Simulation / Hotkey Systems ----
            auto& atmo = world.get_mut<Lu::Component::AtmosphereState>();
            atmo.timeOfDayHours = 16.2f;
            atmo.autoCycle = false;

            const flecs::entity camEnt = world.entity("Sec4Camera")
                .set(Lu::Component::FlyingCamera{
                    .position = glm::vec3(0.0f, 7.5f, 22.0f),
                    .angle = Lu::Component::FlyingCamera::lookAt(
                        glm::vec3(0.0f, 7.5f, 22.0f),
                        glm::vec3(0.0f, 2.5f, -4.0f)),
                    .speed = 13.0f,
                    .rotationSpeed = 0.004f,
                    .fov = glm::radians(58.0f),
                    .nearClip = 0.1f,
                    .farClip = 500.0f
                })
                .add<Lu::Component::Transform>()
                .set(Lu::Component::GrassTrampler{.radius = 1.55f, .strength = 1.30f});

            world.system<Lu::Component::Transform>("Sec4SkyFollowCam")
                .with<Lu::Component::AtmosphereSkyDomeTag>()
                .kind(flecs::OnUpdate)
                .each([camEnt](flecs::iter& it, size_t i, Lu::Component::Transform& skyT) {
                    if (camEnt.is_alive()) {
                        skyT.position = camEnt.get<Lu::Component::Transform>().position;
                        it.entity(i).modified<Lu::Component::Transform>();
                    }
                });

            // Per-frame living wind, persistent bend map, orbiting orb & shockwave simulation
            world.system("Sec4LivingSimUpdate")
                .kind(flecs::PreUpdate)
                .run([orbEnt, wakeEnt1, wakeEnt2, camEnt](flecs::iter& it) {
                    auto w = it.world();
                    const float dt = it.delta_time();
                    auto& sim = w.get_mut<PlaygroundSimState>();
                    auto& ws  = w.get_mut<Lu::Component::WindState>();

                    // 1. Update GlobalWindState & sync to Lu::Component::WindState
                    sim.wind.update(dt);
                    ws.direction     = sim.wind.direction;
                    ws.strength      = sim.wind.strength;
                    ws.speed         = sim.wind.speed;
                    ws.rainIntensity = sim.wind.rainIntensity;

                    // 2. Orbit the glowing Trampler Orb in a figure-8 through the tall wheatgrass meadow
                    sim.orbAngle += dt * 0.62f;
                    const float ox = std::sin(sim.orbAngle) * 7.5f;
                    const float oz = 3.5f + std::sin(sim.orbAngle * 2.0f) * 3.8f;
                    const float oy = sampleTerrainHeight(ox, oz) + 0.65f;
                    const glm::vec3 orbPos(ox, oy, oz);

                    if (orbEnt.is_alive()) {
                        auto& tr = orbEnt.get_mut<Lu::Component::Transform>();
                        tr.position = orbPos;
                        orbEnt.modified<Lu::Component::Transform>();
                    }

                    // Record persistent trail history for viscoelastic trailing wake
                    sim.trailRecordAccum += dt;
                    if (sim.trailRecordAccum >= 0.12f) {
                        sim.trailRecordAccum = 0.0f;
                        sim.orbTrailHistory.push_back(orbPos);
                        if (sim.orbTrailHistory.size() > 24u) {
                            sim.orbTrailHistory.erase(sim.orbTrailHistory.begin());
                        }
                    }
                    if (sim.orbTrailHistory.size() >= 12u) {
                        if (wakeEnt1.is_alive()) {
                            wakeEnt1.get_mut<Lu::Component::Transform>().position = sim.orbTrailHistory[sim.orbTrailHistory.size() - 5u];
                        }
                        if (wakeEnt2.is_alive()) {
                            wakeEnt2.get_mut<Lu::Component::Transform>().position = sim.orbTrailHistory[sim.orbTrailHistory.size() - 11u];
                        }
                    }

                    // 3. Stamp orb + camera + shockwave into PersistentBendMap & step viscoelastic recovery
                    if (camEnt.is_alive()) {
                        const glm::vec3 cPos = camEnt.get<Lu::Component::Transform>().position;
                        sim.bendMap.recenter({cPos.x, cPos.z});
                        sim.bendMap.stampInteractor({cPos.x, cPos.z}, 1.55f, 1.0f);
                    }
                    sim.bendMap.stampInteractor({ox, oz}, 1.85f, 1.0f);
                    sim.bendMap.stepViscoelasticRecovery(dt);

                    // 4. Advance active radial shockwave & push to GPU WindState
                    sim.shockwave.update(dt);
                    if (sim.shockwave.active) {
                        sim.bendMap.stampImpulseWave(sim.shockwave);
                        ws.shockwaveParams = glm::vec4(sim.shockwave.origin.x, sim.shockwave.origin.z,
                                                       sim.shockwave.currentRadius(), sim.shockwave.ringWidth);
                        ws.shockwaveForce  = sim.shockwave.currentForce();
                    } else {
                        ws.shockwaveForce = 0.0f;
                    }
                });

            world.system<const Lu::Component::InputState>("Sec4Hotkeys")
                .kind(flecs::OnUpdate)
                .each([camEnt](flecs::iter& it, size_t, const Lu::Component::InputState& input) {
                    using Lu::KeyCode;
                    auto w = it.world();
                    auto& atmo = w.get_mut<Lu::Component::AtmosphereState>();
                    auto& sim  = w.get_mut<PlaygroundSimState>();
                    const float dt = it.delta_time();

                    if (input.isKeyDown(KeyCode::keyT))
                        atmo.timeOfDayHours = std::fmod(atmo.timeOfDayHours - 3.5f * dt + 24.0f, 24.0f);
                    if (input.isKeyDown(KeyCode::keyY))
                        atmo.timeOfDayHours = std::fmod(atmo.timeOfDayHours + 3.5f * dt, 24.0f);
                    if (input.wasKeyPressedThisFrame(KeyCode::keyC))
                        atmo.autoCycle = !atmo.autoCycle;

                    if (input.wasKeyPressedThisFrame(KeyCode::keyG)) {
                        sim.wind.cyclePreset(false);
                        printf("[Wind] Weather Preset -> %s (strength=%.2f, rain=%.2f)\n",
                               sim.wind.presetName(), sim.wind.targetStrength, sim.wind.targetRain);
                    }

                    if (input.wasKeyPressedThisFrame(KeyCode::keySpace)) {
                        const glm::vec3 blastOrigin = camEnt.is_alive()
                            ? glm::vec3(camEnt.get<Lu::Component::Transform>().position.x, 0.5f,
                                        camEnt.get<Lu::Component::Transform>().position.z - 4.0f)
                            : glm::vec3(0.0f, 0.5f, 2.0f);
                        sim.shockwave.trigger(blastOrigin, 28.0f, 1.55f, 16.0f);
                        printf("[Impulse] Radial Shockwave Blast triggered at (%.1f, %.1f)!\n",
                               blastOrigin.x, blastOrigin.z);
                    }

                    auto setCam = [&](const glm::vec3& pos, const glm::vec3& target, const char* label) {
                        if (!camEnt.is_alive()) return;
                        auto& cam = camEnt.get_mut<Lu::Component::FlyingCamera>();
                        cam.position = pos;
                        cam.angle = Lu::Component::FlyingCamera::lookAt(pos, target);
                        printf("[Camera] Preset: %s\n", label);
                    };

                    if (input.wasKeyPressedThisFrame(KeyCode::key1))
                        setCam({0.0f, 7.5f, 22.0f}, {0.0f, 2.5f, -4.0f}, "1 - Storm & Trample Playground Overview");
                    if (input.wasKeyPressedThisFrame(KeyCode::key2))
                        setCam({-1.0f, 2.2f, 11.5f}, {0.0f, 0.8f, 3.5f}, "2 - Orbiting Orb & Persistent Trail Close-Up");
                    if (input.wasKeyPressedThisFrame(KeyCode::key3))
                        setCam({2.5f, 4.2f, 9.0f}, {10.0f, 3.8f, -4.5f}, "3 - Skeletal Hero Oak/Willow & Pivot-Wind Forest");
                    if (input.wasKeyPressedThisFrame(KeyCode::key4))
                        setCam({-11.0f, 6.5f, 14.0f}, {-14.5f, 4.0f, -4.0f}, "4 - Cliff Leeward Wind-Shadow Comparison");
                });
        }
    };

    int runHeadlessSanity() {
        std::cout << "=== FloraStrategy Section IV Visual Showcase Headless Sanity ===\n";
        // 1. Unified GlobalWindState + WindShadowVolume + TravelingGustFront
        Lu::Flora::GlobalWindState wind{};
        wind.setPreset(Lu::Flora::WeatherWindPreset::ThunderstormGale, true);
        wind.shadowVolumes.push_back({{-16.0f, 4.5f, -4.0f}, {3.6f, 5.2f, 9.5f}, 20.0f, 0.14f});
        const auto exposed   = Lu::Flora::WindField::sampleWind({-24.0f, 3.0f, -4.0f}, wind);
        const auto sheltered = Lu::Flora::WindField::sampleWind({ -9.0f, 3.0f, -4.0f}, wind);
        if (sheltered.shadowFactor >= exposed.shadowFactor * 0.5f) {
            std::cerr << "[FAIL] Wind-shadow attenuation behind cliff failed\n";
            return 1;
        }

        // 2. PersistentBendMap viscoelastic recovery & RG16F packing
        Lu::Flora::PersistentBendMap bendMap(128u, 64.0f, 4.0f);
        bendMap.stampInteractor({2.0f, 3.0f}, 2.0f, 1.0f);
        const float mag0 = glm::length(bendMap.sampleBend({2.5f, 3.0f}));
        for (int i = 0; i < 40; ++i) bendMap.stepViscoelasticRecovery(0.1f);
        const float mag4s = glm::length(bendMap.sampleBend({2.5f, 3.0f}));
        std::vector<uint16_t> rg16f;
        bendMap.packRG16F(rg16f);
        if (mag0 <= 0.1f || mag4s >= mag0 * 0.5f || rg16f.size() != 128u * 128u * 2u) {
            std::cerr << "[FAIL] PersistentBendMap viscoelastic recovery failed\n";
            return 1;
        }

        // 3. DirectionalSpringRig + TreeChopState
        const auto oak = Lu::Flora::Species::buildOakTree(2003u, Lu::Flora::LodLevel::LOD0);
        const auto skel = Lu::Flora::SkeletonBuilder::buildFloraSkeleton("HeadlessOak", oak, 4, 48);
        Lu::Flora::DirectionalSpringRig rig{};
        rig.initFromSkeleton(skel);
        Lu::Flora::FloraImpulseEvent blast{};
        blast.trigger({0.0f, 0.0f, 0.0f}, 24.0f, 1.5f, 15.0f);
        blast.update(0.2f);
        rig.applyShockwave(skel, {3.0f, 0.0f, 0.0f}, blast);
        rig.step(skel, 0.016f, 1.0f);

        Lu::Flora::TreeChopState chop{};
        chop.triggerChop({1.0f, 0.0f, 0.0f});
        for (int i = 0; i < 60; ++i) chop.stepFallRotation(0.033f);
        if (chop.fallAngleRad < 0.5f) {
            std::cerr << "[FAIL] TreeChopState fall physics failed\n";
            return 1;
        }

        std::cout << "  [WindShadow] exposed=" << exposed.shadowFactor << " sheltered=" << sheltered.shadowFactor << "\n"
                  << "  [BendMap] mag(0s)=" << mag0 << " mag(4s)=" << mag4s << " rg16f=" << rg16f.size() << " halfs\n"
                  << "  [SpringRig] bones=" << skel.asset.nodeCount() << " chopAngle=" << chop.fallAngleRad << " rad\n";
        std::cout << "[PASS] Section IV Visual Showcase headless sanity succeeded!\n";
        return 0;
    }

} // namespace Section4Showcase

int main(int argc, char** argv) {
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--headless") == 0) {
            return Section4Showcase::runHeadlessSanity();
        }
        if (std::strcmp(argv[i], "--hd") == 0) {
            Section4Showcase::gTextureSize = 1024u;
        }
    }

    Lu::App("LuEngine FloraStrategy — Section IV Visual Showcase (Storm Wind, Persistent Trails & Shockwaves)",
            false, 1600, 1000)
        .threads(4)
        .importModule<Section4Showcase::Section4WindInteractionModule>()
        .run();

    return 0;
}
