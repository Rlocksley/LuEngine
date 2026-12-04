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

enum class UITweenProperty : uint8_t {
    Position = 0,
    Scale,
    Color,
    Alpha
};

// One-shot or looping eased micro-interaction animation on Transform2D or leaf Mesh2D/Text2D.
struct UITween {
    UITweenProperty property{UITweenProperty::Position};
    UIEase ease{UIEase::EaseOutCubic};
    glm::vec4 from{0.f};
    glm::vec4 to{0.f};
    float duration{0.25f};
    float elapsed{0.f};
    float delay{0.f};
    bool loop{false};
    bool pingPong{false};
    bool destroyOnComplete{false};
    bool removeComponentOnComplete{true};
    std::function<void(flecs::entity)> onComplete{};
};

} // namespace Component
} // namespace Lu
