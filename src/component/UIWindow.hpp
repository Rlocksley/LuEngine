#pragma once

#include "Global.hpp"
#include "UITheme.hpp"
#include "component/Clip2D.hpp"
#include "flecs.h"
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace Lu {
namespace Component {

// Tag placed on a direct child container (UITabContainer, UIScrollMatrix, UIScrollList,
// UIMultiLineTextField, UIStack) so parent UIWindow / UITabContainer automatically propagates
// live size updates to it on resize without rebuilding.
struct UIFillParent {
    glm::vec2 inset{0.f, 0.f}; // optional extra margin subtracted from parent contentSize
};

// AAA 3-Zone Movable/Resizable Window:
//   - Elevation shadow + subtle focus aura (Pass 2 soft SDF)
//   - Integrated title bar (icon, title, optional badge pill, drag-to-move, collapse/close buttons)
//   - Clipped content area (createContent)
//   - Optional docked footer bar (createFooter) + corner SDF GripDots resize handle
struct UIWindow {
    std::string title{};
    std::string subtitle{}; // optional header pill/counter (e.g. "14 / 30")
    uint8_t titleIconKind{UI::IconKind::None};

    glm::vec2 size{420.f, 480.f};
    glm::vec2 minSize{240.f, 180.f};
    glm::vec2 maxSize{1400.f, 960.f};

    float titleBarHeight{38.f};
    float footerHeight{0.f}; // > 0 enables docked bottom footer strip
    glm::vec2 contentPadding{10.f, 10.f};

    bool glass{false};       // false = Pass 1 opaque windowFrame, true = Pass 2 frosted panelGlass
    bool movable{true};
    bool resizable{true};
    bool closable{true};
    bool closeOnEscape{false};
    bool collapsible{true};
    bool collapsed{false};
    bool clampToScreen{true};
    bool visible{true};
    bool clipContent{true};

    glm::vec4 accentColor{0.f, 0.f, 0.f, 0.f}; // alpha 0 = UITheme::accent

    std::function<void(flecs::entity contentSlot, glm::vec2 contentSize)> createContent{};
    std::function<void(flecs::entity footerSlot, glm::vec2 footerSize)> createFooter{};
    std::function<void(flecs::entity headerSlot, glm::vec2 headerSize)> createHeaderActions{};

    std::function<void(flecs::entity window, glm::vec2 newContentSize)> onResize{};
    std::function<void(flecs::entity window)> onClose{};
    std::function<void(flecs::entity window, bool collapsed)> onCollapseChanged{};
    std::function<void(flecs::entity window)> onFocused{};
};

struct UIWindowState {
    flecs::entity shadowT{};
    flecs::entity shadowM{};
    flecs::entity focusAuraT{};
    flecs::entity focusAuraM{};
    flecs::entity frameT{};
    flecs::entity frameM{};
    flecs::entity blockerHit{};

    flecs::entity titleBarT{};
    flecs::entity titleBarM{};
    flecs::entity titleAccentT{};
    flecs::entity titleAccentM{};
    flecs::entity titleIconT{};
    flecs::entity titleIconM{};
    flecs::entity titleLabelT{};
    flecs::entity titleLabelLeaf{};
    flecs::entity subtitleBgT{};
    flecs::entity subtitleBgM{};
    flecs::entity subtitleLabelT{};
    flecs::entity subtitleLabelLeaf{};
    flecs::entity titleDragHit{};
    flecs::entity headerActions{};
    flecs::entity collapseBtn{};
    flecs::entity closeBtn{};
    flecs::entity headerDividerT{};
    flecs::entity headerDividerM{};

    flecs::entity contentClip{};
    flecs::entity content{};

    flecs::entity footerDividerT{};
    flecs::entity footerDividerM{};
    flecs::entity footer{};

    flecs::entity resizeGripT{};
    flecs::entity resizeGripM{};
    flecs::entity resizeHit{};

    glm::vec2 contentSize{0.f, 0.f};
    glm::vec2 appliedSize{0.f, 0.f};
    bool appliedCollapsed{false};
    bool appliedVisible{true};
    bool appliedFocused{false};
    uint32_t appliedThemeVersion{0u};
    std::string appliedTitle{};
    std::string appliedSubtitle{};
    Clip2D appliedContentClip{};

    bool draggingMove{false};
    bool draggingResize{false};
    glm::vec2 moveGrabOffset{0.f, 0.f};
    glm::vec2 resizeStartMouse{0.f, 0.f};
    glm::vec2 resizeStartSize{0.f, 0.f};
};

struct UIWindowDirty {};

// Global singleton tracking window Z-stacking order.
struct UIWindowManager {
    std::vector<flecs::entity> stack{};
    flecs::entity activeWindow{};
};

} // namespace Component
} // namespace Lu
