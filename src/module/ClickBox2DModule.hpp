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

namespace ClickBoxDetail {
    inline bool isAliveClickBox(flecs::entity e) {
        return e.id() != 0 && e.is_alive() && e.has<Component::ClickBox2D>();
    }

    inline bool hitTestLocal(const glm::vec2 local, const Component::ClickBox2D& box) {
        if (box.size.x <= 0.f || box.size.y <= 0.f) return false;
        const glm::vec2 rel = local - box.position;
        if (rel.x < 0.f || rel.y < 0.f || rel.x > box.size.x || rel.y > box.size.y) {
            return false;
        }
        if (box.shape == Component::ClickShape::Rect) {
            return true;
        }
        const glm::vec2 half = box.size * 0.5f;
        const glm::vec2 p = rel - half;
        if (box.shape == Component::ClickShape::Circle) {
            const glm::vec2 norm = p / glm::max(half, glm::vec2(1e-4f));
            return glm::dot(norm, norm) <= 1.0f;
        }
        // Regular hexagon inscribed in bounding box (matches sdHexagon in mesh2d_ui_surface.frag)
        const float r = std::min(half.x, half.y);
        const glm::vec2 q = glm::abs(p);
        return (q.y <= r) && (0.866025404f * q.x + 0.5f * q.y <= r);
    }

    inline bool isHigherCandidate(const uint32_t candZ, const flecs::entity candE,
                                  const uint32_t bestZ, const flecs::entity bestE) {
        return bestE.id() == 0 || candZ > bestZ || (candZ == bestZ && candE.id() > bestE.id());
    }
} // namespace ClickBoxDetail

