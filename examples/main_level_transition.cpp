#include "App.hpp"
#include "Allocator.hpp"
#include "Instance.hpp"
#include "Shape.hpp"
#include "CharacterCamera.hpp"
#include "CharacterCapsule.hpp"
#include "UITheme.hpp"
#include "UIThemeModule.hpp"
#include "UIPanel.hpp"
#include "UILabel.hpp"
#include "UIButton.hpp"
#include "UIGauge.hpp"
#include "component/AnimationStateMachine.hpp"
#include "component/InputState.hpp"
#include "component/Light.hpp"
#include "component/Material.hpp"
#include "component/Mesh.hpp"
#include "component/Skeleton.hpp"
#include "component/Transform.hpp"
#include "component/Transform2D.hpp"
#include "component/Transform2DGpu.hpp"
#include "component/TransformGpu.hpp"

#include <atomic>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace Demo {

static std::atomic<bool> gManualContinueMode{false};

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

// ============================================================================
//  Shared Persistent Tags & Session State
// ============================================================================
struct HeroTag {};

struct PortalDoor {
    glm::vec3 center{0.f};
    float triggerRadius{1.85f};
    int targetLevel{2};
};

struct SessionState {
    int currentLevel{1};
    int transitionCount{0};
    bool dynamicWaveActive{false};
    flecs::entity hero{};
    flecs::entity hudLabel{};
    flecs::entity switchButton{};
    flecs::entity waveButton{};
    float hudRefreshTimer{0.0f};
    float portalCooldown{1.0f};
};

// Teleports the persistent player cleanly to a new level's spawn point
// without destroying or recreating the player entity or its skeleton/capsule.
static void teleportPlayer(flecs::world& world, const glm::vec3& spawnPos, float yaw = 0.0f) {
    auto* session = world.try_get_mut<SessionState>();
    if (!session || !session->hero.is_alive()) return;
    session->portalCooldown = 1.5f;

    if (auto* t = session->hero.try_get_mut<Lu::Component::Transform>()) {
        t->position = spawnPos;
        t->rotation = glm::angleAxis(yaw, glm::vec3(0.f, 1.f, 0.f));
        session->hero.modified<Lu::Component::Transform>();
    }
    if (auto* cap = session->hero.try_get_mut<Lu::Component::CharacterCapsule>()) {
        cap->yaw = yaw;
        cap->verticalSpeed = 0.0f;
        cap->moveSpeed = 0.0f;
        cap->stop();
        cap->teleport(spawnPos);
    }
}

static void refreshHud(flecs::world& world) {
    auto* session = world.try_get<SessionState>();
    if (!session || !session->hudLabel.is_alive()) return;
    const std::string levelName = (session->currentLevel == 1)
        ? "L1: Courtyard"
        : "L2: Sponza";
    const std::string modeStr = gManualContinueMode.load(std::memory_order_relaxed) ? "Manual[M]" : "Auto[M]";
    const std::string waveStr = session->dynamicWaveActive ? "ON" : "OFF";
    const auto vram = Lu::Core::getVramStats();
    const double vramMb = static_cast<double>(vram.allocationBytes) / (1024.0 * 1024.0);
    const uint64_t vkErrs = Lu::Core::validationErrorCount.load(std::memory_order_relaxed);

    char buf[256];
    std::snprintf(buf, sizeof(buf),
        "%s | Swaps:%d | Wave:%s | %s | VRAM:%.0fMB (%u) | VK Err:%llu",
        levelName.c_str(), session->transitionCount, waveStr.c_str(),
        modeStr.c_str(), vramMb, vram.allocationCount,
        static_cast<unsigned long long>(vkErrs));

    if (auto* lbl = session->hudLabel.try_get_mut<Lu::Component::UILabel>()) {
        if (lbl->text != buf) {
            lbl->text = buf;
            session->hudLabel.modified<Lu::Component::UILabel>();
        }
    }
}

// Forward declarations for explicit level transitions & on-the-fly dynamic wave
struct Level1Module;
struct Level2Module;
struct EnemySpawningModule;
static void triggerLevelTransition(flecs::world& world);
static void toggleDynamicWave(flecs::world& world);

// ============================================================================
//  1. Loading World Module (Phase 9.2: 3D Skinned King + Live Progress + Manual Continue)
// ============================================================================
struct LoadingShowcaseTag {};
struct LoadingOrbitOrb { float phase{0.f}; float radius{2.4f}; float height{1.1f}; float speed{1.8f}; };

struct LoadingUiRefs {
    flecs::entity king{};
    flecs::entity statusLabel{};
    flecs::entity progressBar{};
    flecs::entity continueBtn{};
    Lu::Core::StateId idleState{0};
    Lu::Core::StateId waveState{0};
    bool playedReadyWave{false};
};

