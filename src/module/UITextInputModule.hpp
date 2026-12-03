#pragma once

#include <algorithm>
#include <cmath>

#include "UITextInput.hpp"
#include "UITheme.hpp"
#include "UIAnchor.hpp"
#include "UIFocus.hpp"
#include "ClickBox2DModule.hpp"
#include "AssetManager.hpp"
#include "Window.hpp"
#include "component/Clip2D.hpp"
#include "component/Transform2D.hpp"
#include "component/Transform2DGpu.hpp"
#include "component/Mesh2D.hpp"
#include "component/Text2D.hpp"
#include "component/InputState.hpp"

namespace Lu {
namespace Module {

namespace UITextInputDetail {
    inline void destroyEntity(flecs::entity& e) {
        if (e.id() != 0 && e.is_alive()) e.destruct();
        e = flecs::entity{};
    }

    inline void destroyParts(Component::UITextInputState& s) {
        destroyEntity(s.glowTransform);       s.glowMesh = flecs::entity{};
        destroyEntity(s.bodyTransform);       s.bodyMesh = flecs::entity{};
        destroyEntity(s.searchIconTransform);
        destroyEntity(s.clearBtnTransform);   s.clearBtnHit = flecs::entity{}; s.clearBtnMesh = flecs::entity{};
        destroyEntity(s.hit);
        destroyEntity(s.clip);                s.textTransform = flecs::entity{}; s.textLeaf = flecs::entity{};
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

    inline uint32_t decodeCodepointAt(const std::string& s, size_t pos, size_t nextPos) {
        const uint8_t b0 = static_cast<uint8_t>(s[pos]);
        if (b0 < 0x80) return b0;
        uint32_t cp = 0;
        if ((b0 & 0xE0) == 0xC0) cp = b0 & 0x1F;
        else if ((b0 & 0xF0) == 0xE0) cp = b0 & 0x0F;
        else if ((b0 & 0xF8) == 0xF0) cp = b0 & 0x07;
        for (size_t i = pos + 1; i < nextPos; ++i) {
            cp = (cp << 6) | (static_cast<uint8_t>(s[i]) & 0x3F);
        }
        return cp;
    }

    inline bool acceptsCodepoint(const Component::UITextInput& input, const uint32_t cp) {
        if (cp < 32u) return false;
        switch (input.filter) {
            case Component::UITextFilter::Any: return true;
            case Component::UITextFilter::Integer:
                return (cp >= '0' && cp <= '9') || (cp == '-' && input.cursor == 0 && input.text.find('-') == std::string::npos);
            case Component::UITextFilter::Float:
                return (cp >= '0' && cp <= '9') ||
                       (cp == '-' && input.cursor == 0 && input.text.find('-') == std::string::npos) ||
                       (cp == '.' && input.text.find('.') == std::string::npos);
            case Component::UITextFilter::Custom:
                return input.charFilter ? input.charFilter(cp) : true;
        }
        return true;
    }

    inline bool insertUtf8(Component::UITextInput& input, const std::string& incoming) {
        bool changed = false;
        for (size_t pos = 0; pos < incoming.size();) {
            const size_t next = nextBoundary(incoming, pos);
            const uint32_t cp = decodeCodepointAt(incoming, pos, next);
            if (acceptsCodepoint(input, cp)) {
                if (input.maxCharacters == 0 || characterCount(input.text) < input.maxCharacters) {
                    input.text.insert(input.cursor, incoming, pos, next - pos);
                    input.cursor += next - pos;
                    changed = true;
                }
            }
            pos = next;
        }
        return changed;
    }

    inline glm::vec4 activeTextColor(const Component::UITextInput& input, const Component::UITextInputState& state) {
        if (!input.focused && input.text.empty() && !input.placeholder.empty()) {
            return input.placeholderColor;
        }
        if (state.usedThemeStyle && input.textColor == glm::vec4(1.f)) {
            if (const auto* th = UI::Style::tryGetTheme(state.bodyMesh.world())) return th->textInput.textColor;
        }
        return input.textColor;
    }

    inline void applyBodyAndGlow(flecs::world w, const Component::UITextInput& input,
                                 const Component::UITextInputState& state) {
        if (state.usedThemeStyle) {
            const auto* th = UI::Style::tryGetTheme(w);
            const Component::UIStateStyle st = th ? th->textInput : UI::Themes::ArcaneObsidian().textInput;
            const Component::UISurface& surf = !input.enabled ? st.disabled : (input.focused ? st.focused : st.idle);
            if (state.bodyMesh.id() != 0 && state.bodyMesh.is_alive()) {
                auto m = state.bodyMesh.get<Component::Mesh2D>();
                m.color = surf.fill;
                m.params = UI::Style::encodeSurfaceParams(surf);
                m.extra = surf.border;
                state.bodyMesh.set<Component::Mesh2D>(m);
            }
            if (state.glowMesh.id() != 0 && state.glowMesh.is_alive()) {
                auto gm = state.glowMesh.get<Component::Mesh2D>();
                gm.color = input.focused ? surf.glow : glm::vec4(surf.glow.r, surf.glow.g, surf.glow.b, 0.f);
                gm.params = UI::Style::encodeSoftParams(surf);
                gm.extra = UI::Style::encodeSoftExtra(surf);
                state.glowMesh.set<Component::Mesh2D>(gm);
            }
            return;
        }

        if (state.bodyMesh.id() != 0 && state.bodyMesh.is_alive()) {
            auto m = state.bodyMesh.get<Component::Mesh2D>();
            const bool useFocused = input.focused && input.focusedColor.a > 0.f;
            m.color = useFocused ? input.focusedColor : input.color;
            state.bodyMesh.set<Component::Mesh2D>(m);
        }
        if (state.glowMesh.id() != 0 && state.glowMesh.is_alive()) {
            auto gm = state.glowMesh.get<Component::Mesh2D>();
            glm::vec4 gc = input.mesh2Color;
            if (!input.focused) gc.a = 0.f;
            gm.color = gc;
            state.glowMesh.set<Component::Mesh2D>(gm);
        }
    }

    inline void buildParts(flecs::entity e, Component::UITextInput& input,
                           const Component::Transform2D& transform, Component::UITextInputState& state) {
        flecs::world w = e.world();
        const bool usedTheme = (input.mesh.id() == 0 && input.meshPipeline.id() == 0);
        state.usedThemeStyle = usedTheme;

        input.cursor = std::min(input.cursor, input.text.size());
        if (input.maxCharacters > 0 && characterCount(input.text) > input.maxCharacters) {
            size_t pos = 0;
            for (size_t n = 0; n < input.maxCharacters; ++n) pos = nextBoundary(input.text, pos);
            input.text.resize(pos);
            input.cursor = std::min(input.cursor, input.text.size());
        }

        const flecs::entity mesh = UI::Style::resolveMesh(w, input.mesh);
        const flecs::entity bodyPipe = usedTheme ? UI::Style::resolveSurfacePipeline(w, {}, 1.0f) : input.meshPipeline;
        const flecs::entity glowMesh = input.mesh2.id() != 0 ? input.mesh2 : (usedTheme ? mesh : flecs::entity{});
        const flecs::entity glowPipe = input.meshPipeline2.id() != 0
            ? input.meshPipeline2 : (usedTheme ? UI::Style::resolveSoftPipeline(w, {}) : flecs::entity{});
        const flecs::entity font = UI::Style::resolveFont(w, input.font);
        const flecs::entity fontPipe = UI::Style::resolveFontPipeline(w, input.fontPipeline);

        state.resolvedFont = font;
        state.resolvedFontSize = input.fontSize > 0.f ? input.fontSize : 18.f;
        state.leftContentInset = input.showSearchIcon ? 32.f : input.textTransform.position.x;
        state.rightContentInset = input.showClearButton ? 30.f : input.clipInset;

        if (glowMesh.id() != 0 && glowPipe.id() != 0) {
            state.glowTransform = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.position = glm::vec2(-input.glowMargin), .positionZ = 0u,
                                              .scale = input.size + glm::vec2(2.f * input.glowMargin)})
                .add<Component::Transform2DGpu>();
            state.glowMesh = w.entity().set(flecs::Parent{state.glowTransform})
                .set(Component::Mesh2D{
                    .mesh = glowMesh, .pipeline = glowPipe,
                    .color = input.focused ? input.mesh2Color : glm::vec4(input.mesh2Color.r, input.mesh2Color.g, input.mesh2Color.b, 0.f),
                    .params = input.mesh2Param
                });
        }

