#include "App.hpp"
#include "UITheme.hpp"
#include "UIPanel.hpp"
#include "UILabel.hpp"
#include "component/Transform2D.hpp"
#include "component/Transform2DGpu.hpp"
#include "component/Clip2D.hpp"
#include "component/Mesh2D.hpp"
#include "component/InputState.hpp"
#include <GLFW/glfw3.h>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <iomanip>
#include <memory>
#include <sstream>
#include <string>

namespace Demo22 {

static std::string findFont() {
    for (const auto& path : {
             "C:/Windows/Fonts/segoeui.ttf",
             "C:/Windows/Fonts/arial.ttf",
             "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
             "/usr/share/fonts/TTF/DejaVuSans.ttf"}) {
        if (std::filesystem::exists(path)) return path;
    }
    return {};
}

// Generates a colorful procedural 64x64 rune emblem texture so the example needs no external image files.
static Lu::CpuTexture makeRuneTexture(const std::string& name) {
    constexpr uint32_t W = 64, H = 64;
    std::shared_ptr<uint8_t[]> pixels(new uint8_t[W * H * 4]);
    for (uint32_t y = 0; y < H; ++y) {
        for (uint32_t x = 0; x < W; ++x) {
            const float u = (static_cast<float>(x) + 0.5f) / W * 2.f - 1.f;
            const float v = (static_cast<float>(y) + 0.5f) / H * 2.f - 1.f;
            const float r = std::sqrt(u * u + v * v);
            const float ang = std::atan2(v, u);
            const float rings = 0.5f + 0.5f * std::sin(r * 14.f - ang * 2.f);
            const float glow = std::max(0.f, 1.f - r);
            const uint8_t cr = static_cast<uint8_t>(std::clamp((0.18f + 0.72f * glow + 0.15f * rings) * 255.f, 0.f, 255.f));
            const uint8_t cg = static_cast<uint8_t>(std::clamp((0.26f + 0.55f * rings * glow) * 255.f, 0.f, 255.f));
            const uint8_t cb = static_cast<uint8_t>(std::clamp((0.45f + 0.50f * (1.f - r * 0.5f)) * 255.f, 0.f, 255.f));
            const size_t idx = (static_cast<size_t>(y) * W + x) * 4;
            pixels[idx + 0] = cr;
            pixels[idx + 1] = cg;
            pixels[idx + 2] = cb;
            pixels[idx + 3] = 255;
        }
    }
    return Lu::CpuTexture(name, W, H, std::move(pixels), VK_FORMAT_R8G8B8A8_SRGB);
}

struct Phase1Showcase {
    explicit Phase1Showcase(flecs::world& world) {
        using namespace Lu::Component;
        using namespace Lu::UI;

        const flecs::entity runeTex = world.lookup("Texture::Phase1Rune");
        const flecs::entity quadMesh = world.lookup(DefaultAsset::QuadMesh);
        const flecs::entity progressPipe = world.lookup(DefaultAsset::ProgressPipe);
        const flecs::entity edgePipe = world.lookup(DefaultAsset::EdgePipe);

        // ---- Header & Theme Switcher Instructions ----
        world.entity("HeaderPanel")
            .set<Transform2D>({.position = {24.f, 18.f}, .positionZ = Layer::HUD})
            .add<Transform2DGpu>()
            .set(UIPanel{
                .size = {1232.f, 64.f},
                .useThemeSurface = true,
                .glass = false,
                .title = "LUENGINE UI PHASE 1  -  SDF SUITE, THEMES, PANELS, LABELS & HIERARCHICAL CLIPPING",
                .titleSize = 20.f,
                .titlePadding = {20.f, 12.f}
            });

        auto themeStatus = world.entity("ThemeStatusLabel")
            .set<Transform2D>({.position = {44.f, 54.f}, .positionZ = Layer::HUD + 10})
            .add<Transform2DGpu>()
            .set(UILabel{
                .text = "Theme: ArcaneObsidian   |   Press [1] ArcaneObsidian  [2] ImperialGold  [3] GrimIron  [4] TacticalSlate",
                .fontSize = 14.f,
                .color = srgb(0.68f, 0.84f, 0.98f, 1.f),
                .iconKind = IconKind::Gear,
                .iconSize = {16.f, 16.f}
            });

        // ---- Section 1 (Left): Theme Panels, Pass 2 Frosted Glass & Textured+Bordered Icons ----
        world.entity("Section1Panel")
            .set<Transform2D>({.position = {24.f, 102.f}, .positionZ = Layer::HUD})
            .add<Transform2DGpu>()
            .set(UIPanel{
                .size = {410.f, 320.f},
                .useThemeSurface = true,
                .title = "1. Pass 1 Crisp vs Pass 2 Frosted Glass & Mesh2D::extra",
                .titleSize = 15.f
            });

        // Bright backdrop card behind frosted glass panel
        UISurface warmCard{};
        warmCard.fill = srgb(0.74f, 0.28f, 0.20f, 1.f);
        warmCard.border = srgb(0.98f, 0.78f, 0.34f, 1.f);
        warmCard.cornerRadius = 10.f;
        warmCard.borderWidth = 2.f;
        world.entity("BackdropCard")
            .set<Transform2D>({.position = {46.f, 148.f}, .positionZ = Layer::HUD + 20})
            .add<Transform2DGpu>()
            .set(UIPanel{.size = {175.f, 110.f}, .useThemeSurface = false, .surface = warmCard, .title = "Pass 1 Opaque", .titleSize = 14.f});

        // Overlapping Pass 2 translucent frosted glass panel (auto-routed by fill.a < 1)
        world.entity("GlassOverlay")
            .set<Transform2D>({.position = {140.f, 182.f}, .positionZ = Layer::HUD + 40})
            .add<Transform2DGpu>()
            .set(UIPanel{.size = {270.f, 110.f}, .useThemeSurface = true, .glass = true, .title = "Pass 2 Frosted Glass (Auto-Routed)", .titleSize = 14.f});

        // Textured icons with independent SDF rarity borders via Mesh2D::extra (1 draw call each!)
        world.entity("RarityLabel")
            .set<Transform2D>({.position = {46.f, 308.f}, .positionZ = Layer::HUD + 10})
            .add<Transform2DGpu>()
            .set(UILabel{.text = "Single-Draw Textured Icons + SDF Rarity Borders (Mesh2D::extra):", .fontSize = 13.f});

        const auto* initTheme = Style::tryGetTheme(world);
        for (uint32_t i = 0; i < 6; ++i) {
            UISurface iconSurf{};
            iconSurf.fill = {1.f, 1.f, 1.f, 1.f};
            iconSurf.border = initTheme ? initTheme->rarityColors[i] : srgb(0.9f, 0.7f, 0.2f, 1.f);
            iconSurf.glow = glm::vec4(glm::vec3(iconSurf.border), i >= 4 ? 0.45f : 0.0f);
            iconSurf.pulseSpeed = (i == 4) ? 0.9f : 0.f; // Legendary breathing pulse!
            iconSurf.cornerRadius = (i == 1) ? 26.f : (i == 2 ? 10.f : 8.f);
            iconSurf.borderWidth = 2.5f;
            iconSurf.shapeKind = (i == 2) ? Lu::UI::ShapeKind::Chamfer : (i == 3 ? Lu::UI::ShapeKind::Hexagon : Lu::UI::ShapeKind::RoundRect);

            world.entity()
                .set<Transform2D>({.position = {46.f + static_cast<float>(i) * 62.f, 338.f}, .positionZ = Layer::HUD + 20})
                .add<Transform2DGpu>()
                .set(UIPanel{
                    .size = {52.f, 52.f},
                    .useThemeSurface = false,
                    .surface = iconSurf,
                    .texture = runeTex,
                    .blockPointer = false
                });
        }

        // ---- Section 2 (Center): Analytical SDF Shape Primitives & 15 Vector Icons ----
        world.entity("Section2Panel")
            .set<Transform2D>({.position = {454.f, 102.f}, .positionZ = Layer::HUD})
            .add<Transform2DGpu>()
            .set(UIPanel{
                .size = {390.f, 320.f},
                .useThemeSurface = true,
                .title = "2. SDF Shapes & 15 Analytical Vector Icons",
                .titleSize = 15.f
            });

        const std::array<uint8_t, 5> shapeKinds = {
            Lu::UI::ShapeKind::RoundRect, Lu::UI::ShapeKind::Chamfer, Lu::UI::ShapeKind::Hexagon, Lu::UI::ShapeKind::Diamond, Lu::UI::ShapeKind::Bracket
        };
        const std::array<const char*, 5> shapeNames = {"Round", "Chamfer", "Hex", "Diamond", "Bracket"};
        for (size_t i = 0; i < shapeKinds.size(); ++i) {
            UISurface s{};
            s.fill = srgb(0.14f, 0.22f, 0.34f, 1.f);
            s.border = srgb(0.32f, 0.78f, 0.98f, 1.f);
            s.glow = srgb(0.20f, 0.68f, 0.95f, i == 2 ? 0.45f : 0.18f);
            s.pulseSpeed = (i == 2) ? 0.75f : 0.f;
            s.cornerRadius = 10.f;
            s.borderWidth = 2.f;
            s.shapeKind = shapeKinds[i];
            const float x = 472.f + static_cast<float>(i) * 72.f;
            world.entity()
                .set<Transform2D>({.position = {x, 148.f}, .positionZ = Layer::HUD + 20})
                .add<Transform2DGpu>()
                .set(UIPanel{.size = {60.f, 60.f}, .useThemeSurface = false, .surface = s, .blockPointer = false});
            world.entity()
                .set<Transform2D>({.position = {x + 30.f, 214.f}, .positionZ = Layer::HUD + 20})
                .add<Transform2DGpu>()
                .set(UILabel{.text = shapeNames[i], .fontSize = 12.f, .align = Lu::TextAlign::Center});
        }

        // All 15 analytical SDF vector icons (kinds 1..15)
        for (uint8_t icon = 1; icon <= 15; ++icon) {
            const uint8_t col = (icon - 1) % 5;
            const uint8_t row = (icon - 1) / 5;
            world.entity()
                .set<Transform2D>({.position = {484.f + col * 72.f, 248.f + row * 52.f}, .positionZ = Layer::HUD + 20})
                .add<Transform2DGpu>()
                .set(UILabel{
                    .text = "#" + std::to_string(icon),
                    .fontSize = 12.f,
                    .iconKind = icon,
                    .iconSize = {22.f, 22.f},
                    .iconSpacing = 6.f,
                    .iconColor = srgb(0.92f, 0.80f, 0.36f, 1.f)
                });
        }

        // ---- Section 3 (Right): UILabel Alignment, Wrapping, measureText & Zero-Rebuild Live Counter ----
        world.entity("Section3Panel")
            .set<Transform2D>({.position = {864.f, 102.f}, .positionZ = Layer::HUD})
            .add<Transform2DGpu>()
            .set(UIPanel{
                .size = {392.f, 320.f},
                .useThemeSurface = true,
                .title = "3. UILabel, measureText & Zero-Rebuild Sync",
                .titleSize = 15.f
            });

        world.entity("WrappedLabel")
            .set<Transform2D>({.position = {884.f, 148.f}, .positionZ = Layer::HUD + 20})
            .add<Transform2DGpu>()
            .set(UILabel{
                .text = "UILabel wraps cleanly at maxWidth using FreeType metrics from FontPackage::measureText(), with crisp drop shadows and zero boilerplate.",
                .fontSize = 14.f,
                .maxWidth = 352.f,
                .lineSpacing = 1.25f,
                .dropShadow = true
            });

        world.entity("AlignLeft")
            .set<Transform2D>({.position = {884.f, 232.f}, .positionZ = Layer::HUD + 20})
            .add<Transform2DGpu>()
            .set(UILabel{.text = "Left Aligned", .fontSize = 14.f, .align = Lu::TextAlign::Left});
        world.entity("AlignCenter")
            .set<Transform2D>({.position = {1060.f, 256.f}, .positionZ = Layer::HUD + 20})
            .add<Transform2DGpu>()
            .set(UILabel{.text = "Center Aligned", .fontSize = 14.f, .align = Lu::TextAlign::Center});
        world.entity("AlignRight")
            .set<Transform2D>({.position = {1236.f, 280.f}, .positionZ = Layer::HUD + 20})
            .add<Transform2DGpu>()
            .set(UILabel{.text = "Right Aligned", .fontSize = 14.f, .align = Lu::TextAlign::Right});

        auto liveCounter = world.entity("LiveCounterLabel")
            .set<Transform2D>({.position = {884.f, 326.f}, .positionZ = Layer::HUD + 20})
            .add<Transform2DGpu>()
            .set(UILabel{
                .text = "Live zero-rebuild counter: 0.0s",
                .fontSize = 16.f,
                .color = srgb(0.32f, 0.92f, 0.58f, 1.f),
                .iconKind = IconKind::Star,
                .iconSize = {18.f, 18.f}
            });

        auto rectReadout = world.entity("RectReadoutLabel")
            .set<Transform2D>({.position = {884.f, 360.f}, .positionZ = Layer::HUD + 20})
            .add<Transform2DGpu>()
            .set(UILabel{
                .text = "Measured UIRect: ...",
                .fontSize = 13.f,
                .color = srgb(0.70f, 0.78f, 0.88f, 1.f)
            });

        // ---- Section 4 (Bottom-Left): Hierarchical Clip2D (Intersect / Override / Unclipped) ----
        world.entity("Section4Panel")
            .set<Transform2D>({.position = {24.f, 442.f}, .positionZ = Layer::HUD})
            .add<Transform2DGpu>()
            .set(UIPanel{
                .size = {600.f, 256.f},
                .useThemeSurface = true,
                .title = "4. Hierarchical Clip2D: Intersect, Override & Unclipped Escape",
                .titleSize = 15.f
            });

        // Outer Clip2D(Intersect) box
        auto outerClip = world.entity("OuterClip")
            .set<Transform2D>({.position = {48.f, 486.f}, .positionZ = Layer::HUD + 20})
            .add<Transform2DGpu>()
            .set<Clip2D>({.position = {48.f, 486.f}, .size = {340.f, 190.f}, .mode = Clip2DMode::Intersect});

        UISurface clipFrameSurf{};
        clipFrameSurf.fill = srgb(0.06f, 0.09f, 0.14f, 1.f);
        clipFrameSurf.border = srgb(0.28f, 0.68f, 0.96f, 1.f);
        clipFrameSurf.cornerRadius = 6.f;
        clipFrameSurf.borderWidth = 1.5f;
        world.entity("OuterClipVisual").set(flecs::Parent{outerClip})
            .set<Transform2D>({.position = {0.f, 0.f}, .positionZ = 1u})
            .add<Transform2DGpu>()
            .set(UIPanel{.size = {340.f, 190.f}, .useThemeSurface = false, .surface = clipFrameSurf, .blockPointer = false});

        // Inner nested Clip2D(Intersect) shifted right/down so it intersects with OuterClip
        auto innerClip = world.entity("InnerClip").set(flecs::Parent{outerClip})
            .set<Transform2D>({.position = {110.f, 36.f}, .positionZ = 10u})
            .add<Transform2DGpu>()
            .set<Clip2D>({.position = {158.f, 522.f}, .size = {320.f, 120.f}, .mode = Clip2DMode::Intersect});

        UISurface clippedBarSurf{};
        clippedBarSurf.fill = srgb(0.84f, 0.36f, 0.18f, 1.f);
        clippedBarSurf.border = srgb(1.0f, 0.82f, 0.38f, 1.f);
        clippedBarSurf.cornerRadius = 8.f;
        clippedBarSurf.borderWidth = 2.f;
        world.entity("IntersectedContent").set(flecs::Parent{innerClip})
            .set<Transform2D>({.position = {0.f, 0.f}, .positionZ = 2u})
            .add<Transform2DGpu>()
            .set(UIPanel{
                .size = {320.f, 120.f},
                .useThemeSurface = false,
                .surface = clippedBarSurf,
                .blockPointer = false,
                .title = "Clip2DMode::Intersect (clipped by BOTH rects!)",
                .titleSize = 13.f
            });

        // Child of innerClip that ESCAPES via Clip2DMode::Unclipped!
        auto unclippedBadge = world.entity("UnclippedBadge").set(flecs::Parent{innerClip})
            .set<Transform2D>({.position = {245.f, 18.f}, .positionZ = 30u})
            .add<Transform2DGpu>()
            .set<Clip2D>({.mode = Clip2DMode::Unclipped});

        UISurface escapeSurf{};
        escapeSurf.fill = srgb(0.14f, 0.62f, 0.38f, 1.f);
        escapeSurf.border = srgb(0.45f, 0.98f, 0.68f, 1.f);
        escapeSurf.glow = srgb(0.20f, 0.85f, 0.50f, 0.45f);
        escapeSurf.cornerRadius = 8.f;
        escapeSurf.borderWidth = 2.f;
        world.entity("UnclippedPanel").set(flecs::Parent{unclippedBadge})
            .set<Transform2D>({.position = {0.f, 0.f}, .positionZ = 1u})
            .add<Transform2DGpu>()
            .set(UIPanel{
                .size = {205.f, 48.f},
                .useThemeSurface = false,
                .surface = escapeSurf,
                .blockPointer = false,
                .title = "Clip2DMode::Unclipped",
                .titleSize = 13.f
            });

        // Child of innerClip using Clip2DMode::Override to establish its own fresh clip rect outside OuterClip!
        auto overrideBadge = world.entity("OverrideBadge").set(flecs::Parent{innerClip})
            .set<Transform2D>({.position = {245.f, 82.f}, .positionZ = 30u})
            .add<Transform2DGpu>()
            .set<Clip2D>({.position = {403.f, 604.f}, .size = {205.f, 48.f}, .mode = Clip2DMode::Override});

        UISurface overrideSurf = escapeSurf;
        overrideSurf.fill = srgb(0.36f, 0.22f, 0.68f, 1.f);
        overrideSurf.border = srgb(0.76f, 0.58f, 1.0f, 1.f);
        overrideSurf.glow = srgb(0.55f, 0.35f, 0.95f, 0.45f);
        world.entity("OverridePanel").set(flecs::Parent{overrideBadge})
            .set<Transform2D>({.position = {0.f, 0.f}, .positionZ = 1u})
            .add<Transform2DGpu>()
            .set(UIPanel{
                .size = {260.f, 48.f},
                .useThemeSurface = false,
                .surface = overrideSurf,
                .blockPointer = false,
                .title = "Clip2DMode::Override",
                .titleSize = 13.f
            });

        // ---- Section 5 (Bottom-Right): Shaders 3 & 4 Preview (mesh2d_ui_progress & mesh2d_ui_edge) ----
        world.entity("Section5Panel")
            .set<Transform2D>({.position = {644.f, 442.f}, .positionZ = Layer::HUD})
            .add<Transform2DGpu>()
            .set(UIPanel{
                .size = {612.f, 256.f},
                .useThemeSurface = true,
                .title = "5. SDF Progress (Bars / Liquid Orb) & Spline Edge Shaders",
                .titleSize = 15.f
            });

        // Linear segmented shimmer bar
        auto barT = world.entity("ProgressBarPreview")
            .set<Transform2D>({.position = {668.f, 496.f}, .positionZ = Layer::HUD + 20, .scale = {340.f, 28.f}})
            .add<Transform2DGpu>();
        auto barMesh = world.entity().set(flecs::Parent{barT})
            .set(Mesh2D{
                .mesh = quadMesh,
                .pipeline = progressPipe,
                .color = srgb(0.16f, 0.64f, 0.94f, 1.f),
                .uvRect = srgb(0.42f, 0.92f, 0.98f, 1.f),
                .params = {0.72f, 0.f, 8.f, 10.f}, // progress, LinearBar, radius, 10 segments
                .extra = {0.55f, 0.85f, 0.f, 0.f}  // shimmerSpeed, leadingSpark
            });

        // Liquid Orb (Path of Exile style)
        auto orbT = world.entity("LiquidOrbPreview")
            .set<Transform2D>({.position = {1046.f, 488.f}, .positionZ = Layer::HUD + 20, .scale = {170.f, 170.f}})
            .add<Transform2DGpu>();
        auto orbMesh = world.entity().set(flecs::Parent{orbT})
            .set(Mesh2D{
                .mesh = quadMesh,
                .pipeline = progressPipe,
                .color = srgb(0.76f, 0.12f, 0.18f, 1.f),
                .uvRect = srgb(0.98f, 0.42f, 0.36f, 1.f),
                .params = {0.68f, 2.f, 0.045f, 2.4f}, // progress, LiquidOrb, waveAmp, waveSpeed
                .extra = {0.55f, 0.f, 0.f, 0.f}
            });

        // Animated Quadratic Bezier SDF Spline (mesh2d_ui_edge.frag)
        auto bezierT = world.entity("BezierEdgePreview")
            .set<Transform2D>({.position = {668.f, 544.f}, .positionZ = Layer::HUD + 20, .scale = {340.f, 64.f}})
            .add<Transform2DGpu>();
        world.entity().set(flecs::Parent{bezierT})
            .set(Mesh2D{
                .mesh = quadMesh,
                .pipeline = edgePipe,
                .color = srgb(0.96f, 0.78f, 0.28f, 1.f),
                .uvRect = {0.06f, 0.80f, 0.94f, 0.25f},  // from -> to in 0..1 quad space
                .params = {4.f, 1.f, 0.65f, 6.f},        // thickness, QuadraticBezier, pulseSpeed, arrowHead|outerGlow
                .extra = {0.48f, 0.05f, 12.f, 0.55f}     // ctrl point, glowWidth, glowAlpha
            });

        // Orthogonal Stepped Tech-Tree SDF Spline (mesh2d_ui_edge.frag)
        auto orthoT = world.entity("OrthoEdgePreview")
            .set<Transform2D>({.position = {668.f, 616.f}, .positionZ = Layer::HUD + 20, .scale = {340.f, 58.f}})
            .add<Transform2DGpu>();
        world.entity().set(flecs::Parent{orthoT})
            .set(Mesh2D{
                .mesh = quadMesh,
                .pipeline = edgePipe,
                .color = srgb(0.24f, 0.86f, 0.78f, 1.f),
                .uvRect = {0.06f, 0.25f, 0.94f, 0.78f},
                .params = {3.5f, 2.f, 0.50f, 6.f},       // thickness, OrthogonalH, pulseSpeed, arrowHead|outerGlow
                .extra = {0.5f, 0.5f, 10.f, 0.45f}
            });

        // ---- Live Runtime System: Hotkeys 1..4 theme switch + zero-rebuild counter & progress animation ----
        struct DemoClock { float elapsed{0.f}; int activeTheme{1}; };
        world.component<DemoClock>().add(flecs::Singleton);
        world.set<DemoClock>({});

        world.system<const InputState, DemoClock>("Phase1ShowcaseUpdate")
            .each([themeStatus, liveCounter, rectReadout, barMesh, orbMesh](
                      flecs::iter& it, size_t, const InputState& input, DemoClock& clock) {
                flecs::world w = it.world();
                clock.elapsed += it.delta_time();

                auto switchTheme = [&](int id, const char* name, UITheme theme) {
                    if (clock.activeTheme == id) return;
                    clock.activeTheme = id;
                    Lu::UI::setTheme(w, theme);
                    if (auto* lbl = themeStatus.try_get_mut<UILabel>()) {
                        lbl->text = std::string("Theme: ") + name +
                            "   |   Press [1] ArcaneObsidian  [2] ImperialGold  [3] GrimIron  [4] TacticalSlate";
                    }
                };

                if (input.isKeyDown(static_cast<Lu::KeyCode>(GLFW_KEY_1))) switchTheme(1, "ArcaneObsidian", Themes::ArcaneObsidian());
                if (input.isKeyDown(static_cast<Lu::KeyCode>(GLFW_KEY_2))) switchTheme(2, "ImperialGold",   Themes::ImperialGold());
                if (input.isKeyDown(static_cast<Lu::KeyCode>(GLFW_KEY_3))) switchTheme(3, "GrimIron",       Themes::GrimIron());
                if (input.isKeyDown(static_cast<Lu::KeyCode>(GLFW_KEY_4))) switchTheme(4, "TacticalSlate",  Themes::TacticalSlate());

                // Zero-rebuild UILabel live counter update
                if (auto* lbl = liveCounter.try_get_mut<UILabel>()) {
                    std::ostringstream ss;
                    ss << "Live zero-rebuild counter: " << std::fixed << std::setprecision(1) << clock.elapsed << "s";
                    lbl->text = ss.str();
                }
                if (const auto* rect = liveCounter.try_get<UIRect>()) {
                    if (auto* rl = rectReadout.try_get_mut<UILabel>()) {
                        std::ostringstream ss;
                        ss << "Measured UIRect: " << static_cast<int>(rect->size.x) << " x " << static_cast<int>(rect->size.y) << " px";
                        rl->text = ss.str();
                    }
                }

                // Smoothly animate progress bar & liquid orb
                const float wave = 0.55f + 0.35f * std::sin(clock.elapsed * 0.9f);
                if (auto* m = barMesh.try_get_mut<Mesh2D>()) {
                    m->params.x = wave;
                    barMesh.add<Mesh2DGpuDirty>();
                }
                if (auto* m = orbMesh.try_get_mut<Mesh2D>()) {
                    m->params.x = 0.50f + 0.30f * std::cos(clock.elapsed * 0.6f);
                    orbMesh.add<Mesh2DGpuDirty>();
                }
            });
    }
};

} // namespace Demo22

int main() {
    Lu::App("LuEngine UI Phase 1 Showcase", false, 1280, 720)
        .useDefaultUI(Demo22::findFont(), Lu::UI::Themes::ArcaneObsidian())
        .registerTexture(Demo22::makeRuneTexture("Texture::Phase1Rune"))
        .importModule<Demo22::Phase1Showcase>()
        .run();
    return 0;
}