struct LoadingScreenModule {
    explicit LoadingScreenModule(flecs::world& world) {
        using namespace Lu;

        // Register 3D PBR + Skinned pipelines inside Loading World via EcsRequest
        const flecs::entity meshPipe = Assets::registerMeshPipe(world, GraphicsPipelineConfig{
            .name = "MeshPipe::Loading3D",
            .capacity = 256,
            .vertexShader = "shader/mesh_basic.vert.spv",
            .fragmentShader = "shader/mesh_pbr.frag.spv"
        });
        Assets::registerSkeletonPipe(world, GraphicsPipelineConfig{
            .name = "SkeletonPipe::LoadingSkinned",
            .capacity = 2048,
            .vertexShader = "shader/skeleton_basic.vert.spv",
            .fragmentShader = "shader/skeleton_pbr.frag.spv"
        });

        const flecs::entity cubeMesh = Assets::registerShape(world, "Mesh::LoadingPedestal", Shape::Cube{});
        const flecs::entity orbMesh  = Assets::registerShape(world, "Mesh::LoadingOrb", Shape::Sphere{});

        // Load skinned King character into Loading World's own AnimationLibrary + RenderScene
        constexpr const char* kKingModel = "LoadingKing";
        Assets::loadSkeletonModel(
            world, kKingModel, "asset/king/King.gltf",
            "Skeleton::", "SkeletonPipe::LoadingSkinned", 30.0f);

        AnimationGraphBuilder("LoadingKingGraph", kKingModel)
            .clip("Idle", "Idle_Sword", /*looping=*/true)
            .clip("Wave", "Wave", /*looping=*/false)
            .start("Idle")
            .build();

        const auto probe = Component::AnimationStateMachine::create("LoadingKingGraph");
        const Core::StateId idleState = probe.findState("Idle");
        const Core::StateId waveState = probe.findState("Wave");

        // Full SDF UI defaults inside Loading World (ImperialGold theme)
        UI::registerDefaults(world, findFont(), UI::Themes::ImperialGold(), 40u);

        // 3-point studio lighting for the loading showcase (calibrated to mesh_pbr.frag attenuation)
        auto keyLight = world.entity("::Loading::KeyLight")
            .set<Component::Transform>(makeTransform({4.5f, 6.5f, -5.5f}))
            .add<Component::TransformGpu>();
        world.entity().child_of(keyLight)
            .set<Component::Light>({.type = LightType::Point, .color = {1.0f, 0.92f, 0.78f}, .intensity = 6.5f, .radius = 28.f});

        auto rimLight = world.entity("::Loading::RimLight")
            .set<Component::Transform>(makeTransform({-4.5f, 4.5f, 4.5f}))
            .add<Component::TransformGpu>();
        world.entity().child_of(rimLight)
            .set<Component::Light>({.type = LightType::Point, .color = {0.35f, 0.72f, 1.0f}, .intensity = 5.0f, .radius = 25.f});

        auto fillLight = world.entity("::Loading::FillLight")
            .set<Component::Transform>(makeTransform({0.f, 2.5f, -6.5f}))
            .add<Component::TransformGpu>();
        world.entity().child_of(fillLight)
            .set<Component::Light>({.type = LightType::Point, .color = {0.85f, 0.75f, 0.55f}, .intensity = 2.5f, .radius = 20.f});

        // Pedestal under the King
        auto pedestal = world.entity("::Loading::Pedestal")
            .set<Component::Transform>(makeTransform({0.f, -0.25f, 0.f}, {2.6f, 0.5f, 2.6f}))
            .add<Component::TransformGpu>();
        world.entity().child_of(pedestal)
            .set<Component::Mesh>({.mesh = cubeMesh, .pipeline = meshPipe})
            .set<Component::Material>({
                .albedo = {0.16f, 0.14f, 0.12f, 1.f},
                .ambient = {0.06f, 0.05f, 0.04f, 1.f},
                .roughness = 0.35f,
                .metallic = 0.7f
            });

        // Rotating skinned King showcase character
        const flecs::entity kingPrefab = world.lookup("::Skeleton::LoadingKing");
        const flecs::entity king = world.entity("::Loading::King")
            .is_a(kingPrefab)
            .add<LoadingShowcaseTag>()
            .set<Component::Transform>(makeTransform({0.f, 0.0f, 0.f}))
            .set<Component::MeshTransform>(Component::MeshTransform(
                glm::vec3(0.0f, 0.0f, 0.0f),
                glm::radians(180.0f), glm::vec3(0.f, 1.f, 0.f),
                glm::vec3(0.75f)))
            .set<Component::AnimationStateMachine>(Component::AnimationStateMachine::create("LoadingKingGraph"));

        // Orbiting golden accent orbs
        for (int i = 0; i < 6; ++i) {
            const float phase = static_cast<float>(i) * (6.2831853f / 6.f);
            auto orb = world.entity()
                .set<Component::Transform>(makeTransform({std::cos(phase) * 2.4f, 1.1f, std::sin(phase) * 2.4f}, glm::vec3(0.18f)))
                .add<Component::TransformGpu>()
                .set<LoadingOrbitOrb>({phase, 2.4f, 1.1f, 1.8f});
            world.entity().child_of(orb)
                .set<Component::Mesh>({.mesh = orbMesh, .pipeline = meshPipe})
                .set<Component::Material>({
                    .albedo = {0.98f, 0.80f, 0.28f, 1.f},
                    .ambient = {0.22f, 0.16f, 0.05f, 1.f},
                    .emission = {0.55f, 0.38f, 0.08f, 1.f},
                    .roughness = 0.2f,
                    .metallic = 0.9f
                });
        }

        // Loading UI banner at bottom of screen
        auto panel = world.entity("::Loading::Panel")
            .set<Component::Transform2D>({.position = {260.f, 560.f}, .positionZ = 20u})
            .add<Component::Transform2DGpu>()
            .set<Component::UIPanel>({.size = {760.f, 118.f}});

        auto statusLabel = world.entity("::Loading::StatusLabel")
            .child_of(panel)
            .set<Component::Transform2D>({.position = {24.f, 18.f}, .positionZ = 5u})
            .add<Component::Transform2DGpu>()
            .set<Component::UILabel>({.text = "Loading...", .fontSize = 18.f});

        auto progressBar = world.entity("::Loading::ProgressBar")
            .child_of(panel)
            .set<Component::Transform2D>({.position = {24.f, 60.f}, .positionZ = 5u})
            .add<Component::Transform2DGpu>()
            .set<Component::UIProgressBar>({
                .value = 0.05f,
                .size = {540.f, 30.f},
                .valueSmoothTime = 0.08f,
                .trailSmoothTime = 0.35f,
                .shimmerSpeed = 1.8f,
                .label = "Loading..."
            });

        auto continueBtn = world.entity("::Loading::ContinueButton")
            .child_of(panel)
            .set<Component::Transform2D>({.position = {582.f, 54.f}, .positionZ = 6u})
            .add<Component::Transform2DGpu>()
            .set<Component::UIButton>({
                .text = "Continue",
                .fontSize = 15.f,
                .variant = Component::UIButtonVariant::Primary,
                .hotkeyText = "SPACE",
                .size = {154.f, 42.f},
                .onClicked = [](flecs::entity) {
                    if (Lu::IsLevelLoadReady()) {
                        Lu::FinishLevelTransition();
                    }
                }
            });

        world.set<LoadingUiRefs>({king, statusLabel, progressBar, continueBtn, idleState, waveState, false});

        // Smooth turntable spin for the King
        world.system<Component::Transform>("LoadingKingSpin")
            .with<LoadingShowcaseTag>()
            .each([](flecs::iter& it, size_t, Component::Transform& t) {
                const float dt = it.delta_time();
                t.rotation = glm::normalize(t.rotation * glm::angleAxis(dt * 0.65f, glm::vec3(0.f, 1.f, 0.f)));
            });

        // Orbiting orbs animation
        world.system<Component::Transform, LoadingOrbitOrb>("LoadingOrbOrbit")
            .each([](flecs::iter& it, size_t, Component::Transform& t, LoadingOrbitOrb& orb) {
                orb.phase += it.delta_time() * orb.speed;
                t.position = {
                    std::cos(orb.phase) * orb.radius,
                    orb.height + std::sin(orb.phase * 2.0f) * 0.35f,
                    std::sin(orb.phase) * orb.radius
                };
            });

        // Live progress sync + manual continue (SPACE) + camera
        world.system<const Component::InputState>("LoadingProgressAndInput")
            .each([](flecs::iter& it, size_t, const Component::InputState& input) {
                flecs::world w = it.world();
                const auto snap = GetLoadingProgress().snapshot();
                const bool manualMode = gManualContinueMode.load(std::memory_order_relaxed);

                if (auto* refs = w.try_get_mut<LoadingUiRefs>()) {
                    // Starting a fresh transition: snap progress bar + trail back to 0 immediately
                    if (!snap.isGameReady && refs->playedReadyWave) {
                        refs->playedReadyWave = false;
                        if (refs->progressBar.is_alive()) {
                            if (auto* st = refs->progressBar.try_get_mut<Component::UIProgressBarState>()) {
                                st->displayedValue = 0.0f;
                                st->trailValue = 0.0f;
                                st->appliedValue = -1.0f;
                                st->appliedTrail = -1.0f;
                            }
                        }
                    } else if (snap.isGameReady && !refs->playedReadyWave && refs->king.is_alive()) {
                        refs->playedReadyWave = true;
                        if (auto* anim = refs->king.try_get_mut<Component::AnimationStateMachine>()) {
                            anim->crossFade(refs->waveState, 0.15f);
                        }
                    } else if (refs->playedReadyWave && refs->king.is_alive()) {
                        if (auto* anim = refs->king.try_get_mut<Component::AnimationStateMachine>()) {
                            if (anim->activeState() == refs->waveState && anim->isFinished(refs->waveState)) {
                                anim->crossFade(refs->idleState, 0.25f);
                            }
                        }
                    }

                    if (refs->statusLabel.is_alive()) {
                        if (auto* lbl = refs->statusLabel.try_get_mut<Component::UILabel>()) {
                            const std::string text = snap.isGameReady
                                ? (manualMode ? "GPU Ready  |  Press SPACE or click Continue to enter level"
                                              : "GPU Ready  |  Entering Level...")
                                : snap.statusText;
                            if (lbl->text != text) {
                                lbl->text = text;
                                refs->statusLabel.modified<Component::UILabel>();
                            }
                        }
                    }
                    if (refs->progressBar.is_alive()) {
                        if (auto* bar = refs->progressBar.try_get_mut<Component::UIProgressBar>()) {
                            bar->value = snap.isGameReady ? 1.0f : std::max(0.08f, snap.progress01);
                            bar->label = snap.isGameReady
                                ? (manualMode ? "Ready - Press SPACE" : "GPU Ready")
                                : snap.statusText;
                        }
                    }
                }

                // Allow SPACE to enter level immediately once GPU is ready
                if (snap.isGameReady && input.wasKeyPressedThisFrame(KeyCode::keySpace)) {
                    FinishLevelTransition();
                }

                const glm::vec3 camPos{0.f, 1.9f, -5.4f};
                GetChannel(w).send(EcsRequest::UpdateCamera{CameraData{
                    .position = camPos,
                    .direction = glm::normalize(glm::vec3(0.f, 1.05f, 0.f) - camPos),
                    .fov = glm::radians(48.f),
                    .nearClip = 0.1f,
                    .farClip = 200.f
                }});
            });
    }
};

