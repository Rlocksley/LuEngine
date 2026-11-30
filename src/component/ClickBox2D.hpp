#pragma once

#include "Global.hpp"
#include "component/Transform2D.hpp"
#include "component/Clip2D.hpp"
#include "component/InputState.hpp"

namespace Lu {
namespace Component {

// Hit rectangle in the local pixel space of the nearest Transform2D ancestor.
struct ClickBox2D {
    glm::vec2 position{0.f};
    glm::vec2 size{0.f};
    bool enabled{true};
    bool hovered{false};
    bool pressed{false};
};

// Singleton state coordinating pointer capture, top-most click selection, and drag hover suppression.
struct ClickBox2DState {
    flecs::entity captured;      // ClickBox2D currently holding the left mouse press
    bool suppressHover{false};   // When true (e.g. active drag), no ClickBox2D enters or stays hovered
};

struct ClickBox2DHoveredEnter {};
struct ClickBox2DHoveredExit {};
struct ClickBox2DHovered {};
struct ClickBox2DClicked {};
struct ClickBox2DPressed {};
struct ClickBox2DReleased {};

}

namespace Module {
struct ClickBox2D {
    explicit ClickBox2D(flecs::world& world) {
        world.component<Component::ClickBox2D>();
        world.component<Component::ClickBox2DState>().add(flecs::Singleton);
        world.set<Component::ClickBox2DState>({});

        // Like Mesh2D and Text2D, a ClickBox2D is a leaf whose transform is
        // inherited from its nearest Transform2D ancestor.
        // If the box has a Clip2D ancestor (e.g. inside a UIScrollList) the part of the box that is
        // clipped away is not clickable / hoverable: the cursor has to be inside the Clip2D too.
        auto boxQuery = world.query_builder<
            const Component::WorldTransform2D,
            Component::ClickBox2D,
            const Component::Clip2D*>()
            .term_at(0).up()
            .term_at(2).up().optional()
            .build();

        world.system<const Component::InputState, Component::ClickBox2DState>("Update ClickBox2D")
            .kind(flecs::PostUpdate)
            .each([boxQuery](const Component::InputState& input, Component::ClickBox2DState& cbState)  {
                if (cbState.captured.id() != 0 &&
                    (!cbState.captured.is_alive() || !cbState.captured.has<Component::ClickBox2D>())) {
                    cbState.captured = flecs::entity{};
                }

                const glm::vec2 mouse = input.getCursorPosition();
                const bool pressedThisFrame = input.wasMouseButtonPressedThisFrame(MouseButton::mouseLeft);
                const bool releasedThisFrame = input.wasMouseButtonReleasedThisFrame(MouseButton::mouseLeft);

                auto isPointInside = [&](const Component::WorldTransform2D& transform,
                                         const Component::ClickBox2D& box,
                                         const Component::Clip2D* clip) -> bool {
                    if (!box.enabled || box.size.x <= 0.f || box.size.y <= 0.f) return false;
                    const bool insideClip = clip == nullptr ||
                        (mouse.x >= clip->position.x && mouse.y >= clip->position.y &&
                         mouse.x <= clip->position.x + clip->size.x && mouse.y <= clip->position.y + clip->size.y);
                    if (!insideClip) return false;
                    const glm::vec2 local = glm::vec2(glm::inverse(transform.getMatrix()) *
                        glm::vec4(mouse, 0.f, 1.f));
                    return local.x >= box.position.x && local.y >= box.position.y &&
                           local.x <= box.position.x + box.size.x &&
                           local.y <= box.position.y + box.size.y;
                };

                // When overlapping boxes are clicked, only the top-most (highest positionZ) receives the click.
                flecs::entity topClickCandidate;
                uint32_t topClickZ = 0;
                if (pressedThisFrame && cbState.captured.id() == 0) {
                    boxQuery.each([&](flecs::entity e, const Component::WorldTransform2D& transform,
                                      Component::ClickBox2D& box, const Component::Clip2D* clip) {
                        if (!isPointInside(transform, box, clip)) return;
                        if (topClickCandidate.id() == 0 || transform.positionZ > topClickZ ||
                            (transform.positionZ == topClickZ && e.id() > topClickCandidate.id())) {
                            topClickCandidate = e;
                            topClickZ = transform.positionZ;
                        }
                    });
                }

                boxQuery.each([&](flecs::entity e, const Component::WorldTransform2D& transform,
                                  Component::ClickBox2D& box, const Component::Clip2D* clip) {
                    e.remove<Component::ClickBox2DHoveredEnter>();
                    e.remove<Component::ClickBox2DHoveredExit>();
                    e.remove<Component::ClickBox2DClicked>();
                    e.remove<Component::ClickBox2DReleased>();

                    const bool rawHovered = isPointInside(transform, box, clip);

                    if (pressedThisFrame && cbState.captured.id() == 0 && e == topClickCandidate) {
                        cbState.captured = e;
                        box.pressed = true;
                        e.add<Component::ClickBox2DPressed>();
                        e.add<Component::ClickBox2DClicked>();
                    }
                    if (releasedThisFrame || !box.enabled) {
                        if (box.pressed) e.add<Component::ClickBox2DReleased>();
                        box.pressed = false;
                        e.remove<Component::ClickBox2DPressed>();
                        if (cbState.captured == e) cbState.captured = flecs::entity{};
                    }

                    // Hover applies to all boxes under the cursor unless suppressed by an active drag
                    // or blocked from entering new boxes while another box holds mouse capture.
                    bool hovered = false;
                    if (!cbState.suppressHover) {
                        if (cbState.captured.id() != 0 && cbState.captured != e) {
                            hovered = box.hovered && rawHovered;
                        } else {
                            hovered = rawHovered;
                        }
                    }

                    if (hovered && !box.hovered) e.add<Component::ClickBox2DHoveredEnter>();
                    if (!hovered && box.hovered) e.add<Component::ClickBox2DHoveredExit>();
                    if (hovered) e.add<Component::ClickBox2DHovered>();
                    else e.remove<Component::ClickBox2DHovered>();

                    box.hovered = hovered;
                });

                if (releasedThisFrame) {
                    cbState.captured = flecs::entity{};
                }
            });
    }
};
}
}
