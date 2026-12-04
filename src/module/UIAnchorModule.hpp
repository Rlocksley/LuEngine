#pragma once

#include "flecs.h"
#include "UIAnchor.hpp"
#include "UIPanel.hpp"
#include "Window.hpp"
#include "Swapchain.hpp"
#include "component/Transform2D.hpp"
#include <algorithm>
#include <cmath>

namespace Lu {
namespace Module {

namespace UIAnchorDetail {
    inline glm::vec2 getViewportSize() {
        if (Core::vkExtent2D.width > 0 && Core::vkExtent2D.height > 0) {
            return {static_cast<float>(Core::vkExtent2D.width), static_cast<float>(Core::vkExtent2D.height)};
        }
        return {
            static_cast<float>(std::max(Core::windowWidth, 1u)),
            static_cast<float>(std::max(Core::windowHeight, 1u))
        };
    }

    inline glm::vec2 defaultPivotFor(const Component::UIAnchorPreset preset) {
        using P = Component::UIAnchorPreset;
        switch (preset) {
            case P::TopLeft:       return {0.f, 0.f};
            case P::TopCenter:     return {0.5f, 0.f};
            case P::TopRight:      return {1.f, 0.f};
            case P::MiddleLeft:    return {0.f, 0.5f};
            case P::Center:        return {0.5f, 0.5f};
            case P::MiddleRight:   return {1.f, 0.5f};
            case P::BottomLeft:    return {0.f, 1.f};
            case P::BottomCenter:  return {0.5f, 1.f};
            case P::BottomRight:   return {1.f, 1.f};
            case P::StretchTop:    return {0.f, 0.f};
            case P::StretchBottom: return {0.f, 1.f};
            case P::StretchLeft:   return {0.f, 0.f};
            case P::StretchRight:  return {1.f, 0.f};
            case P::StretchAll:    return {0.f, 0.f};
        }
        return {0.f, 0.f};
    }
} // namespace UIAnchorDetail

struct UIAnchor {
    explicit UIAnchor(flecs::world& world) {
        world.component<Component::UIAnchor>();
        world.component<Component::UILayoutItem>();

        world.system<const Component::UIAnchor, Component::Transform2D>("UIAnchor Update")
            .each([](flecs::entity e, const Component::UIAnchor& anchor, Component::Transform2D& transform) {
                glm::vec2 containerSize = UIAnchorDetail::getViewportSize();
                if (anchor.matchParent) {
                    const flecs::entity p = e.parent();
                    if (p.is_valid()) {
                        if (const auto* pr = p.try_get<Component::UIRect>()) {
                            if (pr->size.x > 0.f && pr->size.y > 0.f) containerSize = pr->size;
                        }
                    }
                }

                glm::vec2 widgetSize = anchor.size;
                if (const auto* rect = e.try_get<Component::UIRect>()) {
                    if (widgetSize.x <= 0.f) widgetSize.x = rect->size.x;
                    if (widgetSize.y <= 0.f) widgetSize.y = rect->size.y;
                }

                const glm::vec2 pivot = (anchor.pivot.x >= 0.f && anchor.pivot.y >= 0.f)
                    ? anchor.pivot
                    : UIAnchorDetail::defaultPivotFor(anchor.preset);

                glm::vec2 pos{0.f, 0.f};
                glm::vec2 stretchedSize = widgetSize;
                bool isStretched = false;

                using P = Component::UIAnchorPreset;
                switch (anchor.preset) {
                    case P::TopLeft:
                        pos = anchor.offset - pivot * widgetSize;
                        break;
                    case P::TopCenter:
                        pos = glm::vec2(containerSize.x * 0.5f, 0.f) + anchor.offset - pivot * widgetSize;
                        break;
                    case P::TopRight:
                        pos = glm::vec2(containerSize.x, 0.f) + anchor.offset - pivot * widgetSize;
                        break;
                    case P::MiddleLeft:
                        pos = glm::vec2(0.f, containerSize.y * 0.5f) + anchor.offset - pivot * widgetSize;
                        break;
                    case P::Center:
                        pos = containerSize * 0.5f + anchor.offset - pivot * widgetSize;
                        break;
                    case P::MiddleRight:
                        pos = glm::vec2(containerSize.x, containerSize.y * 0.5f) + anchor.offset - pivot * widgetSize;
                        break;
                    case P::BottomLeft:
                        pos = glm::vec2(0.f, containerSize.y) + anchor.offset - pivot * widgetSize;
                        break;
                    case P::BottomCenter:
                        pos = glm::vec2(containerSize.x * 0.5f, containerSize.y) + anchor.offset - pivot * widgetSize;
                        break;
                    case P::BottomRight:
                        pos = containerSize + anchor.offset - pivot * widgetSize;
                        break;
                    case P::StretchTop:
                        isStretched = true;
                        stretchedSize = {std::max(0.f, containerSize.x - 2.f * anchor.offset.x), widgetSize.y};
                        pos = {anchor.offset.x, anchor.offset.y};
                        break;
                    case P::StretchBottom:
                        isStretched = true;
                        stretchedSize = {std::max(0.f, containerSize.x - 2.f * anchor.offset.x), widgetSize.y};
                        pos = {anchor.offset.x, containerSize.y - anchor.offset.y - stretchedSize.y};
                        break;
                    case P::StretchLeft:
                        isStretched = true;
                        stretchedSize = {widgetSize.x, std::max(0.f, containerSize.y - 2.f * anchor.offset.y)};
                        pos = {anchor.offset.x, anchor.offset.y};
                        break;
                    case P::StretchRight:
                        isStretched = true;
                        stretchedSize = {widgetSize.x, std::max(0.f, containerSize.y - 2.f * anchor.offset.y)};
                        pos = {containerSize.x - anchor.offset.x - stretchedSize.x, anchor.offset.y};
                        break;
                    case P::StretchAll:
                        isStretched = true;
                        stretchedSize = glm::max(glm::vec2(0.f), containerSize - anchor.offset - anchor.size);
                        pos = anchor.offset;
                        break;
                }

                if (std::fabs(transform.position.x - pos.x) > 0.25f ||
                    std::fabs(transform.position.y - pos.y) > 0.25f) {
                    transform.position = pos;
                }

                // Propagate stretched bounds to UIPanel (if present) when size actually changed.
                if (isStretched && stretchedSize.x > 0.f && stretchedSize.y > 0.f) {
                    if (const auto* panel = e.try_get<Component::UIPanel>()) {
                        if (std::fabs(panel->size.x - stretchedSize.x) > 0.5f ||
                            std::fabs(panel->size.y - stretchedSize.y) > 0.5f) {
                            Component::UIPanel updated = *panel;
                            updated.size = stretchedSize;
                            e.set<Component::UIPanel>(updated);
                        }
                    }
                }
            });
    }
};

} // namespace Module
} // namespace Lu
