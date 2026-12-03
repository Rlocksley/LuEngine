#pragma once

#include "Global.hpp"
#include "flecs.h"
#include "../core/Input.hpp"
#include "InputChannel.hpp"

namespace Lu
{
    enum class KeyCode : int
    {
        keyA = GLFW_KEY_A,
        keyB = GLFW_KEY_B,
        keyC = GLFW_KEY_C,
        keyD = GLFW_KEY_D,
        keyE = GLFW_KEY_E,
        keyF = GLFW_KEY_F,
        keyG = GLFW_KEY_G,
        keyH = GLFW_KEY_H,
        keyI = GLFW_KEY_I,
        keyJ = GLFW_KEY_J,
        keyK = GLFW_KEY_K,
        keyL = GLFW_KEY_L,
        keyM = GLFW_KEY_M,
        keyN = GLFW_KEY_N,
        keyO = GLFW_KEY_O,
        keyP = GLFW_KEY_P,
        keyQ = GLFW_KEY_Q,
        keyR = GLFW_KEY_R,
        keyS = GLFW_KEY_S,
        keyT = GLFW_KEY_T,
        keyU = GLFW_KEY_U,
        keyV = GLFW_KEY_V,
        keyW = GLFW_KEY_W,
        keyX = GLFW_KEY_X,
        keyY = GLFW_KEY_Y,
        keyZ = GLFW_KEY_Z,
        key0 = GLFW_KEY_0,
        key1 = GLFW_KEY_1,
        key2 = GLFW_KEY_2,
        key3 = GLFW_KEY_3,
        key4 = GLFW_KEY_4,
        key5 = GLFW_KEY_5,
        key6 = GLFW_KEY_6,
        key7 = GLFW_KEY_7,
        key8 = GLFW_KEY_8,
        key9 = GLFW_KEY_9,
        keyLeft = GLFW_KEY_LEFT,
        keyRight = GLFW_KEY_RIGHT,
        keyUp = GLFW_KEY_UP,
        keyDown = GLFW_KEY_DOWN,
        keySpace = GLFW_KEY_SPACE,
        keyEsc = GLFW_KEY_ESCAPE,
        keyShift = GLFW_KEY_LEFT_SHIFT,
        keyRightShift = GLFW_KEY_RIGHT_SHIFT,
        keyLeftCtrl = GLFW_KEY_LEFT_CONTROL,
        keyRightCtrl = GLFW_KEY_RIGHT_CONTROL,
        keyLeftAlt = GLFW_KEY_LEFT_ALT,
        keyRightAlt = GLFW_KEY_RIGHT_ALT,
        keyEnter = GLFW_KEY_ENTER,
        keyBackspace = GLFW_KEY_BACKSPACE,
        keyTab = GLFW_KEY_TAB,
        keyDelete = GLFW_KEY_DELETE,
        keyHome = GLFW_KEY_HOME,
        keyEnd = GLFW_KEY_END,
        keyF1 = GLFW_KEY_F1,
        keyF2 = GLFW_KEY_F2,
        keyF3 = GLFW_KEY_F3,
        keyF4 = GLFW_KEY_F4,
        keyF5 = GLFW_KEY_F5,
        keyF6 = GLFW_KEY_F6,
        keyF7 = GLFW_KEY_F7,
        keyF8 = GLFW_KEY_F8,
        keyF9 = GLFW_KEY_F9,
        keyF10 = GLFW_KEY_F10,
        keyF11 = GLFW_KEY_F11,
        keyF12 = GLFW_KEY_F12
    };

    enum class MouseButton : int
    {
        mouseLeft = GLFW_MOUSE_BUTTON_LEFT,
        mouseRight = GLFW_MOUSE_BUTTON_RIGHT,
        mouseMiddle = GLFW_MOUSE_BUTTON_MIDDLE,
        mouseButton4 = GLFW_MOUSE_BUTTON_4,
        mouseButton5 = GLFW_MOUSE_BUTTON_5
    };

    namespace Component
    {
        struct Key
        {
            bool down{false};
            bool pressedThisFrame{false};
            bool releasedThisFrame{false};
            bool repeatedThisFrame{false};   // OS key repeat while held (text editing)
            double pressStartedAt{0.0};
            double lastHoldDuration{0.0};
        };

