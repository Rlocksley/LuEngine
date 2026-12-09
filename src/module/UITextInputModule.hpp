#pragma once

#include <algorithm>
#include <cmath>
#include <GLFW/glfw3.h>

#include "UITextInput.hpp"
#include "UIFocus.hpp"
#include "ClickBox2DModule.hpp"
#include "WorldRenderBridge.hpp"
#include "Window.hpp"
#include "component/Clip2D.hpp"
#include "component/Transform2D.hpp"
#include "component/Transform2DGpu.hpp"
#include "component/Mesh2D.hpp"
#include "component/Text2D.hpp"
#include "component/InputState.hpp"

namespace Lu {
namespace Module {

namespace Detail {
    inline void destroyTextInputEntity(flecs::entity& e) {
        if (e.id() != 0 && e.is_alive()) e.destruct();
        e = flecs::entity{};
    }

    inline void destroyTextInputParts(Component::UITextInputState& s) {
        destroyTextInputEntity(s.glowTransform);       s.glowMesh = flecs::entity{};
        destroyTextInputEntity(s.bodyTransform);       s.bodyMesh = flecs::entity{};
        destroyTextInputEntity(s.searchIconTransform); s.searchIconMesh = flecs::entity{};
        destroyTextInputEntity(s.clearTransform);      s.clearMesh = flecs::entity{};
        destroyTextInputEntity(s.clearHit);
        destroyTextInputEntity(s.hit);
        destroyTextInputEntity(s.clip);
        s.textTransform = flecs::entity{};
        s.textLeaf = flecs::entity{};
    }

    inline bool isContinuationByte(char c) { return (static_cast<unsigned char>(c) & 0xC0) == 0x80; }

    inline size_t previousBoundary(const std::string& s, size_t pos) {
        if (pos == 0) return 0;
        --pos;
        while (pos > 0 && isContinuationByte(s[pos])) --pos;
        return pos;
    }

    inline size_t nextBoundary(const std::string& s, size_t pos) {
        if (pos >= s.size()) return s.size();
        ++pos;
        while (pos < s.size() && isContinuationByte(s[pos])) ++pos;
        return pos;
    }

    inline size_t characterCount(const std::string& s) {
        size_t count = 0;
        for (char c : s) count += isContinuationByte(c) ? 0 : 1;
        return count;
    }

    inline bool acceptChar(const Component::UITextInput& input, const uint32_t cp, const std::string& curText) {
        if (cp < 0x20u || cp == 0x7Fu) return false;
        if (input.customFilter && !input.customFilter(cp, curText)) return false;
        if (input.charFilter == Component::UITextCharFilter::Integer) {
            if (cp >= '0' && cp <= '9') return true;
            if (cp == '-' && curText.empty()) return true;
            return false;
        }
        if (input.charFilter == Component::UITextCharFilter::Float) {
            if (cp >= '0' && cp <= '9') return true;
            if (cp == '-' && curText.empty()) return true;
            if (cp == '.' && curText.find('.') == std::string::npos) return true;
            return false;
        }
        return true;
    }

    inline float resolvedFontSize(const Component::UITextInput& input, const bool styled) {
        return (input.fontSize > 0.f) ? input.fontSize : (styled ? 16.f : 16.f);
    }

    inline glm::vec4 resolvedTextColor(flecs::world w, const Component::UITextInput& input,
                                       const bool styled, const bool isPlaceholder) {
        const auto* th = UI::Style::tryGetTheme(w);
        if (isPlaceholder) {
            if (input.placeholderColor.a > 0.001f) return input.placeholderColor;
            return th ? th->textMuted : UI::srgb(0.52f, 0.60f, 0.70f, 0.85f);
        }
        if (!styled) return input.textColor;
        return th ? th->textPrimary : UI::srgb(0.93f, 0.96f, 0.99f, 1.f);
    }

    inline Component::Text2D makeText(flecs::world w, const Component::UITextInput& input,
                                      const bool styled, const std::string& shown) {
        const flecs::entity font = UI::Style::resolveFont(w, input.font);
        const flecs::entity fontPipe = UI::Style::resolveFontPipeline(w, input.fontPipeline);
        return Component::Text2D{
            .text = shown,
            .font = font,
            .pipeline = fontPipe,
            .color = resolvedTextColor(w, input, styled, input.showingPlaceholder()),
            .size = resolvedFontSize(input, styled),
            .lineSpacing = (input.lineSpacing > 0.f) ? input.lineSpacing : 1.0f,
            .align = Lu::TextAlign::Left
        };
    }

