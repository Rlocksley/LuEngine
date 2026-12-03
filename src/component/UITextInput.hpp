#pragma once

#include "component/Transform2D.hpp"
#include "component/Clip2D.hpp"
#include <algorithm>
#include <cstdint>
#include <functional>
#include <string>

namespace Lu {
namespace Component {

enum class UITextFilter : uint8_t {
    Any     = 0,
    Integer = 1,
    Float   = 2,
    Custom  = 3
};

// Single-line text field with UTF-8 editing, blinking caret, placeholder, password masking,
// character filter, search icon, clear (X) button, exact click-to-place caret + horizontal scroll
// (via FontPackage::measureText), UIFocus integration, and GLFW clipboard (Ctrl+C/V/X/A).
struct UITextInput {
    flecs::entity mesh;             // auto-resolved from UITheme when unset
    flecs::entity meshPipeline;
    flecs::entity mesh2;
    flecs::entity meshPipeline2;
    flecs::entity font;
    flecs::entity fontPipeline;
    flecs::entity texture;
    glm::vec4 uvRect{0.f, 0.f, 1.f, 1.f};

    std::string text;
    size_t cursor{static_cast<size_t>(-1)};   // BYTE offset into `text` (always on UTF-8 boundary); -1 = end
    size_t maxCharacters{0};                  // in codepoints, 0 = unlimited

    glm::vec4 color{1.f, 1.f, 1.f, 1.f};          // body color
    glm::vec4 focusedColor{0.f, 0.f, 0.f, 0.f};   // body color while focused, alpha 0 = same as `color`
    glm::vec4 textColor{1.f, 1.f, 1.f, 1.f};
    float fontSize{-1.0f};
    float lineSpacing{1.f};
    glm::vec4 meshParams{0.f, 0.f, 0.f, 0.f};
    glm::vec4 mesh2Param{0.f, 0.f, 0.f, 0.f};
    glm::vec4 mesh2Color{0.f, 0.f, 0.f, 0.f};
    float glowMargin{12.f};

    Transform2D textTransform{.position={10.f, 10.f}, .positionZ=2};
    float clipInset{4.f};

    glm::vec2 size{240.f, 40.f};
    bool enabled{true};

    float blinkInterval{0.53f};

    // state, written by the module
    bool focused{false};
    bool caretVisible{true};
    float blinkTimer{0.f};

    std::function<void(flecs::entity, const std::string&)> onChanged{};
    std::function<void(flecs::entity, const std::string&)> onSubmit{};
    std::function<void(flecs::entity)> onFocus{};
    std::function<void(flecs::entity)> onBlur{};

    // ---- Extended AAA UITextInput features ----
    std::string placeholder;
    glm::vec4 placeholderColor{0.52f, 0.60f, 0.70f, 0.75f};
    char maskChar{'\0'};                          // e.g. '*' for password fields
    UITextFilter filter{UITextFilter::Any};
    std::function<bool(uint32_t codepoint)> charFilter{};
    bool showSearchIcon{false};
    bool showClearButton{false};

    std::string maskedText() const {
        if (maskChar == '\0') return text;
        size_t cpCount = 0;
        for (char c : text) if ((static_cast<unsigned char>(c) & 0xC0) != 0x80) ++cpCount;
        return std::string(cpCount, maskChar);
    }

    std::string displayText() const {
        if (!focused) {
            if (text.empty()) return placeholder.empty() ? std::string(" ") : placeholder;
            return maskedText();
        }
        const std::string visible = maskedText();
        size_t at = std::min(cursor, text.size());
        if (maskChar != '\0') {
            size_t cpBefore = 0;
            for (size_t i = 0; i < at; ++i) {
                if ((static_cast<unsigned char>(text[i]) & 0xC0) != 0x80) ++cpBefore;
            }
            at = std::min(cpBefore, visible.size());
        }
        return visible.substr(0, at) + (caretVisible ? "|" : " ") + visible.substr(at);
    }
};

struct UITextInputState {
    flecs::entity glowTransform;
    flecs::entity glowMesh;
    flecs::entity bodyTransform;
    flecs::entity bodyMesh;
    flecs::entity searchIconTransform;
    flecs::entity clearBtnTransform;
    flecs::entity clearBtnHit;
    flecs::entity clearBtnMesh;
    flecs::entity hit;
    flecs::entity clip;
    flecs::entity textTransform;
    flecs::entity textLeaf;

    flecs::entity resolvedFont;
    float resolvedFontSize{18.f};
    float leftContentInset{10.f};
    float rightContentInset{10.f};
    float horizontalScroll{0.f};
    bool usedThemeStyle{false};
    std::string appliedText;
    glm::vec4 appliedTextColor{0.f};
    bool appliedFocused{false};
    Clip2D appliedClip{};
};

} // namespace Component
} // namespace Lu
