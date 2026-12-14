// =============================================================================
// LuEngine FloraStrategy.md — Section III Visual Showcase (Phases 4–5)
//   "Botanical Diversity: Composable Non-Tree Plant Grammar (FloraPlants.hpp)
//    & Next-Gen Multi-Species Realistic Grass System (FloraGrass.hpp)"
//
// Exhibits:
//   * Center Meadow   : Multi-Species GrassField (Meadow Fescue + Tall Wild
//                       Wheatgrass with 3D seed panicles + Trifoliate Clover +
//                       Woodland Sedge) with interactive camera GrassTrampler
//                       and Lupine/Poppy/Daisy/Yarrow/Lavender wildflower beds.
//   * West Wetland    : Riparian Pond with Water Lilies & Lotus Blossoms,
//                       Cattails, Marsh Reeds, Kelp, Sword Ferns & Hostas.
//   * North Cliff Wall: Phase 3 Cliff draped with Surface-Crawling Ivy
//                       (`buildClimbingVine` using `cliff.queryNearestSurface`),
//                       Hanging Curtain Lianas, and a Fallen Log with Shelf
//                       Polypores, Toadstools & Moss Cushions.
//   * East Arid Corner: Saguaro Cacti, Prickly Pear, Desert Agave & Sagebrush.
//   * South Walkway   : Botanical Specimen Gallery (Berry Bush, Thorny Bramble,
//                       Ground Juniper, Boxwood Hedge, Tropical Elephant Ear,
//                       and all 8 Grass Species Clumps).
//
// Controls:
//   WASD + Mouse : Fly Camera (also acts as interactive GrassTrampler!)
//   1            : Preset — Botanical Garden & Meadow Overview
//   2            : Preset — Multi-Species Meadow & Wildflower Close-Up
//   3            : Preset — Riparian Pond, Cattails & Water Lilies
//   4            : Preset — Cliff Climbing Ivy, Hanging Lianas & Fungi Log
//   5            : Preset — Arid Desert Corner & Specimen Walkway
//   T / Y / C    : Scrub Time-of-Day / Toggle Automatic Day-Night Cycle
//
// Usage:
//   lu_flora_section3_plants_grass.exe            -> Interactive Vulkan 3D Showcase
//   lu_flora_section3_plants_grass.exe --hd       -> 1024x1024 ProcTex materials
//   lu_flora_section3_plants_grass.exe --headless -> Automated headless sanity check
// =============================================================================

#include "App.hpp"
#include "ProcTex.hpp"
#include "Flora.hpp"
#include "AtmosphereModule.hpp"
#include "FlyingCamera.hpp"
#include "GrassModule.hpp"
#include "VirtualShadowPackage.hpp"
#include "component/InputState.hpp"
#include "component/Light.hpp"
#include "component/Material.hpp"
#include "component/Mesh.hpp"
#include "component/Static.hpp"
#include "component/Transform.hpp"
#include "component/TransformGpu.hpp"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>

namespace Section3Showcase {

    static uint32_t gTextureSize = 512u;

    // Pond centered at (-14, -2), radius ~6.5m
    inline float pondDepth(float x, float z) {
        const float dx = (x + 14.0f) / 6.8f;
        const float dz = (z + 2.0f) / 5.4f;
        const float d = std::sqrt(dx * dx + dz * dz);
        return (1.0f - Lu::Flora::Math::smoothstep(0.45f, 1.05f, d)) * 1.15f;
    }

    inline float sampleTerrainHeight(float x, float z) {
        const float gentle = std::sin(x * 0.08f) * std::cos(z * 0.07f) * 0.22f;
        const float r = std::sqrt(x * x + z * z);
        const float rimRise = Lu::Flora::Math::smoothstep(32.0f, 58.0f, r) * 2.2f;
        return gentle + rimRise - pondDepth(x, z);
    }

    inline glm::vec3 sampleTerrainNormal(float x, float z) {
        constexpr float e = 0.25f;
        const float hx = sampleTerrainHeight(x + e, z) - sampleTerrainHeight(x - e, z);
        const float hz = sampleTerrainHeight(x, z + e) - sampleTerrainHeight(x, z - e);
        return glm::normalize(glm::vec3(-hx, 2.0f * e, -hz));
    }

