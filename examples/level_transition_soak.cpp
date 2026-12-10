#include "App.hpp"
#include "Shape.hpp"
#include "UITheme.hpp"
#include "UIThemeModule.hpp"
#include "UIPanel.hpp"
#include "UILabel.hpp"
#include "UIGauge.hpp"
#include "Allocator.hpp"
#include "Instance.hpp"
#include "component/Transform.hpp"
#include "component/TransformGpu.hpp"
#include "component/Transform2D.hpp"
#include "component/Transform2DGpu.hpp"
#include "component/Mesh.hpp"
#include "component/Material.hpp"
#include "component/Light.hpp"
#include "component/InputState.hpp"

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <string>

namespace SoakTest {

static constexpr int kTotalTransitions = 22; // 11 full Level1 <-> Level2 round-trips
static std::atomic<uint64_t> gLoadingTicks{0};
static std::atomic<bool> gTestPassed{false};
static std::atomic<bool> gTestFailed{false};
static std::string gFailureReason;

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

static Lu::Component::Transform makeTransform(const glm::vec3& pos, const glm::vec3& scale = glm::vec3(1.f)) {
    Lu::Component::Transform t{};
    t.position = pos;
    t.scale = scale;
    return t;
}

static Lu::Core::TextureCpu makeCheckerTexture(uint32_t size, uint8_t r, uint8_t g, uint8_t b) {
    auto pixels = std::shared_ptr<uint8_t[]>(new uint8_t[size * size * 4]);
    for (uint32_t y = 0; y < size; ++y) {
        for (uint32_t x = 0; x < size; ++x) {
            const bool hi = (((x / 16) + (y / 16)) % 2) == 0;
            const size_t idx = (static_cast<size_t>(y) * size + x) * 4;
            pixels[idx + 0] = hi ? r : static_cast<uint8_t>(r / 3);
            pixels[idx + 1] = hi ? g : static_cast<uint8_t>(g / 3);
            pixels[idx + 2] = hi ? b : static_cast<uint8_t>(b / 3);
            pixels[idx + 3] = 255;
        }
    }
    Lu::Core::TextureCpu tex(size, size, std::move(pixels));
    tex.vkFormat = VK_FORMAT_R8G8B8A8_SRGB;
    return tex;
}

// ============================================================================
//  1. Loading World Module
// ============================================================================
struct LoadingUiRefs {
    flecs::entity progressBar;
};

struct LoadingScreenModule {
    explicit LoadingScreenModule(flecs::world& world) {
        using namespace Lu;

        const flecs::entity pipe = Assets::registerMeshPipe(world, GraphicsPipelineConfig{
            .name = "MeshPipe::SoakLoading3D",
            .capacity = 64,
            .vertexShader = "shader/mesh_basic.vert.spv",
            .fragmentShader = "shader/mesh_pbr.frag.spv"
        });
        const flecs::entity pyramid = Assets::registerShape(world, "Mesh::SoakLoadingPyramid", Shape::Pyramid{});
        UI::registerDefaults(world, findFont(), UI::Themes::ImperialGold(), 36u);

        auto sun = world.entity("SoakLoading::Sun")
            .set<Component::Transform>(makeTransform({5.f, 8.f, -6.f}))
            .add<Component::TransformGpu>();
        world.entity("SoakLoading::SunLight")
            .child_of(sun)
            .set<Component::Light>({.type = LightType::Point, .color = {1.f, 0.9f, 0.7f}, .intensity = 180.f, .radius = 40.f});

        auto crystal = world.entity("SoakLoading::Crystal")
            .set<Component::Transform>(makeTransform({0.f, 0.f, 0.f}, {1.2f, 1.6f, 1.2f}))
            .add<Component::TransformGpu>();
        world.entity("SoakLoading::CrystalMesh")
            .child_of(crystal)
            .set<Component::Mesh>({.mesh = pyramid, .pipeline = pipe})
            .set<Component::Material>({.albedo = {0.95f, 0.75f, 0.25f, 1.f}, .roughness = 0.25f, .metallic = 0.8f});

        auto panel = world.entity("SoakLoading::Panel")
            .set<Component::Transform2D>({.position = {120.f, 520.f}, .positionZ = 20u})
            .add<Component::Transform2DGpu>()
            .set<Component::UIPanel>({.size = {560.f, 80.f}});

        auto bar = world.entity("SoakLoading::Bar")
            .child_of(panel)
            .set<Component::Transform2D>({.position = {20.f, 26.f}, .positionZ = 5u})
            .add<Component::Transform2DGpu>()
            .set<Component::UIProgressBar>({.value = 0.2f, .size = {520.f, 26.f}, .label = "Soak Loading..."});

        world.set<LoadingUiRefs>({bar});

        world.system("SoakLoadingTick")
            .run([](flecs::iter& it) {
                gLoadingTicks.fetch_add(1, std::memory_order_relaxed);
                flecs::world w = it.world();
                if (auto* refs = w.try_get_mut<LoadingUiRefs>(); refs && refs->progressBar.is_alive()) {
                    const auto snap = GetLoadingProgress().snapshot();
                    if (auto* b = refs->progressBar.try_get_mut<Component::UIProgressBar>()) {
                        b->value = snap.isGameReady ? 1.0f : std::max(0.1f, snap.progress01);
                        b->label = snap.statusText;
                    }
                }
                const glm::vec3 camPos{0.f, 2.f, -6.f};
                GetChannel(w).send(EcsRequest::UpdateCamera{CameraData{
                    .position = camPos,
                    .direction = glm::normalize(glm::vec3(0.f) - camPos),
                    .fov = glm::radians(55.f),
                    .nearClip = 0.1f,
                    .farClip = 200.f
                }});
            });
    }
};

// ============================================================================
//  2. Standalone On-the-Fly Module (tested via DeferWorldAction without loading screen)
// ============================================================================
struct DynamicOverlayModule {
    static Lu::Assets::AssetScope& assets() {
        static Lu::Assets::AssetScope scope;
        return scope;
    }

