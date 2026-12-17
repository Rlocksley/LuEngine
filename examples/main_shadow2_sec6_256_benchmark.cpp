#include "App.hpp"
#include "Shape.hpp"
#include "ShadowPackage.hpp"
#include "LightPackage.hpp"
#include "component/Transform.hpp"
#include "component/TransformGpu.hpp"
#include "component/Static.hpp"
#include "component/Mesh.hpp"
#include "component/Material.hpp"
#include "component/Light.hpp"
#include "component/InputState.hpp"
#include "FlyingCamera.hpp"
#include "ClickBox2D.hpp"

#include "shadow_demo/PointLightDemoState.hpp"
#include "shadow_demo/PointLightDemoTelemetry.hpp"
#include "shadow_demo/PointLightDemoHud.hpp"

#include <cmath>
#include <iostream>
#include <string>

namespace Shadow2Sec6Demo {

static glm::vec3 torchPalette(uint32_t idx) {
    const glm::vec3 kColors[8] = {
        {1.00f, 0.62f, 0.24f}, // Warm Torch
        {0.32f, 0.80f, 1.00f}, // Arcane Cyan
        {1.00f, 0.42f, 0.30f}, // Ember Orange
        {0.40f, 0.95f, 0.56f}, // Emerald
        {0.98f, 0.86f, 0.36f}, // Lantern Gold
        {0.78f, 0.46f, 1.00f}, // Mystic Violet
        {1.00f, 0.52f, 0.72f}, // Rose Brazier
        {0.56f, 0.90f, 0.96f}  // Frost Crystal
    };
    return kColors[idx % 8u];
}

struct Benchmark256Module {
    explicit Benchmark256Module(flecs::world& world) {
        world.component<ControlState>();
        world.set<ControlState>({});
        applyShadowControlsToEngine(world.get<ControlState>());

        world.import<Lu::Module::FlyingCamera>();

        // Camera starts inside room (1, 1) looking diagonally through doorways across the hall.
        world.entity("Flying Camera")
            .set(Lu::Component::FlyingCamera{
                .position = glm::vec3(-18.0f, 4.5f, -18.0f),
                .angle = Lu::Component::FlyingCamera::lookAt(
                    glm::vec3(-18.0f, 4.5f, -18.0f),
                    glm::vec3(15.0f, 2.5f, 15.0f)),
                .speed = 18.0f,
                .rotationSpeed = 0.004f,
                .fov = glm::radians(60.0f),
                .nearClip = 0.1f,
                .farClip = 260.0f
            })
            .add<Lu::Component::Transform>();

        const auto cubeMesh = world.lookup("Mesh::Cube");
        const auto cylMesh = world.lookup("Mesh::Cylinder");
        const auto sphereMesh = world.lookup("Mesh::Sphere");
        const auto pbrPipe = world.lookup("MeshPipe::PBR");

        auto spawnStaticBox = [&](glm::vec3 pos, glm::vec3 scale, glm::vec4 albedo,
                                  float roughness = 0.84f, float metallic = 0.05f, bool castShadows = true) {
            auto t = world.entity()
                .add<Lu::Component::Static>()
                .set<Lu::Component::Transform>({pos, 0.0f, glm::vec3(0.0f, 1.0f, 0.0f), scale})
                .add<Lu::Component::TransformGpu>();

            world.entity()
                .set(flecs::Parent{t})
                .set(Lu::Component::Mesh{.mesh = cubeMesh, .pipeline = pbrPipe, .castShadows = castShadows})
                .set(Lu::Component::Material{
                    .albedo = albedo,
                    .ambient = glm::vec4(0.010f, 0.012f, 0.018f, 1.0f),
                    .roughness = roughness,
                    .metallic = metallic
                });
        };

        // --- 1. Architectural Multi-Room Hall (120m x 120m, 4x4 rooms separated by occluding walls) ---
        const float arenaHalf = 60.0f;
        const float roomSize = 30.0f;
        const float wallHeight = 9.0f;
        const float wallThick = 1.4f;
        const float doorwayWidth = 7.5f;

        // Ground floor
        spawnStaticBox(glm::vec3(0.0f, -0.5f, 0.0f), glm::vec3(arenaHalf * 2.0f + 8.0f, 1.0f, arenaHalf * 2.0f + 8.0f),
                       glm::vec4(0.32f, 0.34f, 0.38f, 1.0f), 0.88f, 0.05f, false);

        // Outer perimeter walls
        const glm::vec4 outerWallCol(0.38f, 0.40f, 0.44f, 1.0f);
        spawnStaticBox(glm::vec3(0.0f, wallHeight * 0.5f, -arenaHalf), glm::vec3(arenaHalf * 2.0f, wallHeight, wallThick), outerWallCol);
        spawnStaticBox(glm::vec3(0.0f, wallHeight * 0.5f,  arenaHalf), glm::vec3(arenaHalf * 2.0f, wallHeight, wallThick), outerWallCol);
        spawnStaticBox(glm::vec3(-arenaHalf, wallHeight * 0.5f, 0.0f), glm::vec3(wallThick, wallHeight, arenaHalf * 2.0f), outerWallCol);
        spawnStaticBox(glm::vec3( arenaHalf, wallHeight * 0.5f, 0.0f), glm::vec3(wallThick, wallHeight, arenaHalf * 2.0f), outerWallCol);

        // Interior occluding walls along X = -30, 0, +30 and Z = -30, 0, +30 with wide archways.
        const glm::vec4 innerWallCol(0.46f, 0.44f, 0.42f, 1.0f);
        const float segHalfSpan = (roomSize - doorwayWidth) * 0.5f;
        const float lintelHeight = 2.6f;

        for (int wi = -1; wi <= 1; ++wi) {
            const float wx = static_cast<float>(wi) * roomSize;
            for (int rz = 0; rz < 4; ++rz) {
                const float zMin = -arenaHalf + static_cast<float>(rz) * roomSize;
                const float zMid = zMin + roomSize * 0.5f;
                spawnStaticBox(glm::vec3(wx, wallHeight * 0.5f, zMin + segHalfSpan * 0.5f),
                               glm::vec3(wallThick, wallHeight, segHalfSpan), innerWallCol);
                spawnStaticBox(glm::vec3(wx, wallHeight * 0.5f, zMin + roomSize - segHalfSpan * 0.5f),
                               glm::vec3(wallThick, wallHeight, segHalfSpan), innerWallCol);
                spawnStaticBox(glm::vec3(wx, wallHeight - lintelHeight * 0.5f, zMid),
                               glm::vec3(wallThick, lintelHeight, doorwayWidth), innerWallCol);
            }
        }

        for (int wzIdx = -1; wzIdx <= 1; ++wzIdx) {
            const float wz = static_cast<float>(wzIdx) * roomSize;
            for (int rx = 0; rx < 4; ++rx) {
                const float xMin = -arenaHalf + static_cast<float>(rx) * roomSize;
                const float xMid = xMin + roomSize * 0.5f;
                spawnStaticBox(glm::vec3(xMin + segHalfSpan * 0.5f, wallHeight * 0.5f, wz),
                               glm::vec3(segHalfSpan, wallHeight, wallThick), innerWallCol);
                spawnStaticBox(glm::vec3(xMin + roomSize - segHalfSpan * 0.5f, wallHeight * 0.5f, wz),
                               glm::vec3(segHalfSpan, wallHeight, wallThick), innerWallCol);
                spawnStaticBox(glm::vec3(xMid, wallHeight - lintelHeight * 0.5f, wz),
                               glm::vec3(doorwayWidth, lintelHeight, wallThick), innerWallCol);
            }
        }

        // Pillars and central crate stacks inside each of the 16 rooms.
        const glm::vec4 pillarCol(0.62f, 0.59f, 0.54f, 1.0f);
        const glm::vec4 crateCol(0.64f, 0.45f, 0.30f, 1.0f);
        for (int rx = 0; rx < 4; ++rx) {
            for (int rz = 0; rz < 4; ++rz) {
                const float cx = -arenaHalf + (static_cast<float>(rx) + 0.5f) * roomSize;
                const float cz = -arenaHalf + (static_cast<float>(rz) + 0.5f) * roomSize;

                const float pOff = 7.5f;
                for (int px = -1; px <= 1; px += 2) {
                    for (int pz = -1; pz <= 1; pz += 2) {
                        auto p = world.entity()
                            .add<Lu::Component::Static>()
                            .set<Lu::Component::Transform>({glm::vec3(cx + px * pOff, 3.5f, cz + pz * pOff), 0.0f, glm::vec3(0.0f, 1.0f, 0.0f), glm::vec3(1.15f, 7.0f, 1.15f)})
                            .add<Lu::Component::TransformGpu>();

                        world.entity()
                            .set(flecs::Parent{p})
                            .set(Lu::Component::Mesh{.mesh = cylMesh, .pipeline = pbrPipe, .castShadows = true})
                            .set(Lu::Component::Material{
                                .albedo = pillarCol,
                                .ambient = glm::vec4(0.010f, 0.012f, 0.018f, 1.0f),
                                .roughness = 0.72f,
                                .metallic = 0.08f
                            });
                    }
                }
                spawnStaticBox(glm::vec3(cx, 1.0f, cz), glm::vec3(2.4f, 2.0f, 2.4f), crateCol, 0.8f, 0.05f);
                spawnStaticBox(glm::vec3(cx + 0.5f, 2.6f, cz - 0.3f), glm::vec3(1.2f, 1.2f, 1.2f), crateCol * 0.9f, 0.78f, 0.05f);
            }
        }

        // --- 2. Dim Moonlight Directional Light ---
        const glm::vec3 moonDir = glm::normalize(glm::vec3(-0.35f, -0.85f, -0.38f));
        Lu::Component::Transform moonTr{};
        moonTr.rotation = glm::quatLookAt(moonDir, glm::vec3(0.0f, 1.0f, 0.0f));
        auto moonRoot = world.entity("MoonLight")
            .add<Lu::Component::Static>()
            .set<Lu::Component::Transform>(moonTr)
            .add<Lu::Component::TransformGpu>();

        auto moonLightEnt = world.entity()
            .set(flecs::Parent{moonRoot})
            .add<Lu::Component::Static>()
            .set(Lu::Component::Light{
                .type = Lu::LightType::Directional,
                .color = glm::vec3(0.55f, 0.65f, 0.85f),
                .intensity = 0.35f,
                .castShadows = true
            })
            .set(Lu::Component::ShadowSettings{
                .sourceRadius = 0.025f,
                .normalBias = 1.1f,
                .depthBias = 0.0005f,
                .maxShadowDistance = 120.0f
            });

        if (auto* ctrl = world.try_get_mut<ControlState>()) {
            ctrl->moonLightEntity = moonLightEnt;
        }

        // --- 3. 256 Shadow-Casting Point Lights (224 Static Cached + 32 Dynamic Orbiting) ---
        constexpr uint32_t kGridSide = 16u;
        constexpr uint32_t kTotalLights = kGridSide * kGridSide; // 256
        const float span = 108.0f;
        const float step = span / static_cast<float>(kGridSide - 1u);
        const float halfSpan = span * 0.5f;

        uint32_t staticCount = 0u;
        uint32_t dynamicCount = 0u;

        for (uint32_t gz = 0u; gz < kGridSide; ++gz) {
            for (uint32_t gx = 0u; gx < kGridSide; ++gx) {
                const uint32_t idx = gz * kGridSide + gx;
                const bool isDynamic = ((idx % 8u) == 0u);

                float x = -halfSpan + static_cast<float>(gx) * step;
                float z = -halfSpan + static_cast<float>(gz) * step;
                const float wallClearance = isDynamic ? 4.0f : 2.1f;
                for (float w : {-60.0f, -30.0f, 0.0f, 30.0f, 60.0f}) {
                    if (std::abs(x - w) < wallClearance) x = w + (x >= w ? wallClearance : -wallClearance);
                    if (std::abs(z - w) < wallClearance) z = w + (z >= w ? wallClearance : -wallClearance);
                }
                if (isDynamic) {
                    // Keep dynamic light orbits strictly clear of room pillars (cx +/- 7.5, cz +/- 7.5).
                    const float roomCx = std::floor((x + arenaHalf) / roomSize) * roomSize - arenaHalf + roomSize * 0.5f;
                    const float roomCz = std::floor((z + arenaHalf) / roomSize) * roomSize - arenaHalf + roomSize * 0.5f;
                    for (int px = -1; px <= 1; px += 2) {
                        for (int pz = -1; pz <= 1; pz += 2) {
                            const float pilX = roomCx + static_cast<float>(px) * 7.5f;
                            const float pilZ = roomCz + static_cast<float>(pz) * 7.5f;
                            const float dx = x - pilX;
                            const float dz = z - pilZ;
                            const float d2 = dx * dx + dz * dz;
                            constexpr float kMinPillarDist = 3.4f;
                            if (d2 < kMinPillarDist * kMinPillarDist) {
                                const float d = std::sqrt(std::max(d2, 1e-4f));
                                x = pilX + (dx / d) * kMinPillarDist;
                                z = pilZ + (dz / d) * kMinPillarDist;
                            }
                        }
                    }
                }
                const float y = isDynamic ? 3.6f : (2.6f + static_cast<float>((gx + gz) % 3u) * 0.85f);
                const glm::vec3 col = torchPalette(idx);

                auto root = world.entity()
                    .set<Lu::Component::Transform>({glm::vec3(x, y, z), 0.0f, glm::vec3(0.0f, 1.0f, 0.0f), glm::vec3(isDynamic ? 0.28f : 0.22f)})
                    .add<Lu::Component::TransformGpu>();

                if (isDynamic) {
                    ++dynamicCount;
                    root.set<DynamicLightAnim>({
                        .center = glm::vec3(x, y, z),
                        .radiusX = 2.0f,
                        .radiusZ = 2.0f,
                        .bobAmp = 0.40f,
                        .speed = 0.85f + 0.12f * static_cast<float>(dynamicCount % 5u),
                        .phase = static_cast<float>(idx) * 0.618f
                    });
                } else {
                    ++staticCount;
                    root.add<Lu::Component::Static>();
                }

                auto bulb = world.entity()
                    .set(flecs::Parent{root})
                    .set(Lu::Component::Mesh{.mesh = sphereMesh, .pipeline = pbrPipe, .castShadows = false})
                    .set(Lu::Component::Material{
                        .albedo = glm::vec4(col, 1.0f),
                        .emission = glm::vec4(col * (isDynamic ? 5.5f : 3.8f), 1.0f),
                        .roughness = 0.12f,
                        .metallic = 0.0f
                    });
                if (!isDynamic) {
                    bulb.add<Lu::Component::Static>();
                }

                const float baseIntensity = isDynamic ? 15.0f : 11.5f;
                const float baseRadius = isDynamic ? 15.0f : 12.5f;

                auto lightEnt = world.entity()
                    .set(flecs::Parent{root})
                    .set(Lu::Component::Light{
                        .type = Lu::LightType::Point,
                        .color = col,
                        .intensity = baseIntensity,
                        .radius = baseRadius,
                        .castShadows = true
                    })
                    .set(Lu::Component::ShadowSettings{
                        .sourceRadius = 0.03f,
                        .normalBias = 1.0f,
                        .depthBias = 0.0004f,
                        .maxShadowDistance = 95.0f,
                        .staticCacheEnabled = !isDynamic
                    });
                if (!isDynamic) {
                    lightEnt.add<Lu::Component::Static>();
                }

                root.set<PointLightNode>({
                    .index = idx,
                    .activationRank = computeInterleavedLightRank(gx, gz),
                    .homePos = glm::vec3(x, y, z),
                    .baseColor = col,
                    .baseIntensity = baseIntensity,
                    .baseRadius = baseRadius,
                    .defaultDynamic = isDynamic,
                    .currentlyDynamic = isDynamic,
                    .lightEntity = lightEnt,
                    .bulbEntity = bulb
                });
            }
        }

        if (auto* ctrl = world.try_get_mut<ControlState>()) {
            ctrl->totalStaticLights = staticCount;
            ctrl->totalDynamicLights = dynamicCount;
        }

        // --- 4. 16 Patrolling Dynamic Obstacles (automatically invalidate overlapped static light caches!) ---
        for (int rx = 0; rx < 4; ++rx) {
            for (int rz = 0; rz < 4; ++rz) {
                const uint32_t roomIdx = static_cast<uint32_t>(rz * 4 + rx);
                const float cx = -arenaHalf + (static_cast<float>(rx) + 0.5f) * roomSize;
                const float cz = -arenaHalf + (static_cast<float>(rz) + 0.5f) * roomSize;
                const bool moveAlongX = ((roomIdx % 2u) == 0u);
                const glm::vec3 startPos(cx + (moveAlongX ? 0.0f : 4.5f), 1.6f, cz + (moveAlongX ? 4.5f : 0.0f));

                auto obs = world.entity()
                    .set<Lu::Component::Transform>({startPos, 0.0f, glm::vec3(0.0f, 1.0f, 0.0f), glm::vec3(1.1f, 3.2f, 1.1f)})
                    .add<Lu::Component::TransformGpu>()
                    .set<PatrolObstacle>({
                        .startPos = startPos,
                        .axis = moveAlongX ? glm::vec3(1.0f, 0.0f, 0.0f) : glm::vec3(0.0f, 0.0f, 1.0f),
                        .travel = 6.5f,
                        .speed = 0.65f + 0.08f * static_cast<float>(roomIdx % 4u),
                        .phase = static_cast<float>(roomIdx) * 0.9f,
                        .rotSpeed = 0.9f
                    });

                world.entity()
                    .set(flecs::Parent{obs})
                    .set(Lu::Component::Mesh{.mesh = cubeMesh, .pipeline = pbrPipe, .castShadows = true})
                    .set(Lu::Component::Material{
                        .albedo = glm::vec4(0.86f, 0.36f, 0.24f, 1.0f),
                        .ambient = glm::vec4(0.012f, 0.014f, 0.020f, 1.0f),
                        .roughness = 0.45f,
                        .metallic = 0.25f
                    });
            }
        }

        // --- 5. Telemetry & Live SDF HUD Modules ---
        world.import<PointLightTelemetryModule>();
        world.import<PointLightHudModule>();

        // --- 6. Scene Animation & UI-Gated Hotkey Systems ---
        world.system<Lu::Component::Transform, const DynamicLightAnim>("AnimateDynamicLightsSystem")
            .each([](flecs::iter& it, size_t, Lu::Component::Transform& tr, const DynamicLightAnim& anim) {
                const auto* ctrl = it.world().try_get<ControlState>();
                const float tm = ctrl ? ctrl->animTime : 0.0f;
                const float t = tm * anim.speed + anim.phase;
                tr.position.x = anim.center.x + std::cos(t) * anim.radiusX;
                tr.position.y = anim.center.y + std::sin(t * 1.4f) * anim.bobAmp;
                tr.position.z = anim.center.z + std::sin(t) * anim.radiusZ;
            });

        world.system<Lu::Component::Transform, const PatrolObstacle>("AnimatePatrolObstaclesSystem")
            .each([](flecs::iter& it, size_t, Lu::Component::Transform& tr, const PatrolObstacle& p) {
                const auto* ctrl = it.world().try_get<ControlState>();
                const float tm = ctrl ? ctrl->obstacleTime : 0.0f;
                const float t = tm * p.speed + p.phase;
                tr.position = p.startPos + p.axis * (std::sin(t) * p.travel);
                tr.rotation = glm::angleAxis(tm * p.rotSpeed + p.phase, glm::vec3(0.0f, 1.0f, 0.0f));
            });

        // Section 2: Live Scene & Light Configuration System (runs only when dirty)
        auto pointNodeQuery = world.query<const PointLightNode>();
        world.system("ApplySceneConfigSystem")
            .immediate()
            .run([pointNodeQuery](flecs::iter& it) {
                flecs::world w = it.world();
                auto* ctrl = w.try_get_mut<ControlState>();
                if (!ctrl || !ctrl->sceneConfigDirty) return;
                ctrl->sceneConfigDirty = false;

                uint32_t activeStatic = 0u;
                uint32_t activeDynamic = 0u;

                pointNodeQuery.each([&](const PointLightNode& node) {
                    const bool active = (node.activationRank < ctrl->activePointLights);
                    if (active) {
                        if (node.currentlyDynamic) ++activeDynamic;
                        else ++activeStatic;
                    }

                    if (node.lightEntity.is_alive()) {
                        if (auto* l = node.lightEntity.try_get_mut<Lu::Component::Light>()) {
                            l->intensity = active ? (node.baseIntensity * ctrl->intensityScale) : 0.0f;
                            l->radius = node.baseRadius * ctrl->radiusScale;
                            l->castShadows = active;
                            node.lightEntity.modified<Lu::Component::Light>();
                        }
                    }

                    if (node.bulbEntity.is_alive()) {
                        if (auto* mat = node.bulbEntity.try_get_mut<Lu::Component::Material>()) {
                            const float emScale = active
                                ? ((node.currentlyDynamic ? 5.5f : 3.8f) * std::clamp(ctrl->intensityScale, 0.35f, 2.2f))
                                : 0.05f;
                            mat->emission = glm::vec4(node.baseColor * emScale, 1.0f);
                            mat->albedo = active
                                ? glm::vec4(node.baseColor, 1.0f)
                                : glm::vec4(0.14f, 0.15f, 0.18f, 1.0f);
                            node.bulbEntity.modified<Lu::Component::Material>();
                        }
                    }
                });

                ctrl->totalStaticLights = activeStatic;
                ctrl->totalDynamicLights = activeDynamic;

                if (ctrl->moonLightEntity.is_alive()) {
                    if (auto* ml = ctrl->moonLightEntity.try_get_mut<Lu::Component::Light>()) {
                        ml->intensity = ctrl->moonlightEnabled ? 0.35f : 0.0f;
                        ml->castShadows = ctrl->moonlightEnabled;
                        ctrl->moonLightEntity.modified<Lu::Component::Light>();
                    }
                }
            });

        world.system<const Lu::Component::InputState>("Shadow2Sec6HotkeySystem")
            .immediate()
            .each([](flecs::iter& it, size_t, const Lu::Component::InputState& input) {
                flecs::world w = it.world();
                const auto* uiCtx = w.try_get<Lu::Component::UIInputContext>();
                if (uiCtx && uiCtx->keyboardCapturedByUI) return;

                auto* ctrl = w.try_get_mut<ControlState>();
                if (!ctrl) return;

                if (input.wasKeyPressedThisFrame(Lu::KeyCode::keyTab)) {
                    ctrl->drawerOpen = !ctrl->drawerOpen;
                }
                if (input.wasKeyPressedThisFrame(Lu::KeyCode::keyC)) {
                    ctrl->staticCache = !ctrl->staticCache;
                    ctrl->uiSyncDirty = true;
                    applyShadowControlsToEngine(*ctrl);
                    pushDemoToast(w, "Static-Light Caching", ctrl->staticCache ? "Enabled" : "Disabled");
                    std::cout << "[Sec6] Static-Light Atlas Caching: " << (ctrl->staticCache ? "ON" : "OFF") << "\n";
                }
                if (input.wasKeyPressedThisFrame(Lu::KeyCode::keyT)) {
                    ctrl->cull25D = !ctrl->cull25D;
                    ctrl->uiSyncDirty = true;
                    applyShadowControlsToEngine(*ctrl);
                    pushDemoToast(w, "Harada 2.5D Culling", ctrl->cull25D ? "Enabled" : "Disabled");
                    std::cout << "[Sec6] Harada 2.5D Depth-Bitmask Tiled Culling: " << (ctrl->cull25D ? "ON" : "OFF") << "\n";
                }
                if (input.wasKeyPressedThisFrame(Lu::KeyCode::keyO)) {
                    ctrl->gpuOcclusion = !ctrl->gpuOcclusion;
                    ctrl->uiSyncDirty = true;
                    applyShadowControlsToEngine(*ctrl);
                    pushDemoToast(w, "GPU Light Occlusion", ctrl->gpuOcclusion ? "Enabled" : "Disabled");
                    std::cout << "[Sec6] GPU Light Occlusion Culling: " << (ctrl->gpuOcclusion ? "ON" : "OFF") << "\n";
                }
                if (input.wasKeyPressedThisFrame(Lu::KeyCode::keyQ)) {
                    ctrl->pcfModeIdx = (ctrl->pcfModeIdx + 1u) % 5u;
                    ctrl->uiSyncDirty = true;
                    applyShadowControlsToEngine(*ctrl);
                    pushDemoToast(w, "PCF Quality", pcfLabel(ctrl->pcfModeIdx));
                    std::cout << "[Sec6] PCF Mode: " << pcfLabel(ctrl->pcfModeIdx) << "\n";
                }
                if (input.wasKeyPressedThisFrame(Lu::KeyCode::keyB)) {
                    ctrl->budgetCapped = !ctrl->budgetCapped;
                    ctrl->viewBudget = ctrl->budgetCapped ? 128u : 0u;
                    ctrl->uiSyncDirty = true;
                    applyShadowControlsToEngine(*ctrl);
                    pushDemoToast(w, "Shadow View Budget",
                                  ctrl->viewBudget > 0u ? "128 views/frame" : "Unlimited");
                    std::cout << "[Sec6] Shadow View Budget: " << (ctrl->viewBudget > 0u ? "128 views/frame" : "Unlimited") << "\n";
                }
                if (input.wasKeyPressedThisFrame(Lu::KeyCode::keyD)) {
                    ctrl->debugMode = (ctrl->debugMode == 0u) ? 1u : 0u;
                    ctrl->uiSyncDirty = true;
                    applyShadowControlsToEngine(*ctrl);
                    pushDemoToast(w, "Shadow Atlas PiP", ctrl->debugMode ? "Visible" : "Hidden");
                    std::cout << "[Sec6] Shadow Atlas PiP: " << (ctrl->debugMode ? "ON" : "OFF") << "\n";
                }
                if (input.wasKeyPressedThisFrame(Lu::KeyCode::keyP)) {
                    ctrl->paused = !ctrl->paused;
                    ctrl->uiSyncDirty = true;
                    pushDemoToast(w, "Simulation", ctrl->paused ? "Paused" : "Resumed");
                    std::cout << "[Sec6] Animation: " << (ctrl->paused ? "PAUSED" : "RUNNING") << "\n";
                }
                if (input.wasKeyPressedThisFrame(Lu::KeyCode::keyH)) {
                    ctrl->statsCardVisible = !ctrl->statsCardVisible;
                    ctrl->uiSyncDirty = true;
                }
                if (input.wasKeyPressedThisFrame(Lu::KeyCode::keyU)) {
                    ctrl->hudVisible = !ctrl->hudVisible;
                }
                if (input.wasKeyPressedThisFrame(Lu::KeyCode::key1)) {
                    ctrl->themeIdx = 0u;
                    ctrl->uiSyncDirty = true;
                    applyThemeByIndex(w, ctrl->themeIdx);
                    pushDemoToast(w, "UI Theme", themeName(ctrl->themeIdx));
                }
                if (input.wasKeyPressedThisFrame(Lu::KeyCode::key2)) {
                    ctrl->themeIdx = 1u;
                    ctrl->uiSyncDirty = true;
                    applyThemeByIndex(w, ctrl->themeIdx);
                    pushDemoToast(w, "UI Theme", themeName(ctrl->themeIdx));
                }
                if (input.wasKeyPressedThisFrame(Lu::KeyCode::key3)) {
                    ctrl->themeIdx = 2u;
                    ctrl->uiSyncDirty = true;
                    applyThemeByIndex(w, ctrl->themeIdx);
                    pushDemoToast(w, "UI Theme", themeName(ctrl->themeIdx));
                }
                if (input.wasKeyPressedThisFrame(Lu::KeyCode::key4)) {
                    ctrl->themeIdx = 3u;
                    ctrl->uiSyncDirty = true;
                    applyThemeByIndex(w, ctrl->themeIdx);
                    pushDemoToast(w, "UI Theme", themeName(ctrl->themeIdx));
                }
            });

        std::cout << "\n=== LuEngine Point-Light 256 Benchmark Showcase (Section 2: Control Center Drawer) ===\n"
                  << "Scene: 16-room occluded hall | " << kTotalLights << " shadow-casting point lights ("
                  << staticCount << " static cached + " << dynamicCount << " dynamic) + 1 moonlight + 16 patrolling obstacles\n"
                  << "  WASD + RMB   : Fly through rooms & corridors\n"
                  << "  [Tab]        : Open / Close slide-out Control Center Drawer (Pipeline / Scene / Display)\n"
                  << "  [C/T/O/Q/B]  : Toggle Cache / 2.5D / GPU Occlusion / PCF Mode / View Budget\n"
                  << "  [D] / [P]    : Toggle Shadow Atlas PiP / Pause Animation\n"
                  << "  [H] / [U]    : Toggle Statistics Card / Toggle Entire HUD\n"
                  << "  [1] - [4]    : Switch UI Theme (Arcane Obsidian / Imperial Gold / Grim Iron / Tactical Slate)\n\n";
    }
};

} // namespace Shadow2Sec6Demo

int main() {
    Lu::App("LuEngine — 256 Point-Light Shadow Benchmark", false, 1600, 900)
        .useDefaultUI(Shadow2Sec6Demo::findUiFont(), Lu::UI::Themes::ArcaneObsidian())
        .registerMeshPipe(Lu::GraphicsPipelineConfig{
            .name = "MeshPipe::PBR",
            .capacity = 100000,
            .vertexShader = "shader/mesh_basic.vert.spv",
            .fragmentShader = "shader/mesh_pbr.frag.spv"
        })
        .registerShape("Mesh::Cube", Lu::Shape::Cube{.halfSize = glm::vec3(0.5f)})
        .registerShape("Mesh::Sphere", Lu::Shape::Sphere{.radius = 0.6f, .latitudes = 14, .longitudes = 16})
        .registerShape("Mesh::Cylinder", Lu::Shape::Cylinder{.radius = 0.5f, .halfHeight = 0.5f, .segments = 16})
        .importModule<Shadow2Sec6Demo::Benchmark256Module>()
        .run();
}