    inline Lu::Flora::MeshData buildGardenTerrain(float halfExtent = 60.0f, int gridN = 96) {
        Lu::Flora::MeshData out{};
        const int stride = gridN + 1;
        out.vertices.reserve(static_cast<size_t>(stride * stride));

        for (int gz = 0; gz <= gridN; ++gz) {
            const float fz = static_cast<float>(gz) / static_cast<float>(gridN);
            const float wz = (fz * 2.0f - 1.0f) * halfExtent;
            for (int gx = 0; gx <= gridN; ++gx) {
                const float fx = static_cast<float>(gx) / static_cast<float>(gridN);
                const float wx = (fx * 2.0f - 1.0f) * halfExtent;
                const float wy = sampleTerrainHeight(wx, wz);
                const glm::vec3 n = sampleTerrainNormal(wx, wz);

                // Biome tinting: lush meadow center, sandy arid east (+X), damp pond bed (-X)
                glm::vec3 col(0.62f, 0.78f, 0.48f);
                const float aridMask = Lu::Flora::Math::smoothstep(9.0f, 18.0f, wx);
                col = glm::mix(col, glm::vec3(0.86f, 0.74f, 0.52f), aridMask);
                const float wetMask = Lu::Flora::Math::smoothstep(0.05f, 0.55f, pondDepth(wx, wz));
                col = glm::mix(col, glm::vec3(0.32f, 0.34f, 0.24f), wetMask);

                out.vertices.push_back(Lu::Vertex::Mesh{
                    {wx, wy, wz}, n, glm::vec4(col, 1.0f), {wx * 0.16f, wz * 0.16f}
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

    inline Lu::Flora::MeshData buildPondWaterDisk(float rx, float rz, float yLevel, int segs = 36) {
        Lu::Flora::MeshData out{};
        const glm::vec3 up(0.0f, 1.0f, 0.0f);
        const glm::vec4 col(0.14f, 0.36f, 0.42f, 1.0f);
        out.vertices.push_back({{0.0f, yLevel, 0.0f}, up, col, {0.5f, 0.5f}});
        for (int s = 0; s < segs; ++s) {
            const float a = (static_cast<float>(s) / static_cast<float>(segs)) * Lu::Flora::kTwoPi;
            out.vertices.push_back({{std::cos(a) * rx, yLevel, std::sin(a) * rz}, up, col * 0.92f,
                                    {0.5f + 0.5f * std::cos(a), 0.5f + 0.5f * std::sin(a)}});
        }
        for (int s = 0; s < segs; ++s) {
            const uint32_t i0 = 1u + static_cast<uint32_t>(s);
            const uint32_t i1 = 1u + static_cast<uint32_t>((s + 1) % segs);
            Lu::Flora::Math::emitCwTriIndices(out, 0u, i0, i1, up);
        }
        return out;
    }

    struct Section3PlantsGrassModule {
        explicit Section3PlantsGrassModule(flecs::world& world) {
            Lu::Assets::ScopedRootScope rootScope(world);
            world.import<Lu::Module::FlyingCamera>();
            world.import<Lu::Module::Atmosphere>();
            world.import<Lu::Module::Grass>();

            printf("\n=== LuEngine FloraStrategy Section III Visual Showcase (Phases 4-5: Plants & AAA Grass) ===\n");
            printf("  Exhibits: Multi-Species Meadow, Wildflowers, Wetland Pond, Cliff Vines/Fungi, Arid & Walkway\n");
            printf("  WASD + Mouse : Fly Camera (tramples grass when flying low!)\n");
            printf("  1            : Preset — Botanical Garden & Meadow Overview\n");
            printf("  2            : Preset — Multi-Species Meadow & Wildflower Close-Up\n");
            printf("  3            : Preset — Riparian Pond, Cattails & Water Lilies\n");
            printf("  4            : Preset — Cliff Climbing Ivy, Hanging Lianas & Fungi Log\n");
            printf("  5            : Preset — Arid Desert Corner & Botanical Walkway\n");
            printf("  T / Y / C    : Scrub Time-of-Day / Toggle Auto Day-Night Cycle\n\n");

            // ---- 1. Pipelines ----
            const flecs::entity opaqueAtmoPipe = Lu::Assets::registerMeshPipe(world, Lu::GraphicsPipelineConfig{
                .name = "MeshPipe::Sec3OpaqueAtmo",
                .capacity = 4096,
                .vertexShader = "shader/mesh_basic.vert.spv",
                .fragmentShader = "shader/mesh_pbr_atmo.frag.spv"
            });

            const flecs::entity cliffTriplanarPipe = Lu::Assets::registerMeshPipe(world, Lu::GraphicsPipelineConfig{
                .name = "MeshPipe::Sec3CliffTriplanar",
                .capacity = 512,
                .vertexShader = "shader/mesh_basic.vert.spv",
                .fragmentShader = "shader/mesh_cliff_triplanar.frag.spv"
            });

            const flecs::entity foliageAtmoPipe = Lu::Assets::registerMeshPipe(world, Lu::GraphicsPipelineConfig{
                .name = "MeshPipe::Sec3FoliageAtmo",
                .capacity = 4096,
                .vertexShader = "shader/mesh_basic.vert.spv",
                .fragmentShader = "shader/mesh_pbr_atmo.frag.spv",
                .cullMode = VK_CULL_MODE_NONE,
                .vsmCullMode = VK_CULL_MODE_NONE
            });

            // ---- 2. Procedural PBR Materials ----
            using Lu::ProcTex::PresetId;
            const std::vector<PresetId> neededPresets = {
                PresetId::MeadowTurf,
                PresetId::HighlandCliffRock,
                PresetId::OakBarkGnarled,
                PresetId::BushFoliageCluster,
                PresetId::FernFrond
            };
            Lu::ProcTex::bakePresetsToDisk(neededPresets, Lu::ProcTex::kDefaultCacheDir, gTextureSize);

            auto regMat = [&](PresetId id, const std::string& tag, float rough = 0.86f) {
                const auto set = Lu::ProcTex::loadOrSynthesizePreset(world, "Tex::Sec3::" + tag, id, Lu::ProcTex::kDefaultCacheDir, gTextureSize);
                return Lu::ProcTex::makeMaterial(set, glm::vec4(1.0f), glm::vec4(0.18f, 0.20f, 0.22f, 1.0f), rough, 0.0f);
            };

            const auto matTerrain   = regMat(PresetId::MeadowTurf,         "MeadowTurf", 0.90f);
            const auto matCliffRock = regMat(PresetId::HighlandCliffRock,  "CliffRock",  0.88f);
            const auto matBark      = regMat(PresetId::OakBarkGnarled,     "OakBark",    0.90f);
            const auto matBushLeaf  = regMat(PresetId::BushFoliageCluster, "BushLeaf",   0.74f);
            const auto matFernLeaf  = regMat(PresetId::FernFrond,          "FernLeaf",   0.72f);

            const Lu::Component::Material matVertexBotanical{
                .albedo = {1.0f, 1.0f, 1.0f, 1.0f},
                .ambient = {0.20f, 0.22f, 0.20f, 1.0f},
                .roughness = 0.68f,
                .metallic = 0.0f
            };
            const Lu::Component::Material matWater{
                .albedo = {0.18f, 0.44f, 0.50f, 1.0f},
                .ambient = {0.10f, 0.18f, 0.22f, 1.0f},
                .roughness = 0.08f,
                .metallic = 0.12f
            };

            // ---- 3. Garden Terrain & Wetland Pond Water ----
            {
                const auto terrain = buildGardenTerrain(60.0f, 96);
                const flecs::entity tMesh = Lu::Assets::registerMeshGeometry(
                    world, "Mesh::Sec3Terrain", terrain.vertices, terrain.indices);
                const auto tEnt = world.entity("Sec3Terrain").add<Lu::Component::Static>()
                    .set(Lu::Component::Transform{glm::vec3(0.0f), glm::vec3(0.0f), glm::vec3(1.0f)})
                    .add<Lu::Component::TransformGpu>();
                world.entity("Sec3Terrain_Mesh").child_of(tEnt)
                    .set(Lu::Component::Mesh{.mesh = tMesh, .pipeline = opaqueAtmoPipe})
                    .set(matTerrain);

                const auto pondWater = buildPondWaterDisk(6.2f, 4.9f, -0.22f, 40);
                const flecs::entity wMesh = Lu::Assets::registerMeshGeometry(
                    world, "Mesh::Sec3PondWater", pondWater.vertices, pondWater.indices);
                const auto wEnt = world.entity("Sec3PondWater").add<Lu::Component::Static>()
                    .set(Lu::Component::Transform{{-14.0f, 0.0f, -2.0f}, glm::vec3(0.0f), glm::vec3(1.0f)})
                    .add<Lu::Component::TransformGpu>();
                world.entity("Sec3PondWater_Mesh").child_of(wEnt)
                    .set(Lu::Component::Mesh{.mesh = wMesh, .pipeline = opaqueAtmoPipe})
                    .set(matWater);
            }

            // Helper to place any FloraBuildResult (wood + foliage)
            auto placeFlora = [&](const std::string& name, const Lu::Flora::FloraBuildResult& build,
                                  const glm::vec3& pos, float yaw, float scale,
                                  const Lu::Component::Material& woodMat,
                                  const Lu::Component::Material& foliageMat,
                                  bool woodTwoSided = false) {
                Lu::Component::Transform t{};
                t.position = pos;
                t.rotation = glm::angleAxis(yaw, glm::vec3(0.0f, 1.0f, 0.0f));
                t.scale = glm::vec3(scale);
                const auto root = world.entity(name.c_str()).add<Lu::Component::Static>()
                    .set(t).add<Lu::Component::TransformGpu>();

                if (!build.woodMesh.empty()) {
                    const flecs::entity wm = Lu::Assets::registerMeshGeometry(
                        world, "Mesh::Sec3::" + name + "::Wood", build.woodMesh.vertices, build.woodMesh.indices);
                    world.entity((name + "::Wood").c_str()).child_of(root).add<Lu::Component::Static>()
                        .set(Lu::Component::Mesh{.mesh = wm, .pipeline = woodTwoSided ? foliageAtmoPipe : opaqueAtmoPipe})
                        .set(woodMat);
                }
                if (!build.foliageMesh.empty()) {
                    const flecs::entity fm = Lu::Assets::registerMeshGeometry(
                        world, "Mesh::Sec3::" + name + "::Foliage", build.foliageMesh.vertices, build.foliageMesh.indices);
                    world.entity((name + "::Foliage").c_str()).child_of(root).add<Lu::Component::Static>()
                        .set(Lu::Component::Mesh{.mesh = fm, .pipeline = foliageAtmoPipe})
                        .set(foliageMat);
                }
            };

            // ---- 4. Register Phase 5 Multi-Species Grass Clump Meshes & Build Meadow GrassField ----
            {
                auto regClump = [&](const char* meshName, const Lu::Flora::GrassClumpDesc& d, uint32_t seed) {
                    const auto m = Lu::Flora::Grass::buildClump(d, seed);
                    Lu::Assets::registerMeshGeometry(world, meshName, m.vertices, m.indices);
                };
                regClump("Mesh::Sec3Grass_Fescue", Lu::Flora::Grass::meadowFescueDesc(), 501u);
                regClump("Mesh::Sec3Grass_Wheat",  Lu::Flora::Grass::wildWheatDesc(),    502u);
                regClump("Mesh::Sec3Grass_Clover", Lu::Flora::Grass::cloverPatchDesc(),  503u);
                regClump("Mesh::Sec3Grass_Sedge",  Lu::Flora::Grass::woodlandSedgeDesc(),504u);
                regClump("Mesh::Sec3Grass_Reeds",  Lu::Flora::Grass::marshReedsDesc(),   505u);

                Lu::Component::GrassField field{};
                field.size = {44.0f, 38.0f};
                field.chunkSize = 8.0f;
                field.bladesPerChunk = 1400; // Multi-blade clumps (each clump = 6-9 blades => ~10k blades/chunk!)
                field.thinStartDist = 16.0f;
                field.maxDrawDist = 68.0f;
                field.windStrength = 0.56f;
                field.windSpeed = 1.65f;
                field.dewWetness = 0.28f;
                field.sssStrength = 0.72f;
                field.heightSampler = [](float x, float z) { return sampleTerrainHeight(x, z); };
                field.exclusionMask = [](float x, float z) {
                    if (pondDepth(x, z) > 0.32f) return true; // Keep pond interior clear
                    if (x > 11.5f) return true;               // Keep arid desert corner clear of lush meadow
                    if (z < -13.5f) return true;              // Keep cliff base clear
                    if (z > 11.5f && z < 15.5f && std::abs(x) < 16.0f) return true; // Keep specimen walkway clear
                    return false;
                };

                // Weighted multi-species ecological palette
                Lu::Component::GrassSpeciesLayer fescue{};
                fescue.meshName = "Mesh::Sec3Grass_Fescue";
                fescue.weight = 0.50f;
                fescue.heightMin = 0.46f; fescue.heightMax = 0.88f;
                fescue.lushColor = {0.86f, 0.98f, 0.78f};
                fescue.dryColor  = {0.96f, 0.92f, 0.68f};

                Lu::Component::GrassSpeciesLayer wheat{};
                wheat.meshName = "Mesh::Sec3Grass_Wheat";
                wheat.weight = 0.24f;
                wheat.heightMin = 0.78f; wheat.heightMax = 1.32f;
                wheat.windStiffness = 1.15f;
                wheat.lushColor = {0.96f, 0.96f, 0.76f};
                wheat.dryColor  = {1.02f, 0.94f, 0.64f};
                wheat.spatialMask = [](float x, float z) {
                    return Lu::Flora::Math::smoothstep(-8.0f, 6.0f, x) * (1.0f - Lu::Flora::Math::smoothstep(0.05f, 0.25f, pondDepth(x, z)));
                };

                Lu::Component::GrassSpeciesLayer clover{};
                clover.meshName = "Mesh::Sec3Grass_Clover";
                clover.weight = 0.18f;
                clover.heightMin = 0.36f; clover.heightMax = 0.62f;
                clover.windStiffness = 1.45f;
                clover.lushColor = {0.82f, 0.98f, 0.78f};
                clover.dryColor  = {0.92f, 0.96f, 0.74f};

                Lu::Component::GrassSpeciesLayer reeds{};
                reeds.meshName = "Mesh::Sec3Grass_Reeds";
                reeds.weight = 0.65f;
                reeds.heightMin = 1.05f; reeds.heightMax = 1.65f;
                reeds.windStiffness = 1.55f;
                reeds.spatialMask = [](float x, float z) {
                    const float pd = pondDepth(x, z);
                    return (pd > 0.02f && pd < 0.34f) ? 1.0f : 0.0f; // Hugs pond shoreline!
                };

                field.speciesLayers = {fescue, wheat, clover, reeds};

                world.entity("Sec3_MultiSpeciesMeadow")
                    .set(Lu::Component::Transform{glm::vec3(0.0f), glm::vec3(0.0f), glm::vec3(1.0f)})
                    .add<Lu::Component::TransformGpu>()
                    .set(field);
            }

            // ---- 5. Wildflower Inflorescence Patches in the Meadow ----
            {
                const auto lupine   = Lu::Flora::Plants::buildInflorescence(Lu::Flora::FlowerPresets::wildLupineSpike(), 4103u);
                const auto poppy    = Lu::Flora::Plants::buildInflorescence(Lu::Flora::FlowerPresets::wildPoppyCup(), 4104u);
                const auto daisy    = Lu::Flora::Plants::buildInflorescence(Lu::Flora::FlowerPresets::meadowDaisyComposite(), 4105u);
                const auto yarrow   = Lu::Flora::Plants::buildInflorescence(Lu::Flora::FlowerPresets::goldenYarrowUmbel(), 4106u);
                const auto lavender = Lu::Flora::Plants::buildInflorescence(Lu::Flora::FlowerPresets::wildLavenderSpike(), 4107u);

                struct FlowerSpot { const char* tag; const Lu::Flora::FloraBuildResult* b; float x, z, sc; };
                const FlowerSpot spots[] = {
                    {"Lupine_A",   &lupine,   -2.5f,  2.2f, 1.25f}, {"Lupine_B",   &lupine,   -1.4f,  3.1f, 1.10f},
                    {"Poppy_A",    &poppy,     2.2f,  1.8f, 1.30f}, {"Poppy_B",    &poppy,     3.4f,  2.7f, 1.15f},
                    {"Daisy_A",    &daisy,    -0.5f,  5.2f, 1.25f}, {"Daisy_B",    &daisy,     1.2f,  5.8f, 1.15f},
                    {"Yarrow_A",   &yarrow,    4.8f, -1.5f, 1.20f}, {"Yarrow_B",   &yarrow,    5.6f, -0.4f, 1.10f},
                    {"Lavender_A", &lavender, -4.2f,  6.4f, 1.25f}, {"Lavender_B", &lavender, -3.1f,  7.0f, 1.15f}
                };
                for (size_t i = 0; i < std::size(spots); ++i) {
                    const auto& s = spots[i];
                    placeFlora(std::string("Flower_") + s.tag, *s.b,
                               {s.x, sampleTerrainHeight(s.x, s.z), s.z}, static_cast<float>(i) * 1.1f, s.sc,
                               matVertexBotanical, matVertexBotanical, true);
                }
            }

            // ---- 6. Wetland Pond Exhibit (Cattails, Water Lilies, Ferns, Hostas, Kelp) ----
            {
                const auto cattails = Lu::Flora::Plants::buildCattailCluster(9, 4102u);
                const auto lilies   = Lu::Flora::Plants::buildWaterLilyPatch(8, 4105u);
                const auto fern     = Lu::Flora::Plants::buildRosette(Lu::Flora::PlantPresets::swordFern(), 4021u);
                const auto hosta    = Lu::Flora::Plants::buildRosette(Lu::Flora::PlantPresets::forestHosta(), 4022u);

                placeFlora("Wetland_WaterLilies_A", lilies, {-14.5f, -0.22f, -2.2f}, 0.4f, 1.25f, matVertexBotanical, matVertexBotanical, true);
                placeFlora("Wetland_WaterLilies_B", lilies, {-12.2f, -0.22f, -0.8f}, 2.1f, 1.05f, matVertexBotanical, matVertexBotanical, true);
                placeFlora("Wetland_Cattails_A",    cattails, {-9.2f, sampleTerrainHeight(-9.2f, -3.5f), -3.5f}, 0.2f, 1.1f, matVertexBotanical, matVertexBotanical, true);
                placeFlora("Wetland_Cattails_B",    cattails, {-18.8f, sampleTerrainHeight(-18.8f, -1.2f), -1.2f}, 1.7f, 1.0f, matVertexBotanical, matVertexBotanical, true);
                placeFlora("Wetland_SwordFern_A",   fern, {-8.6f, sampleTerrainHeight(-8.6f, 0.5f), 0.5f}, 0.5f, 1.2f, matVertexBotanical, matFernLeaf);
                placeFlora("Wetland_SwordFern_B",   fern, {-10.2f, sampleTerrainHeight(-10.2f, 2.2f), 2.2f}, 1.9f, 1.1f, matVertexBotanical, matFernLeaf);
                placeFlora("Wetland_Hosta_A",       hosta, {-9.4f, sampleTerrainHeight(-9.4f, 1.4f), 1.4f}, 0.9f, 1.2f, matVertexBotanical, matVertexBotanical);
            }

            // ---- 7. North Cliff Wall + Surface-Crawling Ivy + Hanging Lianas + Fallen Fungi Log ----
            {
                Lu::Flora::CliffDesc cd{};
                cd.geology = Lu::Flora::CliffGeology::StratifiedSandstone;
                cd.ridgeSpline = { {-10.0f, 0.0f, -1.0f}, {-3.0f, 0.2f, 1.2f}, {4.0f, 0.2f, 0.8f}, {10.0f, 0.0f, -1.2f} };
                cd.wallHeight = 9.0f;
                cd.wallThickness = 5.2f;
                cd.overhangDepth = 2.0f;
                cd.voxelResolution = 0.58f;
                const auto cliff = Lu::Flora::Cliffs::buildCliffWall(cd, 8501u);

                const glm::vec3 cliffPos(0.0f, sampleTerrainHeight(0.0f, -18.0f), -18.0f);
                const flecs::entity cGeo = Lu::Flora::registerRockMesh(world, "Sec3::VineCliff", cliff.mesh);
                const auto cEnt = world.entity("Sec3_VineCliff").add<Lu::Component::Static>()
                    .set(Lu::Component::Transform{cliffPos, glm::vec3(0.0f), glm::vec3(1.0f)})
                    .add<Lu::Component::TransformGpu>();
                world.entity("Sec3_VineCliff::Mesh").child_of(cEnt).add<Lu::Component::Static>()
                    .set(Lu::Component::Mesh{.mesh = cGeo, .pipeline = cliffTriplanarPipe})
                    .set(matCliffRock);

                // Phase 4.3: Climbing Ivy directly querying Phase 3 cliff.queryNearestSurface!
                Lu::Flora::VineDesc ivyDesc{};
                ivyDesc.strandCount = 10;
                ivyDesc.maxLength = 6.2f;
                ivyDesc.startOrigin = {0.0f, 0.4f, 3.2f};
                ivyDesc.startSpreadRadius = 6.5f;
                ivyDesc.surfaceQuery = [&](const glm::vec3& p) { return cliff.queryNearestSurface(p); };
                const auto cliffIvy = Lu::Flora::Plants::buildClimbingVine(ivyDesc, 4101u);
                placeFlora("Cliff_ClimbingIvy", cliffIvy, cliffPos, 0.0f, 1.0f, matBark, matVertexBotanical);

                // Hanging curtain lianas draped from the cliff overhang
                Lu::Flora::HangingVineDesc hDesc{};
                hDesc.strandCount = 14;
                hDesc.lengthMin = 2.2f;
                hDesc.lengthMax = 4.6f;
                hDesc.spanWidth = 9.0f;
                const auto hangingVines = Lu::Flora::Plants::buildHangingVine(hDesc, 4102u);
                placeFlora("Cliff_HangingLianas", hangingVines, cliffPos + glm::vec3(0.0f, 7.6f, 3.4f), 0.0f, 1.0f, matBark, matVertexBotanical);

                // Fallen Nurse Log with Shelf Polypores, Toadstools & Moss Cushions
                const glm::vec3 logPos(-2.5f, sampleTerrainHeight(-2.5f, -11.5f) + 0.25f, -11.5f);
                {
                    Lu::Flora::BranchRecord logSpine{};
                    logSpine.spine = {
                        {{-2.2f, 0.0f, 0.0f}, {1, 0, 0}, 0.34f, 0.0f, 0.0f},
                        {{ 0.0f, 0.06f, 0.15f}, {1, 0, 0}, 0.30f, 2.2f, 0.5f},
                        {{ 2.2f, -0.04f, -0.1f}, {1, 0, 0}, 0.26f, 4.4f, 1.0f}
                    };
                    Lu::Flora::FloraBuildResult logRes{};
                    Lu::Flora::SplineTube::TubeSculptParams lp{};
                    lp.radialSides = 10; lp.capBase = true; lp.capTip = true; lp.barkNoiseAmp = 0.08f;
                    Lu::Flora::SplineTube::sweepBranchTube(logRes.woodMesh, &logRes.woodSkinHints, logSpine.spine, lp);
                    placeFlora("NurseLog_Trunk", logRes, logPos, 0.25f, 1.0f, matBark, matBark);
                }
                placeFlora("NurseLog_Polypores", Lu::Flora::Plants::buildShelfPolyporeCluster(7, 4112u),
                           logPos + glm::vec3(0.4f, 0.02f, 0.30f), 0.25f, 1.25f, matVertexBotanical, matVertexBotanical);
                placeFlora("NurseLog_Toadstools", Lu::Flora::Plants::buildToadstoolCluster(6, {0.82f, 0.16f, 0.12f}, 4110u),
                           logPos + glm::vec3(-1.4f, -0.22f, 0.72f), 0.4f, 1.35f, matVertexBotanical, matVertexBotanical);
                placeFlora("NurseLog_MossCushion", Lu::Flora::Plants::buildMossCushion(0.75f, 0.28f, 4115u),
                           logPos + glm::vec3(1.5f, -0.22f, 0.65f), 0.0f, 1.0f, matVertexBotanical, matVertexBotanical);
            }

            // ---- 8. East Arid Corner (Saguaro, Prickly Pear, Agave, Sagebrush) ----
            {
                placeFlora("Arid_Saguaro_A", Lu::Flora::Plants::buildSaguaroCactus(4.2f, 3, 4120u),
                           {17.5f, sampleTerrainHeight(17.5f, -4.0f), -4.0f}, 0.4f, 1.0f, matVertexBotanical, matVertexBotanical);
                placeFlora("Arid_Saguaro_B", Lu::Flora::Plants::buildSaguaroCactus(3.2f, 2, 4121u),
                           {21.5f, sampleTerrainHeight(21.5f, 0.5f), 0.5f}, 2.1f, 0.92f, matVertexBotanical, matVertexBotanical);
                placeFlora("Arid_PricklyPear_A", Lu::Flora::Plants::buildPricklyPear(10, 4122u),
                           {15.5f, sampleTerrainHeight(15.5f, 1.5f), 1.5f}, 0.8f, 1.35f, matVertexBotanical, matVertexBotanical);
                placeFlora("Arid_Agave_A", Lu::Flora::Plants::buildRosette(Lu::Flora::PlantPresets::desertAgave(), 4123u),
                           {16.2f, sampleTerrainHeight(16.2f, -1.2f), -1.2f}, 0.2f, 1.25f, matVertexBotanical, matVertexBotanical);
                placeFlora("Arid_Sagebrush_A", Lu::Flora::Plants::buildSagebrush(4125u),
                           {19.0f, sampleTerrainHeight(19.0f, 3.8f), 3.8f}, 1.3f, 1.15f, matBark, matBushLeaf);
            }

            // ---- 9. South Botanical Specimen Walkway (Shrubs, Tropicals & 8 Grass Species Clumps) ----
            {
                auto placeWalkway = [&](int slot, const char* name, const Lu::Flora::FloraBuildResult& b,
                                        const Lu::Component::Material& wMat, const Lu::Component::Material& fMat) {
                    const float x = -12.0f + static_cast<float>(slot) * 4.8f;
                    const float z = 13.5f;
                    placeFlora(name, b, {x, sampleTerrainHeight(x, z), z}, 0.3f * slot, 1.0f, wMat, fMat);
                };

                placeWalkway(0, "Specimen_BerryBush",    Lu::Flora::Plants::buildShrub(Lu::Flora::PlantPresets::woodyBerryBush(), 4001u), matBark, matBushLeaf);
                placeWalkway(1, "Specimen_Bramble",      Lu::Flora::Plants::buildShrub(Lu::Flora::PlantPresets::blackberryBramble(), 4002u), matBark, matBushLeaf);
                placeWalkway(2, "Specimen_Juniper",      Lu::Flora::Plants::buildShrub(Lu::Flora::PlantPresets::groundJuniper(), 4003u), matBark, matBushLeaf);
                placeWalkway(3, "Specimen_BoxwoodHedge", Lu::Flora::Plants::buildShrub(Lu::Flora::PlantPresets::boxwoodHedge(), 4004u), matBark, matBushLeaf);
                placeWalkway(4, "Specimen_ElephantEar",  Lu::Flora::Plants::buildRosette(Lu::Flora::PlantPresets::tropicalElephantEar(), 4005u), matVertexBotanical, matVertexBotanical);
                placeWalkway(5, "Specimen_BrackenFern",  Lu::Flora::Plants::buildRosette(Lu::Flora::PlantPresets::brackenFern(), 4006u), matVertexBotanical, matFernLeaf);

                // Display all 8 Grass Species Clumps scaled up slightly along z = 10.2 for close-up inspection
                for (int g = 0; g < 8; ++g) {
                    const auto sp = static_cast<Lu::Flora::GrassSpeciesType>(g);
                    Lu::Flora::FloraBuildResult clumpRes{};
                    clumpRes.foliageMesh = Lu::Flora::Grass::buildSpeciesClump(sp, 510u + static_cast<uint32_t>(g));
                    const float x = -10.5f + static_cast<float>(g) * 3.0f;
                    const float z = 10.2f;
                    placeFlora("GrassSpecimen_" + std::to_string(g), clumpRes,
                               {x, sampleTerrainHeight(x, z), z}, 0.0f, 1.45f, matVertexBotanical, matVertexBotanical);
                }
            }

            // ---- 10. Sun, Flying Camera (with GrassTrampler) & Hotkeys ----
            auto& atmo = world.get_mut<Lu::Component::AtmosphereState>();
            atmo.timeOfDayHours = 9.5f; // Crisp morning light for dew & SSS backlit grass!
            atmo.autoCycle = false;

            const flecs::entity camEnt = world.entity("Sec3Camera")
                .set(Lu::Component::FlyingCamera{
                    .position = glm::vec3(0.0f, 6.2f, 22.0f),
                    .angle = Lu::Component::FlyingCamera::lookAt(
                        glm::vec3(0.0f, 6.2f, 22.0f),
                        glm::vec3(0.0f, 1.5f, -4.0f)),
                    .speed = 12.0f,
                    .rotationSpeed = 0.004f,
                    .fov = glm::radians(58.0f),
                    .nearClip = 0.08f,
                    .farClip = 450.0f
                })
                .add<Lu::Component::Transform>()
                .set(Lu::Component::GrassTrampler{.radius = 1.65f, .strength = 1.35f});

            world.system<Lu::Component::Transform>("Sec3SkyFollowCam")
                .with<Lu::Component::AtmosphereSkyDomeTag>()
                .kind(flecs::OnUpdate)
                .each([camEnt](flecs::iter& it, size_t i, Lu::Component::Transform& skyT) {
                    if (camEnt.is_alive()) {
                        skyT.position = camEnt.get<Lu::Component::Transform>().position;
                        it.entity(i).modified<Lu::Component::Transform>();
                    }
                });

            world.system<const Lu::Component::InputState>("Sec3Hotkeys")
                .kind(flecs::OnUpdate)
                .each([camEnt](flecs::iter& it, size_t, const Lu::Component::InputState& input) {
                    using Lu::KeyCode;
                    auto& atmo = it.world().get_mut<Lu::Component::AtmosphereState>();
                    const float dt = it.delta_time();
                    if (input.isKeyDown(KeyCode::keyT))
                        atmo.timeOfDayHours = std::fmod(atmo.timeOfDayHours - 3.5f * dt + 24.0f, 24.0f);
                    if (input.isKeyDown(KeyCode::keyY))
                        atmo.timeOfDayHours = std::fmod(atmo.timeOfDayHours + 3.5f * dt, 24.0f);
                    if (input.wasKeyPressedThisFrame(KeyCode::keyC))
                        atmo.autoCycle = !atmo.autoCycle;

                    auto setCam = [&](const glm::vec3& pos, const glm::vec3& target, const char* label) {
                        if (!camEnt.is_alive()) return;
                        auto& cam = camEnt.get_mut<Lu::Component::FlyingCamera>();
                        cam.position = pos;
                        cam.angle = Lu::Component::FlyingCamera::lookAt(pos, target);
                        printf("[Camera] Preset: %s\n", label);
                    };

                    if (input.wasKeyPressedThisFrame(KeyCode::key1))
                        setCam({0.0f, 6.2f, 22.0f}, {0.0f, 1.5f, -4.0f}, "1 - Botanical Garden & Meadow Overview");
                    if (input.wasKeyPressedThisFrame(KeyCode::key2))
                        setCam({-1.5f, 1.6f, 8.2f}, {1.2f, 0.7f, 1.5f}, "2 - Multi-Species Meadow & Wildflowers");
                    if (input.wasKeyPressedThisFrame(KeyCode::key3))
                        setCam({-6.5f, 2.8f, 5.2f}, {-14.0f, 0.3f, -2.0f}, "3 - Riparian Pond, Cattails & Water Lilies");
                    if (input.wasKeyPressedThisFrame(KeyCode::key4))
                        setCam({-4.0f, 3.4f, -6.0f}, {0.0f, 3.2f, -16.0f}, "4 - Cliff Climbing Ivy, Lianas & Fungi Log");
                    if (input.wasKeyPressedThisFrame(KeyCode::key5))
                        setCam({11.0f, 3.2f, 10.5f}, {17.5f, 1.6f, -1.0f}, "5 - Arid Desert Corner & Specimen Walkway");
                });
        }
    };

    int runHeadlessSanity() {
        std::cout << "=== FloraStrategy Section III Visual Showcase Headless Sanity ===\n";
        const auto bush = Lu::Flora::Plants::buildShrub(Lu::Flora::PlantPresets::blackberryBramble(), 4002u);
        const auto fern = Lu::Flora::Plants::buildRosette(Lu::Flora::PlantPresets::swordFern(), 4021u);
        const auto agave = Lu::Flora::Plants::buildRosette(Lu::Flora::PlantPresets::desertAgave(), 4123u);
        const auto cattails = Lu::Flora::Plants::buildCattailCluster(9, 4102u);
        const auto lupines = Lu::Flora::Plants::buildInflorescence(Lu::Flora::FlowerPresets::wildLupineSpike(), 4103u);
        const auto saguaro = Lu::Flora::Plants::buildSaguaroCactus(3.8f, 3, 4120u);

        Lu::Flora::CliffDesc cd{};
        cd.voxelResolution = 0.85f;
        const auto cliff = Lu::Flora::Cliffs::buildCliffWall(cd, 8501u);
        Lu::Flora::VineDesc vd{};
        vd.strandCount = 6;
        vd.surfaceQuery = [&](const glm::vec3& p) { return cliff.queryNearestSurface(p); };
        const auto ivy = Lu::Flora::Plants::buildClimbingVine(vd, 4101u);

        const auto fescue = Lu::Flora::Grass::buildClump(Lu::Flora::Grass::meadowFescueDesc(), 501u);
        const auto wheat  = Lu::Flora::Grass::buildClump(Lu::Flora::Grass::wildWheatDesc(), 502u);
        const auto clover = Lu::Flora::Grass::buildClump(Lu::Flora::Grass::cloverPatchDesc(), 503u);

        if (bush.totalTriangles() == 0 || fern.totalTriangles() == 0 || agave.totalTriangles() == 0 ||
            cattails.totalTriangles() == 0 || lupines.totalTriangles() == 0 || saguaro.totalTriangles() == 0 ||
            ivy.totalTriangles() == 0 || fescue.empty() || wheat.empty() || clover.empty()) {
            std::cerr << "[FAIL] Section III plant or grass generation failed\n";
            return 1;
        }

        std::cout << "  [Bramble] tris=" << bush.totalTriangles()
                  << "  [SwordFern] tris=" << fern.totalTriangles()
                  << "  [Agave] tris=" << agave.totalTriangles()
                  << "  [ClimbingIvy] tris=" << ivy.totalTriangles() << "\n"
                  << "  [Cattails] tris=" << cattails.totalTriangles()
                  << "  [Lupines] tris=" << lupines.totalTriangles()
                  << "  [Saguaro] tris=" << saguaro.totalTriangles() << "\n"
                  << "  [GrassClumps] fescue=" << fescue.triangleCount()
                  << " wheat=" << wheat.triangleCount()
                  << " clover=" << clover.triangleCount() << "\n";
        std::cout << "[PASS] Section III Visual Showcase headless sanity succeeded!\n";
        return 0;
    }

} // namespace Section3Showcase

int main(int argc, char** argv) {
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--headless") == 0) {
            return Section3Showcase::runHeadlessSanity();
        }
        if (std::strcmp(argv[i], "--hd") == 0) {
            Section3Showcase::gTextureSize = 1024u;
        }
    }

    Lu::App("LuEngine FloraStrategy — Section III Visual Showcase (Plants & Multi-Species AAA Grass)",
            false, 1600, 1000)
        .threads(4)
        .importModule<Section3Showcase::Section3PlantsGrassModule>()
        .run();

    return 0;
}