// Helper spawning a framed glowing walk-through portal archway with a PortalDoor trigger.
static void spawnPortalDoor(
    flecs::world& world,
    Lu::LevelScope& scope,
    flecs::entity cubeMesh,
    flecs::entity meshPipe,
    flecs::entity frameTex,
    const glm::vec3& centerPos,
    float yawRadians,
    const glm::vec3& glowColor,
    int targetLevel) {
    using namespace Lu;
    const glm::quat rot = glm::angleAxis(yawRadians, glm::vec3(0.f, 1.f, 0.f));
    auto toWorld = [&](const glm::vec3& local) {
        return centerPos + (rot * local);
    };

    auto spawnFramePart = [&](const glm::vec3& localPos, const glm::vec3& scale) {
        auto ent = scope.entity(world)
            .set<Component::Transform>(makeTransform(toWorld(localPos), scale, rot))
            .add<Component::TransformGpu>();
        Component::Material mat{};
        if (frameTex.is_valid()) mat.textures[0] = frameTex;
        mat.albedo = {0.72f, 0.64f, 0.46f, 1.f};
        mat.ambient = {0.06f, 0.05f, 0.04f, 1.f};
        mat.roughness = 0.45f;
        mat.metallic = 0.55f;
        scope.entity(world).child_of(ent)
            .set<Component::Mesh>({.mesh = cubeMesh, .pipeline = meshPipe})
            .set<Component::Material>(mat);
    };

    // Left pillar, right pillar, top archway lintel
    spawnFramePart({-1.55f, 1.85f, 0.f}, {0.55f, 3.7f, 0.65f});
    spawnFramePart({ 1.55f, 1.85f, 0.f}, {0.55f, 3.7f, 0.65f});
    spawnFramePart({ 0.00f, 3.85f, 0.f}, {3.80f, 0.55f, 0.75f});

    // Glowing portal core slab (walk-through, no collider) + calibrated portal glow light
    auto core = scope.entity(world)
        .set<Component::Transform>(makeTransform(toWorld({0.f, 1.80f, 0.f}), {2.55f, 3.55f, 0.14f}, rot))
        .add<Component::TransformGpu>()
        .set<PortalDoor>({centerPos, 1.85f, targetLevel});
    scope.entity(world).child_of(core)
        .set<Component::Mesh>({.mesh = cubeMesh, .pipeline = meshPipe})
        .set<Component::Material>({
            .albedo    = glm::vec4(glowColor * 0.4f, 1.f),
            .ambient   = glm::vec4(glowColor * 0.15f, 1.f),
            .emission  = glm::vec4(glowColor * 0.85f, 1.f),
            .roughness = 0.15f,
            .metallic  = 0.2f
        });

    auto glowLight = scope.entity(world)
        .set<Component::Transform>(makeTransform(toWorld({0.f, 2.2f, -1.2f})))
        .add<Component::TransformGpu>();
    scope.entity(world).child_of(glowLight)
        .set<Component::Light>({
            .type      = LightType::Point,
            .color     = glowColor,
            .intensity = 3.5f,
            .radius    = 14.f
        });
}

// ============================================================================
//  2. Level 1: Courtyard Arena (Phase 9.3: PBR Textures, Physics, NavMesh & AI Patrol)
// ============================================================================
struct WizardPatrolRoute {
    std::vector<glm::vec3> waypoints;
    size_t currentIndex{0};
    float pauseTimer{0.f};
};

struct Level1WizardTag {
    Lu::Core::StateId idleState{0};
    Lu::Core::StateId walkState{0};
    Lu::Core::StateId castState{0};
};

struct Level1Module {
    static Lu::Assets::AssetScope& assets() {
        static Lu::Assets::AssetScope scope;
        return scope;
    }

