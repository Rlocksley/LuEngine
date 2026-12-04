#pragma once

#include "UIButtonModule.hpp"
#include "UIScrollListModule.hpp"
#include "UIScrollMatrixModule.hpp"
#include "UIDragDropModule.hpp"
#include "UITextInputModule.hpp"

namespace Lu {
namespace Module {

struct UIModule {
    explicit UIModule(flecs::world& world) {
        world.import<UIButton>();
        world.import<UIScrollList>();
        world.import<UIScrollMatrix>();
        world.import<UIDragDrop>();
        world.import<UITextInput>();
    }
};

} // namespace Module
} // namespace Lu
