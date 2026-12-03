#pragma once

#include "Global.hpp"
#include <mutex>
#include <string>

namespace Lu
{
    namespace Core
    {
        
        inline std::string windowTitle;
        inline uint32_t windowWidth;
        inline uint32_t windowHeight;
        inline bool fullscreen{false};
        inline GLFWwindow* pGLFWwindow;

        inline glm::vec2 getWindowSize() {
            return glm::vec2(
                static_cast<float>(windowWidth > 0 ? windowWidth : 1u),
                static_cast<float>(windowHeight > 0 ? windowHeight : 1u)
            );
        }

        inline std::mutex& clipboardMutex() {
            static std::mutex m;
            return m;
        }

        inline std::string getClipboardText() {
            std::lock_guard<std::mutex> lock(clipboardMutex());
            if (!pGLFWwindow) return {};
            const char* str = glfwGetClipboardString(pGLFWwindow);
            return str ? std::string(str) : std::string{};
        }

        inline void setClipboardText(const std::string& text) {
            std::lock_guard<std::mutex> lock(clipboardMutex());
            if (!pGLFWwindow) return;
            glfwSetClipboardString(pGLFWwindow, text.c_str());
        }

        void createWindow();
        void destroyWindow();
   }
}