    explicit Level1Module(flecs::world& world) {
        using namespace Lu;
        LevelScope scope(world, "Level1::Scope");

        const flecs::entity pipe = world.lookup("::MeshPipe::Game3D");
        const flecs::entity cube = assets().registerShape(
            world, "Mesh::Level1Cube",
            Shape::Cube{.halfSize = glm::vec3(0.5f), .offset = glm::vec3(0.f), .color = glm::vec4(1.f)},
            /*keepForNav=*/true);
        const flecs::entity streetTex = assets().registerTexture(world, "Tex::Level1Street", "asset/texture/street.png");
        const flecs::entity brickTex  = assets().registerTexture(world, "Tex::Level1Bricks", "asset/texture/bricks.png");

        // Recast/Detour NavMesh for Courtyard Arena
        auto nav = scope.entity(world, "NavMesh").set<Component::NavMesh>({
            .agentRadius     = 0.40f,
            .agentHeight     = 1.80f,
            .maxSlopeDegrees = 45.0f,
            .maxClimb        = 0.40f,
            .cellSize        = 0.25f,
            .cellHeight      = 0.15f,
            .tileSize        = 0,
            .maxAgents       = 32,
            .asyncBake       = false
        });

        auto spawnBox = [&](const char* name, const glm::vec3& pos, const glm::vec3& size,
                            flecs::entity tex, const glm::vec4& tint, bool walkable) {
            auto root = scope.entity(world, name)
                .set<Component::Transform>(makeTransform(pos, size))
                .add<Component::TransformGpu>()
                .set<Component::RigidBodyDesc>({
                    .shape       = Component::ShapeKind::Box,
                    .kind        = Component::BodyKind::Static,
                    .halfExtents = size * 0.5f,
                    .layer       = Layers::STATIC_ENVIRONMENT
                });
            auto meshEnt = scope.entity(world)
                .child_of(root)
                .set<Component::Mesh>({.mesh = cube, .pipeline = pipe})
                .set<Component::Material>({
                    .textures  = {tex},
                    .albedo    = tint,
                    .ambient   = glm::vec4(glm::vec3(tint) * 0.08f, 1.f),
                    .roughness = 0.78f
                });
            if (walkable) {
                meshEnt.set<Component::NavSurface>({.geometry = cube, .area = NavArea::Walkable})
                    .add<Component::NavMemberOf>(nav);
            }
            return root;
        };

        // Courtyard floor (40x40) + perimeter walls + tactical cover pillars
        spawnBox("Floor", {0.f, -0.5f, 0.f}, {40.f, 1.f, 40.f}, streetTex, {0.85f, 0.88f, 0.94f, 1.f}, true);
        spawnBox("WallNorth", {0.f, 1.8f,  20.f}, {40.f, 3.6f, 1.2f}, brickTex, {0.88f, 0.82f, 0.78f, 1.f}, false);
        spawnBox("WallSouth", {0.f, 1.8f, -20.f}, {40.f, 3.6f, 1.2f}, brickTex, {0.88f, 0.82f, 0.78f, 1.f}, false);
        spawnBox("WallEast",  { 20.f, 1.8f, 0.f}, {1.2f, 3.6f, 40.f}, brickTex, {0.88f, 0.82f, 0.78f, 1.f}, false);
        spawnBox("WallWest",  {-20.f, 1.8f, 0.f}, {1.2f, 3.6f, 40.f}, brickTex, {0.88f, 0.82f, 0.78f, 1.f}, false);

        // Interior courtyard pillars & low walls (carved out of NavMesh automatically)
        spawnBox("PillarNW", {-8.f, 1.6f,  8.f}, {2.4f, 3.2f, 2.4f}, brickTex, {0.85f, 0.80f, 0.76f, 1.f}, true);
        spawnBox("PillarNE", { 8.f, 1.6f,  8.f}, {2.4f, 3.2f, 2.4f}, brickTex, {0.85f, 0.80f, 0.76f, 1.f}, true);
        spawnBox("PillarSW", {-8.f, 1.6f, -8.f}, {2.4f, 3.2f, 2.4f}, brickTex, {0.85f, 0.80f, 0.76f, 1.f}, true);
        spawnBox("PillarSE", { 8.f, 1.6f, -8.f}, {2.4f, 3.2f, 2.4f}, brickTex, {0.85f, 0.80f, 0.76f, 1.f}, true);

        // Dynamic pushable Jolt physics crates
        for (int i = 0; i < 8; ++i) {
            const float angle = static_cast<float>(i) * (6.2831853f / 8.f);
            const glm::vec3 pos{std::cos(angle) * 5.2f, 1.2f + (i % 2) * 0.8f, std::sin(angle) * 5.2f};
            auto crate = scope.entity(world)
                .set<Component::Transform>(makeTransform(pos, glm::vec3(0.95f)))
                .add<Component::TransformGpu>()
                .set<Component::RigidBodyDesc>({
                    .shape       = Component::ShapeKind::Box,
                    .kind        = Component::BodyKind::Dynamic,
                    .halfExtents = glm::vec3(0.475f),
                    .mass        = 25.f,
                    .friction    = 0.6f,
                    .restitution = 0.15f,
                    .layer       = Layers::DYNAMIC_ENVIRONMENT
                });
            scope.entity(world)
                .child_of(crate)
                .set<Component::Mesh>({.mesh = cube, .pipeline = pipe})
                .set<Component::Material>({
                    .textures  = {brickTex},
                    .albedo    = {0.92f, 0.72f, 0.45f, 1.f},
                    .ambient   = {0.20f, 0.14f, 0.08f, 1.f},
                    .roughness = 0.65f
                });
        }

        // Lighting: calibrated directional sun + two warm courtyard torch lights (no white blowout)
        const glm::quat sunRot = glm::angleAxis((0.8f - 3.1415926f) * 0.5f, glm::vec3(1.f, 0.f, 0.f));
        auto sun = scope.entity(world, "Sun")
            .set<Component::Transform>(makeTransform({0.f, 30.f, 0.f}, glm::vec3(1.f), sunRot))
            .add<Component::TransformGpu>();
        scope.entity(world)
            .child_of(sun)
            .set<Component::Light>({
                .type      = LightType::Directional,
                .color     = {1.0f, 0.95f, 0.85f},
                .intensity = 1.25f,
                .radius    = 150.f
            });

        for (const glm::vec3& lp : {glm::vec3(-10.f, 5.f, 0.f), glm::vec3(10.f, 5.f, 0.f)}) {
            auto torch = scope.entity(world)
                .set<Component::Transform>(makeTransform(lp))
                .add<Component::TransformGpu>();
            scope.entity(world)
                .child_of(torch)
                .set<Component::Light>({
                    .type      = LightType::Point,
                    .color     = {1.0f, 0.78f, 0.45f},
                    .intensity = 4.5f,
                    .radius    = 26.f
                });
        }

        // Walk-through Portal Door on the North side of the Courtyard -> Level 2 (Sponza Atrium)
        spawnPortalDoor(
            world, scope, cube, pipe, brickTex,
            {0.f, 0.f, 16.5f}, 0.0f, {0.22f, 0.78f, 1.0f}, /*targetLevel=*/2);

        // ---- Patrolling Skinned AI Guards (NavAgent + AIBrain) ----
        constexpr const char* kGuardModel = "Level1Guard";
        assets().loadSkeletonModel(
            world, kGuardModel, "asset/king/King.gltf",
            "Skeleton::", "SkeletonPipe::GameSkinned", 30.0f);

        if (Core::GetAnimationLibrary(world).findGraph("Level1GuardAnim") == UINT32_MAX) {
            AnimationGraphBuilder("Level1GuardAnim", kGuardModel)
                .clip("Idle",  "Idle_Sword",  /*looping=*/true)
                .clip("Walk",  "Walk",        /*looping=*/true)
                .clip("Slash", "Sword_Slash", /*looping=*/false)
                .start("Idle")
                .build();
        }

        const auto guardProbe = Component::AnimationStateMachine::create("Level1GuardAnim");
        const Core::StateId guardIdle  = guardProbe.findState("Idle");
        const Core::StateId guardWalk  = guardProbe.findState("Walk");
        const Core::StateId guardSlash = guardProbe.findState("Slash");

        // Register Level-1-specific AI patrol graph (unregistered in Level1Module::unload)
        const std::string_view kPauseKey = "pauseTimer";
        AIGraphBuilder("Level1PatrolAI")
            .state<AIState::Patrol>("Patrol")
                .onEnter([](flecs::entity e, Component::AIBlackboard&) {
                    if (auto* route = e.try_get_mut<WizardPatrolRoute>(); route && !route->waypoints.empty()) {
                        AI::moveToPoint(e, route->waypoints[route->currentIndex], 2.8f, 0.7f);
                    }
                })
                .onUpdate([](flecs::entity e, Component::AIBlackboard&, float) {
                    if (!e.has<Component::NavMoving>()) {
                        if (auto* route = e.try_get_mut<WizardPatrolRoute>(); route && !route->waypoints.empty()) {
                            AI::moveToPoint(e, route->waypoints[route->currentIndex], 2.8f, 0.7f);
                        }
                    }
                })
                .onEvent<Component::NavArrived>([kPauseKey](flecs::entity e, Component::AIBlackboard& bb) {
                    if (auto* route = e.try_get_mut<WizardPatrolRoute>(); route && !route->waypoints.empty()) {
                        route->currentIndex = (route->currentIndex + 1) % route->waypoints.size();
                    }
                    bb.setFloat(kPauseKey, 0.0f);
                    if (auto* brain = e.try_get_mut<Component::AIBrain>()) {
                        brain->requestState("Idle");
                    }
                })
            .state<AIState::Idle>("Idle")
                .onEnter([kPauseKey](flecs::entity e, Component::AIBlackboard& bb) {
                    bb.setFloat(kPauseKey, 0.0f);
                    if (auto* anim = e.try_get_mut<Component::AnimationStateMachine>()) {
                        if (const auto* tag = e.try_get<Level1WizardTag>()) {
                            anim->crossFade(tag->castState, 0.15f);
                        }
                    }
                })
                .onUpdate([kPauseKey](flecs::entity, Component::AIBlackboard& bb, float dt) {
                    bb.setFloat(kPauseKey, bb.getFloat(kPauseKey, 0.0f) + dt);
                })
            .transition("Idle", "Patrol")
                .when([kPauseKey](flecs::entity, const Component::AIBlackboard& bb) {
                    return bb.getFloat(kPauseKey, 0.0f) >= 2.0f;
                })
                .utility([](flecs::entity, const Component::AIBlackboard&) { return 1.0f; })
            .start("Patrol")
            .build();

        const flecs::entity guardPrefab = world.lookup("::Skeleton::Level1Guard");
        const std::vector<std::vector<glm::vec3>> routes = {
            {{-13.f, 0.f, -13.f}, { 13.f, 0.f, -13.f}, { 13.f, 0.f,  13.f}, {-13.f, 0.f,  13.f}},
            {{ 13.f, 0.f,  13.f}, {-13.f, 0.f,  13.f}, {-13.f, 0.f, -13.f}, { 13.f, 0.f, -13.f}},
            {{  0.f, 0.f,  13.f}, { 13.f, 0.f,   0.f}, {  0.f, 0.f, -13.f}, {-13.f, 0.f,   0.f}}
        };

        for (size_t i = 0; i < routes.size(); ++i) {
            scope.entity(world)
                .is_a(guardPrefab)
                .set<Level1WizardTag>({guardIdle, guardWalk, guardSlash})
                .set<Component::Transform>(makeTransform(routes[i][0]))
                .set<Component::MeshTransform>(Component::MeshTransform(
                    glm::vec3(0.f, 0.f, 0.f),
                    glm::radians(180.f), glm::vec3(0.f, 1.f, 0.f),
                    glm::vec3(0.65f)))
                .set<Component::AnimationStateMachine>(Component::AnimationStateMachine::create("Level1GuardAnim"))
                .set<Component::NavAgent>({
                    .radius           = 0.40f,
                    .height           = 1.80f,
                    .maxSpeed         = 2.8f,
                    .maxAcceleration  = 10.0f,
                    .turnSpeed        = 6.0f,
                    .stoppingDistance = 0.7f,
                    .locomotion       = NavLocomotion::DirectTransform
                })
                .add<Component::NavMemberOf>(nav)
                .set<WizardPatrolRoute>({routes[i], 1, 0.f})
                .set<Component::AIBlackboard>({})
                .set<Component::AIBrain>(Component::AIBrain::create("Level1PatrolAI", 0.1f, static_cast<float>(i) * 0.03f));
        }

        // Level-scoped animation sync system (automatically torn down by UnloadModuleScope!)
        world.system<const Level1WizardTag, Component::AnimationStateMachine>("Level1WizardAnimSync")
            .each([](flecs::entity e, const Level1WizardTag& tag, Component::AnimationStateMachine& anim) {
                const bool moving = e.has<Component::NavMoving>();
                if (moving) {
                    if (anim.activeState() != tag.walkState) {
                        anim.crossFade(tag.walkState, 0.18f);
                    }
                } else if (anim.activeState() == tag.walkState ||
                           (anim.activeState() == tag.castState && anim.isFinished(tag.castState))) {
                    anim.crossFade(tag.idleState, 0.2f);
                }
            });

        // First startup: spawn in courtyard center facing the North portal.
        // Returning from Level 2: emerge right in front of the Level 1 portal facing into the courtyard!
        const bool returningFromPortal =
            (world.try_get<SessionState>() && world.try_get<SessionState>()->transitionCount > 0);
        if (returningFromPortal) {
            teleportPlayer(world, {0.f, 1.2f, 13.8f}, 3.1415926f);
        } else {
            teleportPlayer(world, {0.f, 1.2f, 0.f}, 0.0f);
        }
    }

