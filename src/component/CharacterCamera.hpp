#pragma once

#include "Global.hpp"
#include "WorldRenderBridge.hpp"
#include "component/Transform.hpp"
#include "component/InputState.hpp"
#include "ClickBox2D.hpp"

namespace Lu
{
    namespace Component
    {
        // A third-person orbit camera, similar to the character camera used by WoW.
        struct CharacterCamera
        {
            flecs::entity target{};

            float yaw{0.0f};
            float pitch{0.15f};
            float distance{6.0f};
            float minDistance{2.0f};
            float maxDistance{20.0f};
            float zoomSpeed{2.0f};
            float rotationSpeed{0.005f};
            float fov{glm::radians(60.0f)};
            float nearClip{0.1f};
            float farClip{500.0f};
            glm::vec3 targetOffset{0.0f, 1.5f, 0.0f};
            bool followTargetRotation{false};
            float rotationFollowSmoothTime{0.16f};

            float followedTargetYaw{0.0f};
            float yawOffsetFromTarget{0.0f};
            bool followInitialized{false};

            void update(Transform& cameraTransform, const InputState& input,
                        const Component::UIInputContext* uiCtx = nullptr,
                        Channel* channel = nullptr,
                        float deltaTime = 1.0f / 60.0f)
            {
                const auto* targetTransform = target.is_alive() ? target.try_get<Transform>() : nullptr;
                if (!targetTransform) return;

                if (followTargetRotation) {
                    const glm::vec3 targetForward = targetTransform->rotation * glm::vec3(0.0f, 0.0f, 1.0f);
                    const float targetYaw = std::atan2(targetForward.x, targetForward.z);
                    if (!followInitialized) {
                        followedTargetYaw = targetYaw;
                        yawOffsetFromTarget = yaw - targetYaw;
                        followInitialized = true;
                    } else {
                        const float yawDelta = std::remainder(targetYaw - followedTargetYaw, 6.28318530718f);
                        const float alpha = rotationFollowSmoothTime <= 1e-4f
                            ? 1.0f
                            : (1.0f - std::exp(-deltaTime / rotationFollowSmoothTime));
                        followedTargetYaw += yawDelta * alpha;
                    }
                    yaw = followedTargetYaw + yawOffsetFromTarget;
                }

                const bool blockPointer = uiCtx && (uiCtx->pointerOverUI || uiCtx->pointerCapturedByUI);

                if (!blockPointer && input.isMouseButtonDown(MouseButton::mouseRight))
                {
                    const glm::vec2 delta = input.getCursorDeltaPosition();
                    const float yawDelta = -delta.x * rotationSpeed;
                    yaw += yawDelta;
                    if (followTargetRotation) yawOffsetFromTarget += yawDelta;
                    pitch -= delta.y * rotationSpeed;
                }

                constexpr float maxPitch = glm::radians(89.0f);
                pitch = glm::clamp(pitch, -maxPitch, maxPitch);

                if (!blockPointer) {
                    distance -= input.scroll.deltaScroll.y * zoomSpeed;
                }
                distance = glm::clamp(distance, minDistance, maxDistance);

                const glm::quat orientation =
                    glm::angleAxis(yaw, glm::vec3(0.0f, 1.0f, 0.0f)) *
                    glm::angleAxis(pitch, glm::vec3(1.0f, 0.0f, 0.0f));
                const glm::vec3 focusPoint = targetTransform->position + targetOffset;
                const glm::vec3 cameraPosition = focusPoint + orientation * glm::vec3(0.0f, 0.0f, -distance);
                const glm::vec3 direction = glm::normalize(focusPoint - cameraPosition);

                cameraTransform.position = cameraPosition;
                cameraTransform.rotation = orientation;

                (channel ? *channel : GetChannel()).send(EcsRequest::UpdateCamera{
                    CameraData{
                        .position = cameraPosition,
                        .direction = direction,
                        .fov = fov,
                        .nearClip = nearClip,
                        .farClip = farClip
                    }
                });
            }
        };
    }

    namespace Module
    {
        struct CharacterCamera
        {
            explicit CharacterCamera(flecs::world& world)
            {
                world.component<Component::CharacterCamera>();
                world.system<Component::CharacterCamera, Component::Transform, const Component::InputState>("Character Camera Update")
                    .each([](flecs::iter& it, size_t, Component::CharacterCamera& camera, Component::Transform& transform, const Component::InputState& input)
                    {
                        const auto* uiCtx = it.world().try_get<Component::UIInputContext>();
                        camera.update(transform, input, uiCtx, &GetChannel(it.world()), it.delta_time());
                    });
            }
        };
    }
}
