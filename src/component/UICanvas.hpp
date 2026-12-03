#pragma once

#include "Global.hpp"
#include "flecs.h"
#include "UITheme.hpp"
#include "component/Transform2D.hpp"
#include "component/Clip2D.hpp"
#include <algorithm>
#include <cstdint>
#include <functional>

namespace Lu {
namespace Component {

enum class UICanvasPanButton : uint8_t {
    LeftOnEmpty = 0,
    Middle,
    Right,
    LeftOrMiddle
};

// Attach to any descendant inside a UICanvas (e.g., node labels on 1,300+ node skill trees)
// to hide it cleanly via O(1) Clip2D override when canvas zoom falls outside [minZoom, maxZoom].
struct UILodVisibility {
    float minZoom{0.6f};
    float maxZoom{100.f};
    bool currentlyHidden{false};
};

// Generic pan & zoom 2D spatial viewport (Path of Exile Passive Skill Tree, Civ VI Tech/Civic Tree).
//
//      canvas (Transform2D, Transform2DGpu, UICanvas, UICanvasState, UIRect)
//       |- background (Transform2D -> Mesh2D, analytical SDF Grid ShapeKind::Grid)
//       |- hit        (ClickBox2D: scrollable=true, blockPointer=true for empty-space pan & zoom-to-cursor)
//       `- viewport   (Clip2D(Intersect))
//           `- world  (Transform2D + Transform2DGpu: position = pan, scale = {zoom, zoom})
//               |- edgeLayer (Transform2D at z = +1: holds UIGraphEdge entities)
//               `- nodeLayer (Transform2D at z = +10: holds arbitrary node entities)
struct UICanvas {
    glm::vec2 size{960.f, 640.f};
    glm::vec4 contentBounds{0.f, 0.f, 0.f, 0.f}; // {minX, minY, maxX, maxY} in canvas coords (ignored if max <= min)

    glm::vec2 pan{0.f, 0.f};            // target pan in viewport-local pixels
    float zoom{1.f};                    // target zoom factor
    float minZoom{0.25f};
    float maxZoom{2.5f};
    float zoomStep{0.15f};
    float smoothTime{0.12f};
    UICanvasPanButton panButton{UICanvasPanButton::LeftOrMiddle};
    bool enabled{true};

    bool showGrid{true};
    float gridSpacing{64.f};
    float gridLineWidth{1.f};
    glm::vec4 backgroundColor{0.03f, 0.05f, 0.08f, 1.f};
    glm::vec4 gridColor{0.22f, 0.34f, 0.48f, 0.32f};

    std::function<void(flecs::entity edgeLayer, flecs::entity nodeLayer)> createGraph{};
    std::function<void(flecs::entity canvas, glm::vec2 pan, float zoom)> onViewChanged{};

    void focusOn(glm::vec2 canvasPos, float targetZoom = -1.f) {
        if (targetZoom > 0.f) {
            zoom = std::clamp(targetZoom, minZoom, maxZoom);
        }
        pan = size * 0.5f - canvasPos * zoom;
    }

    glm::vec2 screenToCanvas(glm::vec2 viewportLocalPx) const {
        return (viewportLocalPx - pan) / std::max(zoom, 1e-4f);
    }

    glm::vec2 canvasToScreen(glm::vec2 canvasPos) const {
        return pan + canvasPos * zoom;
    }
};

struct UICanvasState {
    flecs::entity backgroundTransform;
    flecs::entity backgroundMesh;
    flecs::entity hit;
    flecs::entity viewport;
    flecs::entity world;
    flecs::entity edgeLayer;
    flecs::entity nodeLayer;

    glm::vec2 appliedPan{0.f, 0.f};
    float appliedZoom{1.f};
    bool panning{false};
    glm::vec2 panStartMouse{0.f, 0.f};
    glm::vec2 panStartOffset{0.f, 0.f};
    Clip2D appliedClip{};
};

} // namespace Component
} // namespace Lu
