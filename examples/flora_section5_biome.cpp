// =============================================================================
// LuEngine FloraStrategy.md — Section V Grand Finale Showcase (Phase 8)
//   "Alpine-to-Valley Living Biome: Unified PBR Catalog, Ecological Guilds,
//    10-Species Forests, SDF Cliffs & Arches, Surface Vines, Multi-Species
//    Meadows, Pivot-Baked Storm Wind & Persistent Interactive Trampling"
//
// Controls:
//   WASD + Mouse : Fly Camera (interactive GrassTrampler!)
//   G            : Cycle Weather (DeadCalm -> SummerBreeze -> BriskAutumn -> ThunderstormGale)
//   Space        : Trigger Radial Shockwave Blast across the entire biome!
//   1            : Preset — Alpine-to-Valley Biome Panorama
//   2            : Preset — Sunlit Wildflower Meadow & Hero Skeletal Oak
//   3            : Preset — Cliff Escarpment, Climbing Ivy & Natural Rock Arch
//   4            : Preset — Riparian Pond, Willows, Cattails & Water Lilies
//   5            : Preset — Highland Alpine Ridge & Nurse Log Guilds
//   T / Y / C    : Scrub Time-of-Day / Toggle Automatic Day-Night Cycle
//
// Usage:
//   lu_flora_section5_biome.exe            -> Interactive Vulkan 3D Showcase
//   lu_flora_section5_biome.exe --hd       -> 1024x1024 ProcTex materials
//   lu_flora_section5_biome.exe --headless -> Automated headless QA validation
// =============================================================================

#include "App.hpp"
#include "ProcTex.hpp"
#include "Flora.hpp"
#include "AtmosphereModule.hpp"
#include "FlyingCamera.hpp"
#include "GrassModule.hpp"
#include "WindModule.hpp"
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
#include <map>
#include <string>
#include <vector>

namespace Section5Showcase {

    static uint32_t gTextureSize = 512u;
    static bool gStartLodDebug = false;

    // Riparian pond centered at (-18, 6), radius ~7m
    inline float pondDepth(float x, float z) {
        const float dx = (x + 18.0f) / 7.5f;
        const float dz = (z - 6.0f) / 6.0f;
        const float d = std::sqrt(dx * dx + dz * dz);
        return (1.0f - Lu::Flora::Math::smoothstep(0.45f, 1.05f, d)) * 1.25f;
    }

    // Alpine-to-Valley heightfield: rises to +7.5m in the north (-Z), lush valley in center, pond in west
    inline float sampleBiomeHeight(float x, float z) {
        const float alpineSlope = Lu::Flora::Math::smoothstep(-6.0f, -40.0f, z) * 7.2f;
        const float eastHill = Lu::Flora::Math::smoothstep(14.0f, 44.0f, x) * 3.8f;
        const float rolling = std::sin(x * 0.07f) * std::cos(z * 0.06f) * 0.45f
                            + std::sin(x * 0.14f + z * 0.11f) * 0.18f;
        return alpineSlope + eastHill + rolling - pondDepth(x, z);
    }

    inline float sampleBiomeMoisture(float x, float z) {
        const float pd = pondDepth(x, z);
        const float nearPond = Lu::Flora::Math::smoothstep(0.0f, 0.35f, pd);
        const float lowValley = 1.0f - Lu::Flora::Math::smoothstep(0.0f, 3.2f, sampleBiomeHeight(x, z));
        return std::clamp(std::max(nearPond, lowValley * 0.55f), 0.0f, 1.0f);
    }

    inline glm::vec3 sampleBiomeNormal(float x, float z) {
        constexpr float e = 0.30f;
        const float hx = sampleBiomeHeight(x + e, z) - sampleBiomeHeight(x - e, z);
        const float hz = sampleBiomeHeight(x, z + e) - sampleBiomeHeight(x, z - e);
        return glm::normalize(glm::vec3(-hx, 2.0f * e, -hz));
    }

