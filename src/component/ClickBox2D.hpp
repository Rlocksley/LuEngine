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
    bool rightPressed{false};
    bool middlePressed{false};
    bool blockPointer{true};       // prevents clicks, hover, and scroll from leaking to lower Z layers / 3D world
    bool passThroughHover{false};  // allows passive hover observation without occluding widgets below
    bool scrollable{false};        // marks scrollable containers for top-most scroll wheel routing
    ClickShape shape{ClickShape::Rect};
};

// Legacy alias state kept synchronized with UIInputContext for full compatibility.
struct ClickBox2DState {
    flecs::entity captured;      // ClickBox2D currently holding the left mouse press
    bool suppressHover{false};   // When true (e.g. active drag), no ClickBox2D enters or stays hovered
};

// Global UI input coordination singleton (also read by 3D cameras / world picking).
struct UIInputContext {
    flecs::entity topHoverEntity;       // top-most hovered ClickBox2D under cursor
    flecs::entity topScrollTarget;      // highest-Z scrollable ClickBox2D under cursor
    flecs::entity capturedEntity;       // ClickBox2D holding active left press
    flecs::entity rightCapturedEntity;  // ClickBox2D holding active right press
    flecs::entity middleCapturedEntity; // ClickBox2D holding active middle press
    flecs::entity focusedEntity;        // entity holding keyboard focus
    flecs::entity activeModal;          // when alive, blocks all pointer/key input below activeModalMinZ
    uint32_t activeModalMinZ{0u};
    UIMouseModifiers modifiers{};
    bool pointerOverUI{false};
    bool pointerCapturedByUI{false};
    bool keyboardCapturedByUI{false};
    bool keyboardCapturedThisFrame{false};
    bool suppressHover{false};

    flecs::entity lastClickedEntity;
    double lastClickTime{-10.0};
    double doubleClickWindow{0.35};
    double clockSeconds{0.0};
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
