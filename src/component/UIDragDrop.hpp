#pragma once

#include "UITheme.hpp"
#include "component/Transform2D.hpp"
#include "component/Clip2D.hpp"
#include <cstdint>
#include <functional>
#include <string>

namespace Lu {
    namespace Component {

        // How a UIDraggable behaves while dragged:
        //   Move   moves the entity's own Transform2D::position (supports escapeClipOnDrag, bounds & revertOnMiss)
        //   Ghost  keeps the source entity in place and spawns a floating unclipped ghost at dragLayer
        enum class UIDragMode : uint8_t { Move, Ghost };

        // Where a Move-mode UIDraggable with revertOnMiss snaps back on a missed drop:
        //   DragStart  returns to the position where the current drag began
        //   Origin     returns to the initial Transform2D::position recorded when UIDraggable was attached
        enum class UIRevertMode : uint8_t { DragStart, Origin };

        // Makes any 2D entity (with Transform2D + Transform2DGpu) draggable.
        // Composes non-destructively with UIButton / UITooltip / UIRadialGauge on the same entity:
        // shares UIButtonState::hit when present so there is never a competing sibling ClickBox2D.
        struct UIDraggable {
            // Optional visuals (matching UIButton). Leave `mesh` unset to wrap existing visuals.
            flecs::entity mesh;
            flecs::entity meshPipeline;
            flecs::entity mesh2;
            flecs::entity meshPipeline2;
            flecs::entity font;
            flecs::entity fontPipeline;
            flecs::entity texture;
            glm::vec4 uvRect{0.f, 0.f, 1.f, 1.f};
            std::string text;
            glm::vec4 color{1.f, 1.f, 1.f, 1.f};
            glm::vec4 hoverColor{0.f, 0.f, 0.f, -1.f};   // alpha < 0: keep `color`
            glm::vec4 dragColor{0.f, 0.f, 0.f, -1.f};    // alpha < 0: keep `hoverColor` / `color`
            glm::vec4 textColor{1.f, 1.f, 1.f, 1.f};
            float fontSize{-1.0f};
            glm::vec4 meshParams{0.f, 0.f, 0.f, 0.f};
            glm::vec4 mesh2Param{0.f, 0.f, 0.f, 0.f};
            glm::vec4 mesh2Color{0.f, 0.f, 0.f, 0.f};
            glm::vec4 dragMesh2Color{0.f, 0.f, 0.f, -1.f}; // alpha < 0: keep `mesh2Color`
            float lineSpacing{0.f};
            float maxWidth{0.f};
            Lu::TextAlign align{Lu::TextAlign::Center};
            Transform2D textTransform{.positionZ = 2};

            // Size and hit rectangle (in local pixels of this entity's Transform2D).
            glm::vec2 size{64.f, 64.f};
            glm::vec2 hitOffset{0.f, 0.f};
            glm::vec2 hitSize{0.f, 0.f};                 // <= 0 on an axis falls back to `size`

            // Drag behavior.
            bool enabled{true};
            UIDragMode mode{UIDragMode::Move};
            uint32_t group{1u};                          // bitmask matched against UIDropZone::acceptMask
            float dragThreshold{4.f};                    // screen pixels before drag starts (0 = immediate)
            uint32_t dragLayer{UI::Layer::DragLayer};    // target world positionZ while dragging
            bool raiseOnDrag{true};                      // Move mode: raise world positionZ to dragLayer while dragged
            bool escapeClipOnDrag{true};                 // Move mode: attach Clip2D(Unclipped) on drag start, restore on end
            bool revertOnMiss{false};                    // Move mode: snap back if not dropped on an accepting UIDropZone
            UIRevertMode revertMode{UIRevertMode::DragStart};
            glm::vec4 bounds{0.f, 0.f, 0.f, 0.f};        // Move mode: {minX, minY, maxX, maxY} in parent local space

            // Ghost customization (used when mode == UIDragMode::Ghost).
            float ghostAlpha{0.88f};
            glm::vec2 ghostScale{1.f, 1.f};
            flecs::entity ghostMeshPipeline;
            flecs::entity ghostFontPipeline;
            std::function<void(flecs::entity ghost, flecs::entity source, glm::vec2 size)> createGhost{};

            // Runtime state (maintained by Module::UIDragDrop).
            bool hovered{false};
            bool pressed{false};
            bool dragging{false};

