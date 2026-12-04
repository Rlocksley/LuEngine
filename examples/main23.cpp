#include "App.hpp"
#include "UITheme.hpp"
#include "UIAnchor.hpp"
#include "UIFocus.hpp"
#include "UITween.hpp"
#include "UIPanel.hpp"
#include "UILabel.hpp"
#include "UIButton.hpp"
#include "ClickBox2D.hpp"
#include "component/Transform2D.hpp"
#include "component/Transform2DGpu.hpp"
#include <filesystem>
#include <memory>
#include <sstream>
#include <string>

namespace Demo23 {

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

static std::string formatMods(const Lu::Component::UIMouseModifiers m) {
    std::string s;
    if (m.ctrl)  s += "Ctrl+";
    if (m.shift) s += "Shift+";
    if (m.alt)   s += "Alt+";
    return s;
}

struct Phase2Showcase {
    explicit Phase2Showcase(flecs::world& world) {
        using namespace Lu::Component;
        using namespace Lu::UI;

        auto lastEvent = std::make_shared<std::string>("Click, Right-Click, Double-Click, hold Shift/Ctrl/Alt, or press Tab / Enter / Escape!");
        auto themeIdx = std::make_shared<int>(0);

        // ---- 1. Responsive Anchored Top Bar (StretchTop) ----
        world.entity("TopBar")
            .set<Transform2D>({.positionZ = Layer::HUD})
            .add<Transform2DGpu>()
            .set(UIAnchor{.preset = UIAnchorPreset::StretchTop, .offset = {20.f, 14.f}, .size = {0.f, 56.f}, .matchParent = false})
            .set(UIPanel{
                .size = {1240.f, 56.f},
                .useThemeSurface = true,
                .title = "LUENGINE UI PHASE 2  -  CLICKBOX2D, ANCHOR, FOCUS, TWEEN & REFINED UIBUTTON",
                .titleSize = 18.f,
                .titlePadding = {18.f, 16.f}
            });

        // Anchored TopRight Theme Cycle Button
        world.entity("ThemeCycleBtn")
            .set<Transform2D>({.positionZ = Layer::HUD + 20})
            .add<Transform2DGpu>()
            .set(UIAnchor{.preset = UIAnchorPreset::TopRight, .offset = {-32.f, 22.f}, .size = {180.f, 40.f}, .matchParent = false})
            .set(UIFocusable{.tabOrder = 1})
            .set(UIButton{
                .text = "Cycle Theme",
                .variant = UIButtonVariant::Secondary,
                .iconKind = IconKind::Gear,
                .hotkeyText = "T",
                .size = {180.f, 40.f},
                .onClicked = [themeIdx, lastEvent](flecs::entity e) {
                    *themeIdx = (*themeIdx + 1) % 4;
                    const char* names[] = {"ArcaneObsidian", "ImperialGold", "GrimIron", "TacticalSlate"};
                    UITheme themes[] = {Themes::ArcaneObsidian(), Themes::ImperialGold(), Themes::GrimIron(), Themes::TacticalSlate()};
                    Lu::UI::setTheme(e.world(), themes[*themeIdx]);
                    *lastEvent = std::string("Switched theme to ") + names[*themeIdx];
                }
            });

        // ---- 2. Left Panel: UIButton Modes, Variants & Modifiers ----
        world.entity("ModesPanel")
            .set<Transform2D>({.position = {20.f, 90.f}, .positionZ = Layer::HUD})
            .add<Transform2DGpu>()
            .set(UIPanel{
                .size = {400.f, 360.f},
                .useThemeSurface = true,
                .title = "1. UIButton Modes, Variants & Modifiers",
                .titleSize = 15.f
            });

        // Momentary Primary
        world.entity("BtnPrimary")
            .set<Transform2D>({.position = {40.f, 138.f}, .positionZ = Layer::HUD + 20})
            .add<Transform2DGpu>()
            .set(UIFocusable{.tabOrder = 10})
            .set(UIButton{
                .text = "Primary (L/R/2x)",
                .variant = UIButtonVariant::Primary,
                .iconKind = IconKind::Star,
                .size = {175.f, 44.f},
                .onClickedWithModifiers = [lastEvent](flecs::entity, UIMouseModifiers m) {
                    *lastEvent = formatMods(m) + "Left-Clicked Primary Button";
                },
                .onRightClicked = [lastEvent](flecs::entity, UIMouseModifiers m) {
                    *lastEvent = formatMods(m) + "Right-Clicked Primary Button";
                },
                .onDoubleClicked = [lastEvent](flecs::entity) {
                    *lastEvent = "Double-Clicked Primary Button!";
                }
            });

        // Momentary Danger
        world.entity("BtnDanger")
            .set<Transform2D>({.position = {228.f, 138.f}, .positionZ = Layer::HUD + 20})
            .add<Transform2DGpu>()
            .set(UIFocusable{.tabOrder = 11})
            .set(UIButton{
                .text = "Danger",
                .variant = UIButtonVariant::Danger,
                .iconKind = IconKind::Cross,
                .size = {172.f, 44.f},
                .onClicked = [lastEvent](flecs::entity) { *lastEvent = "Clicked Danger Button"; }
            });

        // Toggle & Hold
        world.entity("BtnToggle")
            .set<Transform2D>({.position = {40.f, 198.f}, .positionZ = Layer::HUD + 20})
            .add<Transform2DGpu>()
            .set(UIFocusable{.tabOrder = 12})
            .set(UIButton{
                .text = "Toggle Mode",
                .variant = UIButtonVariant::Secondary,
                .iconKind = IconKind::Check,
                .mode = UIButtonMode::Toggle,
                .size = {175.f, 44.f},
                .onClicked = [lastEvent](flecs::entity e) {
                    const bool sel = e.try_get<UIButton>() && e.try_get<UIButton>()->selected;
                    *lastEvent = std::string("Toggle Button -> ") + (sel ? "ON" : "OFF");
                }
            });

        world.entity("BtnHold")
            .set<Transform2D>({.position = {228.f, 198.f}, .positionZ = Layer::HUD + 20})
            .add<Transform2DGpu>()
            .set(UIFocusable{.tabOrder = 13})
            .set(UIButton{
                .text = "Hold Mode",
                .variant = UIButtonVariant::Secondary,
                .mode = UIButtonMode::Hold,
                .size = {172.f, 44.f},
                .onClicked = [lastEvent](flecs::entity) { *lastEvent = "Holding Button..."; },
                .onRelease = [lastEvent](flecs::entity) { *lastEvent = "Released Hold Button"; }
            });

        // Radio Group (3 buttons)
        const char* radioLabels[] = {"Radio A", "Radio B", "Radio C"};
        for (int i = 0; i < 3; ++i) {
            world.entity()
                .set<Transform2D>({.position = {40.f + i * 122.f, 258.f}, .positionZ = Layer::HUD + 20})
                .add<Transform2DGpu>()
                .set(UIFocusable{.tabOrder = 14 + i})
                .set(UIButton{
                    .text = radioLabels[i],
                    .variant = UIButtonVariant::Secondary,
                    .selected = (i == 0),
                    .mode = UIButtonMode::Radio,
                    .radioGroup = 1u,
                    .size = {114.f, 40.f},
                    .onClicked = [lastEvent, name = std::string(radioLabels[i])](flecs::entity) {
                        *lastEvent = "Selected " + name;
                    }
                });
        }

        // Action Bar Slots with Icon + Hotkey + Stack Badge
        const uint8_t spellIcons[] = {IconKind::Star, IconKind::Plus, IconKind::Lock, IconKind::Search, IconKind::Gear};
        const char* spellKeys[]    = {"Q", "W", "E", "R", "S+1"};
        const char* spellBadges[]  = {"12", "3", "", "99", "1"};
        for (int i = 0; i < 5; ++i) {
            world.entity()
                .set<Transform2D>({.position = {40.f + i * 74.f, 318.f}, .positionZ = Layer::HUD + 20})
                .add<Transform2DGpu>()
                .set(UIFocusable{.tabOrder = 20 + i})
                .set(UIButton{
                    .variant = UIButtonVariant::Primary,
                    .iconKind = spellIcons[i],
                    .iconSize = {26.f, 26.f},
                    .hotkeyText = spellKeys[i],
                    .badgeText = spellBadges[i],
                    .size = {64.f, 64.f},
                    .onClickedWithModifiers = [lastEvent, k = std::string(spellKeys[i])](flecs::entity, UIMouseModifiers m) {
                        *lastEvent = formatMods(m) + "Activated Action Slot [" + k + "]";
                    },
                    .onRightClicked = [lastEvent, k = std::string(spellKeys[i])](flecs::entity, UIMouseModifiers m) {
                        *lastEvent = formatMods(m) + "Right-Clicked Action Slot [" + k + "]";
                    }
                });
        }

        // ---- 3. Center Panel: Shape-Aware Hit-Testing (Circle & Hexagon) + Occlusion Test ----
        world.entity("ShapesPanel")
            .set<Transform2D>({.position = {440.f, 90.f}, .positionZ = Layer::HUD})
            .add<Transform2DGpu>()
            .set(UIPanel{
                .size = {400.f, 360.f},
                .useThemeSurface = true,
                .title = "2. ClickShape (Circle/Hex) & Z-Occlusion",
                .titleSize = 15.f
            });

        // Circle Hit Button
        world.entity("BtnCircle")
            .set<Transform2D>({.position = {474.f, 140.f}, .positionZ = Layer::HUD + 20})
            .add<Transform2DGpu>()
            .set(UIFocusable{.tabOrder = 30})
            .set(UIButton{
                .text = "CIRCLE",
                .variant = UIButtonVariant::Primary,
                .clickShape = ClickShape::Circle,
                .size = {112.f, 112.f},
                .onClicked = [lastEvent](flecs::entity) { *lastEvent = "Clicked Circular HitShape Button!"; }
            });

        // Hexagon Hit Button
        world.entity("BtnHex")
            .set<Transform2D>({.position = {650.f, 140.f}, .positionZ = Layer::HUD + 20})
            .add<Transform2DGpu>()
            .set(UIFocusable{.tabOrder = 31})
            .set(UIButton{
                .text = "HEX",
                .variant = UIButtonVariant::Primary,
                .clickShape = ClickShape::Hexagon,
                .size = {112.f, 112.f},
                .onClicked = [lastEvent](flecs::entity) { *lastEvent = "Clicked Hexagonal HitShape Button!"; }
            });

        // Occlusion Test: Underlying Button overlapped by a higher-Z blocking glass panel
        world.entity("UnderButton")
            .set<Transform2D>({.position = {464.f, 286.f}, .positionZ = Layer::HUD + 20})
            .add<Transform2DGpu>()
            .set(UIButton{
                .text = "Lower-Z Button (Partially Covered)",
                .variant = UIButtonVariant::Secondary,
                .size = {260.f, 54.f},
                .onClicked = [lastEvent](flecs::entity) { *lastEvent = "Clicked EXPOSED part of Lower-Z Button"; }
            });

        world.entity("BlockingShield")
            .set<Transform2D>({.position = {620.f, 272.f}, .positionZ = Layer::HUD + 50})
            .add<Transform2DGpu>()
            .set(UIPanel{
                .size = {196.f, 82.f},
                .useThemeSurface = true,
                .glass = true,
                .blockPointer = true,
                .title = "Higher-Z Blocker",
                .titleSize = 13.f
            });

        // ---- 4. Right Panel: UITween Micro-Interactions ----
        world.entity("TweenPanel")
            .set<Transform2D>({.position = {860.f, 90.f}, .positionZ = Layer::HUD})
            .add<Transform2DGpu>()
            .set(UIPanel{
                .size = {400.f, 360.f},
                .useThemeSurface = true,
                .title = "3. UITween Eased Animations",
                .titleSize = 15.f
            });

        auto tweenCard = world.entity("TweenDemoCard")
            .set<Transform2D>({.position = {950.f, 230.f}, .positionZ = Layer::HUD + 30})
            .add<Transform2DGpu>()
            .set(UIPanel{
                .size = {220.f, 110.f},
                .useThemeSurface = true,
                .glass = true,
                .title = "Animated Card",
                .titleSize = 16.f,
                .titleAlign = Lu::TextAlign::Center
            });

        world.entity("BtnPopTween")
            .set<Transform2D>({.position = {880.f, 140.f}, .positionZ = Layer::HUD + 20})
            .add<Transform2DGpu>()
            .set(UIFocusable{.tabOrder = 40})
            .set(UIButton{
                .text = "Scale Pop",
                .variant = UIButtonVariant::Primary,
                .size = {112.f, 40.f},
                .onClicked = [tweenCard, lastEvent](flecs::entity) {
                    tweenCard.set(UITween{
                        .property = UITweenProperty::Scale,
                        .ease = UIEase::EaseOutBack,
                        .from = {0.72f, 0.72f, 0.f, 0.f},
                        .to   = {1.0f, 1.0f, 0.f, 0.f},
                        .duration = 0.35f
                    });
                    *lastEvent = "Triggered EaseOutBack Scale Pop UITween";
                }
            });

        world.entity("BtnSlideTween")
            .set<Transform2D>({.position = {1004.f, 140.f}, .positionZ = Layer::HUD + 20})
            .add<Transform2DGpu>()
            .set(UIFocusable{.tabOrder = 41})
            .set(UIButton{
                .text = "Slide In",
                .variant = UIButtonVariant::Primary,
                .size = {112.f, 40.f},
                .onClicked = [tweenCard, lastEvent](flecs::entity) {
                    tweenCard.set(UITween{
                        .property = UITweenProperty::Position,
                        .ease = UIEase::EaseOutCubic,
                        .from = {880.f, 330.f, 0.f, 0.f},
                        .to   = {950.f, 230.f, 0.f, 0.f},
                        .duration = 0.40f
                    });
                    *lastEvent = "Triggered EaseOutCubic Slide UITween";
                }
            });

        world.entity("BtnFadeTween")
            .set<Transform2D>({.position = {1128.f, 140.f}, .positionZ = Layer::HUD + 20})
            .add<Transform2DGpu>()
            .set(UIFocusable{.tabOrder = 42})
            .set(UIButton{
                .text = "Alpha Pulse",
                .variant = UIButtonVariant::Secondary,
                .size = {112.f, 40.f},
                .onClicked = [tweenCard, lastEvent](flecs::entity) {
                    tweenCard.set(UITween{
                        .property = UITweenProperty::Alpha,
                        .ease = UIEase::EaseInOutQuad,
                        .from = {0.15f, 0.f, 0.f, 0.f},
                        .to   = {0.82f, 0.f, 0.f, 0.f},
                        .duration = 0.45f
                    });
                    *lastEvent = "Triggered EaseInOutQuad Alpha UITween";
                }
            });

        // ---- 5. Responsive Anchored BottomRight Circular "NEXT TURN" Button ----
        world.entity("NextTurnBtn")
            .set<Transform2D>({.positionZ = Layer::HUD + 30})
            .add<Transform2DGpu>()
            .set(UIAnchor{.preset = UIAnchorPreset::BottomRight, .offset = {-28.f, -74.f}, .size = {96.f, 96.f}, .matchParent = false})
            .set(UIFocusable{.tabOrder = 50})
            .set(UIButton{
                .text = "NEXT\nTURN",
                .variant = UIButtonVariant::Primary,
                .clickShape = ClickShape::Circle,
                .size = {96.f, 96.f},
                .onClicked = [lastEvent](flecs::entity) { *lastEvent = "NEXT TURN pressed (BottomRight UIAnchor)!"; }
            });

        // ---- 6. Responsive Anchored Bottom Status Bar (StretchBottom) ----
        auto bottomBar = world.entity("BottomStatusBar")
            .set<Transform2D>({.positionZ = Layer::HUD})
            .add<Transform2DGpu>()
            .set(UIAnchor{.preset = UIAnchorPreset::StretchBottom, .offset = {20.f, 14.f}, .size = {0.f, 44.f}, .matchParent = false})
            .set(UIPanel{.size = {1240.f, 44.f}, .useThemeSurface = true, .glass = true});

        auto statusLabel = world.entity("StatusLabel").set(flecs::Parent{bottomBar})
            .set<Transform2D>({.position = {16.f, 13.f}, .positionZ = 10u})
            .add<Transform2DGpu>()
            .set(UILabel{.text = *lastEvent, .fontSize = 14.f});

        // ---- Live Telemetry Update System ----
        world.system<const UIInputContext>("Phase2Telemetry")
            .each([statusLabel, lastEvent](const UIInputContext& ctx) {
                if (auto* lbl = statusLabel.try_get_mut<UILabel>()) {
                    std::ostringstream ss;
                    ss << *lastEvent
                       << "   |   pointerOverUI=" << (ctx.pointerOverUI ? "true" : "false")
                       << "   |   focused=" << (ctx.focusedEntity.id() != 0 ? ctx.focusedEntity.name().c_str() : "none");
                    if (ctx.modifiers.ctrl || ctx.modifiers.shift || ctx.modifiers.alt) {
                        ss << "   |   mods=" << formatMods(ctx.modifiers);
                    }
                    lbl->text = ss.str();
                }
            });
    }
};

} // namespace Demo23

int main() {
    Lu::App("LuEngine UI Phase 2 Showcase", false, 1280, 720)
        .useDefaultUI(Demo23::findFont(), Lu::UI::Themes::ArcaneObsidian())
        .importModule<Demo23::Phase2Showcase>()
        .run();
    return 0;
}
