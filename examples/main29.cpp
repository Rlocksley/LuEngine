#include "App.hpp"
#include "Shape.hpp"
#include "UITheme.hpp"
#include "UIThemeModule.hpp"
#include "UIPanel.hpp"
#include "UILabel.hpp"
#include "UIGauge.hpp"
#include "component/Transform.hpp"
#include "component/TransformGpu.hpp"
#include "component/Transform2D.hpp"
#include "component/Transform2DGpu.hpp"
#include "component/Mesh.hpp"
#include "component/Material.hpp"
#include "component/Light.hpp"
#include "component/InputState.hpp"

#include <cmath>
#include <filesystem>
#include <string>

namespace Demo29 {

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

// ============================================================================
//  1. Loading World Module (runs in loadingWorld + loadingScene)
// ============================================================================
struct LoadingCrystal {};
struct LoadingOrb { float phase{0.f}; float radius{2.6f}; float speed{2.0f}; };
struct LoadingUiRefs {
    flecs::entity progressBar;
    flecs::entity statusLabel;
    float elapsed{0.f};
};

struct LoadingScreenModule {
    explicit LoadingScreenModule(flecs::world& world) {
        using namespace Lu;

        // Register 3D resources purely via EcsRequest inside Loading World!
        const flecs::entity pipe = Assets::registerMeshPipe(world, GraphicsPipelineConfig{
            .name = "MeshPipe::Loading3D",
            .capacity = 256,
            .vertexShader = "shader/mesh_basic.vert.spv",
            .fragmentShader = "shader/mesh_pbr.frag.spv"
        });
        const flecs::entity pyramid = Assets::registerShape(world, "Mesh::LoadingPyramid", Shape::Pyramid{});
        const flecs::entity sphere  = Assets::registerShape(world, "Mesh::LoadingSphere", Shape::Sphere{});

        // Register full SDF UI suite inside Loading World too!
        UI::registerDefaults(world, findFont(), UI::Themes::ImperialGold(), 42u);

        // Lighting for the 3D loading scene
        auto sun = world.entity("Loading::Sun")
            .set<Component::Transform>(makeTransform({6.f, 10.f, -8.f}))
            .add<Component::TransformGpu>();
        world.entity("Loading::SunLight")
            .child_of(sun)
            .set<Component::Light>({.type = LightType::Point, .color = {1.0f, 0.92f, 0.72f}, .intensity = 220.f, .radius = 40.f});

        // Central rotating golden crystal
        auto crystalRoot = world.entity("Loading::Crystal")
            .set<Component::Transform>(makeTransform({0.f, 0.3f, 0.f}, {1.35f, 1.9f, 1.35f}))
            .add<Component::TransformGpu>()
            .add<LoadingCrystal>();
        world.entity("Loading::CrystalMesh")
            .child_of(crystalRoot)
            .set<Component::Mesh>({.mesh = pyramid, .pipeline = pipe})
            .set<Component::Material>({
                .albedo = {0.96f, 0.78f, 0.28f, 1.0f},
                .ambient = {0.22f, 0.16f, 0.06f, 1.0f},
                .emission = {0.35f, 0.24f, 0.04f, 1.0f},
                .roughness = 0.22f,
                .metallic = 0.85f
            });

        // Orbiting spheres
        for (int i = 0; i < 6; ++i) {
            const float phase = static_cast<float>(i) * (6.2831853f / 6.f);
            auto orb = world.entity()
                .set<Component::Transform>(makeTransform({std::cos(phase) * 2.6f, 0.3f, std::sin(phase) * 2.6f}, glm::vec3(0.28f)))
                .add<Component::TransformGpu>()
                .set<LoadingOrb>({phase, 2.6f, 2.4f});
            world.entity()
                .child_of(orb)
                .set<Component::Mesh>({.mesh = sphere, .pipeline = pipe})
                .set<Component::Material>({
                    .albedo = {0.30f, 0.82f, 1.0f, 1.0f},
                    .ambient = {0.08f, 0.20f, 0.28f, 1.0f},
                    .emission = {0.15f, 0.55f, 0.85f, 1.0f},
                    .roughness = 0.2f,
                    .metallic = 0.4f
                });
        }

        // Loading UI banner at bottom of screen
        auto panel = world.entity("Loading::Panel")
            .set<Component::Transform2D>({.position = {420.f, 690.f}, .positionZ = 20u})
            .add<Component::Transform2DGpu>()
            .set<Component::UIPanel>({.size = {600.f, 110.f}});

        auto label = world.entity("Loading::StatusLabel")
            .child_of(panel)
            .set<Component::Transform2D>({.position = {24.f, 18.f}, .positionZ = 5u})
            .add<Component::Transform2DGpu>()
            .set<Component::UILabel>({
                .text = "LOADING WORLD ACTIVE  |  Uploading Level on Background Worker...",
                .fontSize = 18.f
            });

        auto progressBar = world.entity("Loading::ProgressBar")
            .child_of(panel)
            .set<Component::Transform2D>({.position = {24.f, 60.f}, .positionZ = 5u})
            .add<Component::Transform2DGpu>()
            .set<Component::UIProgressBar>({
                .value = 0.25f,
                .size = {552.f, 24.f},
                .shimmerSpeed = 1.6f,
                .label = "Streaming Assets..."
            });

        world.set<LoadingUiRefs>({progressBar, label, 0.f});

        // Animate the Loading World smoothly (proves Loading ECS + Active Render Thread run independently!)
        world.system<Component::Transform>("LoadingCrystalSpin")
            .with<LoadingCrystal>()
            .each([](flecs::iter& it, size_t, Component::Transform& t) {
                const float dt = it.delta_time();
                t.rotation = glm::normalize(t.rotation * glm::angleAxis(dt * 1.4f, glm::vec3(0.f, 1.f, 0.f)));
            });

        world.system<Component::Transform, LoadingOrb>("LoadingOrbOrbit")
            .each([](flecs::iter& it, size_t, Component::Transform& t, LoadingOrb& orb) {
                orb.phase += it.delta_time() * orb.speed;
                t.position = {
                    std::cos(orb.phase) * orb.radius,
                    0.3f + std::sin(orb.phase * 2.0f) * 0.45f,
                    std::sin(orb.phase) * orb.radius
                };
            });

        world.system("LoadingCameraAndProgress")
            .run([](flecs::iter& it) {
                flecs::world w = it.world();
                auto* refs = w.try_get_mut<LoadingUiRefs>();
                if (refs) {
                    refs->elapsed += it.delta_time();
                    const auto snap = GetLoadingProgress().snapshot();
                    if (refs->progressBar.is_alive()) {
                        if (auto* bar = refs->progressBar.try_get_mut<Component::UIProgressBar>()) {
                            bar->value = snap.isGameReady ? 1.0f : std::max(0.10f, snap.progress01);
                            bar->label = snap.isGameReady ? "GPU Ready - Switching..." : snap.statusText;
                        }
                    }
                }
                const glm::vec3 camPos{0.f, 2.2f, -6.8f};
                GetChannel(w).send(EcsRequest::UpdateCamera{CameraData{
                    .position = camPos,
                    .direction = glm::normalize(glm::vec3(0.f, 0.3f, 0.f) - camPos),
                    .fov = glm::radians(55.f),
                    .nearClip = 0.1f,
                    .farClip = 200.f
                }});
            });
    }
};

// ============================================================================
//  2. Standalone On-the-Fly Module (Imported via DeferWorldAction WITHOUT loading screen!)
// ============================================================================
struct BonusSpinnerTag {};

struct BonusSpinnerModule {
    explicit BonusSpinnerModule(flecs::world& world) {
        using namespace Lu;
        if (world.lookup("::Bonus::Scope").is_valid()) return;

        const flecs::entity pipe = world.lookup("::MeshPipe::Game3D");
        const flecs::entity sphere = Assets::registerShape(world, "Mesh::BonusOrb", Shape::Sphere{});
        auto scope = world.entity("::Bonus::Scope");

        for (int i = 0; i < 4; ++i) {
            const float a = static_cast<float>(i) * 1.5707963f;
            auto root = world.entity()
                .child_of(scope)
                .set<Component::Transform>(makeTransform({std::cos(a) * 3.8f, 2.4f, std::sin(a) * 3.8f}, glm::vec3(0.38f)))
                .add<Component::TransformGpu>()
                .add<BonusSpinnerTag>();
            world.entity()
                .child_of(root)
                .set<Component::Mesh>({.mesh = sphere, .pipeline = pipe})
                .set<Component::Material>({
                    .albedo = {0.15f, 0.95f, 0.45f, 1.0f},
                    .ambient = {0.06f, 0.25f, 0.12f, 1.0f},
                    .emission = {0.10f, 0.70f, 0.30f, 1.0f},
                    .roughness = 0.18f,
                    .metallic = 0.3f
                });
        }

        if (!world.lookup("BonusSpinnerOrbitSys").is_valid()) {
            world.system<Component::Transform>("BonusSpinnerOrbitSys")
                .with<BonusSpinnerTag>()
                .each([](flecs::iter& it, size_t, Component::Transform& t) {
                    const float angle = it.delta_time() * 1.8f;
                    const float c = std::cos(angle), s = std::sin(angle);
                    const float nx = t.position.x * c - t.position.z * s;
                    const float nz = t.position.x * s + t.position.z * c;
                    t.position.x = nx;
                    t.position.z = nz;
                });
        }
    }