        if (mesh.id() != 0 && bodyPipe.id() != 0) {
            state.bodyTransform = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.positionZ = 1u, .scale = input.size})
                .add<Component::Transform2DGpu>();
            state.bodyMesh = w.entity().set(flecs::Parent{state.bodyTransform})
                .set(Component::Mesh2D{
                    .mesh = mesh, .pipeline = bodyPipe, .texture = input.texture,
                    .color = input.color, .uvRect = input.uvRect, .params = input.meshParams
                });
        }

        // Optional leading search magnifier icon
        if (input.showSearchIcon && mesh.id() != 0) {
            const flecs::entity iconPipe = UI::Style::resolveSurfacePipeline(w, {}, 0.7f);
            if (iconPipe.id() != 0) {
                const float iconS = 16.f;
                state.searchIconTransform = w.entity().set(flecs::Parent{e})
                    .set<Component::Transform2D>({.position = {10.f, (input.size.y - iconS) * 0.5f},
                                                  .positionZ = 2u, .scale = {iconS, iconS}})
                    .add<Component::Transform2DGpu>();
                w.entity().set(flecs::Parent{state.searchIconTransform})
                    .set(Component::Mesh2D{
                        .mesh = mesh, .pipeline = iconPipe, .color = input.placeholderColor,
                        .params = glm::vec4(0.f, 2.0f, 0.f, static_cast<float>(UI::ShapeKind::Search) * 4.f)
                    });
            }
        }

