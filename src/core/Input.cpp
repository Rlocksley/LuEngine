#include "Input.hpp"
#include "Window.hpp"
#include "WorldRenderBridge.hpp"

namespace Lu
{
    namespace Input
    {
        namespace
        {
            Core::InputAction toInputAction(int action)
            {
                switch (action)
                {
                case GLFW_PRESS:
                    return Core::InputAction::Press;
                case GLFW_RELEASE:
                    return Core::InputAction::Release;
                default:
                    return Core::InputAction::Repeat;
                }
            }

            void keyCallback(GLFWwindow*, int key, int, int action, int)
            {
                Core::GetActiveInputChannel().pushKeyEvent(key, toInputAction(action), glfwGetTime());
            }

            void mouseButtonCallback(GLFWwindow*, int button, int action, int)
            {
                Core::GetActiveInputChannel().pushMouseButtonEvent(button, toInputAction(action), glfwGetTime());
            }

            void charCallback(GLFWwindow*, unsigned int codepoint)
            {
                Core::GetActiveInputChannel().pushCharEvent(codepoint, glfwGetTime());
            }

            void cursorPositionCallback(GLFWwindow*, double x, double y)
            {
                Core::GetActiveInputChannel().pushCursorEvent(x, y, glfwGetTime());
            }

            void scrollCallback(GLFWwindow*, double xOffset, double yOffset)
            {
                Core::GetActiveInputChannel().pushScrollEvent(xOffset, yOffset, glfwGetTime());
            }
        }

        void createInput()
        {
            glfwSetKeyCallback(Core::pGLFWwindow, keyCallback);
            glfwSetMouseButtonCallback(Core::pGLFWwindow, mouseButtonCallback);
            glfwSetCharCallback(Core::pGLFWwindow, charCallback);
            glfwSetCursorPosCallback(Core::pGLFWwindow, cursorPositionCallback);
            glfwSetScrollCallback(Core::pGLFWwindow, scrollCallback);
        }
    }
}