            // Callbacks.
            std::function<void(flecs::entity e)> onHoverEnter{};
            std::function<void(flecs::entity e)> onHoverExit{};
            std::function<void(flecs::entity e)> onDragStart{};
            std::function<void(flecs::entity e, glm::vec2 cursorPos)> onDragMove{};
            std::function<void(flecs::entity e, flecs::entity dropZone)> onDropped{};
            std::function<void(flecs::entity e, glm::vec2 cursorPos)> onDropOutside{};
            std::function<void(flecs::entity e)> onDragCancel{};
            std::function<void(flecs::entity e)> onDragEnd{};
        };

        // Written by Module::UIDragDrop: owned helper entities and active drag tracking for a UIDraggable.
        struct UIDraggableState {
            flecs::entity visualBack;
            flecs::entity visualBackMesh;
            flecs::entity visualBody;
            flecs::entity visualBodyMesh;
            flecs::entity textTransform;
            flecs::entity hit;

            glm::vec2 originPosition{0.f, 0.f};
            bool hasOrigin{false};
            glm::vec2 startPosition{0.f, 0.f};
            uint32_t startLayer{0u};
            bool escapedClip{false};
            bool hadPriorClip{false};
            Clip2D priorClip{};
            glm::vec4 appliedColor{0.f, 0.f, 0.f, -1.f};
            glm::vec4 appliedMesh2Color{0.f, 0.f, 0.f, -1.f};
        };

        struct UIDraggableDirty {};

        // Target zone that receives UIDraggable drops. Put on any entity with Transform2D (+ Transform2DGpu).
        struct UIDropZone {
            flecs::entity mesh;
            flecs::entity meshPipeline;
            flecs::entity mesh2;
            flecs::entity meshPipeline2;
            flecs::entity font;
            flecs::entity fontPipeline;
            flecs::entity texture;
            glm::vec4 uvRect{0.f, 0.f, 1.f, 1.f};
            std::string text;
            glm::vec4 color{0.08f, 0.12f, 0.18f, 1.f};
            glm::vec4 hoverColor{0.14f, 0.30f, 0.38f, 1.f};
            glm::vec4 rejectColor{0.28f, 0.12f, 0.14f, 1.f}; // alpha < 0: keep `color` on incompatible hover
            glm::vec4 textColor{0.91f, 0.94f, 0.98f, 1.f};
            float fontSize{-1.0f};
            glm::vec4 meshParams{10.f, 2.f, 0.f, 0.f};
            glm::vec4 hoverMeshParams{10.f, 2.f, 0.f, 0.12f};
            glm::vec4 mesh2Param{0.f, 0.f, 0.f, 0.f};
            glm::vec4 mesh2Color{0.f, 0.f, 0.f, 0.f};
            glm::vec4 hoverMesh2Color{0.22f, 0.72f, 0.95f, 0.55f};
            float lineSpacing{0.f};
            float maxWidth{0.f};
            Lu::TextAlign align{Lu::TextAlign::Center};
            Transform2D textTransform{.positionZ = 2};

            // Hit area & filtering.
            glm::vec2 size{96.f, 96.f};
            bool enabled{true};
            uint32_t acceptMask{0xFFFFFFFFu};            // (zone.acceptMask & draggable.group) != 0
            std::function<bool(flecs::entity zone, flecs::entity draggable)> canAccept{};

            // Runtime state (maintained by Module::UIDragDrop).
            bool hovered{false};
            bool accepted{false};

            // Callbacks.
            std::function<void(flecs::entity zone, flecs::entity draggable)> onDragEnter{};
            std::function<void(flecs::entity zone, flecs::entity draggable)> onDragOver{};
            std::function<void(flecs::entity zone, flecs::entity draggable)> onDragExit{};
            std::function<void(flecs::entity zone, flecs::entity draggable)> onDrop{};
        };

        struct UIDropZoneState {
            flecs::entity visualBack;
            flecs::entity visualBackMesh;
            flecs::entity visualBody;
            flecs::entity visualBodyMesh;
            flecs::entity textTransform;

            glm::vec4 appliedColor{0.f, 0.f, 0.f, -1.f};
            glm::vec4 appliedParams{0.f, 0.f, 0.f, -1.f};
            glm::vec4 appliedMesh2Color{0.f, 0.f, 0.f, -1.f};
        };

        struct UIDropZoneDirty {};

        // Singleton tracking the currently active (or threshold-pending) drag operation across the world.
        struct UIDragDropContext {
            flecs::entity pendingDraggable;
            flecs::entity activeDraggable;
            flecs::entity hoveredZone;
            flecs::entity ghost;
            glm::vec2 pressCursor{0.f, 0.f};
            glm::vec2 grabOffset{0.f, 0.f};
            bool dragging{false};
            bool cancelledUntilRelease{false};
        };
    }
}
