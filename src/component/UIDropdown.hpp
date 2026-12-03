#pragma once

#include "Global.hpp"
#include "flecs.h"
#include "UITheme.hpp"
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace Lu {
namespace Component {

// Trigger UIButton + unclipped UIPopup containing optional UITextInput filter + UIScrollList of options.
struct UIDropdown {
    glm::vec2 size{220.f, 36.f};
    std::vector<std::string> options{};
    uint32_t selectedIndex{0u};
    std::string placeholder{"Select..."};
    bool enabled{true};
    bool searchable{false};
    bool autoFlipUp{true};
    float maxPopupHeight{260.f};
    float optionHeight{34.f};
    float fontSize{15.f};

    std::function<void(flecs::entity slot, uint32_t index, glm::vec2 itemSize)> createOption{};
    std::function<void(flecs::entity dropdown, uint32_t index)> onSelected{};
};

struct UIDropdownState {
    flecs::entity triggerBtn;
    flecs::entity chevronTransform;
    flecs::entity chevronMesh;
    flecs::entity popup;
    flecs::entity listEntity;
    bool open{false};
    std::string filterText;
    uint32_t appliedIndex{UINT32_MAX};
};

// Left/Right chevron stepper with centered value label & optional wrapAround.
struct UIStepper {
    glm::vec2 size{220.f, 36.f};
    std::vector<std::string> options{};
    uint32_t selectedIndex{0u};
    bool wrapAround{true};
    bool enabled{true};
    float fontSize{15.f};
    std::function<void(flecs::entity stepper, uint32_t index)> onChanged{};
};

struct UIStepperState {
    flecs::entity prevBtn;
    flecs::entity nextBtn;
    flecs::entity valueBgTransform;
    flecs::entity valueBgMesh;
    flecs::entity valueTextTransform;
    flecs::entity valueTextLeaf;
    uint32_t appliedIndex{UINT32_MAX};
};

// Horizontal joined SDF radio segments with animated sliding selection pill.
struct UISegmentedControl {
    glm::vec2 size{300.f, 36.f};
    std::vector<std::string> segments{};
    uint32_t selectedIndex{0u};
    bool enabled{true};
    float smoothTime{0.10f};
    float fontSize{14.f};
    std::function<void(flecs::entity control, uint32_t index)> onChanged{};
};

struct UISegmentedControlState {
    flecs::entity trackTransform;
    flecs::entity trackMesh;
    flecs::entity pillTransform;
    flecs::entity pillMesh;
    std::vector<flecs::entity> segmentHits;
    std::vector<flecs::entity> segmentLabels;
    float pillX{0.f};
    bool pillInitialized{false};
    uint32_t appliedIndex{UINT32_MAX};
};

} // namespace Component
} // namespace Lu
