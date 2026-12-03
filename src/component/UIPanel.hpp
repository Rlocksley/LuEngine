#pragma once

#include "Global.hpp"
#include "flecs.h"
#include "UITheme.hpp"
#include "component/Transform2D.hpp"
#include "component/Text2D.hpp"
#include <string>

namespace Lu {
namespace Component {

// Universal styled SDF frame, glass backdrop, card, divider, badge, or textured icon container.
//
//      panel (Transform2D, Transform2DGpu, UIPanel, UIPanelState, UIRect)
//       |- shadow   (Transform2D -> Mesh2D, Pass 2 soft SDF when surface.glow.a > 0)
//       |- body     (Transform2D -> Mesh2D, Pass 1 crisp or Pass 2 glass SDF; uses Mesh2D::extra for border RGBA)
//       |- blocker  (ClickBox2D when blockPointer == true)
//       `- title    (Transform2D -> Text2D when !title.empty())
struct UIPanel {
    glm::vec2 size{240.f, 160.f};
    UISurface surface{};
    bool useThemePanel{true};      // when true, initializes surface from UITheme::panel (or panelGlass if glass == true)
    bool glass{false};             // convenience: selects UITheme::panelGlass when useThemePanel == true

    flecs::entity mesh;            // auto-resolved from UITheme when unset
    flecs::entity meshPipeline;    // auto-resolved from UITheme (Pass 1 crisp or Pass 2 glass based on surface.fill.a)
    flecs::entity softPipeline;    // auto-resolved from UITheme when unset
    flecs::entity texture;
    glm::vec4 uvRect{0.f, 0.f, 1.f, 1.f};
    float shadowOffsetY{4.f};

    bool blockPointer{true};

    std::string title;
    flecs::entity font;
    flecs::entity fontPipeline;
    glm::vec4 titleColor{0.92f, 0.95f, 0.98f, 1.f};
    float titleSize{18.f};
    Lu::TextAlign titleAlign{Lu::TextAlign::Left};
    glm::vec2 titlePadding{14.f, 10.f};
};

struct UIPanelState {
    flecs::entity shadowTransform;
    flecs::entity shadowMesh;
    flecs::entity bodyTransform;
    flecs::entity bodyMesh;
    flecs::entity blocker;
    flecs::entity titleTransform;
    flecs::entity titleLeaf;
};

} // namespace Component
} // namespace Lu
