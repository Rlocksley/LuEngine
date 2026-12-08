#pragma once

#include "StrategyCore.hpp"
#include "Channel.hpp"
#include "Core.hpp"
#include "ClickBox2D.hpp"
#include "component/InputState.hpp"
#include "component/Transform.hpp"
#include "component/TransformGpu.hpp"
#include "PhysicsComponents.hpp"

#include <algorithm>
#include <cmath>
#include <string>

namespace Strategy {

struct RtsCamera {
    // Current smoothed state
    glm::vec3 target{kPlayerBasePos.x, 0.0f, kPlayerBasePos.z};
    float     yaw{glm::radians(35.0f)};      // radians around +Y
    float     zoomDistance{28.0f};           // distance from target along pitch/yaw

    // Desired targets for exponential smoothing
    glm::vec3 desiredTarget{kPlayerBasePos.x, 0.0f, kPlayerBasePos.z};
    float     desiredYaw{glm::radians(35.0f)};
    float     desiredZoom{28.0f};

    // Tuning
    float minZoom{10.0f};
    float maxZoom{72.0f};
    float minPitchRad{glm::radians(28.0f)};  // shallow angle when zoomed in
    float maxPitchRad{glm::radians(64.0f)};  // steep tactical angle when zoomed out
    float panSpeed{24.0f};                   // base pan speed (scales with zoom)
    float zoomStep{4.2f};
    float keyOrbitSpeed{1.5f};               // rad/s for Q/E
    float mouseOrbitSpeed{0.0055f};          // rad/px for MMB / Alt+LMB drag
    float edgePanMarginPx{18.0f};
    float smoothTime{0.075f};

    // Projection
    float fov{glm::radians(55.0f)};
    float nearClip{0.25f};
    float farClip{380.0f};

    // Computed frame-by-frame camera vectors
    glm::vec3 position{0.0f, 20.0f, 20.0f};
    glm::vec3 direction{0.0f, -0.7f, -0.7f};
    float     pitchRad{glm::radians(46.0f)};

    void focusOn(const glm::vec3& worldPos, float optionalZoom = -1.0f) {
        desiredTarget.x = std::clamp(worldPos.x, -kCameraBoundHalf, kCameraBoundHalf);
        desiredTarget.y = 0.0f;
        desiredTarget.z = std::clamp(worldPos.z, -kCameraBoundHalf, kCameraBoundHalf);
        if (optionalZoom > 0.0f) {
            desiredZoom = std::clamp(optionalZoom, minZoom, maxZoom);
        }
    }

    glm::vec3 groundForward() const {
        return glm::normalize(glm::vec3(-std::sin(yaw), 0.0f, -std::cos(yaw)));
    }

    glm::vec3 groundRight() const {
        return glm::normalize(glm::vec3(std::cos(yaw), 0.0f, -std::sin(yaw)));
    }

    void recomputePose() {
        const float zoomT = std::clamp((zoomDistance - minZoom) / std::max(0.001f, maxZoom - minZoom), 0.0f, 1.0f);
        pitchRad = glm::mix(minPitchRad, maxPitchRad, std::pow(zoomT, 0.78f));

        const float horiz = zoomDistance * std::cos(pitchRad);
        const float vert  = zoomDistance * std::sin(pitchRad);
        const glm::vec3 backDir(std::sin(yaw), 0.0f, std::cos(yaw));

        position  = target + backDir * horiz + glm::vec3(0.0f, vert, 0.0f);
        direction = glm::normalize(target - position);
    }

    void computeMouseRay(const glm::vec2& cursorPx, glm::vec3& outOrigin, glm::vec3& outDir) const {
        const float width  = static_cast<float>(Lu::Core::windowWidth);
        const float height = static_cast<float>(Lu::Core::windowHeight);
        if (width < 1.0f || height < 1.0f) {
            outOrigin = position;
            outDir    = direction;
            return;
        }
        const glm::vec3 forward = glm::normalize(direction);
        const glm::vec3 right   = glm::normalize(glm::cross(forward, glm::vec3(0.0f, 1.0f, 0.0f)));
        const glm::vec3 up      = glm::cross(right, forward);

        const float ndcX    = 2.0f * cursorPx.x / width - 1.0f;
        const float ndcY    = 1.0f - 2.0f * cursorPx.y / height;
        const float tangent = std::tan(fov * 0.5f);

        outOrigin = position;
        outDir    = glm::normalize(forward + right * (ndcX * (width / height) * tangent) + up * (ndcY * tangent));
    }

