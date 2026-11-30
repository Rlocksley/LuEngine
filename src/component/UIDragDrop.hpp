#pragma once

#include "component/Transform2D.hpp"
#include "UICore.hpp"
#include <cstdint>
#include <functional>
#include <string>

namespace Lu {
    namespace Component {

        // How a UIDraggable behaves while dragged:
        //   Move   moves the entity's own Transform2D::position (great for cards, windows, nodes; supports bounds & revertOnMiss)
        //   Ghost  keeps the source entity in place and spawns a floating unclipped ghost at dragLayer (great for slots / scrolled lists)
        enum class UIDragMode : uint8_t { Move, Ghost };

        // Where a Move-mode UIDraggable with revertOnMiss snaps back on a missed drop:
        //   DragStart  returns to the position where the current drag began
        //   Origin     returns to the initial Transform2D::position recorded when UIDraggable was attached
        enum class UIRevertMode : uint8_t { DragStart, Origin };

        // Makes any 2D entity (with Transform2D + Transform2DGpu) draggable.
        // Same strategy as UIButton / UIScrollList / UIScrollMatrix:
        //   - Set `mesh` (+ `meshPipeline`, optional `mesh2`, `text`) for a self-contained draggable widget, OR
        //   - Leave `mesh` empty to attach drag-and-drop onto an existing UIButton or custom visual hierarchy
        //     (the module only manages its own owned child entities in UIDraggableState).
        //
        //      draggable (Transform2D, Transform2DGpu, UIDraggable)
        //       |- [optional] back visual  (Mesh2D at z = 0)
        //       |- [optional] body visual  (Mesh2D at z = 1)
        //       |- [optional] text         (Transform2D -> Text2D)
        //       `- hit                     (ClickBox2D: respects ancestor Clip2D)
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
            uint32_t dragLayer{1000u};                   // Transform2D::positionZ while dragging (Move + raiseOnDrag, or Ghost)
            bool raiseOnDrag{true};                      // Move mode: raise positionZ to dragLayer while dragged
            bool revertOnMiss{false};                    // Move mode: snap back if not dropped on an accepting UIDropZone
            UIRevertMode revertMode{UIRevertMode::DragStart}; // Move mode: snap back target on missed drop
            glm::vec4 bounds{0.f, 0.f, 0.f, 0.f};        // Move mode: {minX, minY, maxX, maxY} in parent local space (ignored on axis if max <= min)

            // Ghost customization (used when mode == UIDragMode::Ghost).
            float ghostAlpha{1.f};                       // alpha multiplier for the floating ghost
            glm::vec2 ghostScale{1.f, 1.f};              // scale multiplier for the floating ghost
            flecs::entity ghostMeshPipeline;             // optional non-clipping pipeline override for the ghost
            flecs::entity ghostFontPipeline;             // optional non-clipping font pipeline override for the ghost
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
            glm::vec4 appliedColor{0.f, 0.f, 0.f, -1.f};
            glm::vec4 appliedMesh2Color{0.f, 0.f, 0.f, -1.f};
        };

        // Target zone that receives UIDraggable drops. Put on any entity with Transform2D (+ Transform2DGpu).
        // Leave `mesh` unset for a hit-only drop region, or set `mesh` / `meshPipeline` for automatic idle / accept / reject visuals.
        struct UIDropZone {
            // Optional visuals (matching UIButton).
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

        // Written by Module::UIDragDrop: owned visual entities for a UIDropZone.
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

        // Singleton tracking the currently active (or threshold-pending) drag operation across the world.
        struct UIDragDropContext {
            flecs::entity pendingDraggable;
            flecs::entity activeDraggable;
            flecs::entity hoveredZone;
            flecs::entity ghost;
            glm::vec2 pressCursor{0.f, 0.f};
            glm::vec2 grabOffset{0.f, 0.f};             // parent-local (Move) or world-pixel (Ghost)
            bool dragging{false};
            bool cancelledUntilRelease{false};
        };
    }
}
