#pragma once

#include "Global.hpp"
#include "flecs.h"
#include <cstdint>
#include <functional>

namespace Lu {
namespace Component {

enum class UIEase : uint8_t {
    Linear = 0,
    EaseOutCubic,
    EaseOutBack,
    EaseInOutQuad,
    Exponential
};

enum class UITweenTarget : uint8_t {
    Position = 0,
    Scale,
    Rotation,
    Color,
    Alpha,
    CustomFloat
};

// Lightweight micro-interaction interpolation attached to any 2D entity.
struct UITween {
    UITweenTarget target{UITweenTarget::Position};
    UIEase ease{UIEase::EaseOutCubic};
    glm::vec4 from{0.f};
    glm::vec4 to{1.f};
    float duration{0.20f};
    float delay{0.f};
    float elapsed{0.f};
    float smoothTime{0.10f};            // used when ease == UIEase::Exponential
    bool loop{false};
    bool pingPong{false};
    bool destroyEntityOnComplete{false};
    bool removeComponentOnComplete{true};

    std::function<void(flecs::entity, float value)> onUpdate{};
    std::function<void(flecs::entity)> onComplete{};
};

} // namespace Component
} // namespace Lu