    static void unload(flecs::world& world) {
        Lu::Navigation::clearAll(world);
        Lu::LevelScope::destroy(world, "Level1::Scope");
        assets().unloadAll(world);
        Lu::Core::GetAILibrary().unregisterGraph("Level1PatrolAI");
        Lu::Physics::pruneDeadState(world);
        Lu::UnloadModuleScope(world, "Demo::Level1Module");
    }
};

// ============================================================================
//  3. Level 2: Heavy Sponza Atrium (Phase 9.4: Real Multi-Stage GPU Streaming)
// ============================================================================
struct Level2Module {
    static Lu::Assets::AssetScope& assets() {
        static Lu::Assets::AssetScope scope;
        return scope;
    }

    explicit Level2Module(flecs::world& world) {
        using namespace Lu;
        LevelScope scope(world, "Level2::Scope");

        GetLoadingProgress().set(0.30f, "Registering Sponza PBR pipeline...");
        assets().registerMeshPipe(world, GraphicsPipelineConfig{
            .name           = "MeshPipe::Sponza",
            .capacity       = 1024,
            .vertexShader   = "shader/mesh_basic.vert.spv",
            .fragmentShader = "shader/mesh_pbr.frag.spv",
            .cullMode       = VK_CULL_MODE_NONE
        });

        GetLoadingProgress().set(0.40f, "Loading Sponza GLB (meshes & textures)...");
        const flecs::entity sponzaPrefab = assets().loadModel(
            world,
            "Sponza",
            "asset/sponza/source/scene.glb",
            "Model::",
            "MeshPipe::Sponza",
            /*keepForNav=*/false);

        GetLoadingProgress().set(0.75f, "Spawning Sponza Atrium & Physics Bounds...");
        scope.entity(world, "SponzaInstance")
            .is_a(sponzaPrefab)
            .set<Component::Transform>(makeTransform(glm::vec3(0.f), glm::vec3(2.0f)));

        // Invisible static Jolt floor & atrium NavSurface so the persistent player walks cleanly on Sponza's floor
        const flecs::entity navCube = assets().registerShape(
            world, "Mesh::Level2NavFloor",
            Shape::Cube{.halfSize = glm::vec3(0.5f), .offset = glm::vec3(0.f), .color = glm::vec4(1.f)},
            /*keepForNav=*/true);

        auto nav = scope.entity(world, "NavMesh").set<Component::NavMesh>({
            .agentRadius     = 0.40f,
            .agentHeight     = 1.80f,
            .maxSlopeDegrees = 45.0f,
            .maxClimb        = 0.40f,
            .cellSize        = 0.30f,
            .cellHeight      = 0.15f,
            .tileSize        = 0,
            .maxAgents       = 32,
            .asyncBake       = false
        });

        auto floorCollider = scope.entity(world, "AtriumFloorCollider")
            .set<Component::Transform>(makeTransform({0.f, -0.5f, 0.f}, {56.f, 1.f, 32.f}))
            .add<Component::TransformGpu>()
            .set<Component::RigidBodyDesc>({
                .shape       = Component::ShapeKind::Box,
                .kind        = Component::BodyKind::Static,
                .halfExtents = {28.f, 0.5f, 16.f},
                .layer       = Layers::STATIC_ENVIRONMENT
            })
            .set<Component::NavSurface>({.geometry = navCube, .area = NavArea::Walkable})
            .add<Component::NavMemberOf>(nav);
        (void)floorCollider;

        // Atmospheric Atrium Lighting (physically calibrated for mesh_pbr.frag — rich contrast, zero blowout)
        const glm::quat sunRot = glm::angleAxis((0.85f - 3.1415926f) * 0.5f, glm::vec3(1.f, 0.f, 0.f));
        auto sun = scope.entity(world, "SponzaSun")
            .set<Component::Transform>(makeTransform({0.f, 50.f, 0.f}, glm::vec3(1.f), sunRot))
            .add<Component::TransformGpu>();
        scope.entity(world)
            .child_of(sun)
            .set<Component::Light>({
                .type      = LightType::Directional,
                .color     = {1.0f, 0.90f, 0.76f},
                .intensity = 1.35f,
                .radius    = 200.f
            });

        auto warmLight = scope.entity(world, "SponzaWarmLight")
            .set<Component::Transform>(makeTransform({-8.f, 6.5f, 0.f}))
            .add<Component::TransformGpu>();
        scope.entity(world)
            .child_of(warmLight)
            .set<Component::Light>({
                .type      = LightType::Point,
                .color     = {1.0f, 0.78f, 0.52f},
                .intensity = 6.0f,
                .radius    = 40.f
            });

        auto coolLight = scope.entity(world, "SponzaCoolLight")
            .set<Component::Transform>(makeTransform({8.f, 6.5f, 0.f}))
            .add<Component::TransformGpu>();
        scope.entity(world)
            .child_of(coolLight)
            .set<Component::Light>({
                .type      = LightType::Point,
                .color     = {0.65f, 0.82f, 1.0f},
                .intensity = 4.5f,
                .radius    = 40.f
            });

        // Walk-through Return Portal Door in the center of Sponza; player emerges right in front of it!
        const flecs::entity gamePipe = world.lookup("::MeshPipe::Game3D");
        spawnPortalDoor(
            world, scope, navCube, gamePipe, flecs::entity{},
            {0.f, 0.f, 0.f}, 1.5707963f, {1.0f, 0.78f, 0.24f}, /*targetLevel=*/1);

        // Emerge 2.6m in front of the Sponza portal (just outside the 1.85m trigger radius) facing into the atrium
        teleportPlayer(world, {2.6f, 1.2f, 0.f}, 1.5707963f);
    }