        struct Button
        {
            bool down{false};
            bool pressedThisFrame{false};
            bool releasedThisFrame{false};
            double pressStartedAt{0.0};
            double lastHoldDuration{0.0};
        };

        struct Cursor
        {
            glm::vec2 position{0.0f};
            glm::vec2 deltaPosition{0.0f};
        };

        struct Scroll
        {
            glm::vec2 scroll{0.0f};
            glm::vec2 deltaScroll{0.0f};
        };

        struct InputState
        {
            std::array<Key, GLFW_KEY_LAST + 1> keys{};
            std::array<Button, GLFW_MOUSE_BUTTON_LAST + 1> mouseButtons{};
            Cursor cursor{};
            Scroll scroll{};
            // Text typed during the last frame as UTF-8 (layout aware, includes OS key repeat). Used by UITextInput.
            std::string typedText{};

            // True on the first press and on every OS key repeat: use it for arrows / backspace in text fields.
            bool wasKeyPressedOrRepeatedThisFrame(KeyCode key) const
            {
                const auto& k = keys[static_cast<std::size_t>(key)];
                return k.pressedThisFrame || k.repeatedThisFrame;
            }

            bool isKeyDown(KeyCode key) const
            {
                return keys[static_cast<std::size_t>(key)].down;
            }

            bool wasKeyPressedThisFrame(KeyCode key) const
            {
                return keys[static_cast<std::size_t>(key)].pressedThisFrame;
            }

            bool wasKeyReleasedThisFrame(KeyCode key) const
            {
                return keys[static_cast<std::size_t>(key)].releasedThisFrame;
            }

            double getKeyPressStartedAt(KeyCode key) const
            {
                return keys[static_cast<std::size_t>(key)].pressStartedAt;
            }

            double getKeyLastHoldDuration(KeyCode key) const
            {
                return keys[static_cast<std::size_t>(key)].lastHoldDuration;
            }

            bool isMouseButtonDown(MouseButton button) const
            {
                return mouseButtons[static_cast<std::size_t>(button)].down;
            }

            bool wasMouseButtonPressedThisFrame(MouseButton button) const
            {
                return mouseButtons[static_cast<std::size_t>(button)].pressedThisFrame;
            }

            bool wasMouseButtonReleasedThisFrame(MouseButton button) const
            {
                return mouseButtons[static_cast<std::size_t>(button)].releasedThisFrame;
            }

            double getMouseButtonPressStartedAt(MouseButton button) const
            {
                return mouseButtons[static_cast<std::size_t>(button)].pressStartedAt;
            }

            double getMouseButtonLastHoldDuration(MouseButton button) const
            {
                return mouseButtons[static_cast<std::size_t>(button)].lastHoldDuration;
            }

            glm::vec2 getCursorPosition() const{
                return cursor.position;
            }

            glm::vec2 getCursorDeltaPosition() const {
                return cursor.deltaPosition;
            }

            bool isShiftDown() const {
                return keys[GLFW_KEY_LEFT_SHIFT].down || keys[GLFW_KEY_RIGHT_SHIFT].down;
            }

            bool isCtrlDown() const {
                return keys[GLFW_KEY_LEFT_CONTROL].down || keys[GLFW_KEY_RIGHT_CONTROL].down;
            }

            bool isAltDown() const {
                return keys[GLFW_KEY_LEFT_ALT].down || keys[GLFW_KEY_RIGHT_ALT].down;
            }

            bool isRawKeyDown(int glfwKey) const {
                if (glfwKey < 0 || glfwKey > GLFW_KEY_LAST) return false;
                return keys[static_cast<std::size_t>(glfwKey)].down;
            }

            bool wasRawKeyPressedThisFrame(int glfwKey) const {
                if (glfwKey < 0 || glfwKey > GLFW_KEY_LAST) return false;
                return keys[static_cast<std::size_t>(glfwKey)].pressedThisFrame;
            }

            bool wasRawMousePressedThisFrame(int glfwButton) const {
                if (glfwButton < 0 || glfwButton > GLFW_MOUSE_BUTTON_LAST) return false;
                return mouseButtons[static_cast<std::size_t>(glfwButton)].pressedThisFrame;
            }
        };
    }

