// =============================================================================
// LuEngine FloraStrategy.md — Section I Visual Showcase (Phases 1 & 2)
//   "Watertight Branch Collars, Slope-Conforming Roots, Pipe-Model Forking,
//    Hybrid Space Colonization & 10 AAA Procedural Tree Archetypes"
//
// Exhibits:
//   * Front Center-Left : Bare-Wood "Anatomy" Ancient Oak (emitFoliage=false)
//                         so you can inspect watertight branch collars, Y-forks,
//                         Da Vinci pipe-model taper, fBm gnarl, and knots clearly.
//   * Front Center-Right: Sloped-Hill Ancient Oak (terrainHeightSampler active)
//                         on a steep hillside to verify zero trunk-base holes
//                         and slope-conforming flute-aligned exposed roots.
//   * Arboretum Row 1   : Pine, Oak, Birch, Elder Willow (upgraded classics)
//   * Arboretum Row 2   : Alpine Spruce, Coastal Pine, Ancient Redwood,
//                         Multi-Stem Birch, Autumn Maple, Dead Snag
//
// Controls:
//   WASD + Mouse : Fly Camera
//   1            : Camera Preset — Arboretum Overview
//   2            : Camera Preset — Bare-Wood Collar & Fork Close-Up
//   3            : Camera Preset — Sloped-Hill Root Buttress Close-Up
//   4            : Camera Preset — Redwood & Coastal Pine Ridge
//   T / Y        : Scrub Time-of-Day (Dawn -> Golden Hour -> Noon -> Sunset)
//   C            : Toggle Automatic Day/Night Cycle
//
// Usage:
//   lu_flora_section1_trees.exe            -> Interactive Vulkan 3D Showcase
//   lu_flora_section1_trees.exe --hd       -> 1024x1024 ProcTex materials
//   lu_flora_section1_trees.exe --headless -> Automated headless sanity check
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

namespace Section1Showcase {

    static uint32_t gTextureSize = 512u;

    // Gentle arboretum lawn with a pronounced 25-deg inspection hill around (+7.5, +4.0)
    // so the Sloped-Hill Oak clearly demonstrates slope-conforming roots & zero ground holes.
    inline float sampleTerrainHeight(float x, float z) {
        const float dx = x - 7.5f;
        const float dz = z - 4.0f;
        const float hill = 2.6f * std::exp(-(dx * dx + dz * dz) / 34.0f);
        const float backRidge = Lu::Flora::Math::smoothstep(-16.0f, -38.0f, z) * 3.8f;
        const float ripple = std::sin(x * 0.08f) * std::cos(z * 0.07f) * 0.35f;
        return hill + backRidge + ripple;
    }

    inline glm::vec3 sampleTerrainNormal(float x, float z) {
        constexpr float e = 0.25f;
        const float hx = sampleTerrainHeight(x + e, z) - sampleTerrainHeight(x - e, z);
        const float hz = sampleTerrainHeight(x, z + e) - sampleTerrainHeight(x, z - e);
        return glm::normalize(glm::vec3(-hx, 2.0f * e, -hz));
    }