struct ClickBox2D {
    explicit ClickBox2D(flecs::world& world) {
        world.component<Component::ClickBox2D>();
        world.component<Component::ClickBox2DState>().add(flecs::Singleton);
        world.component<Component::UIInputContext>().add(flecs::Singleton);
        world.set<Component::ClickBox2DState>({});
        world.set<Component::UIInputContext>({});

        // Reset per-frame keyboard capture accumulator before widgets run in OnUpdate.
        world.system<Component::UIInputContext>("UIInputContext Begin Frame")
            .kind(flecs::PreUpdate)
            .each([](Component::UIInputContext& ctx) {
                ctx.keyboardCapturedThisFrame = false;
            });

        // Inherit nearest WorldTransform2D and nearest EffectiveClip2D (supports Intersect, Override, Unclipped).
        auto boxQuery = world.query_builder<
            const Component::WorldTransform2D,
            Component::ClickBox2D,
            const Component::EffectiveClip2D*>()
            .term_at(0).up()
            .term_at(2).up().optional()
            .build();

        world.system<const Component::InputState, Component::ClickBox2DState, Component::UIInputContext>("Update ClickBox2D")
            .kind(flecs::PostUpdate)
            .each([boxQuery](flecs::iter& it, size_t, const Component::InputState& input,
                             Component::ClickBox2DState& cbState, Component::UIInputContext& ctx) {
                ctx.clockSeconds += static_cast<double>(std::clamp(it.delta_time(), 0.f, 0.25f));

                // Synchronize legacy ClickBox2DState.suppressHover with UIInputContext.suppressHover
                const bool suppressHover = cbState.suppressHover || ctx.suppressHover;

                if (!ClickBoxDetail::isAliveClickBox(ctx.capturedEntity)) ctx.capturedEntity = flecs::entity{};
                if (!ClickBoxDetail::isAliveClickBox(ctx.rightCapturedEntity)) ctx.rightCapturedEntity = flecs::entity{};
                if (!ClickBoxDetail::isAliveClickBox(ctx.middleCapturedEntity)) ctx.middleCapturedEntity = flecs::entity{};
                if (ctx.activeModal.id() != 0 && !ctx.activeModal.is_alive()) {
                    ctx.activeModal = flecs::entity{};
                    ctx.activeModalMinZ = 0u;
                }
                if (ctx.focusedEntity.id() != 0 && !ctx.focusedEntity.is_alive()) {
                    ctx.focusedEntity = flecs::entity{};
                }

                const glm::vec2 mouse = input.getCursorPosition();
                const bool leftPressed = input.wasMouseButtonPressedThisFrame(MouseButton::mouseLeft);
                const bool leftReleased = input.wasMouseButtonReleasedThisFrame(MouseButton::mouseLeft);
                const bool rightPressed = input.wasMouseButtonPressedThisFrame(MouseButton::mouseRight);
                const bool rightReleased = input.wasMouseButtonReleasedThisFrame(MouseButton::mouseRight);
                const bool middlePressed = input.wasMouseButtonPressedThisFrame(MouseButton::mouseMiddle);
                const bool middleReleased = input.wasMouseButtonReleasedThisFrame(MouseButton::mouseMiddle);

                ctx.modifiers = Component::UIMouseModifiers{
                    input.isShiftDown(), input.isCtrlDown(), input.isAltDown()
                };

                const bool modalActive = ctx.activeModal.id() != 0 && ctx.activeModal.is_alive();

                auto isPointInside = [&](const Component::WorldTransform2D& transform,
                                         const Component::ClickBox2D& box,
                                         const Component::EffectiveClip2D* clip) -> bool {
                    if (!box.enabled || box.size.x <= 0.f || box.size.y <= 0.f) return false;
                    if (modalActive && transform.positionZ < ctx.activeModalMinZ) return false;
                    if (clip != nullptr && !clip->unclipped) {
                        if (mouse.x < clip->position.x || mouse.y < clip->position.y ||
                            mouse.x > clip->position.x + clip->size.x ||
                            mouse.y > clip->position.y + clip->size.y) {
                            return false;
                        }
                    }
                    const glm::vec2 local = glm::vec2(glm::inverse(transform.getMatrix()) *
                        glm::vec4(mouse, 0.f, 1.f));
                    return ClickBoxDetail::hitTestLocal(local, box);
                };

                // Pass 1: find top-most blocking hit, top-most hoverable hit, and top-most scrollable hit.
                flecs::entity topHit;
                uint32_t topHitZ = 0;
                flecs::entity topBlocking;
                uint32_t topBlockingZ = 0;
                flecs::entity topScroll;
                uint32_t topScrollZ = 0;

                boxQuery.each([&](flecs::entity e, const Component::WorldTransform2D& transform,
                                  Component::ClickBox2D& box, const Component::EffectiveClip2D* clip) {
                    if (!isPointInside(transform, box, clip)) return;
                    if (box.blockPointer && ClickBoxDetail::isHigherCandidate(transform.positionZ, e, topBlockingZ, topBlocking)) {
                        topBlocking = e;
                        topBlockingZ = transform.positionZ;
                    }
                    if (!box.passThroughHover && ClickBoxDetail::isHigherCandidate(transform.positionZ, e, topHitZ, topHit)) {
                        topHit = e;
                        topHitZ = transform.positionZ;
                    }
                    if (box.scrollable && ClickBoxDetail::isHigherCandidate(transform.positionZ, e, topScrollZ, topScroll)) {
                        topScroll = e;
                        topScrollZ = transform.positionZ;
                    }
                });

                // A non-scrollable blocking panel above a scrollable container blocks wheel scroll to lower layers.
                if (topScroll.id() != 0 && topBlocking.id() != 0 && topBlockingZ > topScrollZ) {
                    // Allow scrolling if the top blocking entity is a descendant of the scrollable container
                    // (e.g., hovering a UIButton inside a UIScrollList should still scroll the UIScrollList!).
                    bool isDescendant = false;
                    flecs::entity cur = topBlocking;
                    flecs::entity scrollOwner = topScroll.parent().is_valid() ? topScroll.parent() : topScroll;
                    while (cur.is_valid()) {
                        if (cur == topScroll || cur == scrollOwner) {
                            isDescendant = true;
                            break;
                        }
                        cur = cur.parent();
                    }
                    if (!isDescendant) {
                        topScroll = flecs::entity{};
                    }
                }

                ctx.topScrollTarget = topScroll;
                ctx.topHoverEntity = suppressHover ? flecs::entity{} : topHit;
                ctx.pointerOverUI = (topBlocking.id() != 0 || topHit.id() != 0);

                // Pass 2: update press/release/click/double-click/hover state & tags.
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

                    const bool rawInside = isPointInside(transform, box, clip);

                    // Left mouse button
                    if (leftPressed && ctx.capturedEntity.id() == 0 && e == topHit) {
                        ctx.capturedEntity = e;
                        box.pressed = true;
                        e.add<Component::ClickBox2DPressed>();
                        e.add<Component::ClickBox2DClicked>();

                        if (ctx.lastClickedEntity == e && (ctx.clockSeconds - ctx.lastClickTime) <= ctx.doubleClickWindow) {
                            e.add<Component::ClickBox2DDoubleClicked>();
                            ctx.lastClickedEntity = flecs::entity{};
                            ctx.lastClickTime = -10.0;
                        } else {
                            ctx.lastClickedEntity = e;
                            ctx.lastClickTime = ctx.clockSeconds;
                        }
                    }
                    if (leftReleased || !box.enabled) {
                        if (box.pressed) e.add<Component::ClickBox2DReleased>();
                        box.pressed = false;
                        e.remove<Component::ClickBox2DPressed>();
                        if (ctx.capturedEntity == e) ctx.capturedEntity = flecs::entity{};
                    }

                    // Right mouse button
                    if (rightPressed && ctx.rightCapturedEntity.id() == 0 && e == topHit) {
                        ctx.rightCapturedEntity = e;
                        box.rightPressed = true;
                        e.add<Component::ClickBox2DRightPressed>();
                        e.add<Component::ClickBox2DRightClicked>();
                    }
                    if (rightReleased || !box.enabled) {
                        if (box.rightPressed) e.add<Component::ClickBox2DRightReleased>();
                        box.rightPressed = false;
                        e.remove<Component::ClickBox2DRightPressed>();
                        if (ctx.rightCapturedEntity == e) ctx.rightCapturedEntity = flecs::entity{};
                    }

                    // Middle mouse button
                    if (middlePressed && ctx.middleCapturedEntity.id() == 0 && e == topHit) {
                        ctx.middleCapturedEntity = e;
                        box.middlePressed = true;
                        e.add<Component::ClickBox2DMiddlePressed>();
                        e.add<Component::ClickBox2DMiddleClicked>();
                    }
                    if (middleReleased || !box.enabled) {
                        if (box.middlePressed) e.add<Component::ClickBox2DMiddleReleased>();
                        box.middlePressed = false;
                        e.remove<Component::ClickBox2DMiddlePressed>();
                        if (ctx.middleCapturedEntity == e) ctx.middleCapturedEntity = flecs::entity{};
                    }

                    // Top-most hover (with passThroughHover allowed to observe passively)
                    bool hovered = false;
                    if (!suppressHover) {
                        const bool eligible = (e == topHit) || (box.passThroughHover && rawInside);
                        if (ctx.capturedEntity.id() != 0 && ctx.capturedEntity != e) {
                            hovered = box.hovered && eligible;
                        } else {
                            hovered = eligible;
                        }
                    }

                    if (hovered && !box.hovered) e.add<Component::ClickBox2DHoveredEnter>();
                    if (!hovered && box.hovered) e.add<Component::ClickBox2DHoveredExit>();
                    if (hovered) e.add<Component::ClickBox2DHovered>();
                    else e.remove<Component::ClickBox2DHovered>();

                    box.hovered = hovered;
                });

                if (leftReleased) ctx.capturedEntity = flecs::entity{};
                if (rightReleased) ctx.rightCapturedEntity = flecs::entity{};
                if (middleReleased) ctx.middleCapturedEntity = flecs::entity{};

                ctx.pointerCapturedByUI = (ctx.capturedEntity.id() != 0 ||
                                           ctx.rightCapturedEntity.id() != 0 ||
                                           ctx.middleCapturedEntity.id() != 0 ||
                                           suppressHover);
                ctx.keyboardCapturedByUI = ctx.keyboardCapturedThisFrame;
                cbState.captured = ctx.capturedEntity;
            });
    }
};

} // namespace Module
} // namespace Lu