    static void unload(flecs::world& world) {
        if (auto scope = world.lookup("Bonus::Scope"); scope.is_valid()) {
            scope.destruct();
        }
        Lu::Assets::unregisterMeshGeometry(world, "Mesh::BonusOrb");
        if (auto mod = world.lookup("Demo29::BonusSpinnerModule"); mod.is_valid()) {
            mod.destruct();
        }
    }
};

// ============================================================================
//  3. Level 1 & Level 2 Modules (Explicitly Unloaded & Swapped)
// ============================================================================
struct LevelPropSpin { float speed{1.0f}; };

struct Level1Module {
    explicit Level1Module(flecs::world& world) {
        using namespace Lu;
        const flecs::entity pipe = world.lookup("::MeshPipe::Game3D");
        const flecs::entity cube = Assets::registerShape(world, "Mesh::Level1Cube", Shape::Cube{});
        const flecs::entity floorMesh = Assets::registerShape(world, "Mesh::Level1Floor", Shape::Cube{});

        auto scope = world.entity("::Level1::Scope");

        // Floor
        auto floorRoot = world.entity("Level1::Floor")
            .child_of(scope)
            .set<Component::Transform>(makeTransform({0.f, -0.5f, 0.f}, {14.f, 0.4f, 14.f}))
            .add<Component::TransformGpu>();
        world.entity()
            .child_of(floorRoot)
            .set<Component::Mesh>({.mesh = floorMesh, .pipeline = pipe})
            .set<Component::Material>({.albedo = {0.14f, 0.24f, 0.38f, 1.0f}, .ambient = {0.06f, 0.10f, 0.16f, 1.0f}, .roughness = 0.7f});

        // Azure monoliths
        for (int i = -1; i <= 1; ++i) {
            auto root = world.entity()
                .child_of(scope)
                .set<Component::Transform>(makeTransform({static_cast<float>(i) * 3.0f, 1.2f, 0.f}, {1.1f, 2.2f, 1.1f}))
                .add<Component::TransformGpu>()
                .set<LevelPropSpin>({0.6f + 0.25f * static_cast<float>(i + 1)});
            world.entity()
                .child_of(root)
                .set<Component::Mesh>({.mesh = cube, .pipeline = pipe})
                .set<Component::Material>({
                    .albedo = {0.22f, 0.62f, 0.96f, 1.0f},
                    .ambient = {0.08f, 0.18f, 0.28f, 1.0f},
                    .roughness = 0.3f,
                    .metallic = 0.5f
                });
        }

        // Cool blue-white light
        auto lightRoot = world.entity("Level1::LightRoot")
            .child_of(scope)
            .set<Component::Transform>(makeTransform({5.f, 9.f, -6.f}))
            .add<Component::TransformGpu>();
        world.entity()
            .child_of(lightRoot)
            .set<Component::Light>({.type = LightType::Point, .color = {0.82f, 0.92f, 1.0f}, .intensity = 240.f, .radius = 45.f});
    }

