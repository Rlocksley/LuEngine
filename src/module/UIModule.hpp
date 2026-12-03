#pragma once

#include "ButtonModule.hpp"
#include "ScrollListModule.hpp"
#include "ScrollMatrixModule.hpp"
#include "DragDropModule.hpp"
#include "TextInputModule.hpp"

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