    inline Component::Mesh2D makeBody(flecs::world w, const Component::UITextInput& input,
                                      const bool styled, const bool focused) {
        if (!styled) {
            const bool useFocused = focused && input.focusedColor.a > 0.f;
            return Component::Mesh2D{
                .mesh = input.mesh,
                .pipeline = input.meshPipeline,
                .texture = input.texture,
                .color = useFocused ? input.focusedColor : input.color,
                .uvRect = input.uvRect,
                .params = input.meshParams
            };
        }
        const auto* th = UI::Style::tryGetTheme(w);
        const Component::UISurface surf = th
            ? (focused ? th->textInput.focused : th->textInput.idle)
            : Component::UISurface{};
        return Component::Mesh2D{
            .mesh = UI::Style::resolveMesh(w, input.mesh),
            .pipeline = UI::Style::resolveSurfacePipeline(w, input.meshPipeline, surf.fill.a),
            .texture = input.texture,
            .color = surf.fill,
            .uvRect = input.uvRect,
            .params = UI::Style::encodeSurfaceParams(surf),
            .extra = surf.border
        };
    }

    inline Component::Mesh2D makeGlow(flecs::world w, const Component::UITextInput& input,
                                      const bool styled, const bool focused) {
        if (!styled) {
            glm::vec4 color = input.mesh2Color;
            if (!focused) color.a = 0.f;
            return Component::Mesh2D{
                .mesh = input.mesh2, .pipeline = input.meshPipeline2, .color = color, .params = input.mesh2Param
            };
        }
        const auto* th = UI::Style::tryGetTheme(w);
        Component::UISurface surf = th ? th->textInput.focused : Component::UISurface{};
        surf.glowMargin = input.glowMargin;
        surf.glowSoftness = 10.f;
        glm::vec4 col = surf.glow;
        if (!focused) col.a = 0.f;
        return Component::Mesh2D{
            .mesh = UI::Style::resolveMesh(w, input.mesh2),
            .pipeline = UI::Style::resolveSoftPipeline(w, input.meshPipeline2),
            .color = col,
            .params = UI::Style::encodeSoftParams(surf),
            .extra = UI::Style::encodeSoftExtra(surf)
        };
    }

    // Finds the closest UTF-8 byte boundary to local click X using FontPackage::measureText().
    inline size_t pickCaretByteOffset(const flecs::entity font, const Component::UITextInput& input,
                                      const float fontSize, const float targetX) {
        if (input.text.empty() || targetX <= 0.f) return 0u;
        const std::string vis = input.visualString();
        size_t bestByte = 0u;
        float bestDist = targetX;
        size_t bytePos = 0u;
        size_t visPos = 0u;
        while (bytePos < input.text.size()) {
            const size_t nextByte = nextBoundary(input.text, bytePos);
            const size_t nextVis = (input.maskChar != 0) ? (visPos + 1u) : nextByte;
            const float w = (font.is_valid()
                ? MeasureText(font.world(), font, vis.substr(0, nextVis), fontSize, 1.f, 0.f)
                : Core::GetCurrentBridge().fontMetrics.measureText(0, vis.substr(0, nextVis), fontSize, 1.f, 0.f)).size.x;
            const float d = std::fabs(w - targetX);
            if (d < bestDist) {
                bestDist = d;
                bestByte = nextByte;
            }
            bytePos = nextByte;
            visPos = nextVis;
        }
        return bestByte;
    }

