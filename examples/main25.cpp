#include "App.hpp"
#include "UITheme.hpp"
#include "UIAnchor.hpp"
#include "UIFocus.hpp"
#include "UIPopup.hpp"
#include "UITooltip.hpp"
#include "UIDropdown.hpp"
#include "UITabContainer.hpp"
#include "UICollapsible.hpp"
#include "UIStack.hpp"
#include "UIPanel.hpp"
#include "UILabel.hpp"
#include "UIButton.hpp"
#include "UIToggle.hpp"
#include "UISlider.hpp"
#include "UITextInput.hpp"
#include "UIKeybindCapture.hpp"
#include "component/Transform2D.hpp"
#include "component/Transform2DGpu.hpp"
#include "component/InputState.hpp"
#include <cmath>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace Demo25 {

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

struct SettingsSnapshot {
    // Graphics
    uint32_t windowMode{1u};       // Borderless
    uint32_t resolution{2u};       // 1920 x 1080 (FHD)
    bool vsync{true};
    uint32_t preset{3u};           // Ultra
    float fov{90.f};
    bool bloom{true};
    // Audio
    uint32_t audioDevice{0u};      // System Default
    float masterVol{80.f};
    float musicVol{60.f};
    bool spatialAudio{true};
    // Controls
    Lu::Component::UIKeyBinding moveForward{.key = GLFW_KEY_W};
    Lu::Component::UIKeyBinding interact{.key = GLFW_KEY_E};
    std::string sensitivity{"1.25"};
    bool invertY{false};
    // Gameplay
    uint32_t difficulty{2u};       // Tactician
    std::string commanderName{"Commander"};
    // Interface
    float hudScale{100.f};
    bool combatText{true};
};

struct SettingsModel {
    SettingsSnapshot defaults{};
    SettingsSnapshot committed{};
    SettingsSnapshot current{};
    uint32_t activeTab{0u};

    // Live widget entity handles across all 5 tabs
    flecs::entity windowModeSeg{};
    flecs::entity resolutionDd{};
    flecs::entity vsyncToggle{};
    flecs::entity presetStepper{};
    flecs::entity fovSlider{};
    flecs::entity bloomToggle{};

    flecs::entity audioDeviceDd{};
    flecs::entity masterVolSlider{};
    flecs::entity musicVolSlider{};
    flecs::entity spatialToggle{};

    flecs::entity moveForwardKb{};
    flecs::entity interactKb{};
    flecs::entity sensInput{};
    flecs::entity invertYToggle{};

    flecs::entity difficultyStepper{};
    flecs::entity profileInput{};

    flecs::entity hudScaleSlider{};
    flecs::entity combatTextToggle{};

    void applyToUI(const SettingsSnapshot& s) const {
        using namespace Lu::Component;
        if (windowModeSeg.is_alive())     { if (auto* c = windowModeSeg.try_get_mut<UISegmentedControl>()) c->selectedIndex = s.windowMode; }
        if (resolutionDd.is_alive())      { if (auto* c = resolutionDd.try_get_mut<UIDropdown>())          c->selectedIndex = s.resolution; }
        if (vsyncToggle.is_alive())       { if (auto* c = vsyncToggle.try_get_mut<UIToggle>())             c->checked = s.vsync; }
        if (presetStepper.is_alive())     { if (auto* c = presetStepper.try_get_mut<UIStepper>())          c->selectedIndex = s.preset; }
        if (fovSlider.is_alive())         { if (auto* c = fovSlider.try_get_mut<UISlider>())               c->value = s.fov; }
        if (bloomToggle.is_alive())       { if (auto* c = bloomToggle.try_get_mut<UIToggle>())             c->checked = s.bloom; }

        if (audioDeviceDd.is_alive())     { if (auto* c = audioDeviceDd.try_get_mut<UIDropdown>())         c->selectedIndex = s.audioDevice; }
        if (masterVolSlider.is_alive())   { if (auto* c = masterVolSlider.try_get_mut<UISlider>())         c->value = s.masterVol; }
        if (musicVolSlider.is_alive())    { if (auto* c = musicVolSlider.try_get_mut<UISlider>())          c->value = s.musicVol; }
        if (spatialToggle.is_alive())     { if (auto* c = spatialToggle.try_get_mut<UIToggle>())           c->checked = s.spatialAudio; }

        if (moveForwardKb.is_alive())     { if (auto* c = moveForwardKb.try_get_mut<UIKeybindCapture>())   { c->binding = s.moveForward; c->listening = false; } }
        if (interactKb.is_alive())        { if (auto* c = interactKb.try_get_mut<UIKeybindCapture>())      { c->binding = s.interact; c->listening = false; } }
        if (sensInput.is_alive())         { if (auto* c = sensInput.try_get_mut<UITextInput>())            { c->text = s.sensitivity; c->cursor = c->text.size(); c->selectAllActive = false; } }
        if (invertYToggle.is_alive())     { if (auto* c = invertYToggle.try_get_mut<UIToggle>())           c->checked = s.invertY; }

        if (difficultyStepper.is_alive()) { if (auto* c = difficultyStepper.try_get_mut<UIStepper>())      c->selectedIndex = s.difficulty; }
        if (profileInput.is_alive())      { if (auto* c = profileInput.try_get_mut<UITextInput>())         { c->text = s.commanderName; c->cursor = c->text.size(); c->selectAllActive = false; } }

        if (hudScaleSlider.is_alive())    { if (auto* c = hudScaleSlider.try_get_mut<UISlider>())          c->value = s.hudScale; }
        if (combatTextToggle.is_alive())  { if (auto* c = combatTextToggle.try_get_mut<UIToggle>())        c->checked = s.combatText; }
    }

