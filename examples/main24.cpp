#include "App.hpp"
#include "UITheme.hpp"
#include "UIAnchor.hpp"
#include "UIFocus.hpp"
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
#include <cmath>
#include <filesystem>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

namespace Demo24 {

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

struct Phase3Showcase {
    explicit Phase3Showcase(flecs::world& world) {
        using namespace Lu::Component;
        using namespace Lu::UI;

        auto statusMsg = std::make_shared<std::string>("Interact with UIStack, UIToggle, UISlider, UITextInput (click-to-caret / Ctrl+C/V), and UIKeybindCapture!");

        // ---- Top Anchored Header ----
        world.entity("Header")
            .set<Transform2D>({.positionZ = Layer::HUD})
            .add<Transform2DGpu>()
            .set(UIAnchor{.preset = UIAnchorPreset::StretchTop, .offset = {20.f, 14.f}, .size = {0.f, 54.f}, .matchParent = false})
            .set(UIPanel{
                .size = {1240.f, 54.f},
                .useThemeSurface = true,
                .title = "LUENGINE UI PHASE 3  -  UISTACK, UITOGGLE, UISLIDER, UITEXTINPUT & UIKEYBINDCAPTURE",
                .titleSize = 18.f,
                .titlePadding = {18.f, 15.f}
            });

        // ---- Column 1 (Left): UIStack(Vertical) + UIToggle + UISlider ----
        world.entity("Col1Panel")
            .set<Transform2D>({.position = {20.f, 84.f}, .positionZ = Layer::HUD})
            .add<Transform2DGpu>()
            .set(UIPanel{.size = {404.f, 560.f}, .useThemeSurface = true, .title = "1. UIStack, UIToggle & UISlider", .titleSize = 15.f});

        UIStack col1Stack{};
        col1Stack.direction = UIStackDirection::Vertical;
        col1Stack.size = {368.f, 0.f};
        col1Stack.spacing = {0.f, 12.f};

        // Checkboxes & Switches
        col1Stack.addItem([statusMsg](flecs::entity slot, uint32_t) {
            slot.set(UIFocusable{.tabOrder = 10}).set(UIToggle{
                .checked = true, .label = "Enable V-Sync (Checkbox)", .style = UIToggleStyle::Checkbox,
                .onChanged = [statusMsg](flecs::entity, bool v) { *statusMsg = std::string("V-Sync -> ") + (v ? "ON" : "OFF"); }
            });
        });
        col1Stack.addItem([statusMsg](flecs::entity slot, uint32_t) {
            slot.set(UIFocusable{.tabOrder = 11}).set(UIToggle{
                .checked = true, .label = "Ray-Traced Shadows (Switch)", .style = UIToggleStyle::Switch,
                .onChanged = [statusMsg](flecs::entity, bool v) { *statusMsg = std::string("Ray Tracing -> ") + (v ? "ON" : "OFF"); }
            });
        });
        col1Stack.addItem([statusMsg](flecs::entity slot, uint32_t) {
            slot.set(UIFocusable{.tabOrder = 12}).set(UIToggle{
                .checked = false, .label = "HDR Bloom (Switch)", .style = UIToggleStyle::Switch,
                .onChanged = [statusMsg](flecs::entity, bool v) { *statusMsg = std::string("HDR Bloom -> ") + (v ? "ON" : "OFF"); }
            });
        });

        // Radio group inside horizontal UIStack
        col1Stack.addItem([statusMsg](flecs::entity slot, uint32_t) {
            UIStack radioRow{};
            radioRow.direction = UIStackDirection::Horizontal;
            radioRow.spacing = {18.f, 0.f};
            const char* labels[] = {"Low", "High", "Ultra"};
            for (int i = 0; i < 3; ++i) {
                radioRow.addItem([statusMsg, i, name = std::string(labels[i])](flecs::entity rslot, uint32_t) {
                    rslot.set(UIFocusable{.tabOrder = 13 + i}).set(UIToggle{
                        .checked = (i == 1), .label = name, .style = UIToggleStyle::Radio, .radioGroup = 42u,
                        .onChanged = [statusMsg, name](flecs::entity, bool v) {
                            if (v) *statusMsg = "Quality Preset -> " + name;
                        }
                    });
                });
            }
            slot.set(radioRow);
        });

        // Sliders inside horizontal flex rows: [UILabel] [UISlider] [Reset Button]
        col1Stack.addItem([statusMsg](flecs::entity slot, uint32_t) {
            slot.set(UILabel{.text = "Continuous & Stepped Sliders (drag, click, wheel, arrows):", .fontSize = 13.f});
        });

        col1Stack.addItem([statusMsg](flecs::entity slot, uint32_t) {
            auto sliderRef = std::make_shared<flecs::entity>();
            UIStack row{};
            row.direction = UIStackDirection::Horizontal;
            row.size = {368.f, 32.f};
            row.spacing = {8.f, 0.f};
            row.alignItems = UIAlign::Center;
            row.addItem([](flecs::entity s, uint32_t) {
                s.set(UILayoutItem{.size = {72.f, 20.f}}).set(UILabel{.text = "Volume", .fontSize = 14.f});
            });
            row.addItem([statusMsg, sliderRef](flecs::entity s, uint32_t) {
                *sliderRef = s;
                s.set(UIFocusable{.tabOrder = 20}).set(UISlider{
                    .min = 0.f, .max = 100.f, .value = 75.f, .step = 0.f, .size = {230.f, 28.f},
                    .formatValue = [](float v) { return std::to_string(static_cast<int>(std::round(v))) + "%"; },
                    .onChanged = [statusMsg](flecs::entity, float v) {
                        *statusMsg = "Master Volume: " + std::to_string(static_cast<int>(std::round(v))) + "%";
                    }
                });
            });
            row.addItem([statusMsg, sliderRef](flecs::entity s, uint32_t) {
                s.set(UIButton{
                    .text = "Rst", .variant = UIButtonVariant::Secondary, .size = {48.f, 28.f},
                    .onClicked = [statusMsg, sliderRef](flecs::entity) {
                        if (auto* sl = sliderRef->try_get_mut<UISlider>()) sl->value = 75.f;
                        *statusMsg = "Reset Volume to 75%";
                    }
                });
            });
            slot.set(row);
        });

        col1Stack.addItem([statusMsg](flecs::entity slot, uint32_t) {
            UIStack row{};
            row.direction = UIStackDirection::Horizontal;
            row.size = {368.f, 36.f};
            row.spacing = {8.f, 0.f};
            row.alignItems = UIAlign::Center;
            row.addItem([](flecs::entity s, uint32_t) {
                s.set(UILayoutItem{.size = {72.f, 20.f}}).set(UILabel{.text = "FOV", .fontSize = 14.f});
            });
            row.addItem([statusMsg](flecs::entity s, uint32_t) {
                s.set(UIFocusable{.tabOrder = 21}).set(UISlider{
                    .min = 60.f, .max = 120.f, .value = 90.f, .step = 10.f, .size = {286.f, 32.f},
                    .showTicks = true,
                    .formatValue = [](float v) { return std::to_string(static_cast<int>(std::round(v))) + " deg"; },
                    .onChanged = [statusMsg](flecs::entity, float v) {
                        *statusMsg = "Field of View: " + std::to_string(static_cast<int>(std::round(v))) + " deg";
                    }
                });
            });
            slot.set(row);
        });

        col1Stack.addItem([statusMsg](flecs::entity slot, uint32_t) {
            UIStack row{};
            row.direction = UIStackDirection::Horizontal;
            row.size = {368.f, 36.f};
            row.spacing = {8.f, 0.f};
            row.alignItems = UIAlign::Center;
            row.addItem([](flecs::entity s, uint32_t) {
                s.set(UILayoutItem{.size = {72.f, 20.f}}).set(UILabel{.text = "FPS Cap", .fontSize = 14.f});
            });
            row.addItem([statusMsg](flecs::entity s, uint32_t) {
                s.set(UIFocusable{.tabOrder = 22}).set(UISlider{
                    .min = 30.f, .max = 240.f, .value = 120.f, .step = 30.f, .size = {286.f, 32.f},
                    .showTicks = true,
                    .formatValue = [](float v) { return std::to_string(static_cast<int>(std::round(v))) + " FPS"; },
                    .onChangeCommitted = [statusMsg](flecs::entity, float v) {
                        *statusMsg = "Committed FPS Cap: " + std::to_string(static_cast<int>(std::round(v)));
                    }
                });
            });
            slot.set(row);
        });

        // Dynamic WrapHorizontal Tag Cloud with Add/Remove reflow buttons (placed cleanly inside Col1Stack!)
        col1Stack.addItem([](flecs::entity slot, uint32_t) {
            slot.set(UILabel{.text = "UIStack(WrapHorizontal) Dynamic Reflow:", .fontSize = 13.f});
        });

        auto tagStackRef = std::make_shared<flecs::entity>();
        auto tagCount = std::make_shared<uint32_t>(5u);
        auto rebuildTags = [tagStackRef, tagCount, statusMsg]() {
            if (!tagStackRef->is_alive()) return;
            UIStack ws{};
            ws.direction = UIStackDirection::WrapHorizontal;
            ws.size = {368.f, 118.f};
            ws.padding = {8.f, 8.f, 8.f, 8.f};
            ws.spacing = {8.f, 8.f};
            ws.backgroundColor = srgb(0.05f, 0.08f, 0.12f, 0.9f);
            ws.borderColor = srgb(0.22f, 0.34f, 0.46f, 0.8f);
            ws.itemCount = *tagCount;
            ws.createItem = [statusMsg](flecs::entity s, uint32_t idx) {
                s.set(UIButton{
                    .text = "Tag #" + std::to_string(idx + 1),
                    .variant = UIButtonVariant::Secondary,
                    .size = {78.f, 30.f},
                    .onClicked = [statusMsg, idx](flecs::entity) { *statusMsg = "Clicked Wrap Tag #" + std::to_string(idx + 1); }
                });
            };
            tagStackRef->set(ws);
        };

        col1Stack.addItem([tagCount, rebuildTags, statusMsg](flecs::entity slot, uint32_t) {
            UIStack btnRow{};
            btnRow.direction = UIStackDirection::Horizontal;
            btnRow.spacing = {10.f, 0.f};
            btnRow.addItem([tagCount, rebuildTags, statusMsg](flecs::entity s, uint32_t) {
                s.set(UIButton{
                    .text = "+ Add Tag", .variant = UIButtonVariant::Primary, .size = {112.f, 32.f},
                    .onClicked = [tagCount, rebuildTags, statusMsg](flecs::entity) {
                        if (*tagCount < 12u) { ++(*tagCount); rebuildTags(); *statusMsg = "Added wrap tag (" + std::to_string(*tagCount) + ")"; }
                    }
                });
            });
            btnRow.addItem([tagCount, rebuildTags, statusMsg](flecs::entity s, uint32_t) {
                s.set(UIButton{
                    .text = "- Remove", .variant = UIButtonVariant::Danger, .size = {112.f, 32.f},
                    .onClicked = [tagCount, rebuildTags, statusMsg](flecs::entity) {
                        if (*tagCount > 0u) { --(*tagCount); rebuildTags(); *statusMsg = "Removed wrap tag (" + std::to_string(*tagCount) + ")"; }
                    }
                });
            });
            slot.set(btnRow);
        });

        col1Stack.addItem([tagStackRef, rebuildTags](flecs::entity slot, uint32_t) {
            *tagStackRef = slot;
            rebuildTags();
        });

        world.entity("Col1Stack")
            .set<Transform2D>({.position = {38.f, 128.f}, .positionZ = Layer::HUD + 20})
            .add<Transform2DGpu>()
            .set(col1Stack);

        // ---- Column 2 (Center): Refined UITextInput Variants ----
        world.entity("Col2Panel")
            .set<Transform2D>({.position = {442.f, 84.f}, .positionZ = Layer::HUD})
            .add<Transform2DGpu>()
            .set(UIPanel{.size = {400.f, 560.f}, .useThemeSurface = true, .title = "2. Refined UITextInput Variants", .titleSize = 15.f});

        UIStack col2Stack{};
        col2Stack.direction = UIStackDirection::Vertical;
        col2Stack.size = {364.f, 0.f};
        col2Stack.spacing = {0.f, 14.f};

        col2Stack.addItem([](flecs::entity s, uint32_t) {
            s.set(UILabel{.text = "Search Field (leading icon + clear button):", .fontSize = 13.f});
        });
        col2Stack.addItem([statusMsg](flecs::entity s, uint32_t) {
            s.set(UIFocusable{.tabOrder = 30}).set(UITextInput{
                .placeholder = "Search settings or items...",
                .showSearchIcon = true, .showClearButton = true,
                .size = {360.f, 38.f},
                .onChanged = [statusMsg](flecs::entity, const std::string& t) { *statusMsg = "Search query: \"" + t + "\""; },
                .onSubmit  = [statusMsg](flecs::entity, const std::string& t) { *statusMsg = "Submitted search: \"" + t + "\""; }
            });
        });

        col2Stack.addItem([](flecs::entity s, uint32_t) {
            s.set(UILabel{.text = "Password Field (maskChar = '*'):", .fontSize = 13.f});
        });
        col2Stack.addItem([statusMsg](flecs::entity s, uint32_t) {
            s.set(UIFocusable{.tabOrder = 31}).set(UITextInput{
                .text = "hunter2", .placeholder = "Enter password...", .maskChar = '*',
                .showClearButton = true, .size = {360.f, 38.f},
                .onChanged = [statusMsg](flecs::entity, const std::string& t) {
                    *statusMsg = "Password length: " + std::to_string(t.size());
                }
            });
        });

        col2Stack.addItem([](flecs::entity s, uint32_t) {
            s.set(UILabel{.text = "Integer Filter (digits only) & Float Filter:", .fontSize = 13.f});
        });
        col2Stack.addItem([statusMsg](flecs::entity s, uint32_t) {
            UIStack row{};
            row.direction = UIStackDirection::Horizontal;
            row.spacing = {12.f, 0.f};
            row.addItem([statusMsg](flecs::entity r, uint32_t) {
                r.set(UIFocusable{.tabOrder = 32}).set(UITextInput{
                    .text = "27750", .placeholder = "Port", .charFilter = UITextCharFilter::Integer,
                    .size = {174.f, 38.f},
                    .onChanged = [statusMsg](flecs::entity, const std::string& t) { *statusMsg = "Port (int): " + t; }
                });
            });
            row.addItem([statusMsg](flecs::entity r, uint32_t) {
                r.set(UIFocusable{.tabOrder = 33}).set(UITextInput{
                    .text = "1.25", .placeholder = "Sens", .charFilter = UITextCharFilter::Float,
                    .size = {174.f, 38.f},
                    .onChanged = [statusMsg](flecs::entity, const std::string& t) { *statusMsg = "Sensitivity (float): " + t; }
                });
            });
            s.set(row);
        });

        col2Stack.addItem([](flecs::entity s, uint32_t) {
            s.set(UILabel{.text = "Long Text (click-to-caret, horizontal scroll, Ctrl+A/C/V):", .fontSize = 13.f});
        });
        col2Stack.addItem([statusMsg](flecs::entity s, uint32_t) {
            s.set(UIFocusable{.tabOrder = 34}).set(UITextInput{
                .text = "Click anywhere in this long sentence to place the caret via measureText() and test horizontal scrolling!",
                .showClearButton = true, .size = {360.f, 38.f},
                .onChanged = [statusMsg](flecs::entity, const std::string& t) {
                    *statusMsg = "Edited long text (" + std::to_string(t.size()) + " bytes)";
                }
            });
        });

        world.entity("Col2Stack")
            .set<Transform2D>({.position = {460.f, 128.f}, .positionZ = Layer::HUD + 20})
            .add<Transform2DGpu>()
            .set(col2Stack);

        // ---- Column 3 (Right): UIKeybindCapture with Conflict Detection ----
        world.entity("Col3Panel")
            .set<Transform2D>({.position = {860.f, 84.f}, .positionZ = Layer::HUD})
            .add<Transform2DGpu>()
            .set(UIPanel{.size = {400.f, 560.f}, .useThemeSurface = true, .title = "3. UIKeybindCapture & Conflict Detection", .titleSize = 15.f});

        auto kbEntities = std::make_shared<std::vector<flecs::entity>>();
        auto refreshConflicts = [kbEntities]() {
            for (size_t i = 0; i < kbEntities->size(); ++i) {
                auto* a = (*kbEntities)[i].try_get_mut<UIKeybindCapture>();
                if (!a) continue;
                bool dup = false;
                if (a->binding.isBound()) {
                    for (size_t j = 0; j < kbEntities->size(); ++j) {
                        if (i == j) continue;
                        if (const auto* b = (*kbEntities)[j].try_get<UIKeybindCapture>()) {
                            if (b->binding == a->binding) { dup = true; break; }
                        }
                    }
                }
                a->conflict = dup;
            }
        };

        struct ActionBind { const char* name; UIKeyBinding init; };
        const std::vector<ActionBind> actions = {
            {"Move Forward",   {.key = GLFW_KEY_W}},
            {"Interact / Use", {.key = GLFW_KEY_E}},
            {"Jump / Dodge",   {.key = GLFW_KEY_SPACE}},
            {"Cast Ultimate",  {.key = GLFW_KEY_R, .modifiers = {.shift = true}}},
            {"Primary Attack", {.mouseButton = GLFW_MOUSE_BUTTON_LEFT}}
        };

        UIStack col3Stack{};
        col3Stack.direction = UIStackDirection::Vertical;
        col3Stack.size = {364.f, 0.f};
        col3Stack.spacing = {0.f, 14.f};

        col3Stack.addItem([](flecs::entity s, uint32_t) {
            s.set(UILabel{
                .text = "Click a binding to listen. Press any key/mouse + Shift/Ctrl/Alt. Esc cancels, Backspace clears. Bind two actions to the same key to see conflict highlighting!",
                .fontSize = 13.f, .maxWidth = 360.f, .lineSpacing = 1.25f
            });
        });

        for (const auto& act : actions) {
            col3Stack.addItem([act, kbEntities, refreshConflicts, statusMsg](flecs::entity slot, uint32_t) {
                UIStack row{};
                row.direction = UIStackDirection::Horizontal;
                row.size = {360.f, 36.f};
                row.spacing = {10.f, 0.f};
                row.alignItems = UIAlign::Center;
                row.justifyContent = UIJustify::SpaceBetween;
                row.addItem([name = std::string(act.name)](flecs::entity l, uint32_t) {
                    l.set(UILayoutItem{.size = {155.f, 20.f}}).set(UILabel{.text = name, .fontSize = 14.f});
                });
                row.addItem([act, kbEntities, refreshConflicts, statusMsg](flecs::entity k, uint32_t) {
                    kbEntities->push_back(k);
                    k.set(UIKeybindCapture{
                        .binding = act.init,
                        .size = {190.f, 34.f},
                        .onConflict = [kbEntities](flecs::entity self, UIKeyBinding cand) {
                            if (!cand.isBound()) return false;
                            for (flecs::entity other : *kbEntities) {
                                if (other == self) continue;
                                if (const auto* okb = other.try_get<UIKeybindCapture>()) {
                                    if (okb->binding == cand) return true;
                                }
                            }
                            return false;
                        },
                        .onBound = [name = std::string(act.name), refreshConflicts, statusMsg](flecs::entity, UIKeyBinding b) {
                            refreshConflicts();
                            *statusMsg = "Bound \"" + name + "\" -> " + b.toString();
                        }
                    });
                });
                slot.set(row);
            });
        }

        world.entity("Col3Stack")
            .set<Transform2D>({.position = {878.f, 128.f}, .positionZ = Layer::HUD + 20})
            .add<Transform2DGpu>()
            .set(col3Stack);

        // ---- Bottom Anchored Status Bar ----
        auto bottomBar = world.entity("BottomBar")
            .set<Transform2D>({.positionZ = Layer::HUD})
            .add<Transform2DGpu>()
            .set(UIAnchor{.preset = UIAnchorPreset::StretchBottom, .offset = {20.f, 14.f}, .size = {0.f, 44.f}, .matchParent = false})
            .set(UIPanel{.size = {1240.f, 44.f}, .useThemeSurface = true, .glass = true});

        auto statusLabel = world.entity("StatusLabel").set(flecs::Parent{bottomBar})
            .set<Transform2D>({.position = {16.f, 13.f}, .positionZ = 10u})
            .add<Transform2DGpu>()
            .set(UILabel{.text = *statusMsg, .fontSize = 14.f});

        world.system<const UIInputContext>("Phase3StatusSync")
            .each([statusLabel, statusMsg](const UIInputContext& ctx) {
                if (auto* lbl = statusLabel.try_get_mut<UILabel>()) {
                    lbl->text = *statusMsg + (ctx.keyboardCapturedByUI ? "   [keyboardCapturedByUI=true]" : "");
                }
            });
    }
};

} // namespace Demo24

int main() {
    Lu::App("LuEngine UI Phase 3 Showcase", false, 1280, 720)
        .useDefaultUI(Demo24::findFont(), Lu::UI::Themes::ArcaneObsidian())
        .importModule<Demo24::Phase3Showcase>()
        .run();
    return 0;
}