    namespace Module
    {
        struct InputState
        {
            explicit InputState(flecs::world& world)
            {
                world.component<Component::InputState>().add(flecs::Singleton);
                world.set<Component::InputState>({});

                world.system<Component::InputState>()
                    .kind(flecs::OnLoad)
                    .each([](Component::InputState& input)
                    {
                        for (auto& key : input.keys)
                        {
                            key.pressedThisFrame = false;
                            key.releasedThisFrame = false;
                            key.repeatedThisFrame = false;
                        }
                        input.typedText.clear();
                        for (auto& button : input.mouseButtons)
                        {
                            button.pressedThisFrame = false;
                            button.releasedThisFrame = false;
                        }
                        input.cursor.deltaPosition = glm::vec2(0.0f);
                        input.scroll.deltaScroll = glm::vec2(0.0f);

                        for (const auto& event : Core::GetInputChannel().drainEvents())
                        {
                            switch (event.type)
                            {
                            case Core::InputEventType::Key:
                                if (event.code < 0 || event.code > GLFW_KEY_LAST)
                                {
                                    break;
                                }
                                if (event.action == Core::InputAction::Press)
                                {
                                    auto& key = input.keys[static_cast<std::size_t>(event.code)];
                                    if (!key.down)
                                    {
                                        key.down = true;
                                        key.pressedThisFrame = true;
                                        key.pressStartedAt = event.timestamp;
                                    }
                                }
                                else if (event.action == Core::InputAction::Repeat)
                                {
                                    input.keys[static_cast<std::size_t>(event.code)].repeatedThisFrame = true;
                                }
                                else if (event.action == Core::InputAction::Release)
                                {
                                    auto& key = input.keys[static_cast<std::size_t>(event.code)];
                                    if (key.down)
                                    {
                                        key.down = false;
                                        key.releasedThisFrame = true;
                                        key.lastHoldDuration = std::max(0.0, event.timestamp - key.pressStartedAt);
                                    }
                                }
                                break;
                            case Core::InputEventType::MouseButton:
                                if (event.code < 0 || event.code > GLFW_MOUSE_BUTTON_LAST)
                                {
                                    break;
                                }
                                if (event.action == Core::InputAction::Press)
                                {
                                    auto& button = input.mouseButtons[static_cast<std::size_t>(event.code)];
                                    if (!button.down)
                                    {
                                        button.down = true;
                                        button.pressedThisFrame = true;
                                        button.pressStartedAt = event.timestamp;
                                    }
                                }
                                else if (event.action == Core::InputAction::Release)
                                {
                                    auto& button = input.mouseButtons[static_cast<std::size_t>(event.code)];
                                    if (button.down)
                                    {
                                        button.down = false;
                                        button.releasedThisFrame = true;
                                        button.lastHoldDuration = std::max(0.0, event.timestamp - button.pressStartedAt);
                                    }
                                }
                                break;
                            case Core::InputEventType::Char:
                            {
                                const uint32_t c = static_cast<uint32_t>(event.code);
                                auto& t = input.typedText;
                                if (c < 0x80) t += static_cast<char>(c);
                                else if (c < 0x800) { t += static_cast<char>(0xC0 | (c >> 6)); t += static_cast<char>(0x80 | (c & 0x3F)); }
                                else if (c < 0x10000) { t += static_cast<char>(0xE0 | (c >> 12)); t += static_cast<char>(0x80 | ((c >> 6) & 0x3F)); t += static_cast<char>(0x80 | (c & 0x3F)); }
                                else { t += static_cast<char>(0xF0 | (c >> 18)); t += static_cast<char>(0x80 | ((c >> 12) & 0x3F)); t += static_cast<char>(0x80 | ((c >> 6) & 0x3F)); t += static_cast<char>(0x80 | (c & 0x3F)); }
                                break;
                            }
                            case Core::InputEventType::Cursor:
                            {
                                const glm::vec2 position(static_cast<float>(event.x), static_cast<float>(event.y));
                                input.cursor.deltaPosition += position - input.cursor.position;
                                input.cursor.position = position;
                                break;
                            }
                            case Core::InputEventType::Scroll:
                            {
                                const glm::vec2 delta(static_cast<float>(event.x), static_cast<float>(event.y));
                                input.scroll.scroll += delta;
                                input.scroll.deltaScroll += delta;
                                break;
                            }
                            }
                        }
                    });
            }
        };
    }
}