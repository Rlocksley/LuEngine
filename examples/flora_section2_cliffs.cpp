// =============================================================================
// LuEngine FloraStrategy.md — Section II Visual Showcase (Phase 3)
//   "Multi-Geology Stone Library (8 Types) & Whole Procedural Cliffs
//    (3D SDF + Dual Contouring Overhangs, Arches, Sea-Stacks, Mesas & Triplanar PBR)"
//
// Exhibits:
//   * Back Escarpment : 34m Stratified Sandstone Cliff Wall with true 3D overhangs,
//                       tilted bedding strata, vertical fissures, basalt column toe
//                       stacks, talus scree skirts & rim-top Coastal Pine.
//   * Center-Left     : Natural Carved Limestone Rock Arch (fly right through it!)
//   * Center-Right    : Wave-Undercut Coastal Basalt Sea-Stack
//   * Far-Right       : Flat-Topped Highland Mesa Butte
//   * Front Gallery   : All 8 Geological Stone Families (Granite, Basalt Columns,
//                       Sedimentary Slab, Alpine Slate, River Cobble, Talus Scree,
//                       Amethyst Crystal Outcrop, Mossy Dolmen Ruin)
//
// Controls:
//   WASD + Mouse : Fly Camera
//   1            : Preset — Geological Park Overview
//   2            : Preset — Cliff Overhang, Strata & Basalt Toe Close-Up
//   3            : Preset — Natural Rock Arch View
//   4            : Preset — Sea-Stack & Highland Mesa Vista
//   5            : Preset — 8-Type Stone Specimen Gallery
//   T / Y / C    : Scrub Time-of-Day / Toggle Automatic Day-Night Cycle
//
// Usage:
//   lu_flora_section2_cliffs.exe            -> Interactive Vulkan 3D Showcase
//   lu_flora_section2_cliffs.exe --hd       -> 1024x1024 ProcTex materials
//   lu_flora_section2_cliffs.exe --headless -> Automated headless sanity check
// =============================================================================

#include "App.hpp"
#include "ProcTex.hpp"
#include "Flora.hpp"
#include "AtmosphereModule.hpp"
#include "FlyingCamera.hpp"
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

namespace Section2Showcase {

    static uint32_t gTextureSize = 512u;

    inline float sampleTerrainHeight(float x, float z) {
        const float r = std::sqrt(x * x + z * z);
        const float edgeRise = Lu::Flora::Math::smoothstep(34.0f, 62.0f, r) * 2.5f;
        const float gentle = std::sin(x * 0.06f) * std::cos(z * 0.06f) * 0.25f;
        return gentle + edgeRise;
    }

    inline glm::vec3 sampleTerrainNormal(float x, float z) {
        constexpr float e = 0.25f;
        const float hx = sampleTerrainHeight(x + e, z) - sampleTerrainHeight(x - e, z);
        const float hz = sampleTerrainHeight(x, z + e) - sampleTerrainHeight(x, z - e);
        return glm::normalize(glm::vec3(-hx, 2.0f * e, -hz));
    }

