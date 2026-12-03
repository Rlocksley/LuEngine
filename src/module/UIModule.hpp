#pragma once

#include "UIThemeModule.hpp"
#include "ClickBox2DModule.hpp"
#include "UIFocusModule.hpp"

#include "UIPopupModule.hpp"
#include "UIWindowModule.hpp"

#include "UIAnchorModule.hpp"
#include "UITweenModule.hpp"
#include "UIStackModule.hpp"
#include "UICollapsibleModule.hpp"
#include "UITabContainerModule.hpp"
#include "UIScrollListModule.hpp"
#include "UIScrollMatrixModule.hpp"
#include "UITableModule.hpp"
#include "UICanvasModule.hpp"

#include "UIPanelModule.hpp"
#include "UILabelModule.hpp"
#include "UIButtonModule.hpp"
#include "UIToggleModule.hpp"
#include "UISliderModule.hpp"
#include "UIGaugeModule.hpp"
#include "UITextInputModule.hpp"
#include "UIDropdownModule.hpp"
#include "UIKeybindCaptureModule.hpp"
#include "UIGraphEdgeModule.hpp"

#include "UIDragDropModule.hpp"
#include "UITooltipModule.hpp"
#include "UIToastStackModule.hpp"

namespace Lu {
namespace Module {

// Top-level UI aggregator imported by App.hpp in strict dependency order (§6.2 of UIStrategy.md)
// so every frame settles with zero 1-frame input lag.
struct UIModule {
    explicit UIModule(flecs::world& world) {
        // 1. Theme & Core Input
        world.import<UITheme>();
        world.import<ClickBox2D>();
        world.import<UIFocus>();

        // 2. Overlays & Window Stacking (intercept before underlying widgets)
        world.import<UIPopup>();
        world.import<UIWindow>();

        // 3. Layout, Anchoring & Motion
        world.import<UIAnchor>();
        world.import<UITween>();
        world.import<UIStack>();
        world.import<UICollapsible>();
        world.import<UITabContainer>();
        world.import<UIScrollList>();
        world.import<UIScrollMatrix>();
        world.import<UITable>();
        world.import<UICanvas>();

        // 4. Interactive Widgets
        world.import<UIPanel>();
        world.import<UILabel>();
        world.import<UIButton>();
        world.import<UIToggle>();
        world.import<UISlider>();
        world.import<UIGauge>();
        world.import<UITextInput>();
        world.import<UIDropdown>();
        world.import<UIKeybindCapture>();
        world.import<UIGraphEdge>();

        // 5. Cross-Widget Interactions & Floating Feedback
        world.import<UIDragDrop>();
        world.import<UITooltip>();
        world.import<UIToastStack>();
    }
};

} // namespace Module
} // namespace Lu
