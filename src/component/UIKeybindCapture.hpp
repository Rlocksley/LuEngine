#pragma once

#include "Global.hpp"
#include "flecs.h"
#include "ClickBox2D.hpp"
#include "UITheme.hpp"
#include <cstdint>
#include <functional>
#include <string>

namespace Lu {
namespace Component {

struct UIKeybind {
    int keyCode{-1};               // GLFW_KEY_* or -1 if unbound / mouse bound
    int mouseButton{-1};           // GLFW_MOUSE_BUTTON_* or -1 if unbound / key bound
    UIMouseModifiers modifiers{};

    bool isBound() const { return keyCode >= 0 || mouseButton >= 0; }
    void clear() { keyCode = -1; mouseButton = -1; modifiers = {}; }

    bool operator==(const UIKeybind& o) const {
        return keyCode == o.keyCode && mouseButton == o.mouseButton &&
               modifiers.shift == o.modifiers.shift &&
               modifiers.ctrl == o.modifiers.ctrl &&
               modifiers.alt == o.modifiers.alt;
    }

    std::string displayString() const {
        if (!isBound()) return "Unbound";
        std::string out;
        if (modifiers.ctrl)  out += "Ctrl+";
        if (modifiers.alt)   out += "Alt+";
        if (modifiers.shift) out += "Shift+";

        if (mouseButton >= 0) {
            switch (mouseButton) {
                case GLFW_MOUSE_BUTTON_LEFT:   return out + "LMB";
                case GLFW_MOUSE_BUTTON_RIGHT:  return out + "RMB";
                case GLFW_MOUSE_BUTTON_MIDDLE: return out + "MMB";
                default: return out + "Mouse" + std::to_string(mouseButton + 1);
            }
        }
        if (keyCode >= GLFW_KEY_A && keyCode <= GLFW_KEY_Z) return out + std::string(1, static_cast<char>('A' + (keyCode - GLFW_KEY_A)));
        if (keyCode >= GLFW_KEY_0 && keyCode <= GLFW_KEY_9) return out + std::string(1, static_cast<char>('0' + (keyCode - GLFW_KEY_0)));
        if (keyCode >= GLFW_KEY_F1 && keyCode <= GLFW_KEY_F12) return out + "F" + std::to_string(1 + (keyCode - GLFW_KEY_F1));
        switch (keyCode) {
            case GLFW_KEY_SPACE: return out + "Space";
            case GLFW_KEY_TAB:   return out + "Tab";
            case GLFW_KEY_ENTER: return out + "Enter";
            case GLFW_KEY_LEFT:  return out + "Left";
            case GLFW_KEY_RIGHT: return out + "Right";
            case GLFW_KEY_UP:    return out + "Up";
            case GLFW_KEY_DOWN:  return out + "Down";
            case GLFW_KEY_HOME:  return out + "Home";
            case GLFW_KEY_END:   return out + "End";
            default: {
                const char* kn = glfwGetKeyName(keyCode, 0);
                return out + (kn ? std::string(kn) : ("Key" + std::to_string(keyCode)));
            }
        }
    }
};

// Settings keybind capture control: click to listen (pulsing glow), press any key/mouse + modifiers to bind.
struct UIKeybindCapture {
    UIKeybind binding{};
    glm::vec2 size{180.f, 34.f};
    float fontSize{16.f};
    bool enabled{true};
    bool allowMouseBind{true};
    bool listening{false};
    bool conflict{false};
    std::string listeningText{"Press a key..."};

    std::function<bool(flecs::entity, const UIKeybind&)> onConflict{};
    std::function<void(flecs::entity, const UIKeybind&)> onBound{};
};

struct UIKeybindCaptureState {
    flecs::entity glowTransform;
    flecs::entity glowMesh;
    flecs::entity bodyTransform;
    flecs::entity bodyMesh;
    flecs::entity hit;
    flecs::entity textTransform;
    flecs::entity textLeaf;
    bool skipFirstMouseRelease{false};
    bool appliedListening{false};
    bool appliedConflict{false};
    std::string appliedText;
};

} // namespace Component
} // namespace Lu