    static void unload(flecs::world& world) {
        Lu::Navigation::clearAll(world);
        Lu::LevelScope::destroy(world, "Level2::Scope");
        assets().unloadAll(world);
        Lu::Physics::pruneDeadState(world);
        Lu::UnloadModuleScope(world, "Demo::Level2Module");
    }
};

// ============================================================================
//  4. On-the-Fly Dynamic Module (Phase 9.5: Imported/Unloaded via DeferWorldAction
//     during active gameplay with ZERO loading screen and ZERO frame hitch!)
// ============================================================================
struct DynamicDrone {
    float phase{0.f};
    float radius{3.4f};
    float height{2.2f};
    float speed{2.4f};
};

struct EnemySpawningModule {
    static Lu::Assets::AssetScope& assets() {
        static Lu::Assets::AssetScope scope;
        return scope;
    }

    static Lu::Core::TextureCpu makeEnergyTexture() {
        constexpr uint32_t kSize = 64;
        auto pixels = std::shared_ptr<uint8_t[]>(new uint8_t[kSize * kSize * 4]);
        for (uint32_t y = 0; y < kSize; ++y) {
            for (uint32_t x = 0; x < kSize; ++x) {
                const bool hi = (((x / 8) + (y / 8)) % 2) == 0;
                const size_t idx = (static_cast<size_t>(y) * kSize + x) * 4;
                pixels[idx + 0] = hi ? 40  : 140;
                pixels[idx + 1] = hi ? 255 : 40;
                pixels[idx + 2] = hi ? 160 : 240;
                pixels[idx + 3] = 255;
            }
        }
        Lu::Core::TextureCpu tex(kSize, kSize, std::move(pixels));
        tex.vkFormat = VK_FORMAT_R8G8B8A8_SRGB;
        return tex;
    }