    explicit DynamicOverlayModule(flecs::world& world) {
        using namespace Lu;
        LevelScope scope(world, "Soak::DynamicOverlay");
        const flecs::entity pipe = world.lookup("::MeshPipe::SoakGame3D");
        const flecs::entity sphere = assets().registerShape(world, "Mesh::SoakDynamicSphere", Shape::Sphere{});
        const flecs::entity tex = assets().registerTexture(world, "Tex::SoakDynamic", makeCheckerTexture(64, 80, 240, 120));

        auto root = scope.entity(world)
            .set<Component::Transform>(makeTransform({0.f, 3.2f, 0.f}, glm::vec3(0.5f)))
            .add<Component::TransformGpu>();
        scope.entity(world)
            .child_of(root)
            .set<Component::Mesh>({.mesh = sphere, .pipeline = pipe})
            .set<Component::Material>({.textures = {tex}, .albedo = {1.f, 1.f, 1.f, 1.f}});
    }

    static void unload(flecs::world& world) {
        Lu::LevelScope::destroy(world, "Soak::DynamicOverlay");
        assets().unloadAll(world);
        Lu::UnloadModuleScope(world, "SoakTest::DynamicOverlayModule");
    }
};

// ============================================================================
//  3. Level 1 & Level 2 (with Geometry, Textures, Lights, Physics, NavMesh, UI)
// ============================================================================
struct Level1Module {
    static Lu::Assets::AssetScope& assets() {
        static Lu::Assets::AssetScope scope;
        return scope;
    }

    explicit Level1Module(flecs::world& world) {
        using namespace Lu;
        LevelScope scope(world, "Soak::Level1");

        const flecs::entity pipe = world.lookup("::MeshPipe::SoakGame3D");
        const flecs::entity cube = assets().registerShape(world, "Mesh::SoakL1Cube", Shape::Cube{}, /*keepForNav=*/true);
        const flecs::entity sphere = assets().registerShape(world, "Mesh::SoakL1Sphere", Shape::Sphere{});
        const flecs::entity tex = assets().registerTexture(world, "Tex::SoakL1", makeCheckerTexture(128, 70, 150, 255));

        auto floor = scope.entity(world)
            .set<Component::Transform>(makeTransform({0.f, -0.5f, 0.f}, {10.f, 0.5f, 10.f}))
            .add<Component::TransformGpu>()
            .set<Component::RigidBodyDesc>({
                .shape = Component::ShapeKind::Box,
                .kind = Component::BodyKind::Static,
                .halfExtents = {10.f, 0.5f, 10.f},
                .layer = Layers::STATIC_ENVIRONMENT
            })
            .set<Component::NavSurface>({.geometry = cube});
        scope.entity(world)
            .child_of(floor)
            .set<Component::Mesh>({.mesh = cube, .pipeline = pipe})
            .set<Component::Material>({.textures = {tex}, .albedo = {1.f, 1.f, 1.f, 1.f}});

        // Dynamic physics crates
        for (int i = 0; i < 4; ++i) {
            auto crate = scope.entity(world)
                .set<Component::Transform>(makeTransform({-3.f + i * 2.f, 2.0f + i * 0.4f, 0.f}, glm::vec3(0.5f)))
                .add<Component::TransformGpu>()
                .set<Component::RigidBodyDesc>({
                    .shape = Component::ShapeKind::Box,
                    .kind = Component::BodyKind::Dynamic,
                    .halfExtents = {0.5f, 0.5f, 0.5f},
                    .layer = Layers::DYNAMIC_ENVIRONMENT
                });
            scope.entity(world)
                .child_of(crate)
                .set<Component::Mesh>({.mesh = sphere, .pipeline = pipe})
                .set<Component::Material>({.textures = {tex}, .albedo = {0.3f, 0.7f, 1.f, 1.f}});
        }

        // Level-scoped NavMesh
        scope.entity(world).set<Component::NavMesh>({.tileSize = 0, .asyncBake = false});

        auto lightRoot = scope.entity(world)
            .set<Component::Transform>(makeTransform({4.f, 8.f, -4.f}))
            .add<Component::TransformGpu>();
        scope.entity(world)
            .child_of(lightRoot)
            .set<Component::Light>({.type = LightType::Point, .color = {0.6f, 0.85f, 1.f}, .intensity = 220.f, .radius = 45.f});
    }