    inline Lu::Flora::MeshData buildArboretumTerrain(float halfExtent = 64.0f, int gridN = 96) {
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
                const float slope = 1.0f - n.y;
                glm::vec3 col = glm::mix(glm::vec3(0.76f, 0.88f, 0.68f), glm::vec3(0.62f, 0.58f, 0.52f),
                                         Lu::Flora::Math::smoothstep(0.10f, 0.30f, slope));
                out.vertices.push_back(Lu::Vertex::Mesh{
                    {wx, wy, wz}, n, glm::vec4(col, 1.0f), {wx * 0.20f, wz * 0.20f}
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

    struct Section1TreesModule {
        explicit Section1TreesModule(flecs::world& world) {
            Lu::Assets::ScopedRootScope rootScope(world);
            world.import<Lu::Module::FlyingCamera>();
            world.import<Lu::Module::Atmosphere>();

            printf("\n=== LuEngine FloraStrategy Section I Visual Showcase (Phases 1 & 2) ===\n");
            printf("  Exhibits: 10 AAA Tree Species + Bare-Wood Collar/Fork Anatomy Oak + Sloped-Hill Root Oak\n");
            printf("  WASD + Mouse : Fly Camera\n");
            printf("  1            : Preset — Arboretum Overview\n");
            printf("  2            : Preset — Bare-Wood Collar & Pipe-Model Fork Close-Up\n");
            printf("  3            : Preset — Sloped-Hill Root Buttress Close-Up\n");
            printf("  4            : Preset — Redwood & Coastal Pine Ridge\n");
            printf("  T / Y / C    : Scrub Time-of-Day / Toggle Auto Day-Night Cycle\n\n");

            // ---- 1. Pipelines (PBR + Rayleigh/Mie Atmosphere + VSM Soft Shadows) ----
            const flecs::entity opaqueAtmoPipe = Lu::Assets::registerMeshPipe(world, Lu::GraphicsPipelineConfig{
                .name = "MeshPipe::Sec1OpaqueAtmo",
                .capacity = 2048,
                .vertexShader = "shader/mesh_basic.vert.spv",
                .fragmentShader = "shader/mesh_pbr_atmo.frag.spv"
            });

            const flecs::entity foliageAtmoPipe = Lu::Assets::registerMeshPipe(world, Lu::GraphicsPipelineConfig{
                .name = "MeshPipe::Sec1FoliageAtmo",
                .capacity = 2048,
                .vertexShader = "shader/mesh_basic.vert.spv",
                .fragmentShader = "shader/mesh_pbr_atmo.frag.spv",
                .cullMode = VK_CULL_MODE_NONE,
                .vsmCullMode = VK_CULL_MODE_NONE
            });

            // ---- 2. Procedural PBR Materials via Lu::ProcTex ----
            using Lu::ProcTex::PresetId;
            const std::vector<PresetId> neededPresets = {
                PresetId::MeadowTurf,
                PresetId::PineBarkPlated,
                PresetId::OakBarkGnarled,
                PresetId::BirchBarkPapery,
                PresetId::OakLeafCluster,
                PresetId::BirchLeafCluster,
                PresetId::PineNeedleSpray
            };
            Lu::ProcTex::bakePresetsToDisk(neededPresets, Lu::ProcTex::kDefaultCacheDir, gTextureSize);

            auto regMat = [&](PresetId id, const std::string& tag, const glm::vec4& tint = glm::vec4(1.0f), float rough = 0.85f) {
                const auto set = Lu::ProcTex::loadOrSynthesizePreset(world, "Tex::Sec1::" + tag, id, Lu::ProcTex::kDefaultCacheDir, gTextureSize);
                return Lu::ProcTex::makeMaterial(set, tint, glm::vec4(0.18f, 0.20f, 0.22f, 1.0f), rough, 0.0f);
            };

            const auto matTerrain     = regMat(PresetId::MeadowTurf,       "MeadowTurf",  {1.0f, 1.0f, 1.0f, 1.0f}, 0.88f);
            const auto matPineBark    = regMat(PresetId::PineBarkPlated,   "PineBark",    {1.0f, 1.0f, 1.0f, 1.0f}, 0.90f);
            const auto matOakBark     = regMat(PresetId::OakBarkGnarled,   "OakBark",     {1.0f, 1.0f, 1.0f, 1.0f}, 0.90f);
            const auto matBirchBark   = regMat(PresetId::BirchBarkPapery,  "BirchBark",   {1.0f, 1.0f, 1.0f, 1.0f}, 0.76f);
            const auto matOakLeaf     = regMat(PresetId::OakLeafCluster,   "OakLeaf",     {1.0f, 1.0f, 1.0f, 1.0f}, 0.68f);
            const auto matMapleLeaf   = regMat(PresetId::OakLeafCluster,   "MapleLeaf",   {1.0f, 0.78f, 0.52f, 1.0f}, 0.66f);
            const auto matBirchLeaf   = regMat(PresetId::BirchLeafCluster, "BirchLeaf",   {1.0f, 1.0f, 1.0f, 1.0f}, 0.65f);
            const auto matPineLeaf    = regMat(PresetId::PineNeedleSpray,  "PineNeedle",  {1.0f, 1.0f, 1.0f, 1.0f}, 0.70f);
            const auto matSpruceLeaf  = regMat(PresetId::PineNeedleSpray,  "SpruceNeedle",{0.86f, 0.96f, 0.98f, 1.0f}, 0.68f);

            // ---- 3. Static Arboretum Terrain ----
            {
                const auto terrainData = buildArboretumTerrain(64.0f, 96);
                const flecs::entity terrainMesh = Lu::Assets::registerMeshGeometry(
                    world, "Mesh::Sec1Terrain", terrainData.vertices, terrainData.indices);
                const auto tEnt = world.entity("Sec1Terrain")
                    .add<Lu::Component::Static>()
                    .set(Lu::Component::Transform{glm::vec3(0.0f), glm::vec3(0.0f), glm::vec3(1.0f)})
                    .add<Lu::Component::TransformGpu>();
                world.entity("Sec1Terrain_Mesh")
                    .child_of(tEnt)
                    .set(Lu::Component::Mesh{.mesh = terrainMesh, .pipeline = opaqueAtmoPipe})
                    .set(matTerrain);
            }

            // Helper to register & place any Section I tree on the arboretum terrain
            auto placeTree = [&](const std::string& name,
                                 const Lu::Flora::FloraBuildResult& build,
                                 float x, float z, float yaw, float scale,
                                 const Lu::Component::Material& woodMat,
                                 const Lu::Component::Material& leafMat) {
                const auto reg = Lu::Flora::registerFloraBuild(world, "Sec1::" + name, build);
                const float y = sampleTerrainHeight(x, z);
                Lu::Component::Transform t{};
                t.position = {x, y, z};
                t.rotation = glm::angleAxis(yaw, glm::vec3(0.0f, 1.0f, 0.0f));
                t.scale    = glm::vec3(scale);

                const auto root = world.entity(name.c_str())
                    .add<Lu::Component::Static>()
                    .set(t)
                    .add<Lu::Component::TransformGpu>();

                if (reg.woodMesh.is_valid()) {
                    world.entity((name + "::Wood").c_str())
                        .child_of(root)
                        .add<Lu::Component::Static>()
                        .set(Lu::Component::Mesh{.mesh = reg.woodMesh, .pipeline = opaqueAtmoPipe})
                        .set(woodMat);
                }
                if (reg.foliageMesh.is_valid()) {
                    world.entity((name + "::Foliage").c_str())
                        .child_of(root)
                        .add<Lu::Component::Static>()
                        .set(Lu::Component::Mesh{.mesh = reg.foliageMesh, .pipeline = foliageAtmoPipe})
                        .set(leafMat);
                }
            };

            // ---- 4. Front Hero Inspection Exhibits (Phase 1 Collar & Root-Flare Proofs) ----
            // 4a. Bare-Wood "Anatomy" Oak (no leaves so collars, Y-forks, pipe taper & knots are 100% visible)
            {
                auto anatomyOakDesc = Lu::Flora::Species::oakTreeDesc();
                anatomyOakDesc.emitFoliage = false;
                const auto anatomyOak = Lu::Flora::TreeGrammar::buildTree(anatomyOakDesc, 2003u, Lu::Flora::LodLevel::LOD0);
                placeTree("Hero_AnatomyOak_BareWood", anatomyOak, -6.5f, 4.5f, 0.4f, 1.0f, matOakBark, matOakLeaf);
            }

            // 4b. Sloped-Hill Oak placed directly on the 25-deg hillside with terrainHeightSampler
            {
                constexpr float sx = 5.0f;
                constexpr float sz = 3.5f;
                const float baseY = sampleTerrainHeight(sx, sz);
                auto slopedOakDesc = Lu::Flora::Species::oakTreeDesc();
                slopedOakDesc.terrainHeightSampler = [sx, sz, baseY](float lx, float lz) {
                    return sampleTerrainHeight(sx + lx, sz + lz) - baseY;
                };
                const auto slopedOak = Lu::Flora::TreeGrammar::buildTree(slopedOakDesc, 2049u, Lu::Flora::LodLevel::LOD0);
                placeTree("Hero_SlopedHillOak", slopedOak, sx, sz, 0.0f, 1.0f, matOakBark, matOakLeaf);
            }

            // ---- 5. Arboretum Row 1: Upgraded Classic 4 Species ----
            placeTree("Tree_01_Pine",        Lu::Flora::Species::buildPineTree(1001u),    -18.0f, -8.0f,  0.2f, 1.0f, matPineBark,  matPineLeaf);
            placeTree("Tree_02_Oak",         Lu::Flora::Species::buildOakTree(2003u),      -6.0f, -8.0f,  0.9f, 1.0f, matOakBark,   matOakLeaf);
            placeTree("Tree_03_Birch",       Lu::Flora::Species::buildBirchTree(3007u),     6.0f, -8.0f,  1.4f, 1.0f, matBirchBark, matBirchLeaf);
            placeTree("Tree_04_ElderWillow", Lu::Flora::Species::buildElderWillow(4009u),  18.0f, -8.0f, -0.5f, 1.0f, matOakBark,   matBirchLeaf);

            // ---- 6. Arboretum Row 2: 6 New Phase 2.4 AAA Tree Archetypes ----
            placeTree("Tree_05_AlpineSpruce",   Lu::Flora::Species::buildAlpineSpruce(4101u),   -26.0f, -22.0f, 0.3f, 1.0f, matPineBark,  matSpruceLeaf);
            placeTree("Tree_06_CoastalPine",    Lu::Flora::Species::buildCoastalPine(4201u),    -15.0f, -22.0f, 0.0f, 1.0f, matPineBark,  matPineLeaf);
            placeTree("Tree_07_AncientRedwood", Lu::Flora::Species::buildAncientRedwood(4301u),  -2.0f, -24.0f, 0.5f, 1.0f, matPineBark,  matPineLeaf);
            placeTree("Tree_08_MultiStemBirch", Lu::Flora::Species::buildMultiStemBirch(4401u),  11.0f, -22.0f, 1.1f, 1.0f, matBirchBark, matBirchLeaf);
            placeTree("Tree_09_AutumnMaple",    Lu::Flora::Species::buildAutumnMaple(4501u),     22.0f, -22.0f, 0.7f, 1.0f, matOakBark,   matMapleLeaf);
            placeTree("Tree_10_DeadSnag",       Lu::Flora::Species::buildDeadSnag(4601u),        32.0f, -20.0f, 1.9f, 1.0f, matOakBark,   matOakLeaf);

            // ---- 7. Golden-Hour Sun & Atmosphere ----
            auto& atmo = world.get_mut<Lu::Component::AtmosphereState>();
            atmo.timeOfDayHours = 16.4f;
            atmo.autoCycle = false;

            // ---- 8. Flying Camera & Sky-Sphere Follow ----
            const flecs::entity camEnt = world.entity("Sec1Camera")
                .set(Lu::Component::FlyingCamera{
                    .position = glm::vec3(0.0f, 5.2f, 20.0f),
                    .angle = Lu::Component::FlyingCamera::lookAt(
                        glm::vec3(0.0f, 5.2f, 20.0f),
                        glm::vec3(0.0f, 3.2f, -6.0f)),
                    .speed = 14.0f,
                    .rotationSpeed = 0.004f,
                    .fov = glm::radians(58.0f),
                    .nearClip = 0.1f,
                    .farClip = 550.0f
                })
                .add<Lu::Component::Transform>();

            world.system<Lu::Component::Transform>("Sec1SkyFollowCam")
                .with<Lu::Component::AtmosphereSkyDomeTag>()
                .kind(flecs::OnUpdate)
                .each([camEnt](flecs::iter& it, size_t i, Lu::Component::Transform& skyT) {
                    if (camEnt.is_alive()) {
                        skyT.position = camEnt.get<Lu::Component::Transform>().position;
                        it.entity(i).modified<Lu::Component::Transform>();
                    }
                });

            // ---- 9. Interactive Inspection Hotkeys (1-4 Camera Presets + T/Y/C Time-of-Day) ----
            world.system<const Lu::Component::InputState>("Sec1Hotkeys")
                .kind(flecs::OnUpdate)
                .each([camEnt](flecs::iter& it, size_t, const Lu::Component::InputState& input) {
                    using Lu::KeyCode;
                    auto& atmo = it.world().get_mut<Lu::Component::AtmosphereState>();
                    const float dt = it.delta_time();

                    if (input.isKeyDown(KeyCode::keyT))
                        atmo.timeOfDayHours = std::fmod(atmo.timeOfDayHours - 3.5f * dt + 24.0f, 24.0f);
                    if (input.isKeyDown(KeyCode::keyY))
                        atmo.timeOfDayHours = std::fmod(atmo.timeOfDayHours + 3.5f * dt, 24.0f);
                    if (input.wasKeyPressedThisFrame(KeyCode::keyC)) {
                        atmo.autoCycle = !atmo.autoCycle;
                        printf("[Atmosphere] Auto Day/Night Cycle: %s\n", atmo.autoCycle ? "ON" : "OFF");
                    }

                    auto setCam = [&](const glm::vec3& pos, const glm::vec3& target, const char* label) {
                        if (!camEnt.is_alive()) return;
                        auto& cam = camEnt.get_mut<Lu::Component::FlyingCamera>();
                        cam.position = pos;
                        cam.angle = Lu::Component::FlyingCamera::lookAt(pos, target);
                        printf("[Camera] Preset: %s\n", label);
                    };

                    if (input.wasKeyPressedThisFrame(KeyCode::key1))
                        setCam({0.0f, 5.2f, 20.0f}, {0.0f, 3.2f, -6.0f}, "1 - Arboretum Overview");
                    if (input.wasKeyPressedThisFrame(KeyCode::key2))
                        setCam({-3.0f, 3.6f, 8.6f}, {-6.5f, 3.3f, 4.5f}, "2 - Bare-Wood Collar & Fork Close-Up");
                    if (input.wasKeyPressedThisFrame(KeyCode::key3))
                        setCam({2.2f, 2.6f, 7.6f}, {5.0f, 2.0f, 3.5f}, "3 - Sloped-Hill Root Buttress Close-Up");
                    if (input.wasKeyPressedThisFrame(KeyCode::key4))
                        setCam({-8.0f, 8.5f, -6.0f}, {-6.0f, 9.0f, -23.0f}, "4 - Ancient Redwood & Coastal Pine Ridge");
                });
        }
    };

    int runHeadlessSanity() {
        std::cout << "=== FloraStrategy Section I Visual Showcase Headless Sanity ===\n";
        const auto terrain = buildArboretumTerrain(64.0f, 48);
        if (terrain.empty()) {
            std::cerr << "[FAIL] Arboretum terrain empty\n";
            return 1;
        }
        auto anatomyDesc = Lu::Flora::Species::oakTreeDesc();
        anatomyDesc.emitFoliage = false;
        const auto anatomyOak = Lu::Flora::TreeGrammar::buildTree(anatomyDesc, 2003u, Lu::Flora::LodLevel::LOD0);
        const auto redwood    = Lu::Flora::Species::buildAncientRedwood(4301u, Lu::Flora::LodLevel::LOD0);
        const auto coastal    = Lu::Flora::Species::buildCoastalPine(4201u, Lu::Flora::LodLevel::LOD0);
        const auto maple      = Lu::Flora::Species::buildAutumnMaple(4501u, Lu::Flora::LodLevel::LOD0);
        if (anatomyOak.woodMesh.empty() || !anatomyOak.foliageMesh.empty() || redwood.woodMesh.empty() || coastal.woodMesh.empty() || maple.woodMesh.empty()) {
            std::cerr << "[FAIL] Section I exhibit tree generation failed\n";
            return 1;
        }
        std::cout << "  [Terrain] tris=" << terrain.triangleCount()
                  << "  [AnatomyOak] woodTris=" << anatomyOak.woodMesh.triangleCount()
                  << "  [Redwood] totalTris=" << redwood.totalTriangles()
                  << "  [CoastalPine] totalTris=" << coastal.totalTriangles()
                  << "  [AutumnMaple] totalTris=" << maple.totalTriangles() << "\n";
        std::cout << "[PASS] Section I Visual Showcase headless sanity succeeded!\n";
        return 0;
    }

} // namespace Section1Showcase

int main(int argc, char** argv) {
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--headless") == 0) {
            return Section1Showcase::runHeadlessSanity();
        }
        if (std::strcmp(argv[i], "--hd") == 0) {
            Section1Showcase::gTextureSize = 1024u;
        }
    }

    Lu::App("LuEngine FloraStrategy — Section I Visual Showcase (10 AAA Trees + Collars & Roots)",
            false, 1600, 1000)
        .threads(4)
        .importModule<Section1Showcase::Section1TreesModule>()
        .run();

    return 0;
}
