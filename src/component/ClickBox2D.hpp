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

}
