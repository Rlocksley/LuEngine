#pragma once

#include "UIThemeModule.hpp"
#include "UIAnchorModule.hpp"
#include "UIFocusModule.hpp"
#include "UITweenModule.hpp"
#include "UIPopupModule.hpp"
#include "UIWindowModule.hpp"
#include "UITabContainerModule.hpp"
#include "UICollapsibleModule.hpp"
#include "UIStackModule.hpp"
#include "UIPanelModule.hpp"
#include "UILabelModule.hpp"
#include "UIDropdownModule.hpp"
#include "UIButtonModule.hpp"
#include "UIToggleModule.hpp"
#include "UISliderModule.hpp"
#include "UIGaugeModule.hpp"
#include "UIKeybindCaptureModule.hpp"
#include "UIScrollListModule.hpp"
#include "UIScrollMatrixModule.hpp"
#include "UIMultiLineTextFieldModule.hpp"
#include "UISkillTreeModule.hpp"
#include "UICanvasModule.hpp"
#include "UIGraphEdgeModule.hpp"
#include "UIDragDropModule.hpp"
#include "UITextInputModule.hpp"
#include "UITooltipModule.hpp"
#include "UIToastStackModule.hpp"

namespace Lu {
namespace Module {

struct UIModule {
    explicit UIModule(flecs::world& world) {
        // 1. Theme, Focus, Anchoring, Motion
        world.import<UITheme>();
        world.import<UIFocus>();
        world.import<UIAnchor>();
        world.import<UITween>();

        // 2. Containers & Overlays FIRST (so .immediate().run() PreUpdate builds settle before leaf widgets)
        world.import<UIPopup>();
        world.import<UIWindow>();
        world.import<UITabContainer>();
        world.import<UICollapsible>();
        world.import<UIStack>();
        world.import<UIScrollList>();
        world.import<UIScrollMatrix>();
        world.import<UIMultiLineTextField>();
        world.import<UISkillTree>();
        world.import<UICanvas>();

        // 3. Composite & Leaf Interactive Widgets (UIDropdown before UIButton so trigger/stepper buttons build same frame)
        world.import<UIPanel>();
        world.import<UILabel>();
        world.import<UIDropdown>();
        world.import<UIButton>();
        world.import<UIToggle>();
        world.import<UISlider>();
        world.import<UIGauge>();
        world.import<UIKeybindCapture>();
        world.import<UITextInput>();
        world.import<UIGraphEdge>();

        // 4. Cross-Widget Interactions & Floating Feedback
        world.import<UIDragDrop>();
        world.import<UITooltip>();
        world.import<UIToastStack>();
    }
};

} // namespace Module
} // namespace Lu
