#pragma once

#include "Global.hpp"
#include "UITheme.hpp"
#include "component/Clip2D.hpp"
#include "component/Transform2D.hpp"
#include "flecs.h"
#include <algorithm>
#include <cstdint>
#include <functional>

namespace Lu {
namespace Component {

enum class UICanvasGridStyle : uint8_t {
    Cartesian     = 0,
    Dotted        = 1,
    Constellation = 2
};

// Spatial Pan & Zoom Viewport container for node graphs, skill trees, tech trees, and maps.
struct UICanvas {
    glm::vec2 size{800.f, 600.f};
    bool centerOriginOnInit{true};          // when true, initial pan centers canvas (0,0) in viewport
    glm::vec2 initialPan{0.f, 0.f};         // added on top of center (if centerOriginOnInit) or top-left
    float initialZoom{1.f};
    float minZoom{0.25f};
    float maxZoom{2.5f};
    float zoomStep{0.16f};                  // multiplicative zoom factor per scroll notch
    float smoothTime{0.07f};                // exponential smoothing in seconds (0 = instant)

    bool enabled{true};
    bool allowPan{true};
    bool allowZoom{true};
    bool allowLeftDragPan{true};            // left-drag on empty canvas pans
    bool allowMiddleDragPan{true};          // middle-drag anywhere inside viewport pans
    bool lockPanX{false};
    bool lockPanY{false};
    bool clipViewport{true};

    // Backdrop & procedural SDF grid
    bool showBackground{true};
    bool useThemeBackground{true};
    UISurface backgroundSurface{};
    bool showGrid{true};
    UICanvasGridStyle gridStyle{UICanvasGridStyle::Cartesian};
    float gridSpacing{48.f};
    float gridMajorEvery{4.f};
    glm::vec4 gridColor{0.f, 0.f, 0.f, 0.f}; // alpha 0 = derived from UITheme
    float originAxesAlpha{0.32f};

    // Optional canvas-space content bounds {minX, minY, maxX, maxY}. Active when z > x or w > y.
    glm::vec4 contentBounds{0.f, 0.f, 0.f, 0.f};

    // Optional content builder invoked once per structural build: receives (canvas, edgeLayer, nodeLayer).
    std::function<void(flecs::entity canvas, flecs::entity edgeLayer, flecs::entity nodeLayer)> createContent{};

    // Fires whenever pan or zoom changes (ideal for sticky era headers, minimaps, HUD readouts).
    std::function<void(flecs::entity canvas, glm::vec2 pan, float zoom)> onViewportChanged{};
};

struct UICanvasState {
    // Owned visual & interaction subtree
    flecs::entity backgroundT{};
    flecs::entity backgroundM{};
    flecs::entity gridT{};
    flecs::entity gridM{};
    flecs::entity scrollHit{};
    flecs::entity panHit{};
    flecs::entity viewport{};
    flecs::entity world{};
    flecs::entity backdropLayer{};
    flecs::entity edgeLayer{};
    flecs::entity nodeLayer{};
    flecs::entity overlayLayer{};

    // Live camera state (in viewport-local pixels)
    glm::vec2 pan{0.f, 0.f};
    glm::vec2 targetPan{0.f, 0.f};
    float zoom{1.f};
    float targetZoom{1.f};

    glm::vec2 appliedSize{0.f, 0.f};
    Clip2D appliedClip{};
    uint32_t appliedThemeVersion{0u};
    bool appliedShowGrid{true};
    UICanvasGridStyle appliedGridStyle{UICanvasGridStyle::Cartesian};

    // Panning state (single-source-of-truth owned by UICanvasModule)
    bool draggingLeft{false};
    bool draggingMiddle{false};
    glm::vec2 dragStartMouse{0.f, 0.f};
    glm::vec2 dragStartPan{0.f, 0.f};

    glm::vec2 lastNotifiedPan{1e9f, 1e9f};
    float lastNotifiedZoom{-1.f};

    // Smoothly (or instantly) fly camera so `canvasPos` sits at the center of the viewport.
    void focusOn(const glm::vec2 canvasPos, const float newZoom = -1.f, const bool instant = false) {
        if (newZoom > 0.f) {
            targetZoom = newZoom;
        }
        targetPan = appliedSize * 0.5f - canvasPos * targetZoom;
        if (instant) {
            zoom = targetZoom;
            pan = targetPan;
        }
    }

    // Smoothly (or instantly) frame canvas-space rectangle [minPos, maxPos] with pixel padding.
    void fitBounds(const glm::vec2 minPos, const glm::vec2 maxPos,
                   const float minZoomLimit, const float maxZoomLimit,
                   const float padding = 48.f, const bool instant = false) {
        const glm::vec2 span = glm::max(maxPos - minPos, glm::vec2(1.f));
        const glm::vec2 avail = glm::max(appliedSize - glm::vec2(padding * 2.f), glm::vec2(32.f));
        const float fitZ = std::clamp(std::min(avail.x / span.x, avail.y / span.y), minZoomLimit, maxZoomLimit);
        const glm::vec2 center = (minPos + maxPos) * 0.5f;
        focusOn(center, fitZ, instant);
    }

    // Converts screen-pixel coordinates into canvas-local coordinates.
    glm::vec2 screenToCanvas(const glm::vec2 screenPos, const WorldTransform2D& canvasWorld) const {
        const glm::vec2 local = glm::vec2(glm::inverse(canvasWorld.getMatrix()) * glm::vec4(screenPos, 0.f, 1.f));
        return (local - pan) / std::max(zoom, 1e-4f);
    }

    // Converts canvas-local coordinates into screen-pixel coordinates.
    glm::vec2 canvasToScreen(const glm::vec2 canvasPos, const WorldTransform2D& canvasWorld) const {
        const glm::vec2 local = pan + canvasPos * zoom;
        return glm::vec2(canvasWorld.getMatrix() * glm::vec4(local, 0.f, 1.f));
    }

    // Returns currently visible canvas-space rectangle {minX, minY, maxX, maxY} for frustum culling.
    glm::vec4 visibleCanvasBounds() const {
        const float invZ = 1.f / std::max(zoom, 1e-4f);
        const glm::vec2 minC = -pan * invZ;
        const glm::vec2 maxC = (appliedSize - pan) * invZ;
        return {minC.x, minC.y, maxC.x, maxC.y};
    }
};

struct UICanvasDirty {};

// Declarative zoom-threshold visibility for entities inside a UICanvas.
// Hides/shows subtrees cleanly via Clip2D(Override) without destroying or rebuilding entities.
struct UILodVisibility {
    float minZoom{0.f};       // visible when canvas zoom >= minZoom
    float maxZoom{100.f};     // visible when canvas zoom <= maxZoom
    flecs::entity canvas{};   // optional explicit UICanvas; if unset, auto-resolves nearest UICanvas ancestor
    bool visible{true};       // evaluated runtime state
    bool initialized{false};  // internal sync flag
};

} // namespace Component
} // namespace Lu