    inline Lu::Flora::MeshData buildParkTerrain(float halfExtent = 68.0f, int gridN = 96) {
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
                glm::vec3 col = glm::mix(glm::vec3(0.74f, 0.84f, 0.64f), glm::vec3(0.68f, 0.64f, 0.56f),
                                         Lu::Flora::Math::smoothstep(-6.0f, -24.0f, wz));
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

    struct Section2CliffsModule {
        explicit Section2CliffsModule(flecs::world& world) {
            Lu::Assets::ScopedRootScope rootScope(world);
            world.import<Lu::Module::FlyingCamera>();
            world.import<Lu::Module::Atmosphere>();

            printf("\n=== LuEngine FloraStrategy Section II Visual Showcase (Phase 3: Stones & Whole Cliffs) ===\n");
            printf("  Exhibits: 34m Cliff Wall (Overhangs+Strata), Rock Arch, Sea-Stack, Mesa + 8 Stone Families\n");
            printf("  WASD + Mouse : Fly Camera\n");
            printf("  1            : Preset — Geological Park Overview\n");
            printf("  2            : Preset — Cliff Overhang & Basalt Toe Close-Up\n");
            printf("  3            : Preset — Natural Carved Rock Arch View\n");
            printf("  4            : Preset — Sea-Stack & Highland Mesa Vista\n");
            printf("  5            : Preset — 8-Family Stone Specimen Gallery\n");
            printf("  T / Y / C    : Scrub Time-of-Day / Toggle Auto Day-Night Cycle\n\n");

            // ---- 1. Pipelines (Standard PBR + New World-Space Triplanar Cliff PBR + Foliage) ----
            const flecs::entity opaqueAtmoPipe = Lu::Assets::registerMeshPipe(world, Lu::GraphicsPipelineConfig{
                .name = "MeshPipe::Sec2OpaqueAtmo",
                .capacity = 2048,
                .vertexShader = "shader/mesh_basic.vert.spv",
                .fragmentShader = "shader/mesh_pbr_atmo.frag.spv"
            });

            const flecs::entity cliffTriplanarPipe = Lu::Assets::registerMeshPipe(world, Lu::GraphicsPipelineConfig{
                .name = "MeshPipe::Sec2CliffTriplanar",
                .capacity = 1024,
                .vertexShader = "shader/mesh_basic.vert.spv",
                .fragmentShader = "shader/mesh_cliff_triplanar.frag.spv"
            });

            const flecs::entity foliageAtmoPipe = Lu::Assets::registerMeshPipe(world, Lu::GraphicsPipelineConfig{
                .name = "MeshPipe::Sec2FoliageAtmo",
                .capacity = 1024,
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
                PresetId::GraniteBoulderMossy,
                PresetId::WeatheredRuneMonolith,
                PresetId::PineBarkPlated,
                PresetId::PineNeedleSpray
            };
            Lu::ProcTex::bakePresetsToDisk(neededPresets, Lu::ProcTex::kDefaultCacheDir, gTextureSize);

            auto regMat = [&](PresetId id, const std::string& tag, const glm::vec4& tint = glm::vec4(1.0f), float rough = 0.86f) {
                const auto set = Lu::ProcTex::loadOrSynthesizePreset(world, "Tex::Sec2::" + tag, id, Lu::ProcTex::kDefaultCacheDir, gTextureSize);
                return Lu::ProcTex::makeMaterial(set, tint, glm::vec4(0.18f, 0.20f, 0.22f, 1.0f), rough, 0.0f);
            };

            const auto matTerrain   = regMat(PresetId::MeadowTurf,            "MeadowTurf", {1.0f, 1.0f, 1.0f, 1.0f}, 0.88f);
            const auto matCliffRock = regMat(PresetId::HighlandCliffRock,     "CliffRock",  {1.0f, 1.0f, 1.0f, 1.0f}, 0.88f);
            const auto matBoulder   = regMat(PresetId::GraniteBoulderMossy,   "Boulder",    {1.0f, 1.0f, 1.0f, 1.0f}, 0.84f);
            const auto matRune      = regMat(PresetId::WeatheredRuneMonolith, "RuneStone",  {1.0f, 1.0f, 1.0f, 1.0f}, 0.80f);
            const auto matPineBark  = regMat(PresetId::PineBarkPlated,        "PineBark",   {1.0f, 1.0f, 1.0f, 1.0f}, 0.90f);
            const auto matPineLeaf  = regMat(PresetId::PineNeedleSpray,       "PineNeedle", {1.0f, 1.0f, 1.0f, 1.0f}, 0.70f);
            const Lu::Component::Material matCrystal{
                .albedo = {1.0f, 1.0f, 1.0f, 1.0f},
                .ambient = {0.22f, 0.18f, 0.30f, 1.0f},
                .emission = {0.06f, 0.03f, 0.12f, 1.0f},
                .roughness = 0.22f,
                .metallic = 0.12f
            };

            // ---- 3. Park Terrain ----
            {
                const auto terrainData = buildParkTerrain(68.0f, 96);
                const flecs::entity terrainMesh = Lu::Assets::registerMeshGeometry(
                    world, "Mesh::Sec2Terrain", terrainData.vertices, terrainData.indices);
                const auto tEnt = world.entity("Sec2Terrain")
                    .add<Lu::Component::Static>()
                    .set(Lu::Component::Transform{glm::vec3(0.0f), glm::vec3(0.0f), glm::vec3(1.0f)})
                    .add<Lu::Component::TransformGpu>();
                world.entity("Sec2Terrain_Mesh")
                    .child_of(tEnt)
                    .set(Lu::Component::Mesh{.mesh = terrainMesh, .pipeline = opaqueAtmoPipe})
                    .set(matTerrain);
            }

            auto placeStaticMesh = [&](const std::string& name, const Lu::Flora::MeshData& mesh,
                                       flecs::entity pipe, const Lu::Component::Material& mat,
                                       const glm::vec3& pos, float yaw = 0.0f, float scale = 1.0f) {
                const flecs::entity geo = Lu::Flora::registerRockMesh(world, "Sec2::" + name, mesh);
                Lu::Component::Transform t{};
                t.position = pos;
                t.rotation = glm::angleAxis(yaw, glm::vec3(0.0f, 1.0f, 0.0f));
                t.scale    = glm::vec3(scale);
                const auto ent = world.entity(name.c_str())
                    .add<Lu::Component::Static>()
                    .set(t)
                    .add<Lu::Component::TransformGpu>();
                world.entity((name + "::Mesh").c_str())
                    .child_of(ent)
                    .add<Lu::Component::Static>()
                    .set(Lu::Component::Mesh{.mesh = geo, .pipeline = pipe})
                    .set(mat);
            };

            // ---- 4. Whole Procedural Cliff Escarpment (Back Center, z = -22) ----
            {
                Lu::Flora::CliffDesc cd{};
                cd.geology           = Lu::Flora::CliffGeology::StratifiedSandstone;
                cd.ridgeSpline       = { {-17.0f, 0.0f, -2.5f}, {-6.0f, 0.3f, 2.0f}, {6.0f, 0.2f, 1.5f}, {17.0f, 0.0f, -3.0f} };
                cd.wallHeight        = 13.5f;
                cd.wallThickness     = 7.0f;
                cd.overhangDepth     = 2.8f;
                cd.strataFrequency   = 1.15f;
                cd.strataDipAngleDeg = 7.5f;
                cd.fractureFissures  = 0.62f;
                cd.voxelResolution   = 0.65f;
                cd.bottomSkirtDepth  = 1.8f;
                const auto cliff = Lu::Flora::Cliffs::buildCliffWall(cd, 8001u, Lu::Flora::LodLevel::LOD0);
                const glm::vec3 cliffOrigin(0.0f, sampleTerrainHeight(0.0f, -22.0f), -22.0f);
                placeStaticMesh("Cliff_MainEscarpment", cliff.mesh, cliffTriplanarPipe, matCliffRock, cliffOrigin);

                // Scatter basalt column toe & talus scree at the cliff's auto-generated talusAnchorPoints!
                for (size_t i = 0; i < cliff.talusAnchorPoints.size(); i += 3) {
                    const glm::vec3 wp = cliffOrigin + cliff.talusAnchorPoints[i];
                    const float gy = sampleTerrainHeight(wp.x, wp.z);
                    if (i == 3) {
                        Lu::Flora::BasaltClusterDesc bd{};
                        bd.columnCount = 14;
                        bd.maxHeight = 4.6f;
                        placeStaticMesh("Cliff_BasaltToe", Lu::Flora::Rocks::buildBasaltColumnCluster(bd, 8010u),
                                        cliffTriplanarPipe, matCliffRock, {wp.x, gy, wp.z + 1.0f});
                    } else {
                        placeStaticMesh("Cliff_Talus_" + std::to_string(i),
                                        Lu::Flora::Rocks::buildTalusScree(3.2f, 16, Lu::Flora::RockType::SedimentarySlab, 8020u + static_cast<uint32_t>(i)),
                                        cliffTriplanarPipe, matCliffRock, {wp.x, gy, wp.z + 0.8f});
                    }
                }

                // Perched Wind-Swept Coastal Pine on top of the cliff rim!
                const auto rimPine = Lu::Flora::Species::buildCoastalPine(4201u, Lu::Flora::LodLevel::LOD0);
                const auto regPine = Lu::Flora::registerFloraBuild(world, "Sec2::RimPine", rimPine);
                const auto pineRoot = world.entity("Cliff_RimCoastalPine")
                    .add<Lu::Component::Static>()
                    .set(Lu::Component::Transform{{5.5f, cliffOrigin.y + cd.wallHeight - 0.3f, -21.0f}, glm::vec3(0.0f), glm::vec3(1.0f)})
                    .add<Lu::Component::TransformGpu>();
                world.entity("Cliff_RimCoastalPine::Wood").child_of(pineRoot).add<Lu::Component::Static>()
                    .set(Lu::Component::Mesh{.mesh = regPine.woodMesh, .pipeline = opaqueAtmoPipe}).set(matPineBark);
                world.entity("Cliff_RimCoastalPine::Foliage").child_of(pineRoot).add<Lu::Component::Static>()
                    .set(Lu::Component::Mesh{.mesh = regPine.foliageMesh, .pipeline = foliageAtmoPipe}).set(matPineLeaf);
            }

            // ---- 5. Natural Carved Limestone Rock Arch (Center-Left, x = -22, z = -4) ----
            {
                Lu::Flora::CliffDesc ad{};
                ad.geology           = Lu::Flora::CliffGeology::LimestoneKarst;
                ad.archSpan          = 10.0f;
                ad.archOpeningHeight = 6.2f;
                ad.wallThickness     = 5.2f;
                ad.wallHeight        = 11.0f;
                ad.voxelResolution   = 0.62f;
                const auto arch = Lu::Flora::Cliffs::buildRockArch(ad, 8201u, Lu::Flora::LodLevel::LOD0);
                placeStaticMesh("Cliff_NaturalRockArch", arch.mesh, cliffTriplanarPipe, matCliffRock,
                                {-21.0f, sampleTerrainHeight(-21.0f, -4.0f), -4.0f}, 0.32f);
            }

            // ---- 6. Coastal Basalt Sea-Stack (Center-Right, x = +20, z = -6) ----
            {
                Lu::Flora::CliffDesc sd{};
                sd.geology          = Lu::Flora::CliffGeology::CoastalBasalt;
                sd.radiusX          = 4.6f;
                sd.radiusZ          = 3.8f;
                sd.wallHeight       = 13.0f;
                sd.overhangDepth    = 2.0f;
                sd.fractureFissures = 0.72f;
                sd.voxelResolution  = 0.60f;
                const auto stack = Lu::Flora::Cliffs::buildSeaStack(sd, 8101u, Lu::Flora::LodLevel::LOD0);
                placeStaticMesh("Cliff_CoastalSeaStack", stack.mesh, cliffTriplanarPipe, matCliffRock,
                                {21.0f, sampleTerrainHeight(21.0f, -6.0f), -6.0f});
            }

            // ---- 7. Flat-Topped Highland Mesa Butte (Far Right, x = +34, z = -22) ----
            {
                Lu::Flora::CliffDesc md{};
                md.geology          = Lu::Flora::CliffGeology::StratifiedSandstone;
                md.radiusX          = 6.5f;
                md.radiusZ          = 5.4f;
                md.wallHeight       = 9.5f;
                md.strataFrequency  = 1.35f;
                md.voxelResolution  = 0.68f;
                const auto mesa = Lu::Flora::Cliffs::buildMesaButte(md, 8301u, Lu::Flora::LodLevel::LOD0);
                placeStaticMesh("Cliff_HighlandMesa", mesa.mesh, cliffTriplanarPipe, matCliffRock,
                                {34.0f, sampleTerrainHeight(34.0f, -22.0f), -22.0f});
            }

            // ---- 8. Front 8-Family Geological Stone Specimen Gallery (z = +8.0) ----
            auto galleryPos = [](int idx) -> glm::vec3 {
                const float x = -17.5f + static_cast<float>(idx) * 5.0f;
                const float z = 8.0f;
                return {x, sampleTerrainHeight(x, z), z};
            };

            {
                Lu::Flora::RockDesc d{};
                d.type = Lu::Flora::RockType::GraniteBoulder;
                d.scale = {1.5f, 1.15f, 1.35f};
                placeStaticMesh("Stone_01_GraniteBoulder", Lu::Flora::Rocks::buildGraniteBoulder(d, 6001u),
                                cliffTriplanarPipe, matBoulder, galleryPos(0));
            }
            {
                Lu::Flora::BasaltClusterDesc bd{};
                bd.columnCount = 12; bd.minHeight = 0.7f; bd.maxHeight = 2.6f; bd.hexRadius = 0.28f;
                placeStaticMesh("Stone_02_BasaltColumns", Lu::Flora::Rocks::buildBasaltColumnCluster(bd, 6401u),
                                cliffTriplanarPipe, matCliffRock, galleryPos(1));
            }
            {
                Lu::Flora::RockDesc d{};
                d.type = Lu::Flora::RockType::SedimentarySlab;
                d.scale = {1.85f, 1.25f, 1.45f};
                d.baseTint = {0.86f, 0.72f, 0.56f};
                placeStaticMesh("Stone_03_SedimentarySlab", Lu::Flora::Rocks::buildSedimentarySlab(d, 6501u),
                                cliffTriplanarPipe, matCliffRock, galleryPos(2));
            }
            {
                Lu::Flora::RockDesc d{};
                d.type = Lu::Flora::RockType::AlpineSlateShard;
                d.scale = {1.5f, 2.2f, 1.2f};
                d.dipAngleDeg = 28.0f;
                placeStaticMesh("Stone_04_AlpineSlate", Lu::Flora::Rocks::buildAlpineSlateShard(d, 6601u),
                                cliffTriplanarPipe, matCliffRock, galleryPos(3));
            }
            {
                Lu::Flora::RockDesc d{};
                d.type = Lu::Flora::RockType::RiverCobble;
                d.scale = {1.45f, 0.95f, 1.20f};
                d.wetnessLineY = 0.35f;
                placeStaticMesh("Stone_05_RiverCobble", Lu::Flora::Rocks::buildRiverCobble(d, 6701u),
                                opaqueAtmoPipe, matBoulder, galleryPos(4));
            }
            {
                placeStaticMesh("Stone_06_TalusScree",
                                Lu::Flora::Rocks::buildTalusScree(2.1f, 20, Lu::Flora::RockType::GraniteBoulder, 6801u),
                                cliffTriplanarPipe, matBoulder, galleryPos(5));
            }
            {
                Lu::Flora::RockDesc d{};
                d.type = Lu::Flora::RockType::CrystalOutcrop;
                d.scale = {1.35f, 1.65f, 1.35f};
                d.crystalTint = {0.66f, 0.42f, 0.98f};
                placeStaticMesh("Stone_07_CrystalOutcrop", Lu::Flora::Rocks::buildCrystalOutcrop(d, 6901u),
                                opaqueAtmoPipe, matCrystal, galleryPos(6));
            }
            {
                placeStaticMesh("Stone_08_DolmenRuin", Lu::Flora::Rocks::buildDolmenRuin(6391u, 2.4f, 2.8f),
                                opaqueAtmoPipe, matRune, galleryPos(7));
            }

            // ---- 9. Golden-Hour Sun & Flying Camera ----
            auto& atmo = world.get_mut<Lu::Component::AtmosphereState>();
            atmo.timeOfDayHours = 16.5f;
            atmo.autoCycle = false;

            const flecs::entity camEnt = world.entity("Sec2Camera")
                .set(Lu::Component::FlyingCamera{
                    .position = glm::vec3(0.0f, 8.5f, 28.0f),
                    .angle = Lu::Component::FlyingCamera::lookAt(
                        glm::vec3(0.0f, 8.5f, 28.0f),
                        glm::vec3(0.0f, 4.5f, -10.0f)),
                    .speed = 16.0f,
                    .rotationSpeed = 0.004f,
                    .fov = glm::radians(58.0f),
                    .nearClip = 0.1f,
                    .farClip = 550.0f
                })
                .add<Lu::Component::Transform>();

            world.system<Lu::Component::Transform>("Sec2SkyFollowCam")
                .with<Lu::Component::AtmosphereSkyDomeTag>()
                .kind(flecs::OnUpdate)
                .each([camEnt](flecs::iter& it, size_t i, Lu::Component::Transform& skyT) {
                    if (camEnt.is_alive()) {
                        skyT.position = camEnt.get<Lu::Component::Transform>().position;
                        it.entity(i).modified<Lu::Component::Transform>();
                    }
                });

            world.system<const Lu::Component::InputState>("Sec2Hotkeys")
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
                        setCam({0.0f, 8.5f, 28.0f}, {0.0f, 4.5f, -10.0f}, "1 - Geological Park Overview");
                    if (input.wasKeyPressedThisFrame(KeyCode::key2))
                        setCam({-8.5f, 5.2f, -4.5f}, {0.0f, 5.5f, -20.0f}, "2 - Cliff Overhang & Basalt Toe Close-Up");
                    if (input.wasKeyPressedThisFrame(KeyCode::key3))
                        setCam({-13.5f, 4.2f, 11.5f}, {-21.0f, 4.5f, -4.0f}, "3 - Natural Carved Rock Arch");
                    if (input.wasKeyPressedThisFrame(KeyCode::key4))
                        setCam({12.0f, 8.0f, 10.0f}, {26.0f, 6.5f, -14.0f}, "4 - Sea-Stack & Highland Mesa");
                    if (input.wasKeyPressedThisFrame(KeyCode::key5))
                        setCam({0.0f, 3.6f, 17.5f}, {0.0f, 1.4f, 8.0f}, "5 - 8-Family Stone Specimen Gallery");
                });
        }
    };