    static void unload(flecs::world& world) {
        Lu::Navigation::clearAll(world);
        Lu::LevelScope::destroy(world, "Soak::Level1");
        assets().unloadAll(world);
        Lu::Physics::pruneDeadState(world);
        Lu::UnloadModuleScope(world, "SoakTest::Level1Module");
    }
};

struct Level2Module {
    static Lu::Assets::AssetScope& assets() {
        static Lu::Assets::AssetScope scope;
        return scope;
    }

    explicit Level2Module(flecs::world& world) {
        using namespace Lu;
        LevelScope scope(world, "Soak::Level2");

        const flecs::entity pipe = world.lookup("::MeshPipe::SoakGame3D");
        const flecs::entity cube = assets().registerShape(world, "Mesh::SoakL2Cube", Shape::Cube{}, /*keepForNav=*/true);
        const flecs::entity pyramid = assets().registerShape(world, "Mesh::SoakL2Pyramid", Shape::Pyramid{});
        const flecs::entity tex1 = assets().registerTexture(world, "Tex::SoakL2A", makeCheckerTexture(128, 240, 80, 70));
        const flecs::entity tex2 = assets().registerTexture(world, "Tex::SoakL2B", makeCheckerTexture(64, 240, 190, 60));

        auto floor = scope.entity(world)
            .set<Component::Transform>(makeTransform({0.f, -0.5f, 0.f}, {12.f, 0.5f, 12.f}))
            .add<Component::TransformGpu>()
            .set<Component::RigidBodyDesc>({
                .shape = Component::ShapeKind::Box,
                .kind = Component::BodyKind::Static,
                .halfExtents = {12.f, 0.5f, 12.f},
                .layer = Layers::STATIC_ENVIRONMENT
            })
            .set<Component::NavSurface>({.geometry = cube});
        scope.entity(world)
            .child_of(floor)
            .set<Component::Mesh>({.mesh = cube, .pipeline = pipe})
            .set<Component::Material>({.textures = {tex1}, .albedo = {1.f, 1.f, 1.f, 1.f}});

        for (int i = 0; i < 6; ++i) {
            const float a = static_cast<float>(i) * (6.2831853f / 6.f);
            auto pillar = scope.entity(world)
                .set<Component::Transform>(makeTransform({std::cos(a) * 4.f, 1.2f, std::sin(a) * 4.f}, {0.6f, 1.2f, 0.6f}))
                .add<Component::TransformGpu>()
                .set<Component::RigidBodyDesc>({
                    .shape = Component::ShapeKind::Box,
                    .kind = Component::BodyKind::Static,
                    .halfExtents = {0.6f, 1.2f, 0.6f},
                    .layer = Layers::STATIC_ENVIRONMENT
                });
            scope.entity(world)
                .child_of(pillar)
                .set<Component::Mesh>({.mesh = pyramid, .pipeline = pipe})
                .set<Component::Material>({.textures = {tex2}, .albedo = {1.f, 1.f, 1.f, 1.f}});
        }

        scope.entity(world).set<Component::NavMesh>({.tileSize = 0, .asyncBake = false});

        auto lightRoot = scope.entity(world)
            .set<Component::Transform>(makeTransform({-4.f, 9.f, -5.f}))
            .add<Component::TransformGpu>();
        scope.entity(world)
            .child_of(lightRoot)
            .set<Component::Light>({.type = LightType::Point, .color = {1.f, 0.65f, 0.45f}, .intensity = 260.f, .radius = 50.f});
    }

