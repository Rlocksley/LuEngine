#pragma once

#include "Global.hpp"
#include "UITheme.hpp"
#include "flecs.h"
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace Lu {
namespace Component {

// Trigger button + unclipped UIPopup option list (with optional live search filter and auto-flip).
struct UIDropdown {
    std::vector<std::string> options{};
    uint32_t selectedIndex{0u};
    std::string placeholder{"Select..."};
    glm::vec2 size{220.f, 36.f};
    float rowHeight{30.f};
    float maxPopupHeight{240.f};
    float fontSize{14.f};
    bool searchable{false};
    bool autoFlipUp{true};
    bool enabled{true};

    // Optional generic option row builder (overrides default text button when set)
    std::function<void(flecs::entity slot, uint32_t index, glm::vec2 slotSize)> createOption{};
    std::function<void(flecs::entity, uint32_t index)> onSelected{};
};

struct UIDropdownState {
    flecs::entity triggerBtn{};
    flecs::entity chevronTransform{};
    flecs::entity chevronMesh{};
    flecs::entity popupEntity{};
    bool open{false};
    uint32_t appliedIndex{UINT32_MAX};
    uint32_t appliedThemeVersion{0u};
};

struct UIDropdownDirty {};

// Left/Right chevron stepper with centered value label.
struct UIStepper {
    std::vector<std::string> options{};
    uint32_t selectedIndex{0u};
    glm::vec2 size{220.f, 34.f};
    float buttonWidth{34.f};
    float fontSize{14.f};
    bool wrapAround{true};
    bool enabled{true};
    std::function<void(flecs::entity, uint32_t index)> onChanged{};
};

struct UIStepperState {
    flecs::entity bodyTransform{};
    flecs::entity bodyMesh{};
    flecs::entity leftBtn{};
    flecs::entity rightBtn{};
    flecs::entity valueTransform{};
    flecs::entity valueLeaf{};
    uint32_t appliedIndex{UINT32_MAX};
    uint32_t appliedThemeVersion{0u};
};

struct UIStepperDirty {};

// Horizontal bar of joined SDF buttons with an animated sliding selection pill (Radio semantics).
struct UISegmentedControl {
    std::vector<std::string> options{};
    uint32_t selectedIndex{0u};
    glm::vec2 size{280.f, 34.f};
    float fontSize{13.f};
    float smoothTime{0.09f};
    bool enabled{true};
    std::function<void(flecs::entity, uint32_t index)> onChanged{};
};

struct UISegmentedControlState {
    flecs::entity trackTransform{};
    flecs::entity trackMesh{};
    flecs::entity pillTransform{};
    flecs::entity pillMesh{};
    std::vector<flecs::entity> segHits{};
    std::vector<flecs::entity> segLabels{};
    float currentPillX{0.f};
    float segWidth{0.f};
    uint32_t appliedIndex{UINT32_MAX};
    uint32_t appliedThemeVersion{0u};
};

struct UISegmentedControlDirty {};

} // namespace Component
} // namespace Lu
