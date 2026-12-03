#pragma once

#include "flecs.h"
#include "UITween.hpp"
#include "component/Transform2D.hpp"
#include "component/Mesh2D.hpp"
#include "component/Text2D.hpp"
#include <algorithm>
#include <cmath>
#include <utility>

namespace Lu {
namespace Module {

namespace UITweenDetail {
    inline float evalEase(const Component::UIEase ease, float t) {
        t = std::clamp(t, 0.f, 1.f);
        switch (ease) {
            case Component::UIEase::Linear:
                return t;
            case Component::UIEase::EaseOutCubic: {
                const float u = 1.f - t;
                return 1.f - u * u * u;
            }
            case Component::UIEase::EaseOutBack: {
                constexpr float c1 = 1.70158f;
                constexpr float c3 = c1 + 1.f;
                const float u = t - 1.f;
                return 1.f + c3 * u * u * u + c1 * u * u;
            }
            case Component::UIEase::EaseInOutQuad:
                return t < 0.5f ? (2.f * t * t) : (1.f - std::pow(-2.f * t + 2.f, 2.f) * 0.5f);
            case Component::UIEase::Exponential:
                return t;
        }
        return t;
    }

    inline void applyValue(flecs::entity e, const Component::UITween& tw, const glm::vec4& val) {
        switch (tw.target) {
            case Component::UITweenTarget::Position:
                if (auto* t = e.try_get_mut<Component::Transform2D>()) {
                    t->position = glm::vec2(val.x, val.y);
                    e.modified<Component::Transform2D>();
                }
                break;
            case Component::UITweenTarget::Scale:
                if (auto* t = e.try_get_mut<Component::Transform2D>()) {
                    t->scale = glm::vec2(val.x, val.y);
                    e.modified<Component::Transform2D>();
                }
                break;
            case Component::UITweenTarget::Rotation:
                if (auto* t = e.try_get_mut<Component::Transform2D>()) {
                    t->setAngle(val.x);
                    e.modified<Component::Transform2D>();
                }
                break;
            case Component::UITweenTarget::Color:
                if (auto* m = e.try_get_mut<Component::Mesh2D>()) {
                    m->color = val;
                    e.modified<Component::Mesh2D>();
                }
                if (auto* tx = e.try_get_mut<Component::Text2D>()) {
                    tx->color = val;
                    e.modified<Component::Text2D>();
                }
                break;
            case Component::UITweenTarget::Alpha:
                if (auto* m = e.try_get_mut<Component::Mesh2D>()) {
                    m->color.a = val.x;
                    e.modified<Component::Mesh2D>();
                }
                if (auto* tx = e.try_get_mut<Component::Text2D>()) {
                    tx->color.a = val.x;
                    e.modified<Component::Text2D>();
                }
                break;
            case Component::UITweenTarget::CustomFloat:
                if (tw.onUpdate) tw.onUpdate(e, val.x);
                break;
        }
    }
} // namespace UITweenDetail

struct UITween {
    explicit UITween(flecs::world& world) {
        world.component<Component::UITween>();

        world.system<Component::UITween>("UITween update")
            .kind(flecs::OnUpdate)
            .each([](flecs::iter& it, size_t row, Component::UITween& tw) {
                const flecs::entity e = it.entity(row);
                const float dt = std::clamp(it.delta_time(), 0.f, 0.1f);

                if (tw.delay > 0.f) {
                    tw.delay = std::max(0.f, tw.delay - dt);
                    return;
                }

                if (tw.ease == Component::UIEase::Exponential) {
                    const float alpha = tw.smoothTime > 0.f ? (1.f - std::exp(-dt / tw.smoothTime)) : 1.f;
                    tw.from = glm::mix(tw.from, tw.to, alpha);
                    UITweenDetail::applyValue(e, tw, tw.from);
                    if (glm::length(tw.to - tw.from) < 1e-3f) {
                        UITweenDetail::applyValue(e, tw, tw.to);
                        auto cb = tw.onComplete;
                        const bool destroy = tw.destroyEntityOnComplete;
                        const bool remove = tw.removeComponentOnComplete;
                        if (cb) cb(e);
                        if (e.is_alive()) {
                            if (destroy) e.destruct();
                            else if (remove) e.remove<Component::UITween>();
                        }
                    }
                    return;
                }

                tw.elapsed += dt;
                const float rawT = tw.duration > 1e-5f ? (tw.elapsed / tw.duration) : 1.f;
                const float k = UITweenDetail::evalEase(tw.ease, rawT);
                const glm::vec4 val = glm::mix(tw.from, tw.to, k);
                UITweenDetail::applyValue(e, tw, val);

                if (rawT >= 1.f) {
                    if (tw.pingPong) {
                        std::swap(tw.from, tw.to);
                        tw.elapsed = 0.f;
                        if (!tw.loop) tw.pingPong = false;
                        return;
                    }
                    if (tw.loop) {
                        tw.elapsed = 0.f;
                        return;
                    }
                    auto cb = tw.onComplete;
                    const bool destroy = tw.destroyEntityOnComplete;
                    const bool remove = tw.removeComponentOnComplete;
                    if (cb) cb(e);
                    if (e.is_alive()) {
                        if (destroy) e.destruct();
                        else if (remove) e.remove<Component::UITween>();
                    }
                }
            });
    }
};

} // namespace Module
} // namespace Lu