    inline Lu::Flora::MeshData buildBiomeTerrain(float halfExtent = 68.0f, int gridN = 112) {
        Lu::Flora::MeshData out{};
        const int stride = gridN + 1;
        out.vertices.reserve(static_cast<size_t>(stride * stride));

        for (int gz = 0; gz <= gridN; ++gz) {
            const float wz = (static_cast<float>(gz) / static_cast<float>(gridN) * 2.0f - 1.0f) * halfExtent;
            for (int gx = 0; gx <= gridN; ++gx) {
                const float wx = (static_cast<float>(gx) / static_cast<float>(gridN) * 2.0f - 1.0f) * halfExtent;
                const float wy = sampleBiomeHeight(wx, wz);
                const glm::vec3 n = sampleBiomeNormal(wx, wz);

                // Altitude & moisture terrain color modulation
                glm::vec3 col(0.62f, 0.78f, 0.48f); // Valley meadow
                const float alpineMask = Lu::Flora::Math::smoothstep(3.8f, 6.8f, wy);
                col = glm::mix(col, glm::vec3(0.64f, 0.62f, 0.54f), alpineMask);
                const float wetMask = Lu::Flora::Math::smoothstep(0.05f, 0.55f, pondDepth(wx, wz));
                col = glm::mix(col, glm::vec3(0.28f, 0.32f, 0.24f), wetMask);

                out.vertices.push_back({{wx, wy, wz}, n, glm::vec4(col, 1.0f), {wx * 0.14f, wz * 0.14f}});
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

    inline Lu::Flora::MeshData buildPondWater(float rx, float rz, float yLevel, int segs = 36) {
        Lu::Flora::MeshData out{};
        const glm::vec3 up(0.0f, 1.0f, 0.0f);
        const glm::vec4 col(0.14f, 0.36f, 0.44f, 1.0f);
        out.vertices.push_back({{0.0f, yLevel, 0.0f}, up, col, {0.5f, 0.5f}});
        for (int s = 0; s < segs; ++s) {
            const float a = (static_cast<float>(s) / static_cast<float>(segs)) * Lu::Flora::kTwoPi;
            out.vertices.push_back({{std::cos(a) * rx, yLevel, std::sin(a) * rz}, up, col * 0.90f,
                                    {0.5f + 0.5f * std::cos(a), 0.5f + 0.5f * std::sin(a)}});
        }
        for (int s = 0; s < segs; ++s) {
            const uint32_t i0 = 1u + static_cast<uint32_t>(s);
            const uint32_t i1 = 1u + static_cast<uint32_t>((s + 1) % segs);
            Lu::Flora::Math::emitCwTriIndices(out, 0u, i0, i1, up);
        }
        return out;
    }

    struct BiomeSimState {
        Lu::Flora::GlobalWindState wind{};
        Lu::Flora::PersistentBendMap bendMap{256u, 64.0f, 4.0f};
        Lu::Flora::FloraImpulseEvent shockwave{};
        Lu::Core::LodConfig lodConfig{Lu::Core::LodConfig::FromPreset(Lu::Core::LodQualityPreset::Medium)};
    };

    struct Section5BiomeModule {
        explicit Section5BiomeModule(flecs::world& world) {
            Lu::Assets::ScopedRootScope rootScope(world);
            world.import<Lu::Module::FlyingCamera>();
            world.import<Lu::Module::Atmosphere>();
            world.import<Lu::Module::Grass>();
            world.import<Lu::Module::Wind>();

            printf("\n=== LuEngine FloraStrategy Section V Showcase (Phase 8: Alpine-to-Valley Living Biome) ===\n");
            printf("  Systems: Unified PBR Catalog, Ecological Guilds, SDF Cliffs+Vines, Multi-Species Grass, Storm Wind\n");
            printf("  WASD + Mouse : Fly Camera (tramples meadow grass)\n");
            printf("  G            : Cycle Weather (DeadCalm -> SummerBreeze -> BriskAutumn -> ThunderstormGale)\n");
            printf("  Space        : Trigger Radial Shockwave Blast!\n");
            printf("  1-5          : Camera Presets (Panorama / Valley / Cliffs+Arch / Pond / Alpine+Guilds)\n");
            printf("  T / Y / C    : Scrub Time-of-Day / Toggle Auto Day-Night Cycle\n");
            printf("  L            : Toggle LOD Debug Colors (Green=LOD0, Yellow=LOD1, Orange=LOD2, Red=LOD3)\n\n");

            BiomeSimState simInit{};
            simInit.wind.direction = glm::normalize(glm::vec2(0.90f, 0.42f));
            simInit.wind.setPreset(Lu::Flora::WeatherWindPreset::SummerBreeze, true);
            simInit.lodConfig.debugColorizeLods = gStartLodDebug;
            Lu::Assets::updateLodConfig(world, simInit.lodConfig);
            world.set<BiomeSimState>(std::move(simInit));

            // ---- 1. Pipelines ----
            const flecs::entity opaqueAtmoPipe = Lu::Assets::registerMeshPipe(world, Lu::GraphicsPipelineConfig{
                .name = "MeshPipe::Sec5OpaqueAtmo",
                .capacity = 4096,
                .vertexShader = "shader/mesh_basic.vert.spv",
                .fragmentShader = "shader/mesh_pbr_atmo.frag.spv"
            });
            const flecs::entity cliffTriplanarPipe = Lu::Assets::registerMeshPipe(world, Lu::GraphicsPipelineConfig{
                .name = "MeshPipe::Sec5CliffTriplanar",
                .capacity = 512,
                .vertexShader = "shader/mesh_basic.vert.spv",
                .fragmentShader = "shader/mesh_cliff_triplanar.frag.spv"
            });
            const flecs::entity foliageAtmoPipe = Lu::Assets::registerMeshPipe(world, Lu::GraphicsPipelineConfig{
                .name = "MeshPipe::Sec5FoliageAtmo",
                .capacity = 4096,
                .vertexShader = "shader/mesh_basic.vert.spv",
                .fragmentShader = "shader/mesh_pbr_atmo.frag.spv",
                .cullMode = VK_CULL_MODE_NONE,
                .enableDepthPrepass = false,
                .shadowCullMode = VK_CULL_MODE_NONE
            });
            const flecs::entity windWoodPipe = Lu::Assets::registerMultiMeshPipe(world, Lu::GraphicsPipelineConfig{
                .name = "MultiMeshPipe::Sec5WindWood",
                .capacity = 4096,
                .vertexShader = "shader/multi_mesh_tree_wind.vert.spv",
                .fragmentShader = "shader/multi_mesh_pbr_foliage.frag.spv",
                .shadowVertexShader = "shader/shadow_multimesh_tree_wind.vert.spv"
            });
            const flecs::entity windFoliagePipe = Lu::Assets::registerMultiMeshPipe(world, Lu::GraphicsPipelineConfig{
                .name = "MultiMeshPipe::Sec5WindFoliage",
                .capacity = 4096,
                .vertexShader = "shader/multi_mesh_tree_wind.vert.spv",
                .fragmentShader = "shader/multi_mesh_pbr_foliage.frag.spv",
                .cullMode = VK_CULL_MODE_NONE,
                .enableDepthPrepass = false,
                .shadowVertexShader = "shader/shadow_multimesh_tree_wind.vert.spv",
                .shadowCullMode = VK_CULL_MODE_NONE
            });
            const flecs::entity skelWoodPipe = Lu::Assets::registerSkeletonPipe(world, Lu::GraphicsPipelineConfig{
                .name = "SkelPipe::Sec5Wood",
                .capacity = 512,
                .vertexShader = "shader/skeleton_basic.vert.spv",
                .fragmentShader = "shader/skeleton_pbr_atmo.frag.spv"
            });
            const flecs::entity skelFoliagePipe = Lu::Assets::registerSkeletonPipe(world, Lu::GraphicsPipelineConfig{
                .name = "SkelPipe::Sec5Foliage",
                .capacity = 512,
                .vertexShader = "shader/skeleton_basic.vert.spv",
                .fragmentShader = "shader/skeleton_pbr_atmo.frag.spv",
                .cullMode = VK_CULL_MODE_NONE,
                .enableDepthPrepass = false,
                .shadowCullMode = VK_CULL_MODE_NONE
            });

            // ---- 2. One-Call Unified Lu::Flora <-> Lu::ProcTex Default Catalog (Sub-Phase 8.1) ----
            const Lu::Flora::FloraCatalog cat = Lu::Flora::registerDefaultCatalog(world, gTextureSize, "Sec5Cat");

            const Lu::Component::Material matWater{
                .albedo = {0.16f, 0.42f, 0.50f, 1.0f},
                .ambient = {0.10f, 0.18f, 0.24f, 1.0f},
                .roughness = 0.08f,
                .metallic = 0.12f
            };

            // ---- 3. Terrain & Riparian Pond ----
            {
                const auto terrain = buildBiomeTerrain(68.0f, 112);
                const flecs::entity tMesh = Lu::Assets::registerMeshGeometry(
                    world, "Mesh::Sec5Terrain", terrain.vertices, terrain.indices);
                const auto tEnt = world.entity("Sec5Terrain").add<Lu::Component::Static>()
                    .set(Lu::Component::Transform{glm::vec3(0.0f), glm::vec3(0.0f), glm::vec3(1.0f)})
                    .add<Lu::Component::TransformGpu>();
                world.entity("Sec5Terrain_Mesh").child_of(tEnt)
                    .set(Lu::Component::Mesh{.mesh = tMesh, .pipeline = opaqueAtmoPipe})
                    .set(cat.matTerrain);

                const auto pond = buildPondWater(6.8f, 5.4f, -0.25f, 40);
                const flecs::entity wMesh = Lu::Assets::registerMeshGeometry(
                    world, "Mesh::Sec5PondWater", pond.vertices, pond.indices);
                const auto wEnt = world.entity("Sec5PondWater").add<Lu::Component::Static>()
                    .set(Lu::Component::Transform{{-18.0f, 0.0f, 6.0f}, glm::vec3(0.0f), glm::vec3(1.0f)})
                    .add<Lu::Component::TransformGpu>();
                world.entity("Sec5PondWater_Mesh").child_of(wEnt)
                    .set(Lu::Component::Mesh{.mesh = wMesh, .pipeline = opaqueAtmoPipe})
                    .set(matWater);

                // Floating Water Lilies on the riparian pond
                const auto lilyRoot = world.entity("Sec5_PondWaterLilies").add<Lu::Component::Static>()
                    .set(Lu::Component::Transform{{-17.5f, -0.24f, 6.2f}, glm::vec3(0.0f), glm::vec3(1.3f)})
                    .add<Lu::Component::TransformGpu>();
                world.entity("Sec5_PondWaterLilies::Mesh").child_of(lilyRoot).add<Lu::Component::Static>()
                    .set(Lu::Component::Mesh{.mesh = cat.waterLilies.woodMesh, .pipeline = foliageAtmoPipe})
                    .set(cat.matBotanicalVertex);
            }

            // ---- 4. Northern SDF Cliff Escarpment + Climbing Ivy + Natural Limestone Arch ----
            {
                Lu::Flora::CliffDesc cd{};
                cd.geology = Lu::Flora::CliffGeology::StratifiedSandstone;
                cd.ridgeSpline = { {-14.0f, 0.0f, -2.0f}, {-4.0f, 0.4f, 1.8f}, {5.0f, 0.2f, 1.2f}, {14.0f, 0.0f, -2.0f} };
                cd.wallHeight = 12.0f;
                cd.wallThickness = 6.2f;
                cd.overhangDepth = 2.2f;
                cd.voxelResolution = 0.62f;
                const auto cliff = Lu::Flora::Cliffs::buildCliffWall(cd, 9101u);

                const glm::vec3 cliffPos(0.0f, sampleBiomeHeight(0.0f, -28.0f), -28.0f);
                const flecs::entity cGeo = Lu::Flora::registerRockMesh(world, "Sec5::AlpineCliff", cliff.mesh);
                const auto cEnt = world.entity("Sec5_AlpineCliff").add<Lu::Component::Static>()
                    .set(Lu::Component::Transform{cliffPos, glm::vec3(0.0f), glm::vec3(1.0f)})
                    .add<Lu::Component::TransformGpu>();
                world.entity("Sec5_AlpineCliff::Mesh").child_of(cEnt).add<Lu::Component::Static>()
                    .set(Lu::Component::Mesh{.mesh = cGeo, .pipeline = cliffTriplanarPipe})
                    .set(cat.matCliffRock);

                // Climbing Ivy & Hanging Lianas draped over the cliff face
                Lu::Flora::VineDesc ivd{};
                ivd.strandCount = 9; ivd.maxLength = 6.5f;
                ivd.startOrigin = {0.0f, 0.6f, 3.6f}; ivd.startSpreadRadius = 7.5f;
                ivd.surfaceQuery = [&](const glm::vec3& p) { return cliff.queryNearestSurface(p); };
                const auto ivyReg = Lu::Flora::registerFloraBuild(world, "Sec5::CliffIvy", Lu::Flora::Plants::buildClimbingVine(ivd, 9102u));
                const auto ivEnt = world.entity("Sec5_CliffIvy").add<Lu::Component::Static>()
                    .set(Lu::Component::Transform{cliffPos, glm::vec3(0.0f), glm::vec3(1.0f)})
                    .add<Lu::Component::TransformGpu>();
                if (ivyReg.woodMesh.is_valid())
                    world.entity("Sec5_CliffIvy::W").child_of(ivEnt).set(Lu::Component::Mesh{.mesh = ivyReg.woodMesh, .pipeline = opaqueAtmoPipe}).set(cat.matOakBark);
                if (ivyReg.foliageMesh.is_valid())
                    world.entity("Sec5_CliffIvy::F").child_of(ivEnt).set(Lu::Component::Mesh{.mesh = ivyReg.foliageMesh, .pipeline = foliageAtmoPipe}).set(cat.matBotanicalVertex);

                // Natural Limestone Arch framing the east valley pass
                Lu::Flora::CliffDesc ad{};
                ad.geology = Lu::Flora::CliffGeology::LimestoneKarst;
                ad.archSpan = 9.5f; ad.archOpeningHeight = 5.8f; ad.wallHeight = 10.2f; ad.voxelResolution = 0.68f;
                const auto arch = Lu::Flora::Cliffs::buildRockArch(ad, 9105u);
                const flecs::entity aGeo = Lu::Flora::registerRockMesh(world, "Sec5::ValleyArch", arch.mesh);
                Lu::Component::Transform archT{};
                archT.position = {24.0f, sampleBiomeHeight(24.0f, -12.0f), -12.0f};
                archT.rotation = glm::angleAxis(-0.45f, glm::vec3(0.0f, 1.0f, 0.0f));
                archT.scale    = glm::vec3(1.0f);
                const auto aEnt = world.entity("Sec5_ValleyArch").add<Lu::Component::Static>()
                    .set(archT)
                    .add<Lu::Component::TransformGpu>();
                world.entity("Sec5_ValleyArch::Mesh").child_of(aEnt).add<Lu::Component::Static>()
                    .set(Lu::Component::Mesh{.mesh = aGeo, .pipeline = cliffTriplanarPipe})
                    .set(cat.matCliffRock);
            }

            // ---- 5. Deterministic Ecological Biome Composition (Sub-Phase 8.2) ----
            {
                Lu::Flora::BiomeDesc bd{};
                bd.minXZ = {-38.0f, -34.0f};
                bd.maxXZ = { 38.0f,  34.0f};
                bd.waterLevelY = -0.25f;
                bd.alpineAltitudeY = 3.8f;
                bd.targetTreeCount = 58;
                bd.targetBoulderCount = 20;
                bd.nurseLogGuildCount = 3;
                bd.boulderGuildCount = 4;
                bd.wildflowerPatchCount = 22;
                bd.cliffFootprints = {
                    {{ 0.0f, -28.0f}, 12.5f}, // Northern cliff escarpment
                    {{24.0f, -12.0f},  7.5f}, // Eastern rock arch
                    {{ 2.5f,   1.5f},  4.5f}  // Hero Skeletal Oak clearing
                };
                bd.heightSampler   = [](float x, float z) { return sampleBiomeHeight(x, z); };
                bd.moistureSampler = [](float x, float z) { return sampleBiomeMoisture(x, z); };

                const auto biome = Lu::Flora::Biome::composeBiome(bd, 9001u);
                printf("  [Biome] Composed %zu ecological placements (illegalOverlaps=%u)\n",
                       biome.placements.size(), biome.illegalOverlapCount);

                // Bucket placements by BiomeAssetKind for clean MultiMesh instancing
                std::map<Lu::Flora::BiomeAssetKind, std::vector<Lu::Component::Transform>> buckets;
                for (const auto& p : biome.placements) {
                    Lu::Component::Transform t{};
                    t.position = p.position;
                    t.rotation = glm::angleAxis(p.yawRad, glm::vec3(0.0f, 1.0f, 0.0f));
                    t.scale    = glm::vec3(p.scale);
                    buckets[p.kind].push_back(t);
                }

                auto spawnWindFloraBatch = [&](const std::string& name,
                                               Lu::Flora::BiomeAssetKind kind,
                                               const Lu::Flora::RegisteredFloraLod& reg,
                                               const Lu::Component::Material& woodMat,
                                               const Lu::Component::Material& leafMat,
                                               float heightNorm, float branchAmp, float flutterAmp, float trampleStr,
                                               float cellSize = 14.0f) {
                    const auto it = buckets.find(kind);
                    if (it == buckets.end() || it->second.empty()) return;

                    // Spatial chunking gives each cluster a tight cullSphere so MultiMesh LOD
                    // distance (max(0, distToCenter - worldRadius)) and frustum culling work accurately
                    // instead of lumping the entire biome into a single 75m-radius sphere.
                    std::map<std::pair<int, int>, std::vector<Lu::Component::Transform>> cells;
                    if (cellSize <= 0.0f) {
                        for (size_t i = 0; i < it->second.size(); ++i) {
                            cells[{static_cast<int>(i), 0}].push_back(it->second[i]);
                        }
                    } else {
                        for (const auto& tr : it->second) {
                            const int cx = static_cast<int>(std::floor(tr.position.x / cellSize));
                            const int cz = static_cast<int>(std::floor(tr.position.z / cellSize));
                            cells[{cx, cz}].push_back(tr);
                        }
                    }

                    size_t chunkIdx = 0;
                    for (const auto& [cellKey, cellTransforms] : cells) {
                        (void)cellKey;
                        // Compute tight world-space bounding sphere enclosing every instance in this chunk.
                        glm::vec3 center(0.0f);
                        for (const auto& tr : cellTransforms) {
                            center += tr.position + glm::vec3(0.0f, heightNorm * 0.45f * tr.scale.y, 0.0f);
                        }
                        center /= static_cast<float>(cellTransforms.size());

                        float radius = 0.5f;
                        for (const auto& tr : cellTransforms) {
                            const float maxScale = std::max({std::abs(tr.scale.x), std::abs(tr.scale.y), std::abs(tr.scale.z)});
                            const glm::vec3 instCenter = tr.position + glm::vec3(0.0f, heightNorm * 0.45f * tr.scale.y, 0.0f);
                            const float instRadius = heightNorm * 0.55f * maxScale;
                            radius = std::max(radius, glm::length(instCenter - center) + instRadius);
                        }
                        const glm::vec4 cullSphere(center, radius);

                        const std::string chunkName = "BiomeBatch_" + name + "_" + std::to_string(chunkIdx++);
                        const auto root = world.entity(chunkName.c_str())
                            .set(Lu::Component::Transform{glm::vec3(0.0f), glm::vec3(0.0f), glm::vec3(1.0f)})
                            .add<Lu::Component::TransformGpu>();

                        if (reg.woodMesh.is_valid()) {
                            std::vector<Lu::Component::MultiMeshInstance> wInsts;
                            wInsts.reserve(cellTransforms.size());
                            for (const auto& tr : cellTransforms) wInsts.push_back({tr, woodMat});
                            world.entity((chunkName + "::W").c_str()).child_of(root)
                                .set(Lu::Component::MultiMesh{reg.woodMesh, flecs::entity::null(), windWoodPipe, wInsts, cullSphere})
                                .set(Lu::Component::MultiMeshParams{})
                                .set(Lu::Component::WindMultiMeshTag{branchAmp, 0.0f, heightNorm, trampleStr, 1.0f});
                        }
                        if (reg.foliageMesh.is_valid()) {
                            std::vector<Lu::Component::MultiMeshInstance> fInsts;
                            fInsts.reserve(cellTransforms.size());
                            for (const auto& tr : cellTransforms) fInsts.push_back({tr, leafMat});
                            world.entity((chunkName + "::F").c_str()).child_of(root)
                                .set(Lu::Component::MultiMesh{reg.foliageMesh, flecs::entity::null(), windFoliagePipe, fInsts, cullSphere})
                                .set(Lu::Component::MultiMeshParams{})
                                .set(Lu::Component::WindMultiMeshTag{branchAmp, flutterAmp, heightNorm, trampleStr, 1.0f});
                        }
                    }
                };

                using K = Lu::Flora::BiomeAssetKind;
                // Trees use per-instance chunks (cellSize = 0) for accurate per-tree LOD & frustum culling
                spawnWindFloraBatch("AlpineSpruce", K::AlpineSpruce, cat.alpineSpruce, cat.matPineBark,  cat.matPineLeaf, 10.5f, 0.09f, 0.045f, 0.0f, 0.0f);
                spawnWindFloraBatch("CoastalPine",  K::CoastalPine,  cat.coastalPine,  cat.matPineBark,  cat.matPineLeaf,  8.0f, 0.11f, 0.055f, 0.0f, 0.0f);
                spawnWindFloraBatch("Pine",         K::Pine,         cat.pine,         cat.matPineBark,  cat.matPineLeaf,  9.0f, 0.09f, 0.050f, 0.0f, 0.0f);
                spawnWindFloraBatch("Oak",          K::Oak,          cat.oak,          cat.matOakBark,   cat.matOakLeaf,   8.0f, 0.08f, 0.055f, 0.0f, 0.0f);
                spawnWindFloraBatch("Birch",        K::Birch,        cat.birch,        cat.matBirchBark, cat.matBirchLeaf, 8.5f, 0.12f, 0.065f, 0.0f, 0.0f);
                spawnWindFloraBatch("ElderWillow",  K::ElderWillow,  cat.willow,       cat.matOakBark,   cat.matBirchLeaf, 7.0f, 0.13f, 0.075f, 0.0f, 0.0f);
                spawnWindFloraBatch("AutumnMaple",  K::AutumnMaple,  cat.autumnMaple,  cat.matOakBark,   cat.matOakLeaf,   7.5f, 0.09f, 0.060f, 0.0f, 0.0f);
                spawnWindFloraBatch("DeadSnag",     K::DeadSnag,     cat.deadSnag,     cat.matOakBark,   cat.matOakLeaf,   6.5f, 0.03f, 0.000f, 0.0f, 0.0f);

                spawnWindFloraBatch("BerryBush",    K::BerryBush,    cat.berryBush,    cat.matOakBark,   cat.matBushLeaf,  1.4f, 0.06f, 0.045f, 1.1f);
                spawnWindFloraBatch("SwordFern",    K::SwordFern,    cat.swordFern,    cat.matBotanicalVertex, cat.matFernLeaf, 1.2f, 0.05f, 0.045f, 1.2f);
                spawnWindFloraBatch("Lupine",       K::Lupine,       cat.lupine,       cat.matBotanicalVertex, cat.matBotanicalVertex, 1.0f, 0.05f, 0.03f, 1.3f);
                spawnWindFloraBatch("Poppy",        K::Poppy,        cat.poppy,        cat.matBotanicalVertex, cat.matBotanicalVertex, 0.8f, 0.05f, 0.03f, 1.3f);
                spawnWindFloraBatch("Daisy",        K::Daisy,        cat.daisy,        cat.matBotanicalVertex, cat.matBotanicalVertex, 0.7f, 0.05f, 0.03f, 1.3f);
                spawnWindFloraBatch("Cattails",     K::Cattails,     cat.cattails,     cat.matBotanicalVertex, cat.matBotanicalVertex, 1.9f, 0.08f, 0.04f, 0.8f);
                spawnWindFloraBatch("Polypores",    K::ShelfPolypores,cat.polypores,   cat.matBotanicalVertex, cat.matBotanicalVertex, 1.0f, 0.00f, 0.00f, 0.0f);
                spawnWindFloraBatch("Toadstools",   K::Toadstools,   cat.toadstools,   cat.matBotanicalVertex, cat.matBotanicalVertex, 0.6f, 0.01f, 0.00f, 0.0f);
                spawnWindFloraBatch("MossCushion",  K::MossCushion,  cat.mossCushion,  cat.matBotanicalVertex, cat.matBotanicalVertex, 0.5f, 0.00f, 0.00f, 0.0f);

                // Static Boulders, Talus & Nurse Logs
                auto spawnStaticRockKind = [&](const std::string& name, K kind, flecs::entity mesh, const Lu::Component::Material& mat) {
                    const auto it = buckets.find(kind);
                    if (it == buckets.end() || it->second.empty() || !mesh.is_valid()) return;
                    for (size_t i = 0; i < it->second.size(); ++i) {
                        const auto e = world.entity(("BiomeRock_" + name + "_" + std::to_string(i)).c_str())
                            .add<Lu::Component::Static>().set(it->second[i]).add<Lu::Component::TransformGpu>();
                        world.entity(("BiomeRock_" + name + "_" + std::to_string(i) + "::M").c_str())
                            .child_of(e).add<Lu::Component::Static>()
                            .set(Lu::Component::Mesh{.mesh = mesh, .pipeline = opaqueAtmoPipe}).set(mat);
                    }
                };
                spawnStaticRockKind("Boulder",   K::GraniteBoulder, cat.graniteBoulder, cat.matBoulder);
                spawnStaticRockKind("Talus",     K::TalusScree,     cat.talusScree,     cat.matBoulder);
                spawnStaticRockKind("FallenLog", K::FallenLog,      cat.fallenLog,      cat.matOakBark);
            }

            // ---- 6. Skeletal Hero Ancient Oak in the Sunlit Clearing ----
            {
                const auto oakBuild = Lu::Flora::Species::buildOakTree(2099u, Lu::Flora::LodLevel::LOD0);
                const auto oakSkel  = Lu::Flora::SkeletonBuilder::buildFloraSkeleton("Sec5HeroOak", oakBuild, 4, 48);
                const flecs::entity oakPrefab = Lu::Flora::SkeletonBuilder::registerProceduralFloraSkeleton(
                    world, oakSkel, cat.matOakBark, cat.matOakLeaf, skelWoodPipe, skelFoliagePipe, "Sec5HeroOakGraph");

                const auto& lib = Lu::Core::GetAnimationLibrary(world);
                const auto graphId = lib.findGraph("Sec5HeroOakGraph");
                const auto& graph = lib.graph(graphId);
                Lu::Component::AnimationStateMachine asmComp{};
                asmComp.graph = graphId;
                world.entity("Sec5_HeroSkeletalOak")
                    .is_a(oakPrefab)
                    .set(Lu::Component::Transform{{2.5f, sampleBiomeHeight(2.5f, 1.5f), 1.5f}, glm::vec3(0.0f), glm::vec3(1.08f)})
                    .set(asmComp)
                    .set(Lu::Component::WindSkeletonTreeTag{
                        .windIntensityParam = graph.findParam("windIntensity"),
                        .brushImpactState = graph.findState("BrushImpact"),
                        .brushRadius = 2.4f
                    });
            }

            // ---- 7. Multi-Species Alpine-to-Valley GrassField ----
            {
                Lu::Component::GrassField field{};
                field.size = {64.0f, 58.0f};
                field.chunkSize = 8.0f;
                field.bladesPerChunk = 1200;
                field.thinStartDist = 18.0f;
                field.maxDrawDist = 76.0f;
                field.windStrength = 0.52f;
                field.windSpeed = 1.55f;
                field.dewWetness = 0.24f;
                field.sssStrength = 0.72f;
                field.heightSampler = [](float x, float z) { return sampleBiomeHeight(x, z); };
                field.exclusionMask = [](float x, float z) {
                    if (pondDepth(x, z) > 0.30f) return true;
                    if (z < -23.5f && std::abs(x) < 13.0f) return true; // Cliff base
                    return false;
                };

                Lu::Component::GrassSpeciesLayer fescue{};
                fescue.meshName = "Sec5Cat::Grass::MeadowFescue";
                fescue.weight = 0.45f; fescue.heightMin = 0.44f; fescue.heightMax = 0.84f;
                fescue.spatialMask = [](float x, float z) { return 1.0f - Lu::Flora::Math::smoothstep(3.5f, 5.5f, sampleBiomeHeight(x, z)); };

                Lu::Component::GrassSpeciesLayer wheat{};
                wheat.meshName = "Sec5Cat::Grass::WildWheatgrass";
                wheat.weight = 0.26f; wheat.heightMin = 0.76f; wheat.heightMax = 1.28f;
                wheat.lushColor = {0.96f, 0.94f, 0.72f}; wheat.dryColor = {1.02f, 0.90f, 0.60f};
                wheat.spatialMask = [](float x, float z) { return 1.0f - Lu::Flora::Math::smoothstep(2.5f, 4.5f, sampleBiomeHeight(x, z)); };

                Lu::Component::GrassSpeciesLayer clover{};
                clover.meshName = "Sec5Cat::Grass::Clover";
                clover.weight = 0.16f; clover.heightMin = 0.32f; clover.heightMax = 0.54f;

                Lu::Component::GrassSpeciesLayer reeds{};
                reeds.meshName = "Sec5Cat::Grass::MarshReeds";
                reeds.weight = 0.70f; reeds.heightMin = 1.05f; reeds.heightMax = 1.60f; reeds.windStiffness = 1.55f;
                reeds.spatialMask = [](float x, float z) {
                    const float pd = pondDepth(x, z);
                    return (pd > 0.02f && pd < 0.34f) ? 1.0f : 0.0f;
                };

                Lu::Component::GrassSpeciesLayer alpine{};
                alpine.meshName = "Sec5Cat::Grass::AlpineTussock";
                alpine.weight = 0.75f; alpine.heightMin = 0.36f; alpine.heightMax = 0.62f;
                alpine.spatialMask = [](float x, float z) { return Lu::Flora::Math::smoothstep(3.2f, 5.5f, sampleBiomeHeight(x, z)); };

                field.speciesLayers = {fescue, wheat, clover, reeds, alpine};

                world.entity("Sec5_LivingBiomeGrass")
                    .set(Lu::Component::Transform{glm::vec3(0.0f), glm::vec3(0.0f), glm::vec3(1.0f)})
                    .add<Lu::Component::TransformGpu>()
                    .set(field);
            }

            // ---- 8. Sun, Camera, Living Wind & Hotkeys ----
            auto& atmo = world.get_mut<Lu::Component::AtmosphereState>();
            atmo.timeOfDayHours = 15.8f;
            atmo.autoCycle = false;

            const flecs::entity camEnt = world.entity("Sec5Camera")
                .set(Lu::Component::FlyingCamera{
                    .position = glm::vec3(-4.0f, 11.5f, 30.0f),
                    .angle = Lu::Component::FlyingCamera::lookAt(
                        glm::vec3(-4.0f, 11.5f, 30.0f),
                        glm::vec3(0.0f, 3.0f, -8.0f)),
                    .speed = 15.0f,
                    .rotationSpeed = 0.004f,
                    .fov = glm::radians(58.0f),
                    .nearClip = 0.1f,
                    .farClip = 600.0f
                })
                .add<Lu::Component::Transform>()
                .set(Lu::Component::GrassTrampler{.radius = 1.75f, .strength = 1.35f});

            world.system<Lu::Component::Transform>("Sec5SkyFollowCam")
                .with<Lu::Component::AtmosphereSkyDomeTag>()
                .kind(flecs::OnUpdate)
                .each([camEnt](flecs::iter& it, size_t i, Lu::Component::Transform& skyT) {
                    if (camEnt.is_alive()) {
                        skyT.position = camEnt.get<Lu::Component::Transform>().position;
                        it.entity(i).modified<Lu::Component::Transform>();
                    }
                });

            world.system("Sec5BiomeSimUpdate")
                .kind(flecs::PreUpdate)
                .run([camEnt](flecs::iter& it) {
                    auto w = it.world();
                    const float dt = it.delta_time();
                    auto& sim = w.get_mut<BiomeSimState>();
                    auto& ws  = w.get_mut<Lu::Component::WindState>();

                    sim.wind.update(dt);
                    ws.direction     = sim.wind.direction;
                    ws.strength      = sim.wind.strength;
                    ws.speed         = sim.wind.speed;
                    ws.rainIntensity = sim.wind.rainIntensity;

                    if (camEnt.is_alive()) {
                        const glm::vec3 cp = camEnt.get<Lu::Component::Transform>().position;
                        sim.bendMap.recenter({cp.x, cp.z});
                        sim.bendMap.stampInteractor({cp.x, cp.z}, 1.75f, 1.0f);
                    }
                    sim.bendMap.stepViscoelasticRecovery(dt);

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

            world.system<const Lu::Component::InputState>("Sec5Hotkeys")
                .kind(flecs::OnUpdate)
                .each([camEnt](flecs::iter& it, size_t, const Lu::Component::InputState& input) {
                    using Lu::KeyCode;
                    auto w = it.world();
                    auto& atmo = w.get_mut<Lu::Component::AtmosphereState>();
                    auto& sim  = w.get_mut<BiomeSimState>();
                    const float dt = it.delta_time();

                    if (input.isKeyDown(KeyCode::keyT))
                        atmo.timeOfDayHours = std::fmod(atmo.timeOfDayHours - 3.5f * dt + 24.0f, 24.0f);
                    if (input.isKeyDown(KeyCode::keyY))
                        atmo.timeOfDayHours = std::fmod(atmo.timeOfDayHours + 3.5f * dt, 24.0f);
                    if (input.wasKeyPressedThisFrame(KeyCode::keyC))
                        atmo.autoCycle = !atmo.autoCycle;
                    if (input.wasKeyPressedThisFrame(KeyCode::keyG)) {
                        sim.wind.cyclePreset(false);
                        printf("[Wind] Weather -> %s\n", sim.wind.presetName());
                    }
                    if (input.wasKeyPressedThisFrame(KeyCode::keyL)) {
                        sim.lodConfig.debugColorizeLods = !sim.lodConfig.debugColorizeLods;
                        Lu::Assets::updateLodConfig(w, sim.lodConfig);
                        printf("[LOD Debug] %s (Green=LOD0, Yellow=LOD1, Orange=LOD2, Red=LOD3)\n",
                               sim.lodConfig.debugColorizeLods ? "ON" : "OFF");
                    }
                    if (input.wasKeyPressedThisFrame(KeyCode::keySpace)) {
                        const glm::vec3 org = camEnt.is_alive()
                            ? glm::vec3(camEnt.get<Lu::Component::Transform>().position.x, 0.5f,
                                        camEnt.get<Lu::Component::Transform>().position.z - 5.0f)
                            : glm::vec3(0.0f, 0.5f, 0.0f);
                        sim.shockwave.trigger(org, 32.0f, 1.55f, 17.0f);
                        printf("[Impulse] Biome Radial Shockwave triggered!\n");
                    }

                    auto setCam = [&](const glm::vec3& pos, const glm::vec3& target, const char* label) {
                        if (!camEnt.is_alive()) return;
                        auto& cam = camEnt.get_mut<Lu::Component::FlyingCamera>();
                        cam.position = pos;
                        cam.angle = Lu::Component::FlyingCamera::lookAt(pos, target);
                        printf("[Camera] Preset: %s\n", label);
                    };

                    if (input.wasKeyPressedThisFrame(KeyCode::key1))
                        setCam({-4.0f, 11.5f, 30.0f}, {0.0f, 3.0f, -8.0f}, "1 - Alpine-to-Valley Biome Panorama");
                    if (input.wasKeyPressedThisFrame(KeyCode::key2))
                        setCam({-3.5f, 2.6f, 11.5f}, {2.5f, 2.2f, 1.5f}, "2 - Sunlit Wildflower Meadow & Hero Oak");
                    if (input.wasKeyPressedThisFrame(KeyCode::key3))
                        setCam({6.0f, 8.5f, -4.0f}, {0.0f, 6.5f, -26.0f}, "3 - Cliff Escarpment, Climbing Ivy & Rock Arch");
                    if (input.wasKeyPressedThisFrame(KeyCode::key4))
                        setCam({-8.5f, 3.2f, 14.5f}, {-18.0f, 0.2f, 6.0f}, "4 - Riparian Pond, Willows & Water Lilies");
                    if (input.wasKeyPressedThisFrame(KeyCode::key5))
                        setCam({-14.0f, 9.5f, -12.0f}, {4.0f, 4.5f, -20.0f}, "5 - Highland Alpine Ridge & Guilds");
                });
        }
    };

    int runHeadlessSanity() {
        std::cout << "=== FloraStrategy Section V Visual Showcase Headless QA ===\n";
        Lu::Flora::BiomeDesc bd{};
        bd.minXZ = {-38.0f, -34.0f};
        bd.maxXZ = { 38.0f,  34.0f};
        bd.waterLevelY = -0.25f;
        bd.alpineAltitudeY = 3.8f;
        bd.cliffFootprints = { {{0.0f, -28.0f}, 12.5f}, {{24.0f, -12.0f}, 7.5f} };
        bd.heightSampler   = [](float x, float z) { return sampleBiomeHeight(x, z); };
        bd.moistureSampler = [](float x, float z) { return sampleBiomeMoisture(x, z); };

        const auto runA = Lu::Flora::Biome::composeBiome(bd, 9001u);
        const auto runB = Lu::Flora::Biome::composeBiome(bd, 9001u);
        if (runA.placements.empty() || runA.illegalOverlapCount != 0u || runA.placements.size() != runB.placements.size()) {
            std::cerr << "[FAIL] Biome composition overlap or determinism failure\n";
            return 1;
        }
        for (size_t i = 0; i < runA.placements.size(); ++i) {
            if (runA.placements[i].position != runB.placements[i].position ||
                runA.placements[i].kind != runB.placements[i].kind) {
                std::cerr << "[FAIL] Biome composition not deterministic at index " << i << "\n";
                return 1;
            }
        }
        std::cout << "  [Biome] placements=" << runA.placements.size()
                  << " canopies=" << runA.canopyCenters.size()
                  << " illegalOverlaps=" << runA.illegalOverlapCount
                  << " (100% deterministic)\n";

        auto reportLod = [](const char* label, const Lu::Flora::MeshData& m, float errorScale = 1.0f) {
            if (m.empty()) return;
            Lu::Core::LodBuildOptions opts{};
            opts.errorScale = errorScale;
            const auto chain = Lu::Core::LodBuilder::buildMeshLods(m.vertices, m.indices, opts);
            std::cout << "  [LOD] " << label << ": lod0Tris=" << (m.indices.size() / 3)
                      << " verts=" << m.vertices.size()
                      << " lodCount=" << chain.slices.size() << " |";
            for (size_t i = 0; i < chain.slices.size(); ++i) {
                std::cout << " L" << i << "=" << (chain.slices[i].indexCount / 3)
                          << "(err=" << chain.slices[i].error << ")";
            }
            std::cout << "\n";
        };

        auto reportFlora = [&](const char* name, const Lu::Flora::FloraBuildResult& b) {
            reportLod((std::string(name) + "::Wood").c_str(), b.woodMesh, 1.0f);
            reportLod((std::string(name) + "::Foliage").c_str(), b.foliageMesh, 0.20f);
        };
        reportFlora("Pine",         Lu::Flora::Species::buildPineTree(1001u));
        reportFlora("Oak",          Lu::Flora::Species::buildOakTree(2003u));
        reportFlora("Birch",        Lu::Flora::Species::buildBirchTree(3007u));
        reportFlora("Willow",       Lu::Flora::Species::buildElderWillow(4009u));
        reportFlora("AlpineSpruce", Lu::Flora::Species::buildAlpineSpruce(1101u));
        reportFlora("CoastalPine",  Lu::Flora::Species::buildCoastalPine(1201u));
        reportFlora("AutumnMaple",  Lu::Flora::Species::buildAutumnMaple(1501u));
        reportFlora("BerryBush",    Lu::Flora::Plants::buildShrub(Lu::Flora::PlantPresets::woodyBerryBush(), 4001u));
        reportLod("Grass::MeadowFescue",   Lu::Flora::Grass::buildSpeciesClump(Lu::Flora::GrassSpeciesType::MeadowFescue, 501u));
        reportLod("Grass::WildWheatgrass", Lu::Flora::Grass::buildSpeciesClump(Lu::Flora::GrassSpeciesType::WildWheatgrass, 502u));
        reportLod("Grass::Clover",         Lu::Flora::Grass::buildSpeciesClump(Lu::Flora::GrassSpeciesType::CloverGroundcover, 503u));
        reportLod("Grass::MarshReeds",     Lu::Flora::Grass::buildSpeciesClump(Lu::Flora::GrassSpeciesType::MarshReeds, 504u));
        reportLod("Grass::AlpineTussock",  Lu::Flora::Grass::buildSpeciesClump(Lu::Flora::GrassSpeciesType::AlpineTussock, 505u));

        std::cout << "[PASS] Section V Visual Showcase headless QA succeeded!\n";
        return 0;
    }

} // namespace Section5Showcase

int main(int argc, char** argv) {
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--headless") == 0) {
            return Section5Showcase::runHeadlessSanity();
        }
        if (std::strcmp(argv[i], "--hd") == 0) {
            Section5Showcase::gTextureSize = 1024u;
        }
        if (std::strcmp(argv[i], "--lod-debug") == 0) {
            Section5Showcase::gStartLodDebug = true;
        }
    }

    Lu::App("LuEngine FloraStrategy — Section V Showcase (Alpine-to-Valley Living Biome)",
            false, 1600, 1000)
        .threads(4)
        .importModule<Section5Showcase::Section5BiomeModule>()
        .run();

    return 0;
}
