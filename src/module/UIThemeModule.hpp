#pragma once

#include "flecs.h"
#include "UITheme.hpp"
#include "ResourceHelpers.hpp"
#include "PipelineConfig.hpp"
#include "Vertex.hpp"
#include <string>
#include <vector>

namespace Lu {

namespace Module {

struct UITheme {
    explicit UITheme(flecs::world& world) {
        world.component<Component::UIRect>();
        world.component<Component::UITheme>().add(flecs::Singleton);

        if (!world.has<Component::UITheme>()) {
            Component::UITheme theme = UI::Themes::ArcaneObsidian();
            bindDefaultAssets(world, theme);
            world.set<Component::UITheme>(theme);
        } else {
            auto theme = world.get<Component::UITheme>();
            bindDefaultAssets(world, theme);
            world.set<Component::UITheme>(theme);
        }
    }

    static void bindDefaultAssets(flecs::world& world, Component::UITheme& theme) {
        auto lookupIfUnset = [&](flecs::entity& target, const char* name) {
            if (target.id() == 0) {
                if (auto found = world.lookup(name)) target = found;
            }
        };
        lookupIfUnset(theme.quadMesh,                   UI::DefaultAsset::QuadMesh);
        lookupIfUnset(theme.crispSurfacePipeline,       UI::DefaultAsset::CrispSurfacePipe);
        lookupIfUnset(theme.transparentSurfacePipeline, UI::DefaultAsset::GlassSurfacePipe);
        lookupIfUnset(theme.softPipeline,               UI::DefaultAsset::SoftPipe);
        lookupIfUnset(theme.progressPipeline,           UI::DefaultAsset::ProgressPipe);
        lookupIfUnset(theme.edgePipeline,               UI::DefaultAsset::EdgePipe);
        lookupIfUnset(theme.font,                       UI::DefaultAsset::Font);
        lookupIfUnset(theme.fontPipeline,               UI::DefaultAsset::FontPipe);
    }
};

} // namespace Module

namespace UI {

// Switches the active UITheme singleton at runtime while preserving all registered GPU asset handles
// and bumping `theme.version` so themed widgets refresh with zero subtree rebuilds.
inline void setTheme(flecs::world world, Component::UITheme theme) {
    uint32_t nextVersion = 1u;
    if (const auto* prev = world.try_get<Component::UITheme>()) {
        nextVersion = prev->version + 1u;
        if (theme.quadMesh.id() == 0)                   theme.quadMesh                   = prev->quadMesh;
        if (theme.crispSurfacePipeline.id() == 0)       theme.crispSurfacePipeline       = prev->crispSurfacePipeline;
        if (theme.transparentSurfacePipeline.id() == 0) theme.transparentSurfacePipeline = prev->transparentSurfacePipeline;
        if (theme.softPipeline.id() == 0)               theme.softPipeline               = prev->softPipeline;
        if (theme.progressPipeline.id() == 0)           theme.progressPipeline           = prev->progressPipeline;
        if (theme.edgePipeline.id() == 0)               theme.edgePipeline               = prev->edgePipeline;
        if (theme.font.id() == 0)                       theme.font                       = prev->font;
        if (theme.fontPipeline.id() == 0)               theme.fontPipeline               = prev->fontPipeline;
    }
    Module::UITheme::bindDefaultAssets(world, theme);
    theme.version = nextVersion;
    world.set<Component::UITheme>(theme);
}

// Registers the unit quad, the 4-shader analytical SDF UI pipeline suite (Pass 1 crisp + Pass 2
// transparent/soft/progress/edge/font), optional default font, and installs the chosen UITheme singleton.
inline void registerDefaults(flecs::world& world,
                             const std::string& fontPath = "",
                             Component::UITheme theme = Themes::ArcaneObsidian(),
                             const uint32_t fontPixelSize = 48u) {
    const std::vector<Vertex::Vertex2D> quadVerts = {
        {{0.f, 0.f}, {0.f, 0.f}, {1.f, 1.f, 1.f, 1.f}},
        {{1.f, 0.f}, {1.f, 0.f}, {1.f, 1.f, 1.f, 1.f}},
        {{1.f, 1.f}, {1.f, 1.f}, {1.f, 1.f, 1.f, 1.f}},
        {{0.f, 1.f}, {0.f, 1.f}, {1.f, 1.f, 1.f, 1.f}},
    };
    const std::vector<uint32_t> quadIndices = {0u, 1u, 2u, 0u, 2u, 3u};
    Lu::Assets::registerMesh2DGeometry(world, DefaultAsset::QuadMesh, quadVerts, quadIndices);

    Lu::Assets::registerMesh2DPipe(world, Graphics2DPipelineConfig{
        .name = DefaultAsset::CrispSurfacePipe,
        .capacity = 4096,
        .vertexShader = "shader/mesh2d_ui.vert.spv",
        .fragmentShader = "shader/mesh2d_ui_surface.frag.spv",
        .cullMode = VK_CULL_MODE_NONE,
        .alphaToCoverageEnable = true
    });
    Lu::Assets::registerTransparentMesh2DPipe(world, TransparentGraphics2DPipelineConfig{
        .name = DefaultAsset::GlassSurfacePipe,
        .capacity = 4096,
        .vertexShader = "shader/mesh2d_ui.vert.spv",
        .fragmentShader = "shader/mesh2d_ui_surface.frag.spv",
        .cullMode = VK_CULL_MODE_NONE
    });
    Lu::Assets::registerTransparentMesh2DPipe(world, TransparentGraphics2DPipelineConfig{
        .name = DefaultAsset::SoftPipe,
        .capacity = 4096,
        .vertexShader = "shader/mesh2d_ui.vert.spv",
        .fragmentShader = "shader/mesh2d_ui_soft.frag.spv",
        .cullMode = VK_CULL_MODE_NONE
    });
    Lu::Assets::registerTransparentMesh2DPipe(world, TransparentGraphics2DPipelineConfig{
        .name = DefaultAsset::ProgressPipe,
        .capacity = 2048,
        .vertexShader = "shader/mesh2d_ui.vert.spv",
        .fragmentShader = "shader/mesh2d_ui_progress.frag.spv",
        .cullMode = VK_CULL_MODE_NONE
    });
    Lu::Assets::registerTransparentMesh2DPipe(world, TransparentGraphics2DPipelineConfig{
        .name = DefaultAsset::EdgePipe,
        .capacity = 4096,
        .vertexShader = "shader/mesh2d_ui.vert.spv",
        .fragmentShader = "shader/mesh2d_ui_edge.frag.spv",
        .cullMode = VK_CULL_MODE_NONE
    });
    Lu::Assets::registerFontPipe(world, TransparentGraphics2DPipelineConfig{
        .name = DefaultAsset::FontPipe,
        .capacity = 16384,
        .vertexShader = "shader/font_clip.vert.spv",
        .fragmentShader = "shader/font_clip.frag.spv",
        .cullMode = VK_CULL_MODE_NONE
    });
    if (!fontPath.empty()) {
        FontConfig fc{};
        fc.name = DefaultAsset::Font;
        fc.filePath = fontPath;
        fc.pixelSize = fontPixelSize;
        fc.sdf = true;
        Lu::Assets::registerFont(world, fc);
    }

    Module::UITheme::bindDefaultAssets(world, theme);
    theme.version = 1u;
    world.set<Component::UITheme>(theme);
}

} // namespace UI
} // namespace Lu
