#pragma once

#include "Global.hpp"
#include "UITheme.hpp"
#include "component/Clip2D.hpp"
#include "flecs.h"
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace Lu {
namespace Component {

struct UILogEntry {
    std::string timestamp{};                  // e.g. "[05:42]"
    std::string prefix{};                     // e.g. "[Combat]", "[Guild]", "[Loot]"
    glm::vec4 prefixColor{0.f, 0.f, 0.f, 0.f}; // alpha 0 = UITheme::accent
    std::string text{};
    glm::vec4 textColor{0.f, 0.f, 0.f, 0.f};   // alpha 0 = UITheme::textPrimary
};

// Scrollable multi-line container supporting two unified modes:
//   1. readOnly = true  : Rich colored log (Chat, Combat Log, Guild, System) with word-wrap & autoScrollToBottom
//   2. readOnly = false : Editable multi-line text field (Notes, Journal, Macros) with caret, arrows & clipboard
struct UIMultiLineTextField {
    glm::vec2 size{360.f, 200.f};
    bool readOnly{true};
    bool enabled{true};
    bool showBackground{false};
    bool glass{false};

    glm::vec2 padding{10.f, 8.f};
    float fontSize{13.f};
    float lineSpacing{1.28f};
    float entrySpacing{4.f};

    bool scrollbar{true};
    float scrollbarWidth{6.f};
    float minThumbHeight{24.f};
    float wheelSpeed{42.f};
    float scrollSmoothTime{0.12f};
    float scroll{0.f};

    // Read-only rich log mode
    bool autoScrollToBottom{true};
    uint32_t maxEntries{200u};
    std::vector<UILogEntry> entries{};
    uint32_t entriesVersion{1u};

    // Editable text mode
    std::string text{};
    std::string placeholder{};
    size_t cursor{static_cast<size_t>(-1)};
    float blinkInterval{0.53f};
    bool focused{false};
    bool caretVisible{true};
    float blinkTimer{0.f};
    bool selectAllActive{false};

    std::function<void(flecs::entity, const std::string&)> onChanged{};

    UIMultiLineTextField& appendEntry(UILogEntry entry) {
        entries.push_back(std::move(entry));
        if (maxEntries > 0u && entries.size() > maxEntries) {
            entries.erase(entries.begin(), entries.begin() + static_cast<ptrdiff_t>(entries.size() - maxEntries));
        }
        ++entriesVersion;
        return *this;
    }
};

struct UIMultiLineTextFieldState {
    flecs::entity backgroundT{};
    flecs::entity backgroundM{};
    flecs::entity viewport{};
    flecs::entity content{};
    flecs::entity scrollHit{};
    flecs::entity trackT{};
    flecs::entity trackM{};
    flecs::entity thumbT{};
    flecs::entity thumbVisualT{};
    flecs::entity thumbM{};
    flecs::entity thumbHit{};

    std::vector<flecs::entity> entryEntities{};
    flecs::entity editTextT{};
    flecs::entity editTextLeaf{};

    float contentHeight{0.f};
    float thumbHeight{24.f};
    float appliedScroll{0.f};
    bool draggingThumb{false};
    glm::vec2 appliedSize{0.f, 0.f};
    uint32_t appliedEntriesVersion{0u};
    uint32_t appliedThemeVersion{0u};
    std::string appliedEditDisplay{};
    bool appliedFocused{false};
    Clip2D appliedClip{};
};

struct UIMultiLineTextFieldDirty {};

} // namespace Component
} // namespace Lu