    inline void buildTextInputParts(flecs::entity e, Component::UITextInput& input,
                                    const Component::Transform2D& transform,
                                    Component::UITextInputState& state) {
        flecs::world w = e.world();
        const auto* th = UI::Style::tryGetTheme(w);
        const bool styled = (input.mesh.id() == 0 && input.meshPipeline.id() == 0);
        state.styledMode = styled;
        state.appliedThemeVersion = th ? th->version : 0u;

        input.cursor = std::min(input.cursor, input.text.size());
        if (input.maxCharacters > 0 && characterCount(input.text) > input.maxCharacters) {
            size_t pos = 0;
            for (size_t n = 0; n < input.maxCharacters; ++n) pos = nextBoundary(input.text, pos);
            input.text.resize(pos);
            input.cursor = std::min(input.cursor, input.text.size());
        }

        // Glow layer
        const bool hasGlow = styled || (input.mesh2.id() != 0 && input.meshPipeline2.id() != 0);
        if (hasGlow) {
            state.glowTransform = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({
                    .position = glm::vec2(-input.glowMargin),
                    .positionZ = 0u,
                    .scale = input.size + glm::vec2(2.f * input.glowMargin)
                })
                .add<Component::Transform2DGpu>();
            state.glowMesh = w.entity().set(flecs::Parent{state.glowTransform})
                .set(makeGlow(w, input, styled, input.focused));
        }

        // Body
        state.bodyTransform = w.entity().set(flecs::Parent{e})
            .set<Component::Transform2D>({.positionZ = 1u, .scale = input.size})
            .add<Component::Transform2DGpu>();
        state.bodyMesh = w.entity().set(flecs::Parent{state.bodyTransform})
            .set(makeBody(w, input, styled, input.focused));

        const flecs::entity quad = UI::Style::resolveMesh(w, input.mesh);
        const flecs::entity iconPipe = UI::Style::resolveSurfacePipeline(w, {}, 0.5f);
        const glm::vec4 muted = th ? th->textMuted : UI::srgb(0.55f, 0.64f, 0.74f, 1.f);

        state.leftPad = styled ? 12.f : input.textTransform.position.x;
        state.rightPad = styled ? 12.f : input.clipInset;

        // Optional leading search icon
        if (input.showSearchIcon && quad.id() != 0 && iconPipe.id() != 0) {
            const float iconS = 18.f;
            state.searchIconTransform = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.position = {10.f, (input.size.y - iconS) * 0.5f}, .positionZ = 3u, .scale = {iconS, iconS}})
                .add<Component::Transform2DGpu>();
            state.searchIconMesh = w.entity().set(flecs::Parent{state.searchIconTransform})
                .set(Component::Mesh2D{
                    .mesh = quad, .pipeline = iconPipe, .color = muted,
                    .params = {0.f, 2.0f, 0.f, static_cast<float>(UI::IconKind::Search) * 4.f}
                });
            state.leftPad = 34.f;
        }

        // Optional trailing clear (x) button
        if (input.showClearButton && quad.id() != 0 && iconPipe.id() != 0) {
            const float btnS = 20.f;
            const glm::vec2 clearPos = {input.size.x - btnS - 8.f, (input.size.y - btnS) * 0.5f};
            const bool showNow = !input.text.empty();
            state.appliedClearVisible = showNow;
            state.clearTransform = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.position = clearPos, .positionZ = 4u, .scale = {btnS, btnS}})
                .add<Component::Transform2DGpu>();
            state.clearMesh = w.entity().set(flecs::Parent{state.clearTransform})
                .set(Component::Mesh2D{
                    .mesh = quad, .pipeline = iconPipe,
                    .color = glm::vec4(glm::vec3(muted), showNow ? 0.9f : 0.f),
                    .params = {0.f, 2.0f, 0.f, static_cast<float>(UI::IconKind::Cross) * 4.f}
                });
            state.clearHit = w.entity().set(flecs::Parent{state.clearTransform})
                .set<Component::ClickBox2D>({.size = {btnS, btnS}, .enabled = showNow && input.enabled});
            state.rightPad = 34.f;
        }

        // Hit box
        state.hit = w.entity().set(flecs::Parent{e})
            .set<Component::ClickBox2D>({.size = input.size, .enabled = input.enabled});

        // Clip + text
        glm::vec2 clipPos = transform.position;
        glm::vec2 clipScale = transform.scale;
        if (const auto* world2D = e.try_get<Component::WorldTransform2D>()) {
            clipPos = world2D->position;
            clipScale = world2D->scale;
        }
        const float leftClip = std::max(input.clipInset, state.leftPad - 4.f);
        const float rightClip = std::max(input.clipInset, state.rightPad - 4.f);
        state.appliedClip = Component::Clip2D{
            clipPos + glm::vec2(leftClip, input.clipInset) * clipScale,
            glm::max(input.size - glm::vec2(leftClip + rightClip, 2.f * input.clipInset), glm::vec2(0.f)) * clipScale,
            Component::Clip2DMode::Intersect
        };
        state.clip = w.entity().set(flecs::Parent{e}).set<Component::Clip2D>(state.appliedClip);

        const float fsize = resolvedFontSize(input, styled);
        state.baseTextX = state.leftPad;
        state.baseTextY = styled ? std::max(4.f, (input.size.y - fsize * 1.15f) * 0.5f) : input.textTransform.position.y;
        state.scrollX = 0.f;

        Component::Transform2D tt = input.textTransform;
        tt.position = {state.baseTextX, state.baseTextY};
        if (tt.positionZ == 0u) tt.positionZ = 2u;

        state.textTransform = w.entity().set(flecs::Parent{state.clip})
            .set<Component::Transform2D>(tt)
            .add<Component::Transform2DGpu>();
        state.appliedText = input.displayText();
        state.appliedFocused = input.focused;
        state.appliedPlaceholder = input.showingPlaceholder();
        state.textLeaf = w.entity().set(flecs::Parent{state.textTransform})
            .set(makeText(w, input, styled, state.appliedText));

        e.set<Component::UIRect>({input.size});
    }
} // namespace Detail