    explicit EnemySpawningModule(flecs::world& world) {
        using namespace Lu;
        LevelScope scope(world, "DynamicWave::Scope");

        const flecs::entity pipe = world.lookup("::MeshPipe::Game3D");
        const flecs::entity pyramid = assets().registerShape(world, "Mesh::DynamicDronePyramid", Shape::Pyramid{});
        const flecs::entity sphere  = assets().registerShape(world, "Mesh::DynamicDroneCore", Shape::Sphere{});
        const flecs::entity energyTex = assets().registerTexture(world, "Tex::DynamicEnergy", makeEnergyTexture());

        glm::vec3 anchor{0.f, 0.f, 0.f};
        if (const auto* s = world.try_get<SessionState>(); s && s->hero.is_alive()) {
            if (const auto* t = s->hero.try_get<Component::Transform>()) {
                anchor = t->position;
            }
        }

        // Floating beacon light above the wave
        auto beacon = scope.entity(world, "WaveBeacon")
            .set<Component::Transform>(makeTransform(anchor + glm::vec3(0.f, 4.2f, 0.f), glm::vec3(0.45f)))
            .add<Component::TransformGpu>()
            .set<DynamicDrone>({0.f, 0.f, 4.2f, 3.0f});
        scope.entity(world).child_of(beacon)
            .set<Component::Mesh>({.mesh = sphere, .pipeline = pipe})
            .set<Component::Material>({
                .textures  = {energyTex},
                .albedo    = {0.3f, 1.0f, 0.7f, 1.f},
                .emission  = {0.25f, 0.95f, 0.55f, 1.f},
                .roughness = 0.15f,
                .metallic  = 0.8f
            });
        scope.entity(world).child_of(beacon)
            .set<Component::Light>({
                .type      = LightType::Point,
                .color     = {0.25f, 1.0f, 0.65f},
                .intensity = 3.5f,
                .radius    = 16.f
            });

        // 6 orbiting sentinel drones spawned dynamically around the player
        for (int i = 0; i < 6; ++i) {
            const float phase = static_cast<float>(i) * (6.2831853f / 6.f);
            const glm::vec3 pos = anchor + glm::vec3(std::cos(phase) * 3.4f, 2.2f, std::sin(phase) * 3.4f);
            auto drone = scope.entity(world)
                .set<Component::Transform>(makeTransform(pos, {0.42f, 0.72f, 0.42f}))
                .add<Component::TransformGpu>()
                .set<DynamicDrone>({phase, 3.4f, 2.2f, 2.4f});
            scope.entity(world).child_of(drone)
                .set<Component::Mesh>({.mesh = pyramid, .pipeline = pipe})
                .set<Component::Material>({
                    .textures  = {energyTex},
                    .albedo    = {1.0f, 1.0f, 1.0f, 1.f},
                    .ambient   = {0.10f, 0.28f, 0.18f, 1.f},
                    .emission  = {0.12f, 0.45f, 0.25f, 1.f},
                    .roughness = 0.22f,
                    .metallic  = 0.75f
                });
        }

        // Module-scoped animation system (automatically destroyed by UnloadModuleScope!)
        world.system<Component::Transform, DynamicDrone>("DynamicWaveMotion")
            .each([](flecs::iter& it, size_t, Component::Transform& t, DynamicDrone& d) {
                const float dt = it.delta_time();
                d.phase += dt * d.speed;
                glm::vec3 center{0.f, 0.f, 0.f};
                if (const auto* s = it.world().try_get<SessionState>(); s && s->hero.is_alive()) {
                    if (const auto* ht = s->hero.try_get<Component::Transform>()) {
                        center = ht->position;
                    }
                }
                if (d.radius > 0.01f) {
                    t.position = center + glm::vec3(
                        std::cos(d.phase) * d.radius,
                        d.height + std::sin(d.phase * 2.0f) * 0.45f,
                        std::sin(d.phase) * d.radius);
                } else {
                    t.position = center + glm::vec3(0.f, d.height + std::sin(d.phase) * 0.25f, 0.f);
                }
                t.rotation = glm::normalize(t.rotation * glm::angleAxis(dt * 3.0f, glm::vec3(0.f, 1.f, 0.f)));
            });
    }

    static void unload(flecs::world& world) {
        Lu::LevelScope::destroy(world, "DynamicWave::Scope");
        assets().unloadAll(world);
        Lu::UnloadModuleScope(world, "Demo::EnemySpawningModule");
    }
};

static void toggleDynamicWave(flecs::world& world) {
    auto* session = world.try_get_mut<SessionState>();
    if (!session) return;
    const bool enable = !session->dynamicWaveActive;
    session->dynamicWaveActive = enable;

    // Standalone DeferWorldAction — imports/unloads EnemySpawningModule on the fly
    // with ZERO loading screen transition!
    Lu::DeferWorldAction(world, [enable](flecs::world& gw) {
        if (enable) {
            gw.import<EnemySpawningModule>();
        } else {
            EnemySpawningModule::unload(gw);
        }
        refreshHud(gw);
    });
}

static void triggerLevelTransition(flecs::world& world) {
    auto* session = world.try_get<SessionState>();
    if (!session) return;
    if (Lu::GetRenderMode().load(std::memory_order_acquire) == Lu::RenderMode::Loading) return;

    const int nextLevel = (session->currentLevel == 1) ? 2 : 1;
    const bool manualContinue = gManualContinueMode.load(std::memory_order_relaxed);
    Lu::LevelTransitionOptions opts{};
    opts.autoSwitchToGame = !manualContinue;
    opts.minDisplaySeconds = manualContinue ? 0.0f : 1.4f;

    Lu::RequestLevelTransition(world, [nextLevel](flecs::world& gw) {
        Lu::GetLoadingProgress().set(0.15f, "Unloading previous level...");
        if (nextLevel == 2) {
            Level1Module::unload(gw);
            gw.import<Level2Module>();
            Lu::GetLoadingProgress().set(0.90f, "Uploading Sponza assets to GPU...");
        } else {
            Level2Module::unload(gw);
            Lu::GetLoadingProgress().set(0.55f, "Importing Level 1: Courtyard Arena...");
            gw.import<Level1Module>();
            Lu::GetLoadingProgress().set(0.90f, "Uploading Courtyard assets to GPU...");
        }

        if (auto* s = gw.try_get_mut<SessionState>()) {
            s->currentLevel = nextLevel;
            s->transitionCount += 1;
        }
        refreshHud(gw);
    }, opts);
}

