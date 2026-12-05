#pragma once

#include "flecs.h"
#include "ClickBox2D.hpp"
#include "component/Transform2D.hpp"
#include "component/Clip2D.hpp"
#include "component/InputState.hpp"
#include <algorithm>
#include <cmath>

namespace Lu {
namespace Module {

namespace ClickBox2DDetail {
    inline bool isInsideShape(const glm::vec2 local, const Component::ClickBox2D& box) {
        if (box.shape == Component::ClickShape::Rect) {
            return local.x >= box.position.x && local.y >= box.position.y &&
                   local.x <= box.position.x + box.size.x &&
                   local.y <= box.position.y + box.size.y;
        }
        const glm::vec2 half = box.size * 0.5f;
        const glm::vec2 p = local - (box.position + half);
        if (box.shape == Component::ClickShape::Circle) {
            const glm::vec2 np = p / glm::max(half, glm::vec2(1e-4f));
            return glm::dot(np, np) <= 1.0f;
        }
        // Hexagon (matches sdHexagon in mesh2d_ui_surface.frag)
        const float r = std::min(half.x, half.y);
        if (r <= 0.f) return false;
        const glm::vec3 k(-0.866025404f, 0.5f, 0.577350269f);
        glm::vec2 q = glm::abs(p);
        q -= 2.0f * std::min(glm::dot(glm::vec2(k.x, k.y), q), 0.0f) * glm::vec2(k.x, k.y);
        q -= glm::vec2(std::clamp(q.x, -k.z * r, k.z * r), r);
        return (glm::length(q) * (q.y < 0.f ? -1.f : 1.f)) <= 0.0f;
    }