    void revertToCommitted() {
        current = committed;
        applyToUI(committed);
    }

    void commitCurrent() {
        committed = current;
    }

    void resetActiveTabToDefaults() {
        switch (activeTab) {
            case 0u:
                current.windowMode = defaults.windowMode;
                current.resolution = defaults.resolution;
                current.vsync = defaults.vsync;
                current.preset = defaults.preset;
                current.fov = defaults.fov;
                current.bloom = defaults.bloom;
                break;
            case 1u:
                current.audioDevice = defaults.audioDevice;
                current.masterVol = defaults.masterVol;
                current.musicVol = defaults.musicVol;
                current.spatialAudio = defaults.spatialAudio;
                break;
            case 2u:
                current.moveForward = defaults.moveForward;
                current.interact = defaults.interact;
                current.sensitivity = defaults.sensitivity;
                current.invertY = defaults.invertY;
                break;
            case 3u:
                current.difficulty = defaults.difficulty;
                current.commanderName = defaults.commanderName;
                break;
            case 4u:
                current.hudScale = defaults.hudScale;
                current.combatText = defaults.combatText;
                break;
            default:
                break;
        }
        applyToUI(current);
    }
};

struct SettingsMenuShowcase {
    explicit SettingsMenuShowcase(flecs::world& world) {
        using namespace Lu::Component;
        using namespace Lu::UI;

        auto statusMsg = std::make_shared<std::string>("Hover settings for UITooltip, collapse sections, test searchable UIDropdown, or click Apply for UIModal countdown!");
        auto model = std::make_shared<SettingsModel>();

        // Helper: builds a clean horizontal setting row [Label + Tooltip] [Control]
        auto makeRow = [](const std::string& label, const std::string& tipTitle, const std::string& tipBody,
                          std::function<void(flecs::entity)> buildControl) {
            return [label, tipTitle, tipBody, buildControl = std::move(buildControl)](flecs::entity rowSlot, uint32_t) {
                UIStack row{};
                row.direction = UIStackDirection::Horizontal;
                row.size = {860.f, 38.f};
                row.spacing = {16.f, 0.f};
                row.alignItems = UIAlign::Center;
                row.justifyContent = UIJustify::SpaceBetween;
                row.addItem([label, tipTitle, tipBody](flecs::entity lslot, uint32_t) {
                    lslot.set(UILayoutItem{.size = {260.f, 22.f}})
                         .set(UILabel{.text = label, .fontSize = 14.f});
                    if (!tipTitle.empty()) {
                        lslot.set(UITooltip{.title = tipTitle, .body = tipBody});
                    }
                });
                row.addItem([buildControl, tipTitle, tipBody](flecs::entity cslot, uint32_t) {
                    buildControl(cslot);
                    if (!tipTitle.empty() && !cslot.has<UITooltip>()) {
                        cslot.set(UITooltip{.title = tipTitle, .body = tipBody});
                    }
                });
                rowSlot.set(row);
            };
        };

        // ---- 1. Top Anchored Header + Live 4-Theme Switcher ----
        world.entity("SettingsHeader")
            .set<Transform2D>({.positionZ = Layer::HUD})
            .add<Transform2DGpu>()
            .set(UIAnchor{.preset = UIAnchorPreset::StretchTop, .offset = {20.f, 14.f}, .size = {0.f, 56.f}, .matchParent = false})
            .set(UIPanel{
                .size = {1240.f, 56.f},
                .useThemeSurface = true,
                .title = "LUENGINE AAA SETTINGS MENU  (PHASE 4 SHOWCASE)",
                .titleSize = 18.f,
                .titlePadding = {18.f, 16.f}
            });

        world.entity("ThemeSwitcher")
            .set<Transform2D>({.positionZ = Layer::HUD + 20})
            .add<Transform2DGpu>()
            .set(UIAnchor{.preset = UIAnchorPreset::TopRight, .offset = {-32.f, 25.f}, .size = {340.f, 34.f}, .matchParent = false})
            .set(UITooltip{
                .title = "Live Theme Switcher",
                .subtitle = "Zero-rebuild UITheme propagation",
                .body = "Switches between all 4 built-in AAA art directions at runtime."
            })
            .set(UISegmentedControl{
                .options = {"Arcane", "Imperial", "Grim", "Tactical"},
                .selectedIndex = 0u,
                .size = {340.f, 34.f},
                .onChanged = [statusMsg](flecs::entity e, uint32_t idx) {
                    const char* names[] = {"ArcaneObsidian", "ImperialGold", "GrimIron", "TacticalSlate"};
                    UITheme themes[] = {Themes::ArcaneObsidian(), Themes::ImperialGold(), Themes::GrimIron(), Themes::TacticalSlate()};
                    Lu::UI::setTheme(e.world(), themes[idx % 4]);
                    *statusMsg = std::string("Switched theme to ") + names[idx % 4];
                }
            });

        // ---- 2. Main UITabContainer (Left Tabs: Graphics, Audio, Controls, Gameplay, Interface) ----
        UITabContainer tabs{};
        tabs.size = {1240.f, 560.f};
        tabs.tabPlacement = UITabPlacement::Left;
        tabs.tabSize = {184.f, 46.f};
        tabs.tabSpacing = 6.f;
        tabs.keepPagesAlive = true;
        tabs.onTabChanged = [statusMsg, model](flecs::entity, uint32_t idx) {
            const char* names[] = {"Graphics", "Audio", "Controls", "Gameplay", "Interface"};
            model->activeTab = idx % 5;
            *statusMsg = std::string("Opened tab: ") + names[model->activeTab];
        };

        // TAB 0: Graphics
        tabs.tabs.push_back(UITabDef{
            .title = "Graphics",
            .iconKind = IconKind::Gear,
            .colorAccent = srgb(0.24f, 0.76f, 0.98f, 1.f),
            .createContent = [makeRow, statusMsg, model](flecs::entity page, glm::vec2 contentSize) {
                UIStack pageStack{};
                pageStack.direction = UIStackDirection::Vertical;
                pageStack.size = {contentSize.x, 0.f};
                pageStack.padding = {16.f, 18.f, 16.f, 18.f};
                pageStack.spacing = {0.f, 14.f};

                // Collapsible 1: Display
                pageStack.addItem([makeRow, statusMsg, model](flecs::entity s, uint32_t) {
                    s.set(UILayoutItem{.size = {960.f, 180.f}})
                     .set(UICollapsible{
                        .title = "Display & Resolution",
                        .badgeText = "3",
                        .width = 960.f,
                        .expanded = true,
                        .createContent = [makeRow, statusMsg, model](flecs::entity body, float) {
                            UIStack rows{};
                            rows.direction = UIStackDirection::Vertical;
                            rows.size = {920.f, 0.f};
                            rows.spacing = {0.f, 10.f};

                            rows.addItem(makeRow("Window Mode", "Window Mode",
                                "Borderless Fullscreen enables instant Alt-Tab with zero mode switch delay.",
                                [statusMsg, model](flecs::entity c) {
                                    model->windowModeSeg = c;
                                    c.set(UISegmentedControl{
                                        .options = {"Fullscreen", "Borderless", "Windowed"},
                                        .selectedIndex = model->current.windowMode,
                                        .size = {310.f, 34.f},
                                        .onChanged = [statusMsg, model](flecs::entity, uint32_t idx) {
                                            const char* m[] = {"Fullscreen", "Borderless", "Windowed"};
                                            model->current.windowMode = idx;
                                            *statusMsg = std::string("Window Mode -> ") + m[idx];
                                        }
                                    });
                                }));

                            rows.addItem(makeRow("Resolution (Searchable)", "", "",
                                [statusMsg, model](flecs::entity c) {
                                    model->resolutionDd = c;
                                    // Custom rich createContent tooltip!
                                    c.set(UITooltip{
                                        .customSize = {270.f, 78.f},
                                        .createContent = [](flecs::entity root) {
                                            UIStack ts{};
                                            ts.direction = UIStackDirection::Vertical;
                                            ts.spacing = {0.f, 4.f};
                                            ts.addItem([](flecs::entity r, uint32_t) {
                                                r.set(UILabel{.text = "Searchable UIDropdown", .fontSize = 14.f, .color = srgb(0.32f, 0.88f, 0.98f, 1.f), .iconKind = IconKind::Search});
                                            });
                                            ts.addItem([](flecs::entity r, uint32_t) {
                                                r.set(UILabel{.text = "Click to open an unclipped popup list and type to filter resolutions.", .fontSize = 12.f, .maxWidth = 240.f});
                                            });
                                            root.set(ts);
                                        }
                                    }).set(UIDropdown{
                                        .options = {"1280 x 720 (HD)", "1600 x 900", "1920 x 1080 (FHD)", "2560 x 1440 (QHD)", "3440 x 1440 (UW)", "3840 x 2160 (4K)"},
                                        .selectedIndex = model->current.resolution,
                                        .size = {260.f, 34.f},
                                        .searchable = true,
                                        .onSelected = [statusMsg, model](flecs::entity, uint32_t idx) {
                                            model->current.resolution = idx;
                                            *statusMsg = "Selected resolution option #" + std::to_string(idx + 1);
                                        }
                                    });
                                }));

                            rows.addItem(makeRow("Vertical Sync", "V-Sync",
                                "Synchronizes frame presentation with your monitor refresh rate to prevent tearing.",
                                [statusMsg, model](flecs::entity c) {
                                    model->vsyncToggle = c;
                                    c.set(UIToggle{
                                        .checked = model->current.vsync, .label = "Enabled", .style = UIToggleStyle::Switch,
                                        .onChanged = [statusMsg, model](flecs::entity, bool v) {
                                            model->current.vsync = v;
                                            *statusMsg = std::string("V-Sync -> ") + (v ? "ON" : "OFF");
                                        }
                                    });
                                }));

                            body.set(rows);
                        }
                    });
                });

                // Collapsible 2: Quality & Post-Processing
                pageStack.addItem([makeRow, statusMsg, model](flecs::entity s, uint32_t) {
                    s.set(UILayoutItem{.size = {960.f, 180.f}})
                     .set(UICollapsible{
                        .title = "Quality & Post-Processing",
                        .badgeText = "3",
                        .width = 960.f,
                        .expanded = true,
                        .createContent = [makeRow, statusMsg, model](flecs::entity body, float) {
                            UIStack rows{};
                            rows.direction = UIStackDirection::Vertical;
                            rows.size = {920.f, 0.f};
                            rows.spacing = {0.f, 10.f};

                            rows.addItem(makeRow("Overall Preset", "Quality Preset",
                                "Steps through predefined shader, shadow, and lighting budgets.",
                                [statusMsg, model](flecs::entity c) {
                                    model->presetStepper = c;
                                    c.set(UIStepper{
                                        .options = {"Low", "Medium", "High", "Ultra", "Nightmare"},
                                        .selectedIndex = model->current.preset,
                                        .size = {240.f, 34.f},
                                        .onChanged = [statusMsg, model](flecs::entity, uint32_t idx) {
                                            const char* p[] = {"Low", "Medium", "High", "Ultra", "Nightmare"};
                                            model->current.preset = idx;
                                            *statusMsg = std::string("Quality Preset -> ") + p[idx];
                                        }
                                    });
                                }));

                            rows.addItem(makeRow("Field of View", "Camera FOV",
                                "Horizontal camera field of view in degrees (60 - 120).",
                                [statusMsg, model](flecs::entity c) {
                                    model->fovSlider = c;
                                    c.set(UISlider{
                                        .min = 60.f, .max = 120.f, .value = model->current.fov, .step = 5.f,
                                        .size = {280.f, 30.f}, .showTicks = true,
                                        .formatValue = [](float v) { return std::to_string(static_cast<int>(std::round(v))) + " deg"; },
                                        .onChanged = [statusMsg, model](flecs::entity, float v) {
                                            model->current.fov = v;
                                            *statusMsg = "FOV -> " + std::to_string(static_cast<int>(std::round(v))) + " deg";
                                        }
                                    });
                                }));

                            rows.addItem(makeRow("HDR Bloom & MSAA", "Post-Processing",
                                "Enables physical bloom and 4x MSAA alpha-to-coverage SDF edges.",
                                [statusMsg, model](flecs::entity c) {
                                    model->bloomToggle = c;
                                    c.set(UIToggle{
                                        .checked = model->current.bloom, .label = "Active", .style = UIToggleStyle::Checkbox,
                                        .onChanged = [statusMsg, model](flecs::entity, bool v) {
                                            model->current.bloom = v;
                                            *statusMsg = std::string("HDR Bloom -> ") + (v ? "ON" : "OFF");
                                        }
                                    });
                                }));

                            body.set(rows);
                        }
                    });
                });

                page.set(pageStack);
            }
        });

        // TAB 1: Audio
        tabs.tabs.push_back(UITabDef{
            .title = "Audio",
            .iconKind = IconKind::Star,
            .colorAccent = srgb(0.24f, 0.86f, 0.56f, 1.f),
            .createContent = [makeRow, statusMsg, model](flecs::entity page, glm::vec2 contentSize) {
                UIStack pageStack{};
                pageStack.direction = UIStackDirection::Vertical;
                pageStack.size = {contentSize.x, 0.f};
                pageStack.padding = {16.f, 18.f, 16.f, 18.f};
                pageStack.spacing = {0.f, 14.f};

                pageStack.addItem([makeRow, statusMsg, model](flecs::entity s, uint32_t) {
                    s.set(UILayoutItem{.size = {960.f, 220.f}})
                     .set(UICollapsible{
                        .title = "Output Device & Mixer",
                        .badgeText = "4",
                        .width = 960.f,
                        .expanded = true,
                        .createContent = [makeRow, statusMsg, model](flecs::entity body, float) {
                            UIStack rows{};
                            rows.direction = UIStackDirection::Vertical;
                            rows.size = {920.f, 0.f};
                            rows.spacing = {0.f, 10.f};

                            rows.addItem(makeRow("Output Device", "Audio Output",
                                "Selects the primary playback hardware device.",
                                [statusMsg, model](flecs::entity c) {
                                    model->audioDeviceDd = c;
                                    c.set(UIDropdown{
                                        .options = {"System Default", "Studio Headphones (DAC)", "HDMI Monitor Speakers", "Virtual Surround 7.1"},
                                        .selectedIndex = model->current.audioDevice, .size = {260.f, 34.f}, .searchable = true,
                                        .onSelected = [statusMsg, model](flecs::entity, uint32_t idx) {
                                            model->current.audioDevice = idx;
                                            *statusMsg = "Audio device #" + std::to_string(idx + 1);
                                        }
                                    });
                                }));

                            rows.addItem(makeRow("Master Volume", "Master Volume", "Global gain across all audio buses.",
                                [statusMsg, model](flecs::entity c) {
                                    model->masterVolSlider = c;
                                    c.set(UISlider{
                                        .min = 0.f, .max = 100.f, .value = model->current.masterVol, .size = {280.f, 28.f},
                                        .formatValue = [](float v) { return std::to_string(static_cast<int>(std::round(v))) + "%"; },
                                        .onChanged = [statusMsg, model](flecs::entity, float v) {
                                            model->current.masterVol = v;
                                            *statusMsg = "Master Volume: " + std::to_string(static_cast<int>(std::round(v))) + "%";
                                        }
                                    });
                                }));

                            rows.addItem(makeRow("Music Volume", "Music Volume", "Controls soundtrack loudness.",
                                [statusMsg, model](flecs::entity c) {
                                    model->musicVolSlider = c;
                                    c.set(UISlider{
                                        .min = 0.f, .max = 100.f, .value = model->current.musicVol, .size = {280.f, 28.f},
                                        .formatValue = [](float v) { return std::to_string(static_cast<int>(std::round(v))) + "%"; },
                                        .onChanged = [statusMsg, model](flecs::entity, float v) {
                                            model->current.musicVol = v;
                                            *statusMsg = "Music Volume: " + std::to_string(static_cast<int>(std::round(v))) + "%";
                                        }
                                    });
                                }));

                            rows.addItem(makeRow("HRTF Spatial Audio", "Spatial Audio", "Binaural 3D sound positioning for headphones.",
                                [statusMsg, model](flecs::entity c) {
                                    model->spatialToggle = c;
                                    c.set(UIToggle{.checked = model->current.spatialAudio, .label = "Enabled", .style = UIToggleStyle::Switch,
                                        .onChanged = [statusMsg, model](flecs::entity, bool v) {
                                            model->current.spatialAudio = v;
                                            *statusMsg = std::string("Spatial Audio -> ") + (v ? "ON" : "OFF");
                                        }});
                                }));

                            body.set(rows);
                        }
                    });
                });
                page.set(pageStack);
            }
        });

        // TAB 2: Controls
        tabs.tabs.push_back(UITabDef{
            .title = "Controls",
            .iconKind = IconKind::Lock,
            .colorAccent = srgb(0.96f, 0.72f, 0.22f, 1.f),
            .createContent = [makeRow, statusMsg, model](flecs::entity page, glm::vec2 contentSize) {
                UIStack pageStack{};
                pageStack.direction = UIStackDirection::Vertical;
                pageStack.size = {contentSize.x, 0.f};
                pageStack.padding = {16.f, 18.f, 16.f, 18.f};
                pageStack.spacing = {0.f, 14.f};

                pageStack.addItem([makeRow, statusMsg, model](flecs::entity s, uint32_t) {
                    s.set(UILayoutItem{.size = {960.f, 240.f}})
                     .set(UICollapsible{
                        .title = "Keybindings & Input",
                        .badgeText = "4",
                        .width = 960.f,
                        .expanded = true,
                        .createContent = [makeRow, statusMsg, model](flecs::entity body, float) {
                            UIStack rows{};
                            rows.direction = UIStackDirection::Vertical;
                            rows.size = {920.f, 0.f};
                            rows.spacing = {0.f, 10.f};

                            rows.addItem(makeRow("Move Forward", "Keybind", "Click and press any key or mouse button to rebind.",
                                [statusMsg, model](flecs::entity c) {
                                    model->moveForwardKb = c;
                                    c.set(UIKeybindCapture{.binding = model->current.moveForward, .size = {200.f, 34.f},
                                        .onBound = [statusMsg, model](flecs::entity, UIKeyBinding b) {
                                            model->current.moveForward = b;
                                            *statusMsg = "Move Forward -> " + b.toString();
                                        }});
                                }));
                            rows.addItem(makeRow("Interact / Use", "Keybind", "Click and press any key or mouse button to rebind.",
                                [statusMsg, model](flecs::entity c) {
                                    model->interactKb = c;
                                    c.set(UIKeybindCapture{.binding = model->current.interact, .size = {200.f, 34.f},
                                        .onBound = [statusMsg, model](flecs::entity, UIKeyBinding b) {
                                            model->current.interact = b;
                                            *statusMsg = "Interact -> " + b.toString();
                                        }});
                                }));
                            rows.addItem(makeRow("Mouse Sensitivity", "Mouse Sensitivity", "Float-filtered input field.",
                                [statusMsg, model](flecs::entity c) {
                                    model->sensInput = c;
                                    c.set(UITextInput{.text = model->current.sensitivity, .placeholder = "Sensitivity", .charFilter = UITextCharFilter::Float,
                                        .size = {200.f, 34.f},
                                        .onChanged = [statusMsg, model](flecs::entity, const std::string& t) {
                                            model->current.sensitivity = t;
                                            *statusMsg = "Sensitivity -> " + t;
                                        }});
                                }));
                            rows.addItem(makeRow("Invert Y-Axis", "Invert Y", "Inverts vertical camera pitch.",
                                [statusMsg, model](flecs::entity c) {
                                    model->invertYToggle = c;
                                    c.set(UIToggle{.checked = model->current.invertY, .label = "Inverted", .style = UIToggleStyle::Checkbox,
                                        .onChanged = [statusMsg, model](flecs::entity, bool v) {
                                            model->current.invertY = v;
                                            *statusMsg = std::string("Invert Y -> ") + (v ? "ON" : "OFF");
                                        }});
                                }));
                            body.set(rows);
                        }
                    });
                });
                page.set(pageStack);
            }
        });

        // TAB 3: Gameplay
        tabs.tabs.push_back(UITabDef{
            .title = "Gameplay",
            .iconKind = IconKind::Plus,
            .colorAccent = srgb(0.86f, 0.36f, 0.92f, 1.f),
            .createContent = [makeRow, statusMsg, model](flecs::entity page, glm::vec2 contentSize) {
                UIStack pageStack{};
                pageStack.direction = UIStackDirection::Vertical;
                pageStack.size = {contentSize.x, 0.f};
                pageStack.padding = {16.f, 18.f, 16.f, 18.f};
                pageStack.spacing = {0.f, 14.f};

                pageStack.addItem([makeRow, statusMsg, model](flecs::entity s, uint32_t) {
                    s.set(UILayoutItem{.size = {960.f, 160.f}})
                     .set(UICollapsible{
                        .title = "Campaign & Profile",
                        .width = 960.f, .expanded = true,
                        .createContent = [makeRow, statusMsg, model](flecs::entity body, float) {
                            UIStack rows{};
                            rows.direction = UIStackDirection::Vertical;
                            rows.size = {920.f, 0.f};
                            rows.spacing = {0.f, 10.f};
                            rows.addItem(makeRow("Difficulty", "Difficulty", "Adjusts AI aggressiveness and resource bonuses.",
                                [statusMsg, model](flecs::entity c) {
                                    model->difficultyStepper = c;
                                    c.set(UIStepper{.options = {"Story", "Normal", "Tactician", "Deity"}, .selectedIndex = model->current.difficulty, .size = {240.f, 34.f},
                                        .onChanged = [statusMsg, model](flecs::entity, uint32_t i) {
                                            model->current.difficulty = i;
                                            *statusMsg = "Difficulty index -> " + std::to_string(i);
                                        }});
                                }));
                            rows.addItem(makeRow("Commander Name", "Profile Name", "Displayed in multiplayer lobbies and save headers.",
                                [statusMsg, model](flecs::entity c) {
                                    model->profileInput = c;
                                    c.set(UITextInput{.text = model->current.commanderName, .placeholder = "Enter name...", .showClearButton = true, .size = {240.f, 34.f},
                                        .onChanged = [statusMsg, model](flecs::entity, const std::string& t) {
                                            model->current.commanderName = t;
                                            *statusMsg = "Profile -> " + t;
                                        }});
                                }));
                            body.set(rows);
                        }
                    });
                });
                page.set(pageStack);
            }
        });

        // TAB 4: Interface
        tabs.tabs.push_back(UITabDef{
            .title = "Interface",
            .iconKind = IconKind::Search,
            .colorAccent = srgb(0.18f, 0.86f, 0.78f, 1.f),
            .createContent = [makeRow, statusMsg, model](flecs::entity page, glm::vec2 contentSize) {
                UIStack pageStack{};
                pageStack.direction = UIStackDirection::Vertical;
                pageStack.size = {contentSize.x, 0.f};
                pageStack.padding = {16.f, 18.f, 16.f, 18.f};
                pageStack.spacing = {0.f, 14.f};

                pageStack.addItem([makeRow, statusMsg, model](flecs::entity s, uint32_t) {
                    s.set(UILayoutItem{.size = {960.f, 160.f}})
                     .set(UICollapsible{
                        .title = "HUD & Telemetry",
                        .width = 960.f, .expanded = true,
                        .createContent = [makeRow, statusMsg, model](flecs::entity body, float) {
                            UIStack rows{};
                            rows.direction = UIStackDirection::Vertical;
                            rows.size = {920.f, 0.f};
                            rows.spacing = {0.f, 10.f};
                            rows.addItem(makeRow("HUD Scale", "HUD Scale", "Global UI scaling factor.",
                                [statusMsg, model](flecs::entity c) {
                                    model->hudScaleSlider = c;
                                    c.set(UISlider{.min = 75.f, .max = 150.f, .value = model->current.hudScale, .step = 5.f, .size = {280.f, 28.f}, .showTicks = true,
                                        .formatValue = [](float v) { return std::to_string(static_cast<int>(std::round(v))) + "%"; },
                                        .onChanged = [statusMsg, model](flecs::entity, float v) {
                                            model->current.hudScale = v;
                                            *statusMsg = "HUD Scale -> " + std::to_string(static_cast<int>(std::round(v))) + "%";
                                        }});
                                }));
                            rows.addItem(makeRow("Floating Combat Text", "Combat Text", "Shows damage numbers and status procs.",
                                [statusMsg, model](flecs::entity c) {
                                    model->combatTextToggle = c;
                                    c.set(UIToggle{.checked = model->current.combatText, .label = "Visible", .style = UIToggleStyle::Switch,
                                        .onChanged = [statusMsg, model](flecs::entity, bool v) {
                                            model->current.combatText = v;
                                            *statusMsg = std::string("Combat Text -> ") + (v ? "ON" : "OFF");
                                        }});
                                }));
                            body.set(rows);
                        }
                    });
                });
                page.set(pageStack);
            }
        });

        world.entity("SettingsTabs")
            .set<Transform2D>({.position = {20.f, 84.f}, .positionZ = Layer::HUD})
            .add<Transform2DGpu>()
            .set(tabs);

        // ---- 3. Bottom Footer Bar with Context Menu Demo & Apply -> UIModal Countdown ----
        auto footerBar = world.entity("FooterBar")
            .set<Transform2D>({.positionZ = Layer::HUD})
            .add<Transform2DGpu>()
            .set(UIAnchor{.preset = UIAnchorPreset::StretchBottom, .offset = {20.f, 14.f}, .size = {0.f, 52.f}, .matchParent = false})
            .set(UIPanel{.size = {1240.f, 52.f}, .useThemeSurface = true, .glass = true});

        auto statusLabel = world.entity("StatusLabel").set(flecs::Parent{footerBar})
            .set<Transform2D>({.position = {16.f, 16.f}, .positionZ = 10u})
            .add<Transform2DGpu>()
            .set(UILabel{.text = *statusMsg, .fontSize = 13.f});

        // Right-anchored footer action buttons
        auto openMenu = [statusMsg, model](flecs::world w, glm::vec2 pos) {
            Lu::UI::openContextMenu(w, pos, {
                {.label = "Reset Active Tab", .iconKind = IconKind::Cross, .shortcutHint = "Ctrl+R",
                 .onSelect = [statusMsg, model]() {
                     model->resetActiveTabToDefaults();
                     *statusMsg = "ContextMenu: Reset Active Tab to defaults";
                 }},
                {.label = "Copy Config JSON", .iconKind = IconKind::Star, .shortcutHint = "Ctrl+C",
                 .onSelect = [statusMsg]() { *statusMsg = "ContextMenu: Copied Config JSON"; }},
                {.isSeparator = true},
                {.label = "Quick Presets", .iconKind = IconKind::Gear, .subItems = {
                    {.label = "Competitive (240 FPS)", .onSelect = [statusMsg, model]() {
                        model->current.windowMode = 0u;
                        model->current.resolution = 2u;
                        model->current.vsync = false;
                        model->current.preset = 0u;
                        model->current.fov = 110.f;
                        model->current.bloom = false;
                        model->applyToUI(model->current);
                        *statusMsg = "Preset -> Competitive (240 FPS)";
                    }},
                    {.label = "Cinematic (Ultra 4K)",  .onSelect = [statusMsg, model]() {
                        model->current.windowMode = 1u;
                        model->current.resolution = 5u;
                        model->current.vsync = true;
                        model->current.preset = 4u;
                        model->current.fov = 85.f;
                        model->current.bloom = true;
                        model->applyToUI(model->current);
                        *statusMsg = "Preset -> Cinematic (Ultra 4K)";
                    }},
                    {.label = "Steam Deck / Balanced", .onSelect = [statusMsg, model]() {
                        model->current.windowMode = 1u;
                        model->current.resolution = 0u;
                        model->current.vsync = true;
                        model->current.preset = 1u;
                        model->current.fov = 90.f;
                        model->current.bloom = true;
                        model->applyToUI(model->current);
                        *statusMsg = "Preset -> Balanced";
                    }}
                }}
            });
        };

        world.entity("ContextMenuBtn")
            .set<Transform2D>({.positionZ = Layer::HUD + 20})
            .add<Transform2DGpu>()
            .set(UIAnchor{.preset = UIAnchorPreset::BottomRight, .offset = {-290.f, -22.f}, .size = {144.f, 36.f}, .matchParent = false})
            .set(UITooltip{.title = "UIContextMenu", .body = "Left-click or Right-click to open a cascading context menu with submenus."})
            .set(UIButton{
                .text = "Context Menu",
                .variant = UIButtonVariant::Secondary,
                .size = {144.f, 36.f},
                .onClicked = [openMenu](flecs::entity e) {
                    const auto* inp = e.world().try_get<InputState>();
                    openMenu(e.world(), inp ? inp->getCursorPosition() : glm::vec2(800.f, 500.f));
                },
                .onRightClicked = [openMenu](flecs::entity e, UIMouseModifiers) {
                    const auto* inp = e.world().try_get<InputState>();
                    openMenu(e.world(), inp ? inp->getCursorPosition() : glm::vec2(800.f, 500.f));
                }
            });

        world.entity("ApplyBtn")
            .set<Transform2D>({.positionZ = Layer::HUD + 20})
            .add<Transform2DGpu>()
            .set(UIAnchor{.preset = UIAnchorPreset::BottomRight, .offset = {-32.f, -22.f}, .size = {120.f, 36.f}, .matchParent = false})
            .set(UITooltip{.title = "Apply Settings", .body = "Opens a translucent Pass 2 UIModal confirmation with a 15-second auto-revert countdown."})
            .set(UIButton{
                .text = "Apply",
                .variant = UIButtonVariant::Primary,
                .iconKind = IconKind::Check,
                .size = {120.f, 36.f},
                .onClicked = [statusMsg, model](flecs::entity e) {
                    auto confirmed = std::make_shared<bool>(false);
                    e.world().entity("ApplyConfirmModal")
                        .set<Transform2D>({.positionZ = Layer::ModalScrim})
                        .add<Transform2DGpu>()
                        .set(UIModal{
                            .title = "Keep Display Settings?",
                            .message = "Your new display and graphics settings have been applied. Confirm to keep them, or they will automatically revert when the timer expires.",
                            .size = {470.f, 235.f},
                            .dismissOnEscape = true,
                            .countdownSeconds = 15.f,
                            .actions = {
                                {.label = "Revert Now", .isDanger = true,
                                 .onClick = [statusMsg, model](flecs::entity) {
                                     model->revertToCommitted();
                                     *statusMsg = "Reverted settings via UIModal!";
                                 }},
                                {.label = "Keep Changes", .isPrimary = true,
                                 .onClick = [statusMsg, model, confirmed](flecs::entity) {
                                     *confirmed = true;
                                     model->commitCurrent();
                                     *statusMsg = "Confirmed & saved settings!";
                                 }}
                            },
                            .onTimeout = [statusMsg, model](flecs::entity) {
                                model->revertToCommitted();
                                *statusMsg = "UIModal countdown expired - settings auto-reverted!";
                            },
                            .onDismissed = [model, confirmed](flecs::entity) {
                                if (!*confirmed) {
                                    model->revertToCommitted();
                                }
                            }
                        });
                }
            });

        world.entity("RevertBtn")
            .set<Transform2D>({.positionZ = Layer::HUD + 20})
            .add<Transform2DGpu>()
            .set(UIAnchor{.preset = UIAnchorPreset::BottomRight, .offset = {-162.f, -22.f}, .size = {116.f, 36.f}, .matchParent = false})
            .set(UIButton{
                .text = "Revert",
                .variant = UIButtonVariant::Danger,
                .size = {116.f, 36.f},
                .onClicked = [statusMsg, model](flecs::entity) {
                    model->revertToCommitted();
                    *statusMsg = "Reverted all unsaved changes.";
                }
            });

        world.system("Phase4StatusSync")
            .each([statusLabel, statusMsg]() {
                if (auto* lbl = statusLabel.try_get_mut<UILabel>()) {
                    if (lbl->text != *statusMsg) lbl->text = *statusMsg;
                }
            });
    }
};

} // namespace Demo25

int main() {
    Lu::App("LuEngine UI Phase 4 - AAA Settings Menu", false, 1280, 720)
        .useDefaultUI(Demo25::findFont(), Lu::UI::Themes::ArcaneObsidian())
        .importModule<Demo25::SettingsMenuShowcase>()
        .run();
    return 0;
}