    static void unload(flecs::world& world) {
        Lu::Navigation::clearAll(world);
        Lu::LevelScope::destroy(world, "Soak::Level2");
        assets().unloadAll(world);
        Lu::Physics::pruneDeadState(world);
        Lu::UnloadModuleScope(world, "SoakTest::Level2Module");
    }
};

// ============================================================================
//  4. Automated Soak Harness (Persistent Module)
// ============================================================================
struct SoakDriverState {
    int currentLevel{1};
    int transitionsCompleted{0};
    int settleFrames{0};
    bool waitingForKeyResetCheck{false};
    bool dynamicOverlayImported{false};
    bool baselineCaptured{false};
    Lu::Core::VramStats baselineVram{};
    flecs::entity persistentMarker{};
};

struct SoakDriverModule {
    explicit SoakDriverModule(flecs::world& world) {
        using namespace Lu;

        Assets::registerMeshPipe(world, GraphicsPipelineConfig{
            .name = "MeshPipe::SoakGame3D",
            .capacity = 512,
            .vertexShader = "shader/mesh_basic.vert.spv",
            .fragmentShader = "shader/mesh_pbr.frag.spv"
        });
        UI::registerDefaults(world, findFont(), UI::Themes::ArcaneObsidian(), 36u);

        // Persistent physics body + entity that MUST survive all 22 transitions untouched!
        auto marker = world.entity("Soak::PersistentMarker")
            .set<Component::Transform>(makeTransform({0.f, 1.0f, -2.5f}, glm::vec3(0.3f)))
            .add<Component::TransformGpu>()
            .set<Component::RigidBodyDesc>({
                .shape = Component::ShapeKind::Sphere,
                .kind = Component::BodyKind::Kinematic,
                .halfExtents = {0.3f, 0.3f, 0.3f},
                .layer = Layers::PLAYER_BODY
            });

        world.set<SoakDriverState>({1, 0, 0, false, false, false, {}, marker});

        world.system<const Component::InputState>("SoakDriverSystem")
            .each([](flecs::iter& it, size_t, const Component::InputState& input) {
                flecs::world w = it.world();

                const glm::vec3 camPos{0.f, 5.f, -11.f};
                GetChannel(w).send(EcsRequest::UpdateCamera{CameraData{
                    .position = camPos,
                    .direction = glm::normalize(glm::vec3(0.f, 1.f, 0.f) - camPos),
                    .fov = glm::radians(55.f),
                    .nearClip = 0.1f,
                    .farClip = 250.f
                }});

                auto* st = w.try_get_mut<SoakDriverState>();
                if (!st || gTestFailed.load() || gTestPassed.load()) return;

                // Verify persistent entity & its Jolt body survived intact
                if (!st->persistentMarker.is_alive() || !st->persistentMarker.has<Component::PhysicsBody>()) {
                    gFailureReason = "Persistent entity or its PhysicsBody was lost during transition!";
                    gTestFailed.store(true);
                    Core::isRunning.store(false);
                    return;
                }

                // Wait a few Game frames per cycle so deferred deletions and input events flush
                st->settleFrames++;
                if (st->settleFrames < 4) return;

                // Check held-key reset invariant after transition #1
                if (st->waitingForKeyResetCheck) {
                    st->waitingForKeyResetCheck = false;
                    if (input.isKeyDown(KeyCode::keyW)) {
                        gFailureReason = "Stuck key detected: KeyCode::keyW remained pressed after level transition!";
                        gTestFailed.store(true);
                        Core::isRunning.store(false);
                        return;
                    }
                    std::printf("[SoakTest] Input ResetAll check PASSED (no stuck keys across transition)\n");
                }

                // Capture warm steady-state VRAM baseline after 2 transitions (back on Level 1)
                if (st->transitionsCompleted == 2 && !st->baselineCaptured) {
                    st->baselineVram = Core::getVramStats();
                    st->baselineCaptured = true;
                    std::printf("[SoakTest] Warm baseline (cycle 2, Level 1): allocs=%u, bytes=%llu\n",
                        st->baselineVram.allocationCount,
                        static_cast<unsigned long long>(st->baselineVram.allocationBytes));
                }

                // Exercise standalone DeferWorldAction (no loading screen) on cycles 3 and 4
                if (st->transitionsCompleted == 3 && !st->dynamicOverlayImported) {
                    st->dynamicOverlayImported = true;
                    DeferWorldAction(w, [](flecs::world& gw) { gw.import<DynamicOverlayModule>(); });
                    st->settleFrames = 0;
                    return;
                }
                if (st->transitionsCompleted == 4 && st->dynamicOverlayImported) {
                    st->dynamicOverlayImported = false;
                    DeferWorldAction(w, [](flecs::world& gw) { DynamicOverlayModule::unload(gw); });
                    st->settleFrames = 0;
                    return;
                }

                // Finished all 22 transitions (back on Level 1)! Run final assertions.
                if (st->transitionsCompleted >= kTotalTransitions) {
                    const auto finalVram = Core::getVramStats();
                    const uint64_t valErrors = Core::validationErrorCount.load(std::memory_order_relaxed);
                    const uint64_t loadingTicks = gLoadingTicks.load(std::memory_order_relaxed);

                    std::printf("[SoakTest] Final (cycle %d, Level %d): allocs=%u, bytes=%llu | validationErrors=%llu | loadingTicks=%llu\n",
                        st->transitionsCompleted, st->currentLevel,
                        finalVram.allocationCount,
                        static_cast<unsigned long long>(finalVram.allocationBytes),
                        static_cast<unsigned long long>(valErrors),
                        static_cast<unsigned long long>(loadingTicks));

                    if (valErrors != 0) {
                        gFailureReason = "Vulkan validation errors occurred (" + std::to_string(valErrors) + ")";
                        gTestFailed.store(true);
                    } else if (loadingTicks == 0) {
                        gFailureReason = "Loading World never ticked during transitions!";
                        gTestFailed.store(true);
                    } else if (finalVram.allocationCount != st->baselineVram.allocationCount ||
                               finalVram.allocationBytes != st->baselineVram.allocationBytes) {
                        gFailureReason = "VRAM leak detected! Baseline (" +
                            std::to_string(st->baselineVram.allocationCount) + " allocs, " +
                            std::to_string(st->baselineVram.allocationBytes) + " bytes) != Final (" +
                            std::to_string(finalVram.allocationCount) + " allocs, " +
                            std::to_string(finalVram.allocationBytes) + " bytes)";
                        gTestFailed.store(true);
                    } else {
                        gTestPassed.store(true);
                    }
                    Core::isRunning.store(false);
                    return;
                }

                // Before transition #1, simulate a held key to test InputChannel::pushResetAllEvent
                if (st->transitionsCompleted == 0) {
                    Core::GetBridge(w).inputChannel.pushKeyEvent(static_cast<int>(KeyCode::keyW), Core::InputAction::Press, 0.0);
                    st->waitingForKeyResetCheck = true;
                }

                const int nextLevel = (st->currentLevel == 1) ? 2 : 1;
                const int nextCount = st->transitionsCompleted + 1;
                st->settleFrames = 0;

                // Keep minDisplaySeconds small (0.05s) so 22 cycles complete in ~2-3 seconds while
                // still guaranteeing Loading World renders multiple real frames every cycle.
                LevelTransitionOptions opts{};
                opts.autoSwitchToGame = true;
                opts.minDisplaySeconds = 0.05f;

                RequestLevelTransition(w, [nextLevel, nextCount](flecs::world& gw) {
                    GetLoadingProgress().set(0.25f, "Unloading level...");
                    if (nextLevel == 2) {
                        Level1Module::unload(gw);
                        GetLoadingProgress().set(0.65f, "Importing Level 2...");
                        gw.import<Level2Module>();
                    } else {
                        Level2Module::unload(gw);
                        GetLoadingProgress().set(0.65f, "Importing Level 1...");
                        gw.import<Level1Module>();
                    }
                    GetLoadingProgress().set(0.90f, "Uploading GPU resources...");

                    if (auto* s = gw.try_get_mut<SoakDriverState>()) {
                        s->currentLevel = nextLevel;
                        s->transitionsCompleted = nextCount;
                    }
                }, opts);
            });
    }
};

} // namespace SoakTest

int main() {
    Lu::App("LuEngine Phase 8 — 22-Cycle Level Transition Soak Test", false, 800, 600)
        .importModule<SoakTest::SoakDriverModule>()
        .importModule<SoakTest::Level1Module>()
        .importLoadingModule<SoakTest::LoadingScreenModule>()
        .run();

    if (SoakTest::gTestPassed.load()) {
        std::printf("\n===========================================================\n");
        std::printf("  SOAK TEST PASSED: %d transitions, 0 leaks, 0 VK errors!\n", SoakTest::kTotalTransitions);
        std::printf("===========================================================\n");
        return 0;
    }

    std::fprintf(stderr, "\n[SOAK TEST FAILED] %s\n",
        SoakTest::gFailureReason.empty() ? "Exited before completion" : SoakTest::gFailureReason.c_str());
    return 1;
}