    bool worldToScreen(const glm::vec3& worldPos, glm::vec2& outScreenPx) const {
        const float width  = static_cast<float>(Lu::Core::windowWidth);
        const float height = static_cast<float>(Lu::Core::windowHeight);
        if (width < 1.0f || height < 1.0f) return false;

        const glm::vec3 forward = glm::normalize(direction);
        const glm::vec3 right   = glm::normalize(glm::cross(forward, glm::vec3(0.0f, 1.0f, 0.0f)));
        const glm::vec3 up      = glm::cross(right, forward);

        const glm::vec3 toPoint = worldPos - position;
        const float depth = glm::dot(toPoint, forward);
        if (depth <= nearClip || depth >= farClip) return false;

        const float tangent = std::tan(fov * 0.5f);
        const float aspect  = width / height;
        const float ndcX    = glm::dot(toPoint, right) / (depth * tangent * aspect);
        const float ndcY    = glm::dot(toPoint, up)    / (depth * tangent);

        outScreenPx.x = (ndcX * 0.5f + 0.5f) * width;
        outScreenPx.y = (0.5f - ndcY * 0.5f) * height;
        return true;
    }
};

struct CursorWorldState {
    bool          valid{false};
    bool          hitPhysics{false};
    bool          pointerBlockedByUI{false};
    bool          keyboardBlockedByUI{false};
    glm::vec3     worldPoint{0.0f};
    glm::vec3     worldNormal{0.0f, 1.0f, 0.0f};
    flecs::entity hitEntity{};
    std::string   hitEntityName{"None"};
    flecs::entity reticleEntity{};
};

struct StrategyCameraModule {
    explicit StrategyCameraModule(flecs::world& world) {
        world.component<RtsCamera>();
        world.component<CursorWorldState>().add(flecs::Singleton);

        // 1. Create RTS Camera entity
        RtsCamera camInit{};
        camInit.recomputePose();

        Lu::Component::Transform camTr{};
        camTr.position = camInit.position;
        const auto camEntity = world.entity("StrategyRtsCamera")
            .set<RtsCamera>(camInit)
            .set<Lu::Component::Transform>(camTr)
            .add<Lu::Component::TransformGpu>();

        // 2. Persistent Jolt PhysicsRayCast entity for cursor world picking
        const auto aimEntity = world.entity("StrategyCursorAim")
            .set<Lu::Component::Transform>({})
            .set<Lu::Component::PhysicsRay>({})
            .set<Lu::Component::PhysicsRayHit>({})
            .add<Lu::Component::PhysicsRayCast>();

        // 3. Subtle OIT 3D cursor reticle on the ground
        const auto cylMesh   = world.lookup(kMeshCylinder);
        const auto ghostPipe = world.lookup(kPipeGhost);
        Lu::Component::Transform reticleTr{};
        reticleTr.position = glm::vec3(0.0f, -100.0f, 0.0f);
        reticleTr.scale    = glm::vec3(0.0f);
        const auto reticleRoot = world.entity("StrategyCursorReticle")
            .set<Lu::Component::Transform>(reticleTr)
            .add<Lu::Component::TransformGpu>();
        if (cylMesh.is_alive() && ghostPipe.is_alive()) {
            world.entity()
                .set(flecs::Parent{reticleRoot})
                .set<Lu::Component::Mesh>({.mesh = cylMesh, .pipeline = ghostPipe})
                .set<Lu::Component::Material>(makeGhostMaterial(glm::vec3(0.95f, 0.80f, 0.32f), 0.45f, 0.35f));
        }

        CursorWorldState cwInit{};
        cwInit.reticleEntity = reticleRoot;
        world.set<CursorWorldState>(cwInit);

        if (auto* gs = world.try_get_mut<StrategyGameState>()) {
            gs->cameraEntity    = camEntity;
            gs->cursorAimEntity = aimEntity;
        }

        // 4. RTS Camera Update System (PreUpdate — updates camera before cursor ray generation)
        world.system<RtsCamera, Lu::Component::Transform, const Lu::Component::InputState>("StrategyRtsCameraUpdate")
            .kind(flecs::PreUpdate)
            .each([](flecs::iter& it, size_t, RtsCamera& cam, Lu::Component::Transform& tr,
                     const Lu::Component::InputState& input) {
                flecs::world w = it.world();
                const float dt = std::min(it.delta_time(), 0.1f);
                const auto* uiCtx = w.try_get<Lu::Component::UIInputContext>();
                const auto* gs    = w.try_get<StrategyGameState>();

                const bool blockPointer  = uiCtx && (uiCtx->pointerOverUI || uiCtx->pointerCapturedByUI);
                const bool blockKeyboard = uiCtx && uiCtx->keyboardCapturedByUI;

                // Keyboard Pan (WASD + Arrow Keys)
                glm::vec3 panDir(0.0f);
                if (!blockKeyboard) {
                    const float fwdInput =
                        static_cast<float>((input.isKeyDown(Lu::KeyCode::keyW) || input.isKeyDown(Lu::KeyCode::keyUp)) ? 1 : 0) -
                        static_cast<float>((input.isKeyDown(Lu::KeyCode::keyS) || input.isKeyDown(Lu::KeyCode::keyDown)) ? 1 : 0);
                    const float rightInput =
                        static_cast<float>((input.isKeyDown(Lu::KeyCode::keyD) || input.isKeyDown(Lu::KeyCode::keyRight)) ? 1 : 0) -
                        static_cast<float>((input.isKeyDown(Lu::KeyCode::keyA) || input.isKeyDown(Lu::KeyCode::keyLeft)) ? 1 : 0);
                    panDir += cam.groundForward() * fwdInput + cam.groundRight() * rightInput;

                    // Keyboard Orbit (Q / E)
                    const float orbitInput =
                        static_cast<float>(input.isKeyDown(Lu::KeyCode::keyE) ? 1 : 0) -
                        static_cast<float>(input.isKeyDown(Lu::KeyCode::keyQ) ? 1 : 0);
                    cam.desiredYaw += orbitInput * cam.keyOrbitSpeed * dt;

                    // Quick Recenter on Player Base (Space or Home)
                    if (input.wasKeyPressedThisFrame(Lu::KeyCode::keySpace) ||
                        input.wasKeyPressedThisFrame(Lu::KeyCode::keyHome)) {
                        cam.focusOn(kPlayerBasePos, 28.0f);
                    }
                }

                // Optional Screen-Edge Pan (only when pointer is not blocked by UI)
                if (!blockPointer && gs && gs->edgePanEnabled) {
                    const float winW = static_cast<float>(Lu::Core::windowWidth);
                    const float winH = static_cast<float>(Lu::Core::windowHeight);
                    if (winW > 64.0f && winH > 64.0f) {
                        const glm::vec2 c = input.cursor.position;
                        if (c.x >= 0.0f && c.x <= winW && c.y >= 0.0f && c.y <= winH) {
                            if (c.x < cam.edgePanMarginPx)        panDir -= cam.groundRight();
                            if (c.x > winW - cam.edgePanMarginPx) panDir += cam.groundRight();
                            if (c.y < cam.edgePanMarginPx)        panDir += cam.groundForward();
                            if (c.y > winH - cam.edgePanMarginPx) panDir -= cam.groundForward();
                        }
                    }
                }

                if (glm::length(panDir) > 0.001f) {
                    const float zoomFactor = glm::mix(0.65f, 2.2f,
                        std::clamp((cam.zoomDistance - cam.minZoom) / (cam.maxZoom - cam.minZoom), 0.0f, 1.0f));
                    cam.desiredTarget += glm::normalize(panDir) * (cam.panSpeed * zoomFactor * dt);
                    cam.desiredTarget.x = std::clamp(cam.desiredTarget.x, -kCameraBoundHalf, kCameraBoundHalf);
                    cam.desiredTarget.z = std::clamp(cam.desiredTarget.z, -kCameraBoundHalf, kCameraBoundHalf);
                    cam.desiredTarget.y = 0.0f;
                }

                // Mouse Orbit (Middle-Mouse Drag, or Alt + Left-Mouse Drag)
                if (!blockPointer) {
                    const bool altDown = uiCtx && uiCtx->modifiers.alt;
                    const bool orbitDrag =
                        input.isMouseButtonDown(Lu::MouseButton::mouseMiddle) ||
                        (altDown && input.isMouseButtonDown(Lu::MouseButton::mouseLeft));
                    if (orbitDrag) {
                        cam.desiredYaw -= input.cursor.deltaPosition.x * cam.mouseOrbitSpeed;
                    }

                    // Scroll Zoom (yields when 'R' is held during building placement mode)
                    const bool rotatingBuilding = gs && gs->buildModeActive && input.isKeyDown(Lu::KeyCode::keyR);
                    if (!rotatingBuilding && std::abs(input.scroll.deltaScroll.y) > 0.001f) {
                        cam.desiredZoom = std::clamp(
                            cam.desiredZoom - input.scroll.deltaScroll.y * cam.zoomStep,
                            cam.minZoom,
                            cam.maxZoom);
                    }
                }

                // Frame-rate-independent exponential smoothing
                const float alpha = (cam.smoothTime > 1e-4f) ? (1.0f - std::exp(-dt / cam.smoothTime)) : 1.0f;
                cam.target       = glm::mix(cam.target, cam.desiredTarget, alpha);
                cam.yaw          = glm::mix(cam.yaw, cam.desiredYaw, alpha);
                cam.zoomDistance = glm::mix(cam.zoomDistance, cam.desiredZoom, alpha);
                cam.recomputePose();

                tr.position = cam.position;
                tr.rotation = glm::quatLookAt(cam.direction, glm::vec3(0.0f, 1.0f, 0.0f));

                Lu::GetChannel().send(Lu::EcsRequest::UpdateCamera{
                    Lu::CameraData{
                        .position  = cam.position,
                        .direction = cam.direction,
                        .fov       = cam.fov,
                        .nearClip  = cam.nearClip,
                        .farClip   = cam.farClip
                    }
                });
            });

        // 5. Build Jolt PhysicsRay under cursor (PreUpdate, after camera pose update)
        world.system<Lu::Component::PhysicsRay, const Lu::Component::InputState>("StrategyBuildCursorRay")
            .with<Lu::Component::PhysicsRayCast>()
            .kind(flecs::PreUpdate)
            .each([camEntity](Lu::Component::PhysicsRay& ray, const Lu::Component::InputState& input) {
                const auto* cam = camEntity.try_get<RtsCamera>();
                if (!cam) return;
                cam->computeMouseRay(input.cursor.position, ray.origin, ray.direction);
                ray.maxDistance = cam->farClip;
            });

        // 6. Resolve CursorWorldState & update 3D ground reticle (OnUpdate)
        world.system<CursorWorldState, const Lu::Component::InputState>("StrategyResolveCursorWorld")
            .kind(flecs::OnUpdate)
            .each([camEntity, aimEntity](flecs::iter& it, size_t, CursorWorldState& cw,
                                         const Lu::Component::InputState& input) {
                flecs::world w = it.world();
                const auto* uiCtx = w.try_get<Lu::Component::UIInputContext>();
                cw.pointerBlockedByUI  = uiCtx && (uiCtx->pointerOverUI || uiCtx->pointerCapturedByUI);
                cw.keyboardBlockedByUI = uiCtx && uiCtx->keyboardCapturedByUI;

                const auto* cam = camEntity.try_get<RtsCamera>();
                const auto* hit = aimEntity.try_get<Lu::Component::PhysicsRayHit>();

                cw.valid      = false;
                cw.hitPhysics = false;
                cw.hitEntity  = {};
                cw.hitEntityName = "None";

                if (hit && hit->hit) {
                    cw.valid       = true;
                    cw.hitPhysics  = true;
                    cw.worldPoint  = hit->point;
                    cw.worldNormal = hit->normal;
                    flecs::entity e = w.entity(hit->entity);
                    if (e.is_alive()) {
                        cw.hitEntity = e;
                        const char* n = e.name().c_str();
                        cw.hitEntityName = (n && n[0] != '\0') ? std::string(n) : ("Entity#" + std::to_string(e.id()));
                    }
                } else if (cam) {
                    // Analytical y = 0 ground plane fallback
                    glm::vec3 ro, rd;
                    cam->computeMouseRay(input.cursor.position, ro, rd);
                    if (std::abs(rd.y) > 1e-4f) {
                        const float t = (kFloorTopY - ro.y) / rd.y;
                        if (t > 0.0f && t < cam->farClip) {
                            cw.valid         = true;
                            cw.worldPoint    = ro + rd * t;
                            cw.worldNormal   = glm::vec3(0.0f, 1.0f, 0.0f);
                            cw.hitEntityName = "Ground Plane (Fallback)";
                        }
                    }
                }

                // Update 3D reticle visibility & position
                if (cw.reticleEntity.is_alive()) {
                    if (auto* rt = cw.reticleEntity.try_get_mut<Lu::Component::Transform>()) {
                        if (cw.valid && !cw.pointerBlockedByUI) {
                            rt->position = cw.worldPoint + glm::vec3(0.0f, 0.16f, 0.0f);
                            rt->scale    = glm::vec3(0.75f, 0.03f, 0.75f);
                        } else {
                            rt->scale = glm::vec3(0.0f);
                        }
                    }
                }
            });
    }
};

} // namespace Strategy
