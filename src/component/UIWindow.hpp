#pragma once

#include "Global.hpp"
#include "flecs.h"
#include "UITheme.hpp"
#include "component/Transform2D.hpp"
#include "component/Clip2D.hpp"
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace Lu {
namespace Component {

// Floating, draggable, resizable, Z-stacked window with soft SDF elevation shadow,
// pointer-blocking frame, shade/collapse & close buttons, and generic content slot.
struct UIWindow {
    std::string title{"Window"};
    glm::vec2 size{480.f, 360.f};
    glm::vec2 minSize{220.f, 140.f};
    glm::vec2 maxSize{0.f, 0.f};    // <= 0 means unbounded
    float titleBarHeight{36.f};
    float contentPadding{10.f};
    float titleFontSize{16.f};

    bool visible{true};
    bool collapsed{false};          // window shade mode (title bar only)
    bool movable{true};
    bool resizable{true};
    bool closable{true};
    bool collapsible{true};
    bool closeOnEscape{false};
    bool clampToScreen{true};
    bool glass{false};
    bool useThemeFrame{true};
    UISurface surface{};

    std::function<void(flecs::entity contentSlot, glm::vec2 contentSize)> createContent{};
    std::function<void(flecs::entity win)> onClose{};
    std::function<void(flecs::entity win, glm::vec2 newSize)> onResized{};
    std::function<void(flecs::entity win)> onFocused{};
};

struct UIWindowState {
    flecs::entity shadowTransform;
    flecs::entity shadowMesh;
    flecs::entity frameTransform;
    flecs::entity frameMesh;
    flecs::entity blocker;
    flecs::entity titleBarTransform;
    flecs::entity titleBarMesh;
    flecs::entity titleBarHit;
    flecs::entity titleTextTransform;
    flecs::entity titleTextLeaf;
    flecs::entity collapseBtn;
    flecs::entity closeBtn;
    flecs::entity contentClip;
    flecs::entity content;
    flecs::entity resizeGripTransform;
    flecs::entity resizeGripMesh;
    flecs::entity resizeGripHit;

    bool draggingMove{false};
    bool draggingResize{false};
    glm::vec2 dragOffset{0.f, 0.f};
    glm::vec2 resizeStartMouse{0.f, 0.f};
    glm::vec2 resizeStartSize{0.f, 0.f};

    bool appliedVisible{true};
    bool appliedCollapsed{false};
    glm::vec2 appliedSize{0.f, 0.f};
    std::string appliedTitle;
    Clip2D appliedContentClip{};
};

// Singleton managing window Z-stacking (promotes clicked window to Layer::ActiveWindow).
struct UIWindowManager {
    std::vector<flecs::entity> stackOrder; // bottom -> top
    flecs::entity activeWindow;
};

} // namespace Component
} // namespace Lu