        // Optional trailing clear ('X') button
        if (input.showClearButton && mesh.id() != 0) {
            const flecs::entity iconPipe = UI::Style::resolveSurfacePipeline(w, {}, 0.7f);
            const float btnS = 20.f;
            state.clearBtnTransform = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.position = {input.size.x - btnS - 6.f, (input.size.y - btnS) * 0.5f},
                                              .positionZ = 3u})
                .add<Component::Transform2DGpu>();
            auto iconT = w.entity().set(flecs::Parent{state.clearBtnTransform})
                .set<Component::Transform2D>({.scale = {btnS, btnS}})
                .add<Component::Transform2DGpu>();
            if (iconPipe.id() != 0) {
                state.clearBtnMesh = w.entity().set(flecs::Parent{iconT})
                    .set(Component::Mesh2D{
                        .mesh = mesh, .pipeline = iconPipe,
                        .color = input.text.empty() ? glm::vec4(0.f) : input.placeholderColor,
                        .params = glm::vec4(0.f, 2.0f, 0.f, static_cast<float>(UI::ShapeKind::Cross) * 4.f)
                    });
            }
            state.clearBtnHit = w.entity().set(flecs::Parent{state.clearBtnTransform})
                .set<Component::ClickBox2D>({.size = {btnS, btnS}, .enabled = input.enabled && !input.text.empty()});
        }

        state.hit = w.entity().set(flecs::Parent{e})
            .set<Component::ClickBox2D>({.size = input.size, .enabled = input.enabled, .blockPointer = true});

        glm::vec2 clipPosition = transform.position;
        glm::vec2 clipScale = transform.scale;
        if (const auto* world2D = e.try_get<Component::WorldTransform2D>()) {
            clipPosition = world2D->position;
            clipScale = world2D->scale;
        }
        state.appliedClip = Component::Clip2D{
            clipPosition + glm::vec2(state.leftContentInset - 2.f, input.clipInset) * clipScale,
            glm::max(glm::vec2(input.size.x - (state.leftContentInset - 2.f) - state.rightContentInset,
                               input.size.y - 2.f * input.clipInset), glm::vec2(0.f)) * clipScale,
            Component::Clip2DMode::Intersect
        };
        state.clip = w.entity().set(flecs::Parent{e}).set<Component::Clip2D>(state.appliedClip);

        Component::Transform2D tt = input.textTransform;
        tt.position.x = state.leftContentInset;
        if (tt.positionZ == 0u) tt.positionZ = 2u;
        state.textTransform = w.entity().set(flecs::Parent{state.clip}).set(tt).add<Component::Transform2DGpu>();

        state.appliedText = input.displayText();
        state.appliedTextColor = activeTextColor(input, state);
        if (font.id() != 0 && fontPipe.id() != 0) {
            state.textLeaf = w.entity().set(flecs::Parent{state.textTransform})
                .set(Component::Text2D{
                    .text = state.appliedText, .font = font, .pipeline = fontPipe,
                    .color = state.appliedTextColor, .size = state.resolvedFontSize,
                    .lineSpacing = input.lineSpacing > 0.f ? input.lineSpacing : 1.f,
                    .align = Lu::TextAlign::Left
                });
        }
        state.appliedFocused = input.focused;

        applyBodyAndGlow(w, input, state);
        e.set<Component::UIRect>({input.size});
    }
} // namespace UITextInputDetail

