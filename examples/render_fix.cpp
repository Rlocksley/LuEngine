// =============================================================================
// LuEngine RenderScene Unified Route Verification Showcase (render_fix.cpp)
//
// Each level explicitly registers/unregisters pipelines so it executes a
// DIFFERENT command-buffer branch inside RenderScene::recordFullFrame:
//   [1] Opaque Only          : !hasVolumetric && !hasTransparent3D (+ FXAA + 2D UI)
//   [2] Opaque + Volumetric  :  hasVolumetric && !hasTransparent3D (+ FXAA + 2D UI)
//   [3] Opaque + WBOIT       : !hasVolumetric &&  hasTransparent3D (+ FXAA + 2D UI)
//   [4] Full Stack           :  hasVolumetric &&  hasTransparent3D (+ FXAA + 2D UI)
//   [5] Alpha-Cutout Test    :  enableDepthPrepass = false (NO_DEPTH_PREPASS_BIT)
//
// Every level switch transitions through LoadingScreenModule using
// Lu::RequestLevelTransition.
//
// Controls:
//   1 - 5       : Switch level (via Loading Screen)
//   Space       : Toggle Shadow Atlas PiP debug overlay
//   WASD + Mouse: Fly Camera
// =============================================================================

#include "App.hpp"
#include "LevelScope.hpp"
#include "LevelTransition.hpp"
#include "LoadingProgress.hpp"
#include "ResourceHelpers.hpp"
#include "ShadowPackage.hpp"
#include "Shape.hpp"
#include "Texture.hpp"
#include "FlyingCamera.hpp"
#include "FireVfxModule.hpp"
#include "UITheme.hpp"
#include "UIThemeModule.hpp"
#include "UIPanel.hpp"
#include "UILabel.hpp"
#include "UIGauge.hpp"
#include "component/InputState.hpp"
#include "component/Light.hpp"
#include "component/Material.hpp"
#include "component/Mesh.hpp"
#include "component/Static.hpp"
#include "component/Transform.hpp"
#include "component/Transform2D.hpp"
#include "component/Transform2DGpu.hpp"
#include "component/TransformGpu.hpp"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace RenderFixDemo {

    static std::string findFont() {
        for (const auto& path : {
                 "C:/Windows/Fonts/segoeui.ttf",
                 "C:/Windows/Fonts/arial.ttf",
                 "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
                 "/usr/share/fonts/TTF/DejaVuSans.ttf"}) {
            if (std::filesystem::exists(path)) return path;
        }
        return {};
    }

    static Lu::Component::Transform makeTransform(
        const glm::vec3& pos,
        const glm::vec3& scale = glm::vec3(1.f),
        const glm::quat& rot = glm::quat(1.f, 0.f, 0.f, 0.f)) {
        Lu::Component::Transform t{};
        t.position = pos;
        t.rotation = rot;
        t.scale = scale;
        return t;
    }

    // Builds an RGBA8 radial leaf/ring alpha-cutout texture (corners alpha = 0).
    static Lu::Core::TextureCpu makeAlphaCutoutTexture(uint32_t size = 128) {
        const size_t byteCount = static_cast<size_t>(size) * size * 4u;
        std::shared_ptr<uint8_t[]> pixels(new uint8_t[byteCount](), std::default_delete<uint8_t[]>());
        for (uint32_t y = 0; y < size; ++y) {
            for (uint32_t x = 0; x < size; ++x) {
                const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(size) * 2.0f - 1.0f;
                const float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(size) * 2.0f - 1.0f;
                const float r = std::sqrt(u * u + v * v);
                const float angle = std::atan2(v, u);
                const float lobes = 0.62f + 0.24f * std::cos(angle * 6.0f);
                const uint8_t alpha = (r < lobes && r > 0.14f) ? 255u : 0u;
                const float shade = std::clamp(1.0f - r * 0.45f, 0.45f, 1.0f);
                const size_t idx = (static_cast<size_t>(y) * size + x) * 4u;
                pixels[idx + 0] = static_cast<uint8_t>(48.0f * shade);
                pixels[idx + 1] = static_cast<uint8_t>(185.0f * shade);
                pixels[idx + 2] = static_cast<uint8_t>(68.0f * shade);
                pixels[idx + 3] = alpha;
            }
        }
        Lu::Core::TextureCpu tex(size, size, pixels);
        tex.vkFormat = VK_FORMAT_R8G8B8A8_SRGB;
        return tex;
    }

    struct LevelInfo {
        int id{1};
        const char* title{};
        const char* flags{};
        const char* branch{};
        const char* notes{};
    };

    static const LevelInfo kLevels[5] = {
        {
            1,
            "Level 1: Opaque Only (Shared Depth Prepass + FXAA)",
            "hasVolumetric = false  |  hasTransparent3D = false  |  has2D = true",
            "DepthPrepass -> LightCull/Shadows -> Opaque (LOAD_OP_LOAD) -> FXAA -> 2D UI",
            "Baseline unified 1x path. No volumetric or WBOIT passes are recorded."
        },
        {
            2,
            "Level 2: Opaque + Volumetric (1/2-res FireVfx)",
            "hasVolumetric = true   |  hasTransparent3D = false  |  has2D = true",
            "DepthPrepass -> Opaque (STORE) -> depth->READ_ONLY -> Volumetric -> Comp -> FXAA -> UI",
            "Depth buffer exposed read-only to half-res SDF fire before compositing onto postProcess."
        },
        {
            3,
            "Level 3: Opaque + Transparent 3D (WBOIT Glass)",
            "hasVolumetric = false  |  hasTransparent3D = true   |  has2D = true",
            "DepthPrepass -> Opaque (STORE) -> WBOIT (shared depth) -> Comp -> FXAA -> 2D UI",
            "Overlapping transparent glass panes accumulate against the shared 1x depth buffer."
        },
        {
            4,
            "Level 4: Full Stack (Volumetric + WBOIT)",
            "hasVolumetric = true   |  hasTransparent3D = true   |  has2D = true",
            "Opaque -> READ_ONLY -> Volumetric -> ATTACHMENT -> WBOIT -> Comp Both -> FXAA -> UI",
            "Exercises every 1x barrier & depth layout transition in RenderScene::recordFullFrame."
        },
        {
            5,
            "Level 5: Alpha-Cutout Test (NO_DEPTH_PREPASS_BIT)",
            "hasVolumetric = false  |  hasTransparent3D = false  |  enableDepthPrepass = false",
            "SolidPrepass (cards skipped) -> Opaque+Cutout (discard) -> FXAA -> 2D UI",
            "Verifies zero black square artifacts around alpha-tested cutout cards."
        }
    };

    struct RouteSession {
        int currentLevel{1};
        bool shadowDebug{false};
        flecs::entity camEnt{};
        flecs::entity titleLabel{};
        flecs::entity flagsLabel{};
        flecs::entity branchLabel{};
        flecs::entity notesLabel{};
    };

    struct SpinTag {
        float speed{0.8f};
    };

    static void updateHudText(flecs::world& w) {
        auto* s = w.try_get<RouteSession>();
        if (!s) return;
        const auto& info = kLevels[std::clamp(s->currentLevel, 1, 5) - 1];
        if (s->titleLabel.is_alive()) {
            auto& l = s->titleLabel.get_mut<Lu::Component::UILabel>();
            l.text = info.title;
            s->titleLabel.modified<Lu::Component::UILabel>();
        }
        if (s->flagsLabel.is_alive()) {
            auto& l = s->flagsLabel.get_mut<Lu::Component::UILabel>();
            l.text = info.flags;
            s->flagsLabel.modified<Lu::Component::UILabel>();
        }
        if (s->branchLabel.is_alive()) {
            auto& l = s->branchLabel.get_mut<Lu::Component::UILabel>();
            l.text = std::string("Branch: ") + info.branch;
            s->branchLabel.modified<Lu::Component::UILabel>();
        }
        if (s->notesLabel.is_alive()) {
            auto& l = s->notesLabel.get_mut<Lu::Component::UILabel>();
            l.text = info.notes;
            s->notesLabel.modified<Lu::Component::UILabel>();
        }
    }

    // Spawns common lit stage geometry (floor, pillars, sun light) into the given LevelScope.
    static void spawnBaseStage(flecs::world& world, Lu::LevelScope& scope, flecs::entity opaquePipe) {
        const flecs::entity floorMesh = Lu::Assets::registerShape(
            world, "RF::FloorMesh",
            Lu::Shape::Cube{.halfSize = glm::vec3(14.0f, 0.25f, 14.0f), .offset = glm::vec3(0.f), .color = glm::vec4(0.32f, 0.35f, 0.40f, 1.f)});
        const flecs::entity pillarMesh = Lu::Assets::registerShape(
            world, "RF::PillarMesh",
            Lu::Shape::Cube{.halfSize = glm::vec3(0.55f, 2.2f, 0.55f), .offset = glm::vec3(0.f), .color = glm::vec4(0.72f, 0.74f, 0.78f, 1.f)});
        const flecs::entity cubeMesh = Lu::Assets::registerShape(
            world, "RF::CenterCube",
            Lu::Shape::Cube{.halfSize = glm::vec3(0.95f), .offset = glm::vec3(0.f), .color = glm::vec4(0.92f, 0.58f, 0.28f, 1.f)});

        const Lu::Component::Material matMatte{.albedo = {1.f, 1.f, 1.f, 1.f}, .ambient = {0.22f, 0.24f, 0.28f, 1.f}, .roughness = 0.75f, .metallic = 0.05f};

        auto floorEnt = world.entity("RF_Floor").child_of(scope.root()).add<Lu::Component::Static>()
            .set(makeTransform({0.0f, -0.25f, 0.0f}))
            .add<Lu::Component::TransformGpu>();
        world.entity("RF_Floor::M").child_of(floorEnt).add<Lu::Component::Static>()
            .set(Lu::Component::Mesh{.mesh = floorMesh, .pipeline = opaquePipe})
            .set(matMatte);

        const glm::vec3 pillarPos[4] = {{-5.0f, 2.2f, -4.5f}, {5.0f, 2.2f, -4.5f}, {-5.0f, 2.2f, 4.5f}, {5.0f, 2.2f, 4.5f}};
        for (int i = 0; i < 4; ++i) {
            auto p = world.entity(("RF_Pillar_" + std::to_string(i)).c_str()).child_of(scope.root()).add<Lu::Component::Static>()
                .set(makeTransform(pillarPos[i]))
                .add<Lu::Component::TransformGpu>();
            world.entity(("RF_Pillar_" + std::to_string(i) + "::M").c_str()).child_of(p).add<Lu::Component::Static>()
                .set(Lu::Component::Mesh{.mesh = pillarMesh, .pipeline = opaquePipe})
                .set(matMatte);
        }

        auto hero = world.entity("RF_SpinCube").child_of(scope.root())
            .set(makeTransform({0.0f, 1.35f, -1.5f}))
            .add<Lu::Component::TransformGpu>()
            .set(SpinTag{0.7f});
        world.entity("RF_SpinCube::M").child_of(hero)
            .set(Lu::Component::Mesh{.mesh = cubeMesh, .pipeline = opaquePipe})
            .set(matMatte);

        // Directional sun casting shadows (LightModule expects Transform/TransformGpu on entity.parent())
        auto sunRot = glm::quat(glm::vec3(glm::radians(-42.0f), glm::radians(32.0f), 0.0f));
        auto sunRig = world.entity("RF_Sun").child_of(scope.root())
            .set(makeTransform({0.0f, 14.0f, 0.0f}, glm::vec3(1.f), sunRot))
            .add<Lu::Component::TransformGpu>();
        world.entity("RF_Sun::L").child_of(sunRig)
            .set(Lu::Component::Light{
                .type = Lu::LightType::Directional,
                .color = {1.0f, 0.96f, 0.88f},
                .intensity = 2.6f,
                .castShadows = true
            });
    }

    static void unloadActiveLevel(flecs::world& world, int levelId) {
        Lu::LevelScope::destroy(world, "RF::LevelScope");

        // Unregister optional pipelines so switching back to Level 1 truly disables
        // hasVolumetric / hasTransparent3D in RenderScene::recordFullFrame!
        if (levelId == 2 || levelId == 4) {
            Lu::Assets::unregisterMultiMeshPipe(world, "VolumetricPipe::FireSmoke");
            Lu::Assets::unregisterMultiMeshPipe(world, "VolumetricPipe::FireVolume");
            Lu::Assets::unregisterMultiMeshPipe(world, "VolumetricPipe::FireSpark");
        }
        if (levelId == 3 || levelId == 4) {
            Lu::Assets::unregisterMeshPipe(world, "MeshPipe::RF_GlassOIT");
        }
        if (levelId == 5) {
            Lu::Assets::unregisterMeshPipe(world, "MeshPipe::RF_Cutout");
        }
    }

    static void loadLevel(flecs::world& world, int levelId) {
        Lu::LevelScope scope(world, "RF::LevelScope");
        Lu::GetLoadingProgress().set(0.25f, "Registering pipelines...");

        const flecs::entity opaquePipe = Lu::Assets::registerMeshPipe(world, Lu::GraphicsPipelineConfig{
            .name = "MeshPipe::RF_Opaque",
            .capacity = 512,
            .vertexShader = "shader/mesh_basic.vert.spv",
            .fragmentShader = "shader/mesh_pbr.frag.spv"
        });

        spawnBaseStage(world, scope, opaquePipe);

        if (levelId == 2 || levelId == 4) {
            Lu::GetLoadingProgress().set(0.55f, "Building Volumetric FireVfx pass...");
            // Re-register volumetric pipes if previously unloaded.
            Lu::Assets::registerVolumetricMultiMeshPipe(world, Lu::VolumetricGraphicsPipelineConfig{
                .name = "VolumetricPipe::FireSmoke",
                .capacity = Lu::Core::MAX_MULTI_MESH_INSTANCES,
                .vertexShader = "shader/multi_mesh_particle_billboard.vert.spv",
                .fragmentShader = "shader/multi_mesh_fire_smoke_fast.frag.spv",
                .cullMode = VK_CULL_MODE_NONE
            });
            Lu::Assets::registerVolumetricMultiMeshPipe(world, Lu::VolumetricGraphicsPipelineConfig{
                .name = "VolumetricPipe::FireVolume",
                .capacity = Lu::Core::MAX_MULTI_MESH_INSTANCES,
                .vertexShader = "shader/multi_mesh_volumetric_fire.vert.spv",
                .fragmentShader = "shader/multi_mesh_volumetric_fire.frag.spv",
                .cullMode = VK_CULL_MODE_FRONT_BIT
            });
            Lu::Assets::registerVolumetricMultiMeshPipe(world, Lu::VolumetricGraphicsPipelineConfig{
                .name = "VolumetricPipe::FireSpark",
                .capacity = Lu::Core::MAX_MULTI_MESH_INSTANCES,
                .vertexShader = "shader/multi_mesh_particle_billboard.vert.spv",
                .fragmentShader = "shader/multi_mesh_fire_spark_fast.frag.spv",
                .cullMode = VK_CULL_MODE_NONE
            });

            world.entity("RF_Campfire").child_of(scope.root())
                .set(makeTransform({(levelId == 4) ? -2.2f : 0.0f, 0.25f, 1.5f}))
                .add<Lu::Component::TransformGpu>()
                .set(Lu::Component::FireEmitter{
                    .preset = Lu::FirePreset::Bonfire,
                    .scale = 1.25f,
                    .intensity = 1.3f,
                    .enablePointLight = true
                });
        }

        if (levelId == 3 || levelId == 4) {
            Lu::GetLoadingProgress().set(0.75f, "Building WBOIT transparent glass panes...");
            const flecs::entity glassPipe = Lu::Assets::registerTransparentMeshPipe(world, Lu::TransparentGraphicsPipelineConfig{
                .name = "MeshPipe::RF_GlassOIT",
                .capacity = 64,
                .vertexShader = "shader/mesh_basic.vert.spv",
                .fragmentShader = "shader/mesh_basic_oit.frag.spv",
                .cullMode = VK_CULL_MODE_NONE
            });
            const flecs::entity paneMesh = Lu::Assets::registerShape(
                world, "RF::GlassPane",
                Lu::Shape::Cube{.halfSize = glm::vec3(1.6f, 1.3f, 0.08f), .offset = glm::vec3(0.f), .color = glm::vec4(1.f)});

            const float baseX = (levelId == 4) ? 2.1f : 0.0f;
            const glm::vec4 colors[3] = {
                {0.25f, 0.72f, 1.0f, 0.42f},
                {1.0f, 0.35f, 0.55f, 0.40f},
                {0.35f, 1.0f, 0.52f, 0.38f}
            };
            for (int i = 0; i < 3; ++i) {
                auto g = world.entity(("RF_Glass_" + std::to_string(i)).c_str()).child_of(scope.root())
                    .add<Lu::Component::Static>()
                    .set(makeTransform({baseX + (i - 1) * 0.85f, 1.6f, 1.2f + i * 0.9f}))
                    .add<Lu::Component::TransformGpu>();
                world.entity(("RF_Glass_" + std::to_string(i) + "::M").c_str()).child_of(g)
                    .add<Lu::Component::Static>()
                    .set(Lu::Component::Mesh{.mesh = paneMesh, .pipeline = glassPipe})
                    .set(Lu::Component::Material{.albedo = colors[i], .roughness = 0.08f, .metallic = 0.0f});
            }
        }

        if (levelId == 5) {
            Lu::GetLoadingProgress().set(0.70f, "Building alpha-cutout cards (NO_DEPTH_PREPASS_BIT)...");
            const flecs::entity cutoutPipe = Lu::Assets::registerMeshPipe(world, Lu::GraphicsPipelineConfig{
                .name = "MeshPipe::RF_Cutout",
                .capacity = 64,
                .vertexShader = "shader/mesh_basic.vert.spv",
                .fragmentShader = "shader/mesh_pbr_atmo.frag.spv",
                .cullMode = VK_CULL_MODE_NONE,
                .enableDepthPrepass = false,
                .shadowCullMode = VK_CULL_MODE_NONE
            });
            const flecs::entity cardMesh = Lu::Assets::registerShape(
                world, "RF::CutoutCard",
                Lu::Shape::Square{.halfSize = 1.65f, .offset = glm::vec3(0.f), .color = glm::vec4(1.f)});
            const flecs::entity texEnt = world.entity("RF::AlphaLeafTex");
            Lu::GetChannel(world).send(Lu::EcsRequest::RegisterTexture{
                texEnt.id(),
                makeAlphaCutoutTexture(128)
            });

            Lu::Component::Material leafMat{};
            leafMat.albedo = {1.f, 1.f, 1.f, 1.f};
            leafMat.ambient = {0.25f, 0.30f, 0.25f, 1.f};
            leafMat.roughness = 0.65f;
            leafMat.textures[0] = texEnt;

            for (int i = 0; i < 4; ++i) {
                const float yaw = static_cast<float>(i) * 0.7854f;
                auto c = world.entity(("RF_CutoutCard_" + std::to_string(i)).c_str()).child_of(scope.root())
                    .add<Lu::Component::Static>()
                    .set(makeTransform({(i - 1.5f) * 2.1f, 2.0f, 1.6f}, glm::vec3(1.f),
                                       glm::angleAxis(yaw, glm::vec3(0.f, 1.f, 0.f))))
                    .add<Lu::Component::TransformGpu>();
                world.entity(("RF_CutoutCard_" + std::to_string(i) + "::M").c_str()).child_of(c)
                    .add<Lu::Component::Static>()
                    .set(Lu::Component::Mesh{.mesh = cardMesh, .pipeline = cutoutPipe})
                    .set(leafMat);
            }
        }

        if (auto* s = world.try_get_mut<RouteSession>()) {
            s->currentLevel = levelId;
        }
        updateHudText(world);
        Lu::GetLoadingProgress().set(1.0f, "Route level ready.");
    }

    static void switchLevel(flecs::world& world, int targetLevel) {
        auto* s = world.try_get<RouteSession>();
        if (!s || targetLevel < 1 || targetLevel > 5 || targetLevel == s->currentLevel) return;
        if (Lu::GetRenderMode().load(std::memory_order_acquire) == Lu::RenderMode::Loading) return;

        const int prevLevel = s->currentLevel;
        Lu::LevelTransitionOptions opts{};
        opts.autoSwitchToGame = true;
        opts.minDisplaySeconds = 0.85f;

        Lu::RequestLevelTransition(world, [prevLevel, targetLevel](flecs::world& gw) {
            Lu::GetLoadingProgress().set(0.10f, "Unloading previous route level...");
            unloadActiveLevel(gw, prevLevel);
            loadLevel(gw, targetLevel);
        }, opts);
    }

    // -------------------------------------------------------------------------
    // Loading Screen Level (drawn whenever switching between Levels 1-5)
    // -------------------------------------------------------------------------
    struct LoadingScreenModule {
        explicit LoadingScreenModule(flecs::world& world) {
            Lu::UI::registerDefaults(world, findFont(), Lu::UI::Themes::ArcaneObsidian(), 22u);

            Lu::Component::UISurface loadSurface{};
            loadSurface.fill = {0.06f, 0.08f, 0.12f, 0.94f};
            loadSurface.cornerRadius = 10.f;

            auto panel = world.entity("RFLoad_Panel")
                .add<Lu::Component::Transform2DGpu>()
                .set(Lu::Component::Transform2D{.position = {340.f, 290.f}, .positionZ = 200u})
                .set(Lu::Component::UIPanel{.size = {600.f, 140.f}, .useThemeSurface = false, .surface = loadSurface, .blockPointer = false});

            auto title = world.entity("RFLoad_Title").child_of(panel)
                .add<Lu::Component::Transform2DGpu>()
                .set(Lu::Component::Transform2D{.position = {24.f, 22.f}, .positionZ = 210u})
                .set(Lu::Component::UILabel{.text = "Switching RenderScene Route...", .fontSize = 20.f});

            auto status = world.entity("RFLoad_Status").child_of(panel)
                .add<Lu::Component::Transform2DGpu>()
                .set(Lu::Component::Transform2D{.position = {24.f, 56.f}, .positionZ = 210u})
                .set(Lu::Component::UILabel{.text = "Preparing pipelines...", .fontSize = 14.f});

            auto bar = world.entity("RFLoad_Bar").child_of(panel)
                .add<Lu::Component::Transform2DGpu>()
                .set(Lu::Component::Transform2D{.position = {24.f, 92.f}, .positionZ = 210u})
                .set(Lu::Component::UIProgressBar{.value = 0.0f, .size = {552.f, 22.f}});

            world.system("RFLoadUpdate").kind(flecs::OnUpdate).run([title, status, bar](flecs::iter&) {
                const auto snap = Lu::GetLoadingProgress().snapshot();
                if (status.is_alive()) {
                    auto& l = status.get_mut<Lu::Component::UILabel>();
                    l.text = snap.statusText;
                    status.modified<Lu::Component::UILabel>();
                }
                if (bar.is_alive()) {
                    auto& g = bar.get_mut<Lu::Component::UIProgressBar>();
                    g.value = snap.progress01;
                    bar.modified<Lu::Component::UIProgressBar>();
                }
                (void)title;
            });
        }
    };

    // -------------------------------------------------------------------------
    // Main Persistent Module (Camera, UI Overlay, Hotkeys, Initial Level 1)
    // -------------------------------------------------------------------------
    struct RenderFixModule {
        explicit RenderFixModule(flecs::world& world) {
            world.import<Lu::Module::FlyingCamera>();
            world.import<Lu::Module::FireVfx>();
            Lu::UI::registerDefaults(world, findFont(), Lu::UI::Themes::ArcaneObsidian(), 20u);

            RouteSession session{};
            session.camEnt = world.entity("RFCamera")
                .set(Lu::Component::FlyingCamera{
                    .position = glm::vec3(0.0f, 3.8f, 9.8f),
                    .angle = Lu::Component::FlyingCamera::lookAt(
                        glm::vec3(0.0f, 3.8f, 9.8f),
                        glm::vec3(0.0f, 1.4f, 0.0f)),
                    .speed = 9.0f,
                    .rotationSpeed = 0.004f,
                    .fov = glm::radians(58.0f),
                    .nearClip = 0.1f,
                    .farClip = 200.0f
                })
                .add<Lu::Component::Transform>();

            // Crisp 2D UI description panel (drawn AFTER FXAA!)
            Lu::Component::UISurface hudSurface{};
            hudSurface.fill = {0.05f, 0.07f, 0.11f, 0.86f};
            hudSurface.cornerRadius = 8.f;

            auto panel = world.entity("RF_HudPanel")
                .add<Lu::Component::Transform2DGpu>()
                .set(Lu::Component::Transform2D{.position = {16.f, 16.f}, .positionZ = 200u})
                .set(Lu::Component::UIPanel{.size = {790.f, 132.f}, .useThemeSurface = false, .surface = hudSurface, .blockPointer = false});

            session.titleLabel = world.entity("RF_HudTitle").child_of(panel)
                .set(Lu::Component::Transform2D{.position = {16.f, 12.f}, .positionZ = 210u})
                .set(Lu::Component::UILabel{.text = "", .fontSize = 18.f});

            session.flagsLabel = world.entity("RF_HudFlags").child_of(panel)
                .set(Lu::Component::Transform2D{.position = {16.f, 40.f}, .positionZ = 210u})
                .set(Lu::Component::UILabel{.text = "", .fontSize = 13.f});

            session.branchLabel = world.entity("RF_HudBranch").child_of(panel)
                .set(Lu::Component::Transform2D{.position = {16.f, 62.f}, .positionZ = 210u})
                .set(Lu::Component::UILabel{.text = "", .fontSize = 13.f});

            session.notesLabel = world.entity("RF_HudNotes").child_of(panel)
                .set(Lu::Component::Transform2D{.position = {16.f, 84.f}, .positionZ = 210u})
                .set(Lu::Component::UILabel{.text = "", .fontSize = 13.f});

            world.entity("RF_HudKeys").child_of(panel)
                .set(Lu::Component::Transform2D{.position = {16.f, 108.f}, .positionZ = 210u})
                .set(Lu::Component::UILabel{.text = "Keys: [1] Opaque  [2] Volumetric  [3] WBOIT  [4] Full Stack  [5] Alpha-Cutout  |  [Space] Shadow PiP", .fontSize = 12.f});

            world.set<RouteSession>(session);

            // Start on Level 1 (unload FireVfx volumetric pipes first so Level 1 is truly Opaque Only!)
            Lu::Assets::unregisterMultiMeshPipe(world, "VolumetricPipe::FireSmoke");
            Lu::Assets::unregisterMultiMeshPipe(world, "VolumetricPipe::FireVolume");
            Lu::Assets::unregisterMultiMeshPipe(world, "VolumetricPipe::FireSpark");
            loadLevel(world, 1);

            world.system<Lu::Component::Transform, const SpinTag>("RF_SpinSystem")
                .kind(flecs::OnUpdate)
                .each([](flecs::iter& it, size_t i, Lu::Component::Transform& t, const SpinTag& spin) {
                    t.rotation = glm::normalize(
                        glm::angleAxis(spin.speed * it.delta_time(), glm::vec3(0.f, 1.f, 0.f)) * t.rotation);
                    it.entity(i).modified<Lu::Component::Transform>();
                });

            world.system<const Lu::Component::InputState>("RF_Hotkeys")
                .kind(flecs::OnUpdate)
                .each([](flecs::iter& it, size_t, const Lu::Component::InputState& input) {
                    auto w = it.world();
                    if (input.wasKeyPressedThisFrame(Lu::KeyCode::key1)) switchLevel(w, 1);
                    if (input.wasKeyPressedThisFrame(Lu::KeyCode::key2)) switchLevel(w, 2);
                    if (input.wasKeyPressedThisFrame(Lu::KeyCode::key3)) switchLevel(w, 3);
                    if (input.wasKeyPressedThisFrame(Lu::KeyCode::key4)) switchLevel(w, 4);
                    if (input.wasKeyPressedThisFrame(Lu::KeyCode::key5)) switchLevel(w, 5);
                    if (input.wasKeyPressedThisFrame(Lu::KeyCode::keySpace)) {
                        if (auto* s = w.try_get_mut<RouteSession>()) {
                            s->shadowDebug = !s->shadowDebug;
                            Lu::Core::SetShadowDebugMode(s->shadowDebug ? 1u : 0u);
                        }
                    }
                });
        }
    };

} // namespace RenderFixDemo

int main() {
    Lu::App("LuEngine — RenderScene Route Verification (render_fix.cpp)", false, 1280, 720)
        .threads(4)
        .importModule<RenderFixDemo::RenderFixModule>()
        .importLoadingModule<RenderFixDemo::LoadingScreenModule>()
        .run();
    return 0;
}
