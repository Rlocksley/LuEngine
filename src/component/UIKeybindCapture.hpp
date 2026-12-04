#pragma once

#include "Global.hpp"
#include "UITheme.hpp"
#include "ClickBox2D.hpp"
#include "flecs.h"
#include <GLFW/glfw3.h>
#include <cstdint>
#include <functional>
#include <string>

namespace Lu {
namespace Component {

struct UIKeyBinding {
    int key{0};                // GLFW_KEY_* (0 = none)
    int mouseButton{-1};       // GLFW_MOUSE_BUTTON_* (-1 = none)
    UIMouseModifiers modifiers{};

    bool isBound() const { return key != 0 || mouseButton >= 0; }

    bool operator==(const UIKeyBinding& o) const {
        return key == o.key && mouseButton == o.mouseButton &&
               modifiers.shift == o.modifiers.shift &&
               modifiers.ctrl == o.modifiers.ctrl &&
               modifiers.alt == o.modifiers.alt;
    }

    std::string toString() const {
        if (!isBound()) return "Unbound";
        std::string s;
        if (modifiers.ctrl)  s += "Ctrl + ";
        if (modifiers.shift) s += "Shift + ";
        if (modifiers.alt)   s += "Alt + ";
        if (mouseButton >= 0) {
            if (mouseButton == GLFW_MOUSE_BUTTON_LEFT)   return s + "Mouse Left";
            if (mouseButton == GLFW_MOUSE_BUTTON_RIGHT)  return s + "Mouse Right";
            if (mouseButton == GLFW_MOUSE_BUTTON_MIDDLE) return s + "Mouse Middle";
            return s + "Mouse " + std::to_string(mouseButton + 1);
        }
        if (key >= GLFW_KEY_A && key <= GLFW_KEY_Z) return s + std::string(1, static_cast<char>('A' + (key - GLFW_KEY_A)));
        if (key >= GLFW_KEY_0 && key <= GLFW_KEY_9) return s + std::string(1, static_cast<char>('0' + (key - GLFW_KEY_0)));
        if (key >= GLFW_KEY_F1 && key <= GLFW_KEY_F12) return s + "F" + std::to_string(1 + (key - GLFW_KEY_F1));
        switch (key) {
            case GLFW_KEY_SPACE: return s + "Space";
            case GLFW_KEY_TAB:   return s + "Tab";
            case GLFW_KEY_ENTER: return s + "Enter";
            case GLFW_KEY_UP:    return s + "Up";
            case GLFW_KEY_DOWN:  return s + "Down";
            case GLFW_KEY_LEFT:  return s + "Left";
            case GLFW_KEY_RIGHT: return s + "Right";
            default:             return s + "Key " + std::to_string(key);
        }
    }
};

// AAA Settings keybind capture control: click to listen, press key/mouse+modifiers to bind,
// Escape cancels, Backspace/Delete clears, onConflict highlights duplicates.
struct UIKeybindCapture {
    UIKeyBinding binding{};
    glm::vec2 size{180.f, 34.f};
    float fontSize{14.f};
    bool enabled{true};
    bool listening{false};
    bool conflict{false};

    std::function<bool(flecs::entity, UIKeyBinding)> onConflict{};
    std::function<void(flecs::entity, UIKeyBinding)> onBound{};
};

struct UIKeybindCaptureState {
    flecs::entity glowTransform{};
    flecs::entity glowMesh{};
    flecs::entity bodyTransform{};
    flecs::entity bodyMesh{};
    flecs::entity hit{};
    flecs::entity textTransform{};
    flecs::entity textLeaf{};

    bool ignoreClickThisFrame{false};
    std::string appliedLabel{};
    bool appliedListening{false};
    bool appliedConflict{false};
    uint32_t appliedThemeVersion{0u};
};

struct UIKeybindCaptureDirty {};

} // namespace Component
} // namespace Lu