// ============================================================================
//  3. Persistent Game Module (Kept Alive Across All Level Transitions!)
// ============================================================================
struct PersistentModule {
    explicit PersistentModule(flecs::world& world) {
        using namespace Lu;

        world.import<Module::CharacterCamera>();
        world.import<Module::CharacterCapsuleModule>();

        // Shared 3D PBR & Skinned pipelines kept across all levels
        Assets::registerMeshPipe(world, GraphicsPipelineConfig{
            .name = "MeshPipe::Game3D",
            .capacity = 4096,
            .vertexShader = "shader/mesh_basic.vert.spv",
            .fragmentShader = "shader/mesh_pbr.frag.spv"
        });
        Assets::registerSkeletonPipe(world, GraphicsPipelineConfig{
            .name = "SkeletonPipe::GameSkinned",
            .capacity = 4096,
            .vertexShader = "shader/skeleton_basic.vert.spv",
            .fragmentShader = "shader/skeleton_pbr.frag.spv"
        });

        // Shared SDF UI defaults kept across all levels
        UI::registerDefaults(world, findFont(), UI::Themes::ArcaneObsidian(), 40u);

        // Persistent player model & animation graph
        constexpr const char* kHeroModel = "PlayerAdventurer";
        Assets::loadSkeletonModel(
            world, kHeroModel, "asset/adventurer/Adventurer.gltf",
            "Skeleton::", "SkeletonPipe::GameSkinned", 30.0f);

        auto& animLib = Core::GetAnimationLibrary(world);
        animLib.createMaskFromNode("Hero::UpperBody", kHeroModel, "Torso");

        AnimationGraphBuilder("HeroGraph", kHeroModel)
            .clip("Idle", "Idle")
            .clip("Walk", "Walk")
            .clip("Run",  "Run")
            .blend1D("Locomotion", "speed", {{"Idle", 0.0f}, {"Walk", 0.5f}, {"Run", 1.0f}})
            .clip("Wave", "Wave", /*looping=*/false)
            .layer("Interaction", "Wave", "Locomotion", "Hero::UpperBody",
                   /*blendIn=*/0.1f, /*blendOut=*/0.15f, /*onFinish=*/"Locomotion")
            .start("Locomotion")
            .build();

        // Persistent Hero entity
        const flecs::entity heroPrefab = world.lookup("::Skeleton::PlayerAdventurer");
        const flecs::entity hero = world.entity("::Persistent::Hero")
            .is_a(heroPrefab)
            .add<HeroTag>()
            .set<Component::Transform>(makeTransform({0.f, 1.2f, 0.f}))
            .set<Component::MeshTransform>(Component::MeshTransform(
                glm::vec3(0.0f, 0.0f, 0.0f),
                glm::radians(180.0f), glm::vec3(0.f, 1.f, 0.f),
                glm::vec3(0.6f)))
            .set<Component::AnimationStateMachine>(Component::AnimationStateMachine::create("HeroGraph"))
            .set<Component::CharacterCapsule>({.radius = 0.35f, .halfHeight = 0.55f})
            .add<Component::PhysicsFocus>();

        // Persistent 3rd-person orbit camera following Hero
        world.entity("::Persistent::Camera")
            .set<Component::CharacterCamera>({
                .target = hero,
                .yaw = 0.0f,
                .pitch = 0.18f,
                .distance = 7.5f,
                .farClip = 350.f,
                .targetOffset = glm::vec3(0.f, 0.9f, 0.f)
            })
            .set<Component::Transform>({});

        // Persistent top HUD bar with clickable buttons
        auto hudPanel = world.entity("::Persistent::HudPanel")
            .set<Component::Transform2D>({.position = {16.f, 16.f}, .positionZ = 20u})
            .add<Component::Transform2DGpu>()
            .set<Component::UIPanel>({.size = {1248.f, 64.f}});

        auto hudLabel = world.entity("::Persistent::HudLabel")
            .child_of(hudPanel)
            .set<Component::Transform2D>({.position = {18.f, 20.f}, .positionZ = 5u})
            .add<Component::Transform2DGpu>()
            .set<Component::UILabel>({
                .text = "Level 1: Courtyard Arena  |  Transitions: 0  |  WASD Move  |  Shift Run  |  Space Jump  |  RMB Orbit",
                .fontSize = 15.f
            });

        auto switchBtn = world.entity("::Persistent::SwitchLevelButton")
            .child_of(hudPanel)
            .set<Component::Transform2D>({.position = {880.f, 11.f}, .positionZ = 6u})
            .add<Component::Transform2DGpu>()
            .set<Component::UIButton>({
                .text = "Switch Level",
                .fontSize = 15.f,
                .variant = Component::UIButtonVariant::Primary,
                .hotkeyText = "TAB",
                .size = {170.f, 42.f},
                .onClicked = [](flecs::entity e) {
                    flecs::world w = e.world();
                    triggerLevelTransition(w);
                }
            });

        auto waveBtn = world.entity("::Persistent::DynamicWaveButton")
            .child_of(hudPanel)
            .set<Component::Transform2D>({.position = {1062.f, 11.f}, .positionZ = 6u})
            .add<Component::Transform2DGpu>()
            .set<Component::UIButton>({
                .text = "Dynamic Wave",
                .fontSize = 15.f,
                .variant = Component::UIButtonVariant::Secondary,
                .hotkeyText = "E",
                .size = {170.f, 42.f},
                .onClicked = [](flecs::entity e) {
                    flecs::world w = e.world();
                    toggleDynamicWave(w);
                }
            });

        world.set<SessionState>({1, 0, false, hero, hudLabel, switchBtn, waveBtn});

        // Persistent Hero locomotion + wave animation controller
        const auto probe = Component::AnimationStateMachine::create("HeroGraph");
        const Core::ParamId speedParam = probe.findParam("speed");
        const Core::StateId waveState = probe.findState("Interaction");

        const flecs::entity prePhysics = world.lookup("PrePhysics");
        world.system<Component::CharacterCapsule, Component::AnimationStateMachine, const Component::InputState>("PersistentHeroController")
            .with<HeroTag>()
            .kind(prePhysics)
            .each([speedParam, waveState](flecs::iter& it, size_t,
                                          Component::CharacterCapsule& capsule,
                                          Component::AnimationStateMachine& anim,
                                          const Component::InputState& input) {
                const float dt = it.delta_time() > 0.0f ? it.delta_time() : (1.0f / 60.0f);
                if (input.isKeyDown(KeyCode::keyA)) capsule.turn(2.5f * dt);
                if (input.isKeyDown(KeyCode::keyD)) capsule.turn(-2.5f * dt);

                if (input.isKeyDown(KeyCode::keyW)) capsule.moveForward(input.isKeyDown(KeyCode::keyShift));
                else capsule.stop();

                if (input.wasKeyPressedThisFrame(KeyCode::keySpace)) capsule.jump();

                const float walk = capsule.maxWalkSpeed;
                const float run = capsule.maxRunSpeed;
                const float s = capsule.moveSpeed;
                anim.setParam(speedParam, s <= walk ? 0.5f * s / walk : 0.5f + 0.5f * (s - walk) / (run - walk));

                if (input.wasKeyPressedThisFrame(KeyCode::keyF) && anim.activeState() != waveState) {
                    anim.setState(waveState);
                }
            });

        // Persistent hotkey controller (Tab = switch level, M = auto/manual continue, E = on-the-fly wave)
        // + periodic live VRAM & Vulkan validation HUD telemetry refresh
        world.system<const Component::InputState>("PersistentHotkeyAndTelemetry")
            .each([](flecs::iter& it, size_t, const Component::InputState& input) {
                flecs::world w = it.world();
                if (input.wasKeyPressedThisFrame(KeyCode::keyTab)) {
                    triggerLevelTransition(w);
                }
                if (input.wasKeyPressedThisFrame(KeyCode::keyM)) {
                    const bool prev = gManualContinueMode.load(std::memory_order_relaxed);
                    gManualContinueMode.store(!prev, std::memory_order_relaxed);
                    refreshHud(w);
                }
                if (input.wasKeyPressedThisFrame(KeyCode::keyE)) {
                    toggleDynamicWave(w);
                }
                if (auto* s = w.try_get_mut<SessionState>()) {
                    if (s->portalCooldown > 0.0f) {
                        s->portalCooldown = std::max(0.0f, s->portalCooldown - it.delta_time());
                    }
                    s->hudRefreshTimer += it.delta_time();
                    if (s->hudRefreshTimer >= 0.5f) {
                        s->hudRefreshTimer = 0.0f;
                        refreshHud(w);
                    }
                }
            });

        // Walk-through Portal Door trigger system: walking into a level's doorway triggers transition
        world.system<const PortalDoor>("PortalDoorTriggerSystem")
            .each([](flecs::iter& it, size_t, const PortalDoor& portal) {
                flecs::world w = it.world();
                auto* s = w.try_get_mut<SessionState>();
                if (!s || s->portalCooldown > 0.0f || !s->hero.is_alive()) return;
                if (s->currentLevel == portal.targetLevel) return;
                const auto* heroT = s->hero.try_get<Component::Transform>();
                if (!heroT) return;

                const glm::vec2 delta{heroT->position.x - portal.center.x, heroT->position.z - portal.center.z};
                if (glm::length(delta) <= portal.triggerRadius) {
                    s->portalCooldown = 1.5f;
                    triggerLevelTransition(w);
                }
            });
    }
};

} // namespace Demo

int main() {
    Lu::App("LuEngine — Level Transition Showcase", false, 1280, 720)
        .threads(4)
        .importModule<Demo::PersistentModule>()
        .importModule<Demo::Level1Module>()
        .importLoadingModule<Demo::LoadingScreenModule>()
        .run();
    return 0;
}
