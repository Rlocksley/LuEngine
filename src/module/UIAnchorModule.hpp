#pragma once

#include "flecs.h"
#include "UIAnchor.hpp"
#include "Window.hpp"
#include "component/Transform2D.hpp"
#include <algorithm>
#include <cmath>

namespace Lu {
namespace Module {

namespace UIAnchorDetail {
    inline glm::vec2 defaultPivotFor(const Component::UIAnchorPreset preset) {
        using P = Component::UIAnchorPreset;
        switch (preset) {
            case P::TopLeft:       return {0.0f, 0.0f};
            case P::TopCenter:     return {0.5f, 0.0f};
            case P::TopRight:      return {1.0f, 0.0f};
            case P::MiddleLeft:    return {0.0f, 0.5f};
            case P::Center:        return {0.5f, 0.5f};
            case P::MiddleRight:   return {1.0f, 0.5f};
            case P::BottomLeft:    return {0.0f, 1.0f};
            case P::BottomCenter:  return {0.5f, 1.0f};
            case P::BottomRight:   return {1.0f, 1.0f};
            default:               return {0.0f, 0.0f};
        }
    }

    inline void applyAnchor(flecs::entity e, const Component::UIAnchor& anchor, Component::Transform2D& transform) {
        glm::vec2 parentSize = Core::getWindowSize();
        if (anchor.matchParent) {
            const flecs::entity parent = e.parent();
            if (parent.is_valid()) {
                if (const auto* rect = parent.try_get<Component::UIRect>()) {
                    if (rect->size.x > 0.f && rect->size.y > 0.f) {
                        parentSize = rect->size;
                    }
                }
            }
        }

        glm::vec2 widgetSize = anchor.size;
        if (const auto* rect = e.try_get<Component::UIRect>()) {
            if (widgetSize.x <= 0.f) widgetSize.x = rect->size.x;
            if (widgetSize.y <= 0.f) widgetSize.y = rect->size.y;
        }

        const glm::vec2 defPivot = defaultPivotFor(anchor.preset);
        const glm::vec2 pivot{
            anchor.pivot.x >= 0.f ? anchor.pivot.x : defPivot.x,
            anchor.pivot.y >= 0.f ? anchor.pivot.y : defPivot.y
        };

        glm::vec2 pos{0.f, 0.f};
        glm::vec2 outSize = widgetSize;
        bool updateRect = false;

        using P = Component::UIAnchorPreset;
        switch (anchor.preset) {
            case P::TopLeft:      pos = glm::vec2(0.f, 0.f) + anchor.offset - pivot * widgetSize; break;
            case P::TopCenter:    pos = glm::vec2(parentSize.x * 0.5f, 0.f) + anchor.offset - pivot * widgetSize; break;
            case P::TopRight:     pos = glm::vec2(parentSize.x, 0.f) + anchor.offset - pivot * widgetSize; break;
            case P::MiddleLeft:   pos = glm::vec2(0.f, parentSize.y * 0.5f) + anchor.offset - pivot * widgetSize; break;
            case P::Center:       pos = parentSize * 0.5f + anchor.offset - pivot * widgetSize; break;
            case P::MiddleRight:  pos = glm::vec2(parentSize.x, parentSize.y * 0.5f) + anchor.offset - pivot * widgetSize; break;
            case P::BottomLeft:   pos = glm::vec2(0.f, parentSize.y) + anchor.offset - pivot * widgetSize; break;
            case P::BottomCenter: pos = glm::vec2(parentSize.x * 0.5f, parentSize.y) + anchor.offset - pivot * widgetSize; break;
            case P::BottomRight:  pos = parentSize + anchor.offset - pivot * widgetSize; break;
            case P::StretchTop:
                pos = glm::vec2(anchor.offset.x, anchor.offset.y);
                outSize = glm::vec2(std::max(0.f, parentSize.x - 2.f * anchor.offset.x), widgetSize.y);
                updateRect = true;
                break;
            case P::StretchBottom:
                outSize = glm::vec2(std::max(0.f, parentSize.x - 2.f * anchor.offset.x), widgetSize.y);
                pos = glm::vec2(anchor.offset.x, parentSize.y - outSize.y - anchor.offset.y);
                updateRect = true;
                break;
            case P::StretchLeft:
                pos = glm::vec2(anchor.offset.x, anchor.offset.y);
                outSize = glm::vec2(widgetSize.x, std::max(0.f, parentSize.y - 2.f * anchor.offset.y));
                updateRect = true;
                break;
            case P::StretchRight:
                outSize = glm::vec2(widgetSize.x, std::max(0.f, parentSize.y - 2.f * anchor.offset.y));
                pos = glm::vec2(parentSize.x - outSize.x - anchor.offset.x, anchor.offset.y);
                updateRect = true;
                break;
            case P::StretchAll:
                pos = anchor.offset;
                outSize = glm::max(glm::vec2(0.f), parentSize - 2.f * anchor.offset - anchor.size);
                updateRect = true;
                break;
        }

        if (std::fabs(transform.position.x - pos.x) > 0.01f || std::fabs(transform.position.y - pos.y) > 0.01f) {
            transform.position = pos;
            e.modified<Component::Transform2D>();
        }
        if (updateRect) {
            const auto* curRect = e.try_get<Component::UIRect>();
            if (!curRect || std::fabs(curRect->size.x - outSize.x) > 0.01f || std::fabs(curRect->size.y - outSize.y) > 0.01f) {
                e.set<Component::UIRect>({outSize});
            }
        }
    }
} // namespace UIAnchorDetail

struct UIAnchor {
    explicit UIAnchor(flecs::world& world) {
        world.component<Component::UIRect>();
        world.component<Component::UILayoutItem>();
        world.component<Component::UIAnchor>();

        world.observer<const Component::UIAnchor, Component::Transform2D>()
            .event(flecs::OnSet)
            .each([](flecs::entity e, const Component::UIAnchor& anchor, Component::Transform2D& transform) {
                UIAnchorDetail::applyAnchor(e, anchor, transform);
            });

        world.system<const Component::UIAnchor, Component::Transform2D>("UIAnchor update")
            .kind(flecs::OnUpdate)
            .each([](flecs::entity e, const Component::UIAnchor& anchor, Component::Transform2D& transform) {
                UIAnchorDetail::applyAnchor(e, anchor, transform);
            });
    }
};

} // namespace Module
} // namespace Lu