struct UITextInput {
    explicit UITextInput(flecs::world& world) {
        world.component<Component::UITextInput>();
        world.component<Component::UITextInputState>();
        world.component<Component::UITextInputDirty>();
        world.import<ClickBox2D>();

        world.observer<const Component::UITextInput>()
            .with<Component::Transform2D>().filter()
            .event(flecs::OnSet)
            .each([](flecs::entity e, const Component::UITextInput&) {
                e.add<Component::UITextInputDirty>();
            });

        world.observer()
            .with<Component::UITextInput>().filter()
            .with<Component::Transform2D>()
            .event(flecs::OnAdd)
            .each([](flecs::entity e) {
                e.add<Component::UITextInputDirty>();
            });

        world.system<Component::UITextInput, const Component::Transform2D>("Build UITextInput")
            .with<Component::UITextInputDirty>()
            .kind(flecs::PreUpdate)
            .immediate()
            .run([](flecs::iter& it) {
                struct Pending { flecs::entity e; Component::Transform2D tr; };
                std::vector<Pending> batch;
                while (it.next()) {
                    auto trs = it.field<const Component::Transform2D>(1);
                    for (size_t i = 0; i < it.count(); ++i) {
                        batch.push_back({it.entity(i), trs[i]});
                    }
                }
                for (auto& item : batch) {
                    if (!item.e.is_alive()) continue;
                    auto* input = item.e.try_get_mut<Component::UITextInput>();
                    if (!input) continue;
                    Component::UITextInputState state;
                    if (auto* prev = item.e.try_get_mut<Component::UITextInputState>()) {
                        Detail::destroyTextInputParts(*prev);
                    }
                    Detail::buildTextInputParts(item.e, *input, item.tr, state);
                    item.e.set<Component::UITextInputState>(state);
                    item.e.remove<Component::UITextInputDirty>();
                }
            });

        world.observer<const Component::Transform2D, const Component::UITextInput>()
            .event(flecs::OnRemove)
            .each([](flecs::entity e, const Component::Transform2D&, const Component::UITextInput&) {
                if (auto* state = e.try_get_mut<Component::UITextInputState>()) {
                    Detail::destroyTextInputParts(*state);
                }
                e.remove<Component::UITextInputState>();
                e.remove<Component::UITextInputDirty>();
            });

        // Editing, focus, click-to-caret, horizontal scroll, clipboard, and blinking
        world.system<const Component::WorldTransform2D, Component::UITextInput,
                     Component::UITextInputState, const Component::InputState>("UITextInput update")
            .each([](flecs::iter& it, size_t row, const Component::WorldTransform2D& world2D,
                     Component::UITextInput& input, Component::UITextInputState& state,
                     const Component::InputState& keys) {
                const flecs::entity e = it.entity(row);
                flecs::world w = e.world();
                auto* ctx = w.try_get_mut<Component::UIInputContext>();
                using Component::ClickBox2DClicked;

                const auto* box = state.hit.is_alive() ? state.hit.try_get<Component::ClickBox2D>() : nullptr;
                const bool clicked = state.hit.is_alive() && state.hit.has<ClickBox2DClicked>();
                const bool clearClicked = state.clearHit.is_alive() && state.clearHit.has<ClickBox2DClicked>();

                bool restartBlink = false;
                bool textChanged = false;

                // Clear button
                if (clearClicked && input.enabled && !input.text.empty()) {
                    input.text.clear();
                    input.cursor = 0;
                    state.scrollX = 0.f;
                    textChanged = true;
                    restartBlink = true;
                }

                // Focus resolution (synced with UIFocus if UIFocusable is attached)
                bool wantFocus = input.focused;
                if (e.has<Component::UIFocusable>()) {
                    wantFocus = e.has<Component::UIFocused>();
                }
                if (!input.enabled) {
                    wantFocus = false;
                } else if (clicked) {
                    if (!input.focused) restartBlink = true;
                    wantFocus = true;
                    const flecs::entity font = UI::Style::resolveFont(w, input.font);
                    const float fsize = Detail::resolvedFontSize(input, state.styledMode);
                    const glm::vec2 local = glm::vec2(glm::inverse(world2D.getMatrix()) *
                                                      glm::vec4(keys.getCursorPosition(), 0.f, 1.f));
                    const float textLocalX = local.x - state.baseTextX + state.scrollX;
                    input.cursor = Detail::pickCaretByteOffset(font, input, fsize, textLocalX);
                    input.selectAllActive = false;
                    restartBlink = true;
                } else if (!e.has<Component::UIFocusable>() && input.focused &&
                           keys.wasMouseButtonPressedThisFrame(MouseButton::mouseLeft) &&
                           !(box && box->hovered) && !clearClicked) {
                    wantFocus = false;
                }
                if (input.focused && keys.wasKeyPressedThisFrame(KeyCode::keyEsc)) wantFocus = false;

                // Keyboard & clipboard while focused
                if (input.focused && wantFocus) {
                    if (ctx) ctx->keyboardCapturedByUI = true;
                    input.cursor = std::min(input.cursor, input.text.size());

                    const bool ctrlDown = ctx ? ctx->modifiers.ctrl
                        : (keys.keys[GLFW_KEY_LEFT_CONTROL].down || keys.keys[GLFW_KEY_RIGHT_CONTROL].down);

                    if (ctrlDown && keys.wasKeyPressedThisFrame(KeyCode::keyA)) {
                        input.selectAllActive = true;
                        input.cursor = input.text.size();
                        restartBlink = true;
                    }
                    if (ctrlDown && keys.wasKeyPressedThisFrame(KeyCode::keyC) && Core::pGLFWwindow) {
                        if (input.maskChar == 0) {
                            glfwSetClipboardString(Core::pGLFWwindow, input.text.c_str());
                        }
                    }
                    if (ctrlDown && keys.wasKeyPressedThisFrame(KeyCode::keyV) && Core::pGLFWwindow) {
                        if (const char* clipStr = glfwGetClipboardString(Core::pGLFWwindow)) {
                            if (input.selectAllActive) {
                                input.text.clear();
                                input.cursor = 0;
                                input.selectAllActive = false;
                            }
                            std::string paste(clipStr);
                            std::string accepted;
                            size_t count = Detail::characterCount(input.text);
                            for (size_t i = 0; i < paste.size();) {
                                const size_t next = Detail::nextBoundary(paste, i);
                                const uint32_t cp = static_cast<unsigned char>(paste[i]);
                                if (Detail::acceptChar(input, cp, input.text + accepted) &&
                                    (input.maxCharacters == 0 || count < input.maxCharacters)) {
                                    accepted.append(paste, i, next - i);
                                    ++count;
                                }
                                i = next;
                            }
                            if (!accepted.empty()) {
                                input.text.insert(input.cursor, accepted);
                                input.cursor += accepted.size();
                                textChanged = true;
                            }
                        }
                    }

                    // Typed characters (ignore when Ctrl is held)
                    if (!ctrlDown && !keys.typedText.empty()) {
                        if (input.selectAllActive) {
                            input.text.clear();
                            input.cursor = 0;
                            input.selectAllActive = false;
                        }
                        std::string accepted;
                        size_t count = Detail::characterCount(input.text);
                        for (size_t i = 0; i < keys.typedText.size();) {
                            const size_t next = Detail::nextBoundary(keys.typedText, i);
                            const uint32_t cp = static_cast<unsigned char>(keys.typedText[i]);
                            if (Detail::acceptChar(input, cp, input.text + accepted) &&
                                (input.maxCharacters == 0 || count < input.maxCharacters)) {
                                accepted.append(keys.typedText, i, next - i);
                                ++count;
                            }
                            i = next;
                        }
                        if (!accepted.empty()) {
                            input.text.insert(input.cursor, accepted);
                            input.cursor += accepted.size();
                            textChanged = true;
                        }
                    }

                    if (keys.wasKeyPressedOrRepeatedThisFrame(KeyCode::keyBackspace)) {
                        if (input.selectAllActive && !input.text.empty()) {
                            input.text.clear();
                            input.cursor = 0;
                            input.selectAllActive = false;
                            textChanged = true;
                        } else if (input.cursor > 0) {
                            const size_t from = Detail::previousBoundary(input.text, input.cursor);
                            input.text.erase(from, input.cursor - from);
                            input.cursor = from;
                            textChanged = true;
                        }
                    }
                    if (keys.wasKeyPressedOrRepeatedThisFrame(KeyCode::keyDelete) && input.cursor < input.text.size()) {
                        const size_t to = Detail::nextBoundary(input.text, input.cursor);
                        input.text.erase(input.cursor, to - input.cursor);
                        input.selectAllActive = false;
                        textChanged = true;
                    }
                    if (keys.wasKeyPressedOrRepeatedThisFrame(KeyCode::keyLeft)) {
                        input.cursor = Detail::previousBoundary(input.text, input.cursor);
                        input.selectAllActive = false;
                        restartBlink = true;
                    }
                    if (keys.wasKeyPressedOrRepeatedThisFrame(KeyCode::keyRight)) {
                        input.cursor = Detail::nextBoundary(input.text, input.cursor);
                        input.selectAllActive = false;
                        restartBlink = true;
                    }
                    if (keys.wasKeyPressedOrRepeatedThisFrame(KeyCode::keyHome)) {
                        input.cursor = 0;
                        input.selectAllActive = false;
                        restartBlink = true;
                    }
                    if (keys.wasKeyPressedOrRepeatedThisFrame(KeyCode::keyEnd)) {
                        input.cursor = input.text.size();
                        input.selectAllActive = false;
                        restartBlink = true;
                    }
                    if (keys.wasKeyPressedThisFrame(KeyCode::keyEnter) && input.onSubmit) {
                        input.onSubmit(e, input.text);
                    }
                    if (textChanged) restartBlink = true;
                }

                // Focus changes
                const bool focusChanged = (wantFocus != input.focused);
                input.focused = wantFocus;
                if (focusChanged) {
                    input.selectAllActive = false;
                    restartBlink = true;
                    if (!input.focused && ctx) ctx->keyboardCapturedByUI = false;
                    if (input.focused && input.onFocus) input.onFocus(e);
                    if (!input.focused && input.onBlur) input.onBlur(e);
                }
                if (textChanged && input.onChanged) input.onChanged(e, input.text);

                // Horizontal scroll tracking so caret stays inside visible clip width
                if (input.focused && state.textTransform.is_alive()) {
                    const flecs::entity font = UI::Style::resolveFont(w, input.font);
                    const float fsize = Detail::resolvedFontSize(input, state.styledMode);
                    const std::string vis = input.visualString();
                    size_t visAt = std::min(input.cursor, input.text.size());
                    if (input.maskChar != 0) {
                        size_t c = 0;
                        for (size_t i = 0; i < visAt; ++i) {
                            if (!Detail::isContinuationByte(input.text[i])) ++c;
                        }
                        visAt = std::min(c, vis.size());
                    }
                    const float caretX = MeasureText(w, font, vis.substr(0, visAt), fsize, 1.f, 0.f).size.x;
                    const float visibleW = std::max(20.f, input.size.x - state.leftPad - state.rightPad - 8.f);
                    if (caretX - state.scrollX > visibleW) state.scrollX = caretX - visibleW;
                    if (caretX - state.scrollX < 0.f) state.scrollX = caretX;
                    if (auto* tt = state.textTransform.try_get_mut<Component::Transform2D>()) {
                        tt->position.x = state.baseTextX - state.scrollX;
                    }
                } else if (!input.focused && state.scrollX > 0.f && state.textTransform.is_alive()) {
                    state.scrollX = 0.f;
                    if (auto* tt = state.textTransform.try_get_mut<Component::Transform2D>()) {
                        tt->position.x = state.baseTextX;
                    }
                }

                // Caret blinking
                if (restartBlink) {
                    input.caretVisible = true;
                    input.blinkTimer = 0.f;
                } else if (input.focused && input.blinkInterval > 0.f) {
                    input.blinkTimer += std::clamp(it.delta_time(), 0.f, 0.1f);
                    if (input.blinkTimer >= input.blinkInterval) {
                        input.blinkTimer = std::fmod(input.blinkTimer, input.blinkInterval);
                        input.caretVisible = !input.caretVisible;
                    }
                }

                // Clear button visibility sync
                if (input.showClearButton) {
                    const bool wantClear = !input.text.empty();
                    if (wantClear != state.appliedClearVisible) {
                        state.appliedClearVisible = wantClear;
                        if (state.clearMesh.is_alive()) {
                            if (const auto* cur = state.clearMesh.try_get<Component::Mesh2D>()) {
                                Component::Mesh2D nm = *cur;
                                nm.color.a = wantClear ? 0.9f : 0.f;
                                state.clearMesh.set<Component::Mesh2D>(nm);
                            }
                        }
                        if (state.clearHit.is_alive()) {
                            if (auto* cb = state.clearHit.try_get_mut<Component::ClickBox2D>()) {
                                cb->enabled = wantClear && input.enabled;
                            }
                        }
                    }
                }

                // Apply leaf updates only when changed
                const auto* th = UI::Style::tryGetTheme(w);
                const uint32_t themeVer = th ? th->version : 0u;
                const bool themeChanged = (themeVer != state.appliedThemeVersion);
                const std::string shown = input.displayText();
                const bool isPlaceholder = input.showingPlaceholder();

                if ((shown != state.appliedText || isPlaceholder != state.appliedPlaceholder || themeChanged) &&
                    state.textLeaf.is_alive()) {
                    state.appliedText = shown;
                    state.appliedPlaceholder = isPlaceholder;
                    state.textLeaf.set<Component::Text2D>(Detail::makeText(w, input, state.styledMode, shown));
                }
                if (input.focused != state.appliedFocused || themeChanged) {
                    state.appliedFocused = input.focused;
                    state.appliedThemeVersion = themeVer;
                    if (state.glowMesh.id() && state.glowMesh.is_alive()) {
                        state.glowMesh.set<Component::Mesh2D>(Detail::makeGlow(w, input, state.styledMode, input.focused));
                    }
                    if ((state.styledMode || input.focusedColor.a > 0.f) && state.bodyMesh.is_alive()) {
                        state.bodyMesh.set<Component::Mesh2D>(Detail::makeBody(w, input, state.styledMode, input.focused));
                    }
                }
                if (box && box->enabled != input.enabled && state.hit.is_alive()) {
                    if (auto* cb = state.hit.try_get_mut<Component::ClickBox2D>()) {
                        cb->enabled = input.enabled;
                    }
                }

                // Clip2D in world pixels
                const float leftClip = std::max(input.clipInset, state.leftPad - 4.f);
                const float rightClip = std::max(input.clipInset, state.rightPad - 4.f);
                const Component::Clip2D clip{
                    world2D.position + glm::vec2(leftClip, input.clipInset) * world2D.scale,
                    glm::max(input.size - glm::vec2(leftClip + rightClip, 2.f * input.clipInset), glm::vec2(0.f)) * world2D.scale,
                    Component::Clip2DMode::Intersect
                };
                if (state.clip.is_alive() && (clip.position != state.appliedClip.position ||
                                              clip.size != state.appliedClip.size)) {
                    state.appliedClip = clip;
                    state.clip.set<Component::Clip2D>(clip);
                }
            });
    }
};

} // namespace Module
} // namespace Lu
