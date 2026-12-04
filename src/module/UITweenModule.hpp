#pragma once

#include "flecs.h"
#include "UITween.hpp"
#include "UIPanel.hpp"
#include "UILabel.hpp"
#include "component/Transform2D.hpp"
#include "component/Mesh2D.hpp"
#include "component/Text2D.hpp"
#include <algorithm>
#include <cmath>

namespace Lu {
namespace Module {

namespace UITweenDetail {
    inline float evalEase(const Component::UIEase ease, const float x) {
        const float t = std::clamp(x, 0.f, 1.f);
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
                return (t < 0.5f) ? (2.f * t * t) : (1.f - std::pow(-2.f * t + 2.f, 2.f) * 0.5f);
            case Component::UIEase::Exponential:
                return (t >= 1.f) ? 1.f : (1.f - std::pow(2.f, -10.f * t));
        }
        return t;
    }

    inline void applyColorOrAlpha(flecs::entity target, const glm::vec4& val, const bool alphaOnly) {
        if (!target.is_alive()) return;
        if (auto* m = target.try_get_mut<Component::Mesh2D>()) {
            if (alphaOnly) m->color.a = val.a;
            else m->color = val;
            target.add<Component::Mesh2DGpuDirty>();
        }
        if (auto* t = target.try_get_mut<Component::Text2D>()) {
            if (alphaOnly) t->color.a = val.a;
            else t->color = val;
            target.add<Component::Text2DGpuDirty>();
        }
        if (auto* lbl = target.try_get_mut<Component::UILabel>()) {
            if (alphaOnly) lbl->color.a = val.a;
            else lbl->color = val;
        }
        if (const auto* ps = target.try_get<Component::UIPanelState>()) {
            if (ps->bodyMesh.id() != 0 && ps->bodyMesh.is_alive()) {
                applyColorOrAlpha(ps->bodyMesh, val, alphaOnly);
            }
            if (ps->titleLeaf.id() != 0 && ps->titleLeaf.is_alive()) {
                applyColorOrAlpha(ps->titleLeaf, val, alphaOnly);
            }
        }
    }
} // namespace UITweenDetail

struct UITween {
    explicit UITween(flecs::world& world) {
        world.component<Component::UITween>();

        world.system<Component::UITween>("UITween Update")
            .each([](flecs::iter& it, size_t row, Component::UITween& tw) {
                const flecs::entity e = it.entity(row);
                const float dt = it.delta_time();
                tw.elapsed += dt;
                if (tw.elapsed < tw.delay) return;

                const float activeTime = tw.elapsed - tw.delay;
                const float dur = std::max(tw.duration, 1e-4f);
                const float rawT = activeTime / dur;

                float normT = std::clamp(rawT, 0.f, 1.f);
                bool finished = false;
                if (rawT >= 1.f) {
                    if (tw.loop) {
                        if (tw.pingPong) {
                            const int cycle = static_cast<int>(std::floor(rawT));
                            const float frac = rawT - std::floor(rawT);
                            normT = (cycle % 2 == 1) ? (1.f - frac) : frac;
                        } else {
                            normT = rawT - std::floor(rawT);
                        }
                    } else {
                        normT = 1.f;
                        finished = true;
                    }
                }

                const float k = UITweenDetail::evalEase(tw.ease, normT);
                const glm::vec4 cur = glm::mix(tw.from, tw.to, k);

                switch (tw.property) {
                    case Component::UITweenProperty::Position:
                        if (auto* tr = e.try_get_mut<Component::Transform2D>()) {
                            tr->position = {cur.x, cur.y};
                        }
                        break;
                    case Component::UITweenProperty::Scale:
                        if (auto* tr = e.try_get_mut<Component::Transform2D>()) {
                            tr->scale = {cur.x, cur.y};
                        }
                        break;
                    case Component::UITweenProperty::Color:
                        UITweenDetail::applyColorOrAlpha(e, cur, false);
                        break;
                    case Component::UITweenProperty::Alpha:
                        UITweenDetail::applyColorOrAlpha(e, {1.f, 1.f, 1.f, cur.x}, true);
                        break;
                }

                if (finished) {
                    auto cb = tw.onComplete;
                    const bool destroy = tw.destroyOnComplete;
                    const bool removeComp = tw.removeComponentOnComplete;
                    if (cb) cb(e);
                    if (destroy) {
                        e.destruct();
                    } else if (removeComp) {
                        e.remove<Component::UITween>();
                    }
                }
            });
    }
};

} // namespace Module
} // namespace Lu
