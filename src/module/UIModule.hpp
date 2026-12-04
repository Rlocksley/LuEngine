#pragma once

#include "UIThemeModule.hpp"
#include "UIAnchorModule.hpp"
#include "UIFocusModule.hpp"
#include "UITweenModule.hpp"
#include "UIStackModule.hpp"
#include "UIPanelModule.hpp"
#include "UILabelModule.hpp"
#include "UIButtonModule.hpp"
#include "UIToggleModule.hpp"
#include "UISliderModule.hpp"
#include "UIKeybindCaptureModule.hpp"
#include "UIScrollListModule.hpp"
#include "UIScrollMatrixModule.hpp"
#include "UIDragDropModule.hpp"
#include "UITextInputModule.hpp"

namespace Lu {
namespace Module {

struct UIModule {
    explicit UIModule(flecs::world& world) {
        world.import<UITheme>();
        world.import<UIFocus>();
        world.import<UIAnchor>();
        world.import<UITween>();
        world.import<UIStack>();
        world.import<UIPanel>();
        world.import<UILabel>();
        world.import<UIButton>();
        world.import<UIToggle>();
        world.import<UISlider>();
        world.import<UIKeybindCapture>();
        world.import<UIScrollList>();
        world.import<UIScrollMatrix>();
        world.import<UIDragDrop>();
        world.import<UITextInput>();
    }
};

} // namespace Module
} // namespace Lu