    static void unload(flecs::world& world) {
        if (auto scope = world.lookup("Level1::Scope"); scope.is_valid()) {
            scope.destruct();
        }
        Lu::Assets::unregisterMeshGeometry(world, "Mesh::Level1Cube");
        Lu::Assets::unregisterMeshGeometry(world, "Mesh::Level1Floor");
        if (auto mod = world.lookup("Demo29::Level1Module"); mod.is_valid()) {
            mod.destruct();
        }
    }
};

struct Level2Module {
    explicit Level2Module(flecs::world& world) {
        using namespace Lu;
        const flecs::entity pipe = world.lookup("::MeshPipe::Game3D");
        const flecs::entity pyramid = Assets::registerShape(world, "Mesh::Level2Pyramid", Shape::Pyramid{});
        const flecs::entity cylinder = Assets::registerShape(world, "Mesh::Level2Cylinder", Shape::Cylinder{});
        const flecs::entity floorMesh = Assets::registerShape(world, "Mesh::Level2Floor", Shape::Cube{});

        auto scope = world.entity("::Level2::Scope");

        // Obsidian floor
        auto floorRoot = world.entity("Level2::Floor")
            .child_of(scope)
            .set<Component::Transform>(makeTransform({0.f, -0.5f, 0.f}, {14.f, 0.4f, 14.f}))
            .add<Component::TransformGpu>();
        world.entity()
            .child_of(floorRoot)
            .set<Component::Mesh>({.mesh = floorMesh, .pipeline = pipe})
            .set<Component::Material>({.albedo = {0.26f, 0.12f, 0.14f, 1.0f}, .ambient = {0.10f, 0.05f, 0.06f, 1.0f}, .roughness = 0.65f});

        // Crimson citadel spire
        auto spire = world.entity("Level2::Spire")
            .child_of(scope)
            .set<Component::Transform>(makeTransform({0.f, 1.8f, 0.f}, {1.8f, 3.2f, 1.8f}))
            .add<Component::TransformGpu>()
            .set<LevelPropSpin>({-0.9f});
        world.entity()
            .child_of(spire)
            .set<Component::Mesh>({.mesh = pyramid, .pipeline = pipe})
            .set<Component::Material>({
                .albedo = {0.92f, 0.22f, 0.24f, 1.0f},
                .ambient = {0.25f, 0.06f, 0.06f, 1.0f},
                .emission = {0.35f, 0.05f, 0.05f, 1.0f},
                .roughness = 0.25f,
                .metallic = 0.65f
            });

        // Flanking pillars
        for (float x : {-3.6f, 3.6f}) {
            auto pillar = world.entity()
                .child_of(scope)
                .set<Component::Transform>(makeTransform({x, 1.2f, 1.0f}, {0.8f, 2.4f, 0.8f}))
                .add<Component::TransformGpu>()
                .set<LevelPropSpin>({1.1f});
            world.entity()
                .child_of(pillar)
                .set<Component::Mesh>({.mesh = cylinder, .pipeline = pipe})
                .set<Component::Material>({
                    .albedo = {0.95f, 0.65f, 0.22f, 1.0f},
                    .ambient = {0.20f, 0.14f, 0.05f, 1.0f},
                    .roughness = 0.3f,
                    .metallic = 0.7f
                });
        }

        // Warm ember light
        auto lightRoot = world.entity("Level2::LightRoot")
            .child_of(scope)
            .set<Component::Transform>(makeTransform({-5.f, 9.f, -6.f}))
            .add<Component::TransformGpu>();
        world.entity()
            .child_of(lightRoot)
            .set<Component::Light>({.type = LightType::Point, .color = {1.0f, 0.72f, 0.55f}, .intensity = 260.f, .radius = 45.f});
    }

