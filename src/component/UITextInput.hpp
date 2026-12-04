#pragma once

#include "UITheme.hpp"
#include "component/Transform2D.hpp"
#include "component/Clip2D.hpp"
#include <algorithm>
#include <cstdint>
#include <functional>
#include <string>

namespace Lu {
namespace Component {

enum class UITextCharFilter : uint8_t {
    Any = 0,
    Integer,
    Float
};

// Single-line text field with owned-part cleanup, UITheme defaults, placeholder, password masking,
// character filters, search/clear buttons, measureText click-to-caret & horizontal scroll, UIFocus, and clipboard.
struct UITextInput {
    // Optional explicit asset overrides (leave unset to auto-resolve from UITheme)
    flecs::entity mesh{};
    flecs::entity meshPipeline{};
    flecs::entity mesh2{};
    flecs::entity meshPipeline2{};
    flecs::entity font{};
    flecs::entity fontPipeline{};
    flecs::entity texture{};
    glm::vec4 uvRect{0.f, 0.f, 1.f, 1.f};

    std::string text{};
    std::string placeholder{};
    glm::vec4 placeholderColor{0.f, 0.f, 0.f, 0.f}; // alpha 0 = UITheme::textMuted
    char maskChar{0};                                // e.g. '*' for password fields
    UITextCharFilter charFilter{UITextCharFilter::Any};
    std::function<bool(uint32_t codepoint, const std::string& currentText)> customFilter{};

    bool showSearchIcon{false};
    bool showClearButton{false};

    size_t cursor{static_cast<size_t>(-1)};         // BYTE offset into `text` (on a UTF-8 boundary); -1 = end
    size_t maxCharacters{0};                        // in characters (codepoints), 0 = unlimited

    glm::vec4 color{1.f, 1.f, 1.f, 1.f};
    glm::vec4 focusedColor{0.f, 0.f, 0.f, 0.f};
    glm::vec4 textColor{1.f, 1.f, 1.f, 1.f};
    float fontSize{-1.0f};
    float lineSpacing{1.0f};
    glm::vec4 meshParams{0.f, 0.f, 0.f, 0.f};
    glm::vec4 mesh2Param{0.f, 0.f, 0.f, 0.f};
    glm::vec4 mesh2Color{0.f, 0.f, 0.f, 0.f};
    float glowMargin{12.f};

    Transform2D textTransform{.position = {10.f, 10.f}, .positionZ = 2u};
    float clipInset{4.f};

    glm::vec2 size{240.f, 40.f};
    bool enabled{true};
    float blinkInterval{0.53f};

    // Runtime state maintained by Module::UITextInput
    bool focused{false};
    bool caretVisible{true};
    float blinkTimer{0.f};
    bool selectAllActive{false};

    std::function<void(flecs::entity, const std::string&)> onChanged{};
    std::function<void(flecs::entity, const std::string&)> onSubmit{};
    std::function<void(flecs::entity)> onFocus{};
    std::function<void(flecs::entity)> onBlur{};

    std::string visualString() const {
        if (maskChar == 0) return text;
        size_t chars = 0;
        for (char c : text) {
            if ((static_cast<unsigned char>(c) & 0xC0) != 0x80) ++chars;
        }
        return std::string(chars, maskChar);
    }

    bool showingPlaceholder() const {
        return !focused && text.empty() && !placeholder.empty();
    }

    std::string displayText() const {
        if (showingPlaceholder()) return placeholder;
        const std::string vis = visualString();
        if (!focused) return vis.empty() ? std::string(" ") : vis;
        // Map byte cursor to visual byte offset (1:1 when unmasked, char index when masked)
        size_t at = std::min(cursor, text.size());
        if (maskChar != 0) {
            size_t charsBefore = 0;
            for (size_t i = 0; i < at; ++i) {
                if ((static_cast<unsigned char>(text[i]) & 0xC0) != 0x80) ++charsBefore;
            }
            at = std::min(charsBefore, vis.size());
        }
        return vis.substr(0, at) + (caretVisible ? "|" : " ") + vis.substr(at);
    }
};

// Non-destructive owned-part handles tracked by Module::UITextInput.
struct UITextInputState {
    flecs::entity glowTransform{};
    flecs::entity glowMesh{};
    flecs::entity bodyTransform{};
    flecs::entity bodyMesh{};
    flecs::entity searchIconTransform{};
    flecs::entity searchIconMesh{};
    flecs::entity clearTransform{};
    flecs::entity clearMesh{};
    flecs::entity clearHit{};
    flecs::entity hit{};
    flecs::entity clip{};
    flecs::entity textTransform{};
    flecs::entity textLeaf{};

    bool styledMode{false};
    float scrollX{0.f};
    float baseTextX{10.f};
    float baseTextY{10.f};
    float leftPad{10.f};
    float rightPad{10.f};
    std::string appliedText{};
    bool appliedFocused{false};
    bool appliedPlaceholder{false};
    bool appliedClearVisible{false};
    Clip2D appliedClip{};
    uint32_t appliedThemeVersion{0u};
};

struct UITextInputDirty {};

} // namespace Component
} // namespace Lu