struct UITextInput {
    explicit UITextInput(flecs::world& world) {
        world.component<Component::UITextInput>();
        world.component<Component::UITextInputState>();
        world.import<ClickBox2D>();

        world.observer<Component::UITextInput, const Component::Transform2D>()
            .event(flecs::OnSet)
            .each([](flecs::entity e, Component::UITextInput& input, const Component::Transform2D& transform) {
                Component::UITextInputState state;
                if (auto* prev = e.try_get_mut<Component::UITextInputState>()) {
                    UITextInputDetail::destroyParts(*prev);
                }
                UITextInputDetail::buildParts(e, input, transform, state);
                e.set<Component::UITextInputState>(state);
            });

        world.observer<const Component::UITextInput>()
            .event(flecs::OnRemove)
            .each([](flecs::entity e, const Component::UITextInput&) {
                if (auto* state = e.try_get_mut<Component::UITextInputState>()) {
                    UITextInputDetail::destroyParts(*state);
                }
                e.remove<Component::UITextInputState>();
            });

        world.system<const Component::WorldTransform2D, Component::UITextInput,
                     Component::UITextInputState, const Component::InputState>("UITextInput update")
            .each([](flecs::iter& it, size_t row, const Component::WorldTransform2D& world2D,
                     Component::UITextInput& input, Component::UITextInputState& state,
                     const Component::InputState& keys) {
                const flecs::entity e = it.entity(row);
                flecs::world w = e.world();
                using Component::ClickBox2DClicked;

                const bool clicked = state.hit.id() != 0 && state.hit.is_alive() && state.hit.has<ClickBox2DClicked>();
                const bool clearClicked = state.clearBtnHit.id() != 0 && state.clearBtnHit.is_alive() &&
                                          state.clearBtnHit.has<ClickBox2DClicked>();

                bool restartBlink = false;
                bool textChanged = false;

                if (clearClicked && input.enabled) {
                    if (!input.text.empty()) {
                        input.text.clear();
                        input.cursor = 0;
                        textChanged = true;
                        restartBlink = true;
                    }
                }

                // ---- focus ----
                bool wantFocus = input.focused;
                if (!input.enabled) wantFocus = false;
                if (clicked && input.enabled) {
                    wantFocus = true;
                    restartBlink = true;
                    // Exact click-to-place caret using FontPackage::measureText / hitTestTextCaret
                    const glm::vec2 local = glm::vec2(glm::inverse(world2D.getMatrix()) *
                        glm::vec4(keys.getCursorPosition(), 0.f, 1.f));
                    const float localX = (local.x - state.leftContentInset) + state.horizontalScroll;
                    const std::string visible = input.maskedText();
                    const size_t hitOffset = Core::GetAssetManager().hitTestTextCaret(
                        state.resolvedFont, visible, state.resolvedFontSize, localX);
                    if (input.maskChar == '\0') {
                        input.cursor = std::min(hitOffset, input.text.size());
                    } else {
                        size_t bytePos = 0;
                        for (size_t k = 0; k < hitOffset && bytePos < input.text.size(); ++k) {
                            bytePos = UITextInputDetail::nextBoundary(input.text, bytePos);
                        }
                        input.cursor = bytePos;
                    }
                } else if (wantFocus && keys.wasMouseButtonPressedThisFrame(MouseButton::mouseLeft) && !clearClicked) {
                    wantFocus = false;
                }
                if (wantFocus && keys.wasKeyPressedThisFrame(KeyCode::keyEsc)) {
                    wantFocus = false;
                }

                // Sync with UIFocusContext
                if (auto* focusCtx = w.try_get_mut<Component::UIFocusContext>()) {
                    if (focusCtx->navigatedByKeyboard && focusCtx->focused == e && input.enabled) {
                        wantFocus = true;
                    } else if (focusCtx->focused.id() != 0 && focusCtx->focused != e && wantFocus && !clicked) {
                        wantFocus = false;
                    }
                }

                const bool gainedFocus = wantFocus && !input.focused;
                const bool lostFocus = !wantFocus && input.focused;
                input.focused = wantFocus;
                if (gainedFocus) {
                    input.blinkTimer = 0.f;
                    input.caretVisible = true;
                    if (auto* ictx = w.try_get_mut<Component::UIInputContext>()) {
                        ictx->focusedEntity = e;
                    }
                    if (input.onFocus) input.onFocus(e);
                } else if (lostFocus) {
                    if (auto* ictx = w.try_get_mut<Component::UIInputContext>()) {
                        if (ictx->focusedEntity == e) ictx->focusedEntity = flecs::entity{};
                    }
                    if (input.onBlur) input.onBlur(e);
                }

                // ---- editing while focused ----
                if (input.focused) {
                    if (auto* ictx = w.try_get_mut<Component::UIInputContext>()) {
                        ictx->keyboardCapturedThisFrame = true;
                        ictx->keyboardCapturedByUI = true;
                    }
                    input.cursor = std::min(input.cursor, input.text.size());

                    const bool ctrl = keys.isCtrlDown();
                    if (ctrl && keys.wasKeyPressedThisFrame(KeyCode::keyC)) {
                        if (input.maskChar == '\0') Core::setClipboardText(input.text);
                    } else if (ctrl && keys.wasKeyPressedThisFrame(KeyCode::keyX)) {
                        if (input.maskChar == '\0') Core::setClipboardText(input.text);
                        if (!input.text.empty()) {
                            input.text.clear();
                            input.cursor = 0;
                            textChanged = true;
                            restartBlink = true;
                        }
                    } else if (ctrl && keys.wasKeyPressedThisFrame(KeyCode::keyV)) {
                        const std::string pasted = Core::getClipboardText();
                        if (!pasted.empty() && UITextInputDetail::insertUtf8(input, pasted)) {
                            textChanged = true;
                            restartBlink = true;
                        }
                    } else if (ctrl && keys.wasKeyPressedThisFrame(KeyCode::keyA)) {
                        input.cursor = input.text.size();
                        restartBlink = true;
                    } else if (!ctrl && !keys.typedText.empty()) {
                        if (UITextInputDetail::insertUtf8(input, keys.typedText)) {
                            textChanged = true;
                            restartBlink = true;
                        }
                    }

                    if (keys.wasKeyPressedOrRepeatedThisFrame(KeyCode::keyBackspace) && input.cursor > 0) {
                        const size_t prev = UITextInputDetail::previousBoundary(input.text, input.cursor);
                        input.text.erase(prev, input.cursor - prev);
                        input.cursor = prev;
                        textChanged = true;
                        restartBlink = true;
                    }
                    if (keys.wasKeyPressedOrRepeatedThisFrame(KeyCode::keyDelete) && input.cursor < input.text.size()) {
                        const size_t next = UITextInputDetail::nextBoundary(input.text, input.cursor);
                        input.text.erase(input.cursor, next - input.cursor);
                        textChanged = true;
                        restartBlink = true;
                    }
                    if (keys.wasKeyPressedOrRepeatedThisFrame(KeyCode::keyLeft) && input.cursor > 0) {
                        input.cursor = UITextInputDetail::previousBoundary(input.text, input.cursor);
                        restartBlink = true;
                    }
                    if (keys.wasKeyPressedOrRepeatedThisFrame(KeyCode::keyRight) && input.cursor < input.text.size()) {
                        input.cursor = UITextInputDetail::nextBoundary(input.text, input.cursor);
                        restartBlink = true;
                    }
                    if (keys.wasKeyPressedThisFrame(KeyCode::keyHome)) { input.cursor = 0; restartBlink = true; }
                    if (keys.wasKeyPressedThisFrame(KeyCode::keyEnd))  { input.cursor = input.text.size(); restartBlink = true; }

                    if (restartBlink) {
                        input.blinkTimer = 0.f;
                        input.caretVisible = true;
                    } else if (input.blinkInterval > 0.f) {
                        input.blinkTimer += std::clamp(it.delta_time(), 0.f, 0.1f);
                        if (input.blinkTimer >= input.blinkInterval) {
                            input.blinkTimer -= input.blinkInterval;
                            input.caretVisible = !input.caretVisible;
                        }
                    }

                    if (keys.wasKeyPressedThisFrame(KeyCode::keyEnter) && input.onSubmit) {
                        input.onSubmit(e, input.text);
                    }
                }

                if (textChanged && input.onChanged) input.onChanged(e, input.text);

                // ---- Horizontal text scrolling so caret stays inside visible field ----
                const float visibleW = std::max(8.f, input.size.x - state.leftContentInset - state.rightContentInset - 4.f);
                if (input.focused) {
                    const std::string beforeCaret = input.maskChar == '\0'
                        ? input.text.substr(0, std::min(input.cursor, input.text.size()))
                        : std::string(UITextInputDetail::characterCount(input.text.substr(0, std::min(input.cursor, input.text.size()))), input.maskChar);
                    const float caretX = Core::GetAssetManager().measureText(
                        state.resolvedFont, beforeCaret, state.resolvedFontSize, 1.f, 0.f).size.x;
                    if (caretX - state.horizontalScroll > visibleW) {
                        state.horizontalScroll = caretX - visibleW;
                    } else if (caretX < state.horizontalScroll) {
                        state.horizontalScroll = caretX;
                    }
                } else {
                    state.horizontalScroll = 0.f;
                }

                if (state.textTransform.id() != 0 && state.textTransform.is_alive()) {
                    const float targetX = state.leftContentInset - state.horizontalScroll;
                    auto tt = state.textTransform.get<Component::Transform2D>();
                    if (std::fabs(tt.position.x - targetX) > 0.1f) {
                        tt.position.x = targetX;
                        state.textTransform.set<Component::Transform2D>(tt);
                    }
                }

                // ---- Clear button visibility ----
                if (state.clearBtnHit.id() != 0 && state.clearBtnHit.is_alive()) {
                    const bool showClear = input.enabled && !input.text.empty();
                    if (auto* hb = state.clearBtnHit.try_get_mut<Component::ClickBox2D>()) {
                        hb->enabled = showClear;
                    }
                    if (state.clearBtnMesh.id() != 0 && state.clearBtnMesh.is_alive()) {
                        auto cm = state.clearBtnMesh.get<Component::Mesh2D>();
                        const glm::vec4 c = showClear ? input.placeholderColor : glm::vec4(0.f);
                        if (cm.color != c) {
                            cm.color = c;
                            state.clearBtnMesh.set<Component::Mesh2D>(cm);
                        }
                    }
                }

                // ---- Sync text leaf ----
                const std::string shown = input.displayText();
                const glm::vec4 tc = UITextInputDetail::activeTextColor(input, state);
                if (state.textLeaf.id() != 0 && state.textLeaf.is_alive() &&
                    (shown != state.appliedText || tc != state.appliedTextColor)) {
                    state.appliedText = shown;
                    state.appliedTextColor = tc;
                    auto t = state.textLeaf.get<Component::Text2D>();
                    t.text = shown;
                    t.color = tc;
                    state.textLeaf.set<Component::Text2D>(t);
                }

                // ---- Sync body / glow on focus change ----
                if (input.focused != state.appliedFocused) {
                    state.appliedFocused = input.focused;
                    UITextInputDetail::applyBodyAndGlow(w, input, state);
                }

                // ---- Keep Clip2D synced in world pixels ----
                const Component::Clip2D clip{
                    world2D.position + glm::vec2(state.leftContentInset - 2.f, input.clipInset) * world2D.scale,
                    glm::max(glm::vec2(input.size.x - (state.leftContentInset - 2.f) - state.rightContentInset,
                                       input.size.y - 2.f * input.clipInset), glm::vec2(0.f)) * world2D.scale,
                    Component::Clip2DMode::Intersect
                };
                if (state.clip.id() != 0 && state.clip.is_alive() &&
                    (clip.position != state.appliedClip.position || clip.size != state.appliedClip.size)) {
                    state.appliedClip = clip;
                    state.clip.set<Component::Clip2D>(clip);
                }
            });
    }
};

} // namespace Module
} // namespace Lu