    int runHeadlessSanity() {
        std::cout << "=== FloraStrategy Section II Visual Showcase Headless Sanity ===\n";
        Lu::Flora::CliffDesc cd{};
        const auto wall  = Lu::Flora::Cliffs::buildCliffWall(cd, 8001u, Lu::Flora::LodLevel::LOD0);
        const auto stack = Lu::Flora::Cliffs::buildSeaStack(cd, 8101u, Lu::Flora::LodLevel::LOD0);
        const auto arch  = Lu::Flora::Cliffs::buildRockArch(cd, 8201u, Lu::Flora::LodLevel::LOD0);
        const auto mesa  = Lu::Flora::Cliffs::buildMesaButte(cd, 8301u, Lu::Flora::LodLevel::LOD0);
        const auto basalt = Lu::Flora::Rocks::buildBasaltColumnCluster({}, 6401u);
        if (wall.mesh.empty() || wall.colliderMesh.empty() || stack.mesh.empty() || arch.mesh.empty() || mesa.mesh.empty() || basalt.empty()) {
            std::cerr << "[FAIL] Section II cliff or rock generation failed\n";
            return 1;
        }
        std::cout << "  [CliffWall] tris=" << wall.mesh.triangleCount()
                  << " colliderTris=" << wall.colliderMesh.triangleCount()
                  << " talusAnchors=" << wall.talusAnchorPoints.size() << "\n"
                  << "  [SeaStack] tris=" << stack.mesh.triangleCount()
                  << "  [RockArch] tris=" << arch.mesh.triangleCount()
                  << "  [MesaButte] tris=" << mesa.mesh.triangleCount()
                  << "  [BasaltColumns] tris=" << basalt.triangleCount() << "\n";
        std::cout << "[PASS] Section II Visual Showcase headless sanity succeeded!\n";
        return 0;
    }

} // namespace Section2Showcase

int main(int argc, char** argv) {
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--headless") == 0) {
            return Section2Showcase::runHeadlessSanity();
        }
        if (std::strcmp(argv[i], "--hd") == 0) {
            Section2Showcase::gTextureSize = 1024u;
        }
    }

    Lu::App("LuEngine FloraStrategy — Section II Visual Showcase (8 Stone Types + Whole Procedural Cliffs)",
            false, 1600, 1000)
        .threads(4)
        .importModule<Section2Showcase::Section2CliffsModule>()
        .run();

    return 0;
}
