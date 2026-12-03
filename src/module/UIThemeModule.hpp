#pragma once

#include "flecs.h"
#include "UITheme.hpp"
#include "AssetManager.hpp"
#include "PipelineConfig.hpp"
#include "Vertex.hpp"
#include <string>
#include <vector>

namespace Lu {

namespace Module {

struct UITheme {
    explicit UITheme(flecs::world& world) {
        world.component<Component::UITheme>().add(flecs::Singleton);

        // If the user hasn't already installed a UITheme (e.g. via App::useDefaultUI / Lu::UI::registerDefaults),
        // install ArcaneObsidian and bind any registered default assets.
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

// Registers the unit quad, the 4-shader analytical SDF UI pipeline suite (Pass 1 crisp + Pass 2 transparent/soft/progress/edge/font),
// optional default font, and installs the chosen UITheme singleton directly on a flecs::world.
inline void registerDefaults(flecs::world& world,
                             const std::string& fontPath = "",
                             Component::UITheme theme = Themes::ArcaneObsidian(),
                             const uint32_t fontPixelSize = 48u) {
    auto& am = Core::GetAssetManager();
    const std::vector<Vertex::Vertex2D> quadVerts = {
        {{0.f, 0.f}, {0.f, 0.f}, {1.f, 1.f, 1.f, 1.f}},
        {{1.f, 0.f}, {1.f, 0.f}, {1.f, 1.f, 1.f, 1.f}},
        {{1.f, 1.f}, {1.f, 1.f}, {1.f, 1.f, 1.f, 1.f}},
        {{0.f, 1.f}, {0.f, 1.f}, {1.f, 1.f, 1.f, 1.f}},
    };
    const std::vector<uint32_t> quadIndices = {0u, 1u, 2u, 0u, 2u, 3u};
    am.registerMesh2DGeometry(DefaultAsset::QuadMesh, quadVerts, quadIndices);

    am.registerMesh2DPipe(Graphics2DPipelineConfig{
        .name = DefaultAsset::CrispSurfacePipe,
        .capacity = 4096,
        .vertexShader = "shader/mesh2d_ui.vert.spv",
        .fragmentShader = "shader/mesh2d_ui_surface.frag.spv",
        .cullMode = VK_CULL_MODE_NONE,
        .alphaToCoverageEnable = true
    });
    am.registerTransparentMesh2DPipe(TransparentGraphics2DPipelineConfig{
        .name = DefaultAsset::GlassSurfacePipe,
        .capacity = 4096,
        .vertexShader = "shader/mesh2d_ui.vert.spv",
        .fragmentShader = "shader/mesh2d_ui_surface.frag.spv",
        .cullMode = VK_CULL_MODE_NONE
    });
    am.registerTransparentMesh2DPipe(TransparentGraphics2DPipelineConfig{
        .name = DefaultAsset::SoftPipe,
        .capacity = 4096,
        .vertexShader = "shader/mesh2d_ui.vert.spv",
        .fragmentShader = "shader/mesh2d_ui_soft.frag.spv",
        .cullMode = VK_CULL_MODE_NONE
    });
    am.registerTransparentMesh2DPipe(TransparentGraphics2DPipelineConfig{
        .name = DefaultAsset::ProgressPipe,
        .capacity = 2048,
        .vertexShader = "shader/mesh2d_ui.vert.spv",
        .fragmentShader = "shader/mesh2d_ui_progress.frag.spv",
        .cullMode = VK_CULL_MODE_NONE
    });
    am.registerTransparentMesh2DPipe(TransparentGraphics2DPipelineConfig{
        .name = DefaultAsset::EdgePipe,
        .capacity = 4096,
        .vertexShader = "shader/mesh2d_ui.vert.spv",
        .fragmentShader = "shader/mesh2d_ui_edge.frag.spv",
        .cullMode = VK_CULL_MODE_NONE
    });
    am.registerFontPipe(TransparentGraphics2DPipelineConfig{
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
        am.registerFont(fc);
    }

    Module::UITheme::bindDefaultAssets(world, theme);
    world.set<Component::UITheme>(theme);
}

} // namespace UI
} // namespace Lu