    static void unload(flecs::world& world) {
        if (auto scope = world.lookup("Level2::Scope"); scope.is_valid()) {
            scope.destruct();
        }
        Lu::Assets::unregisterMeshGeometry(world, "Mesh::Level2Pyramid");
        Lu::Assets::unregisterMeshGeometry(world, "Mesh::Level2Cylinder");
        Lu::Assets::unregisterMeshGeometry(world, "Mesh::Level2Floor");
        if (auto mod = world.lookup("Demo29::Level2Module"); mod.is_valid()) {
            mod.destruct();
        }
    }
};

// ============================================================================
//  4. Persistent Game Module (Kept Alive Across All Level Transitions!)
// ============================================================================
struct GameSessionState {
    int currentLevel{1};
    int transitionCount{0};
    bool bonusActive{false};
    flecs::entity hudLabel;
};

struct PersistentModule {
    explicit PersistentModule(flecs::world& world) {
        using namespace Lu;

        // Shared 3D PBR pipeline kept across both levels
        Assets::registerMeshPipe(world, GraphicsPipelineConfig{
            .name = "MeshPipe::Game3D",
            .capacity = 2048,
            .vertexShader = "shader/mesh_basic.vert.spv",
            .fragmentShader = "shader/mesh_pbr.frag.spv"
        });

        // Shared UI defaults kept across both levels
        UI::registerDefaults(world, findFont(), UI::Themes::ArcaneObsidian(), 40u);

        auto hudPanel = world.entity("Persistent::HudPanel")
            .set<Component::Transform2D>({.position = {20.f, 20.f}, .positionZ = 20u})
            .add<Component::Transform2DGpu>()
            .set<Component::UIPanel>({.size = {760.f, 64.f}});

        auto hudLabel = world.entity("Persistent::HudLabel")
            .child_of(hudPanel)
            .set<Component::Transform2D>({.position = {18.f, 20.f}, .positionZ = 5u})
            .add<Component::Transform2DGpu>()
            .set<Component::UILabel>({
                .text = "Level 1: Azure Plaza  |  Transitions: 0  |  [TAB] Switch Level  |  [E] Toggle On-The-Fly Module",
                .fontSize = 16.f
            });

        world.set<GameSessionState>({1, 0, false, hudLabel});

        // Shared spin system for level props
        world.system<Component::Transform, const LevelPropSpin>("LevelPropSpinSys")
            .each([](flecs::iter& it, size_t, Component::Transform& t, const LevelPropSpin& spin) {
                t.rotation = glm::normalize(t.rotation * glm::angleAxis(it.delta_time() * spin.speed, glm::vec3(0.f, 1.f, 0.f)));
            });

        // Game camera + hotkey controller
        world.system<const Component::InputState>("PersistentController")
            .each([](flecs::iter& it, size_t, const Component::InputState& input) {
                flecs::world w = it.world();

                // Update 3D Game camera
                const glm::vec3 camPos{0.f, 4.6f, -10.5f};
                GetChannel(w).send(EcsRequest::UpdateCamera{CameraData{
                    .position = camPos,
                    .direction = glm::normalize(glm::vec3(0.f, 1.0f, 0.f) - camPos),
                    .fov = glm::radians(55.f),
                    .nearClip = 0.1f,
                    .farClip = 300.f
                }});

                auto* session = w.try_get_mut<GameSessionState>();
                if (!session) return;

                // [TAB] Explicit Level Transition through Loading World (1.5s min display so you can watch it!)
                if (input.wasKeyPressedThisFrame(KeyCode::keyTab)) {
                    const int nextLevel = (session->currentLevel == 1) ? 2 : 1;
                    RequestLevelTransition(w, [nextLevel](flecs::world& gw) {
                        GetLoadingProgress().set(0.25f, "Unloading previous level...");
                        // Explicitly unload the old level (keeping PersistentModule untouched!)
                        if (nextLevel == 2) {
                            Level1Module::unload(gw);
                            Physics::pruneDeadState(gw);
                            GetLoadingProgress().set(0.65f, "Importing Level 2: Crimson Citadel...");
                            gw.import<Level2Module>();
                        } else {
                            Level2Module::unload(gw);
                            Physics::pruneDeadState(gw);
                            GetLoadingProgress().set(0.65f, "Importing Level 1: Azure Plaza...");
                            gw.import<Level1Module>();
                        }
                        GetLoadingProgress().set(0.90f, "Uploading assets to GPU...");

                        if (auto* s = gw.try_get_mut<GameSessionState>()) {
                            s->currentLevel = nextLevel;
                            s->transitionCount += 1;
                            if (s->hudLabel.is_alive()) {
                                if (auto* lbl = s->hudLabel.try_get_mut<Component::UILabel>()) {
                                    lbl->text = (nextLevel == 1 ? "Level 1: Azure Plaza" : "Level 2: Crimson Citadel")
                                        + std::string("  |  Transitions: ") + std::to_string(s->transitionCount)
                                        + "  |  [TAB] Switch Level  |  [E] Toggle On-The-Fly Module";
                                }
                            }
                        }
                    }, LevelTransitionOptions{.autoSwitchToGame = true, .minDisplaySeconds = 1.5f});
                }

                // [E] Standalone DeferWorldAction WITHOUT a loading screen (import/unload BonusSpinnerModule on the fly!)
                if (input.wasKeyPressedThisFrame(KeyCode::keyE)) {
                    const bool enableBonus = !session->bonusActive;
                    session->bonusActive = enableBonus;
                    DeferWorldAction(w, [enableBonus](flecs::world& gw) {
                        if (enableBonus) {
                            gw.import<BonusSpinnerModule>();
                        } else {
                            BonusSpinnerModule::unload(gw);
                        }
                    });
                }
            });
    }
};

} // namespace Demo29

// Pure minimal main() — zero App::register* calls, 100% EcsRequest-driven!
int main() {
    Lu::App("LuEngine - Phase 6 Level Transition Demo (main29)", false, 1440, 860)
        .importModule<Demo29::PersistentModule>()
        .importModule<Demo29::Level1Module>()
        .importLoadingModule<Demo29::LoadingScreenModule>()
        .run();
    return 0;
}
