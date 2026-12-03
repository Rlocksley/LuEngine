#pragma once

#include "Global.hpp"
#include "flecs.h"
#include "UITheme.hpp"
#include "component/Transform2D.hpp"
#include "component/Text2D.hpp"
#include <cstdint>
#include <string>

namespace Lu {
namespace Component {

// Ergonomic single-entity text widget with exact FontPackage::measureText sizing, drop shadow,
// and leading texture or analytical SDF vector icon.
//
//      label (Transform2D, Transform2DGpu, UILabel, UILabelState, UIRect)
//       |- icon     (Transform2D -> Mesh2D: texture or SDF vector icon)
//       |- shadow   (Transform2D -> Text2D, offset {1, 1}, dark drop shadow)
//       `- text     (Transform2D -> Text2D)
struct UILabel {
    std::string text;
    flecs::entity font;
    flecs::entity fontPipeline;
    glm::vec4 color{0.92f, 0.95f, 0.98f, 1.f};
    float fontSize{18.f};
    float lineSpacing{1.0f};
    Lu::TextAlign align{Lu::TextAlign::Left};
    float maxWidth{0.f};

    bool dropShadow{true};
    glm::vec4 shadowColor{0.f, 0.f, 0.f, 0.65f};
    glm::vec2 shadowOffset{1.f, 1.f};

    // Leading icon (texture or SDF vector icon from UI::ShapeKind)
    flecs::entity iconTexture;
    glm::vec4 iconUvRect{0.f, 0.f, 1.f, 1.f};
    uint8_t iconKind{0u};          // 0 = none (unless iconTexture is set); 1..17 = analytical SDF icon
    glm::vec2 iconSize{18.f, 18.f};
    glm::vec4 iconColor{1.f, 1.f, 1.f, 1.f};
    float iconSpacing{6.f};
    float iconStrokeWidth{2.f};
};

struct UILabelState {
    flecs::entity iconTransform;
    flecs::entity iconMesh;
    flecs::entity shadowTransform;
    flecs::entity shadowLeaf;
    flecs::entity textTransform;
    flecs::entity textLeaf;
    std::string appliedText;
    glm::vec4 appliedColor{0.f};
    glm::vec2 measuredSize{0.f};
};

} // namespace Component
} // namespace Lu