    inline bool isHigherZ(const uint32_t zA, const flecs::entity_t idA,
                          const uint32_t zB, const flecs::entity_t idB) {
        return (zA > zB) || (zA == zB && idA > idB);
    }
} // namespace ClickBox2DDetail

struct ClickBox2D {
    explicit ClickBox2D(flecs::world& world) {
        world.component<Component::ClickBox2D>();
        world.component<Component::ClickBox2DState>().add(flecs::Singleton);
        world.component<Component::UIInputContext>().add(flecs::Singleton);
        world.set<Component::ClickBox2DState>({});
        world.set<Component::UIInputContext>({});

        auto boxQuery = world.query_builder<
            const Component::WorldTransform2D,
            Component::ClickBox2D,
            const Component::EffectiveClip2D*>()
            .term_at(0).up()
            .term_at(2).up().optional()
            .build();

        world.system<const Component::InputState, Component::ClickBox2DState, Component::UIInputContext>("Update ClickBox2D")
            .kind(flecs::PostUpdate)
            .each([boxQuery](const Component::InputState& input,
                             Component::ClickBox2DState& cbState,
                             Component::UIInputContext& ctx) {
                // Keep legacy ClickBox2DState and UIInputContext in sync (cbState.suppressHover is authoritative;
                // never OR with ctx.suppressHover or it latches permanently to true after the first drag!).
                const bool suppressHover = cbState.suppressHover;
                ctx.suppressHover = suppressHover;

                if (cbState.captured.id() != 0 &&
                    (!cbState.captured.is_alive() || !cbState.captured.has<Component::ClickBox2D>())) {
                    cbState.captured = flecs::entity{};
                }
                if (ctx.activeModal.id() != 0 && !ctx.activeModal.is_alive()) {
                    ctx.activeModal = flecs::entity{};
                }

                // Modal Z floor (blocks all pointer input below the active modal)
                uint32_t modalMinZ = 0u;
                if (ctx.activeModal.id() != 0) {
                    if (const auto* mt = ctx.activeModal.try_get<Component::WorldTransform2D>()) {
                        modalMinZ = mt->positionZ;
                    }
                }

                // Live modifier snapshot
                ctx.modifiers.shift = input.keys[GLFW_KEY_LEFT_SHIFT].down || input.keys[GLFW_KEY_RIGHT_SHIFT].down;
                ctx.modifiers.ctrl  = input.keys[GLFW_KEY_LEFT_CONTROL].down || input.keys[GLFW_KEY_RIGHT_CONTROL].down;
                ctx.modifiers.alt   = input.keys[GLFW_KEY_LEFT_ALT].down || input.keys[GLFW_KEY_RIGHT_ALT].down;

                const glm::vec2 mouse = input.getCursorPosition();
                const bool leftPressed   = input.wasMouseButtonPressedThisFrame(MouseButton::mouseLeft);
                const bool leftReleased  = input.wasMouseButtonReleasedThisFrame(MouseButton::mouseLeft);
                const bool rightPressed  = input.wasMouseButtonPressedThisFrame(MouseButton::mouseRight);
                const bool rightReleased = input.wasMouseButtonReleasedThisFrame(MouseButton::mouseRight);
                const bool midPressed    = input.wasMouseButtonPressedThisFrame(MouseButton::mouseMiddle);
                const bool midReleased   = input.wasMouseButtonReleasedThisFrame(MouseButton::mouseMiddle);

                auto isPointInside = [&](const Component::WorldTransform2D& transform,
                                         const Component::ClickBox2D& box,
                                         const Component::EffectiveClip2D* clip) -> bool {
                    if (!box.enabled || box.size.x <= 0.f || box.size.y <= 0.f) return false;
                    if (modalMinZ > 0u && transform.positionZ < modalMinZ) return false;
                    if (clip != nullptr && !clip->unclipped) {
                        if (mouse.x < clip->position.x || mouse.y < clip->position.y ||
                            mouse.x > clip->position.x + clip->size.x ||
                            mouse.y > clip->position.y + clip->size.y) {
                            return false;
                        }
                    }
                    const glm::vec2 local = glm::vec2(glm::inverse(transform.getMatrix()) *
                                                      glm::vec4(mouse, 0.f, 1.f));
                    return ClickBox2DDetail::isInsideShape(local, box);
                };

                // Pass 1: find top-most blocking box, top-most hover box, and top-most scroll target.
                flecs::entity topBlocking;
                uint32_t topBlockingZ = 0u;
                flecs::entity topHover;
                uint32_t topHoverZ = 0u;
                flecs::entity topScroll;
                uint32_t topScrollZ = 0u;

                boxQuery.each([&](flecs::entity e, const Component::WorldTransform2D& transform,
                                  Component::ClickBox2D& box, const Component::EffectiveClip2D* clip) {
                    if (!isPointInside(transform, box, clip)) return;

                    if (box.blockPointer && !box.passThroughHover) {
                        if (topBlocking.id() == 0 ||
                            ClickBox2DDetail::isHigherZ(transform.positionZ, e.id(), topBlockingZ, topBlocking.id())) {
                            topBlocking = e;
                            topBlockingZ = transform.positionZ;
                        }
                    }
                    if (!box.passThroughHover) {
                        if (topHover.id() == 0 ||
                            ClickBox2DDetail::isHigherZ(transform.positionZ, e.id(), topHoverZ, topHover.id())) {
                            topHover = e;
                            topHoverZ = transform.positionZ;
                        }
                    }
                    if (box.isScrollTarget) {
                        if (topScroll.id() == 0 ||
                            ClickBox2DDetail::isHigherZ(transform.positionZ, e.id(), topScrollZ, topScroll.id())) {
                            topScroll = e;
                            topScrollZ = transform.positionZ;
                        }
                    }
                });

                // If a higher-Z blocking panel outside the scroll container's hierarchy sits above it,
                // block scrolling through it (but allow scrolling when hovering children inside the container).
                if (topScroll.id() != 0 && topBlocking.id() != 0 &&
                    topBlocking != topScroll && topBlockingZ > topScrollZ) {
                    const flecs::entity scrollOwner = topScroll.parent();
                    bool blockingInsideScroll = false;
                    if (scrollOwner.is_valid()) {
                        for (flecs::entity cur = topBlocking; cur.is_valid(); cur = cur.parent()) {
                            if (cur == scrollOwner) {
                                blockingInsideScroll = true;
                                break;
                            }
                        }
                    }
                    if (!blockingInsideScroll) {
                        topScroll = flecs::entity{};
                    }
                }

                // Top-most click candidate is topHover (or topBlocking if no non-passthrough hover)
                const flecs::entity topClickCandidate = topHover.id() != 0 ? topHover : topBlocking;

                // Double-click detection on left press
                bool isDoubleClick = false;
                if (leftPressed && cbState.captured.id() == 0 && topClickCandidate.id() != 0) {
                    const double now = input.getMouseButtonPressStartedAt(MouseButton::mouseLeft);
                    if (ctx.lastClickEntity == topClickCandidate && (now - ctx.lastClickTime) <= ctx.doubleClickWindow) {
                        isDoubleClick = true;
                        ctx.lastClickEntity = flecs::entity{};
                        ctx.lastClickTime = -10.0;
                    } else {
                        ctx.lastClickEntity = topClickCandidate;
                        ctx.lastClickTime = now;
                    }
                }

                // Pass 2: dispatch tags and update box states.
                boxQuery.each([&](flecs::entity e, const Component::WorldTransform2D& transform,
                                  Component::ClickBox2D& box, const Component::EffectiveClip2D* clip) {
                    e.remove<Component::ClickBox2DHoveredEnter>();
                    e.remove<Component::ClickBox2DHoveredExit>();
                    e.remove<Component::ClickBox2DClicked>();
                    e.remove<Component::ClickBox2DReleased>();
                    e.remove<Component::ClickBox2DRightClicked>();
                    e.remove<Component::ClickBox2DRightReleased>();
                    e.remove<Component::ClickBox2DMiddleClicked>();
                    e.remove<Component::ClickBox2DMiddleReleased>();
                    e.remove<Component::ClickBox2DDoubleClicked>();

                    const bool rawHovered = isPointInside(transform, box, clip);

                    // Left button
                    if (leftPressed && cbState.captured.id() == 0 && e == topClickCandidate) {
                        cbState.captured = e;
                        box.pressed = true;
                        e.add<Component::ClickBox2DPressed>();
                        e.add<Component::ClickBox2DClicked>();
                        if (isDoubleClick) e.add<Component::ClickBox2DDoubleClicked>();
                    }
                    if (leftReleased || !box.enabled) {
                        if (box.pressed) e.add<Component::ClickBox2DReleased>();
                        box.pressed = false;
                        e.remove<Component::ClickBox2DPressed>();
                        if (cbState.captured == e) cbState.captured = flecs::entity{};
                    }

                    // Right button (top-most only)
                    if (rightPressed && e == topClickCandidate) {
                        e.add<Component::ClickBox2DRightPressed>();
                        e.add<Component::ClickBox2DRightClicked>();
                    }
                    if (rightReleased || !box.enabled) {
                        if (e.has<Component::ClickBox2DRightPressed>()) e.add<Component::ClickBox2DRightReleased>();
                        e.remove<Component::ClickBox2DRightPressed>();
                    }

                    // Middle button (top-most only)
                    if (midPressed && e == topClickCandidate) {
                        e.add<Component::ClickBox2DMiddlePressed>();
                        e.add<Component::ClickBox2DMiddleClicked>();
                    }
                    if (midReleased || !box.enabled) {
                        if (e.has<Component::ClickBox2DMiddlePressed>()) e.add<Component::ClickBox2DMiddleReleased>();
                        e.remove<Component::ClickBox2DMiddlePressed>();
                    }

                    // Top-most hover (with passThroughHover support)
                    bool hovered = false;
                    if (!suppressHover && rawHovered) {
                        const bool occludedByBlocker = (topBlocking.id() != 0 && topBlocking != e &&
                            ClickBox2DDetail::isHigherZ(topBlockingZ, topBlocking.id(), transform.positionZ, e.id()));
                        const bool eligible = box.passThroughHover
                            ? !occludedByBlocker
                            : (e == topHover);
                        if (eligible) {
                            if (cbState.captured.id() != 0 && cbState.captured != e) {
                                hovered = box.hovered;
                            } else {
                                hovered = true;
                            }
                        }
                    }

                    if (hovered && !box.hovered) e.add<Component::ClickBox2DHoveredEnter>();
                    if (!hovered && box.hovered) e.add<Component::ClickBox2DHoveredExit>();
                    if (hovered) e.add<Component::ClickBox2DHovered>();
                    else e.remove<Component::ClickBox2DHovered>();

                    box.hovered = hovered;
                });

                if (leftReleased) {
                    cbState.captured = flecs::entity{};
                }

                // Publish UIInputContext snapshot
                ctx.topHoverEntity      = suppressHover ? flecs::entity{} : topHover;
                ctx.topScrollTarget     = topScroll;
                ctx.capturedEntity      = cbState.captured;
                ctx.pointerOverUI       = (topBlocking.id() != 0) || (topHover.id() != 0) || (ctx.activeModal.id() != 0);
                ctx.pointerCapturedByUI = (cbState.captured.id() != 0) || suppressHover;
            });
    }
};

} // namespace Module
} // namespace Lu
