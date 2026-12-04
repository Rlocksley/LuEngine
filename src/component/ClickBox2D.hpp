#pragma once

#include "Global.hpp"
#include "component/Transform2D.hpp"
#include "component/Clip2D.hpp"
#include "component/InputState.hpp"
#include <cstdint>

namespace Lu {
namespace Component {

enum class ClickShape : uint8_t {
    Rect    = 0,
    Circle  = 1,
    Hexagon = 2
};

struct UIMouseModifiers {
    bool shift{false};
    bool ctrl{false};
    bool alt{false};
};

// Hit region in the local pixel space of the nearest Transform2D ancestor.
struct ClickBox2D {
    glm::vec2 position{0.f};
    glm::vec2 size{0.f};
    bool enabled{true};
    bool hovered{false};
    bool pressed{false};
    ClickShape shape{ClickShape::Rect};
    bool blockPointer{true};      // blocks hover, clicks, and wheel from leaking to lower Z layers / 3D world
    bool passThroughHover{false}; // observes hover passively without blocking widgets behind it
    bool isScrollTarget{false};   // marks scrollable containers for top-most wheel routing
};

// Legacy singleton retained for full compatibility with UIDragDropModule (synced with UIInputContext).
struct ClickBox2DState {
    flecs::entity captured;      // ClickBox2D currently holding the left mouse press
    bool suppressHover{false};   // When true (e.g. active drag), no ClickBox2D enters or stays hovered
};

// Global UI input & focus context singleton. 3D cameras / raycasters yield when pointerOverUI or keyboardCapturedByUI is true.
struct UIInputContext {
    flecs::entity topHoverEntity{};       // top-most ClickBox2D under cursor
    flecs::entity topScrollTarget{};      // highest-Z scrollable container under cursor
    flecs::entity capturedEntity{};       // entity holding active left mouse press
    flecs::entity focusedEntity{};        // entity holding keyboard focus
    flecs::entity activeModal{};          // when valid, blocks all pointer/key input below modal Z
    UIMouseModifiers modifiers{};         // live Shift / Ctrl / Alt state
    bool pointerOverUI{false};            // 3D cameras / raycasters yield when true
    bool pointerCapturedByUI{false};      // true during drag / slider / scrollbar / press
    bool keyboardCapturedByUI{false};     // true during UITextInput / UIKeybindCapture
    bool suppressHover{false};            // true during active UIDragDrop

    // Internal double-click tracking
    flecs::entity lastClickEntity{};
    double lastClickTime{-10.0};
    double doubleClickWindow{0.35};
};

struct ClickBox2DHoveredEnter {};
struct ClickBox2DHoveredExit {};
struct ClickBox2DHovered {};
struct ClickBox2DClicked {};
struct ClickBox2DPressed {};
struct ClickBox2DReleased {};

struct ClickBox2DRightClicked {};
struct ClickBox2DRightPressed {};
struct ClickBox2DRightReleased {};
struct ClickBox2DMiddleClicked {};
struct ClickBox2DMiddlePressed {};
struct ClickBox2DMiddleReleased {};
struct ClickBox2DDoubleClicked {};

} // namespace Component
} // namespace Lu
