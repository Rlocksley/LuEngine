#pragma once

#include <algorithm>
#include <cmath>

#include "UITextInput.hpp"
#include "ClickBox2D.hpp"
#include "component/Clip2D.hpp"
#include "component/Transform2D.hpp"
#include "component/Transform2DGpu.hpp"
#include "component/Mesh2D.hpp"
#include "component/Text2D.hpp"
#include "component/InputState.hpp"

namespace Lu {
namespace Module {

namespace Detail {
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

    inline Component::Text2D makeText(const Component::UITextInput& input, const std::string& shown) {
        return Component::Text2D{
            .text=shown, .font=input.font, .pipeline=input.fontPipeline,
            .color=input.textColor, .size=input.fontSize,
            .lineSpacing=input.lineSpacing, .align=Lu::TextAlign::Left
        };
    }

    inline Component::Mesh2D makeBody(const Component::UITextInput& input, bool focused) {
        const bool useFocused = focused && input.focusedColor.a > 0.f;
        return Component::Mesh2D{
            .mesh=input.mesh, .pipeline=input.meshPipeline, .texture=input.texture,
            .color=useFocused ? input.focusedColor : input.color,
            .uvRect=input.uvRect, .params=input.meshParams
        };
    }

    inline Component::Mesh2D makeGlow(const Component::UITextInput& input, bool focused) {
        glm::vec4 color = input.mesh2Color;
        if (!focused) color.a = 0.f;
        return Component::Mesh2D{
            .mesh=input.mesh2, .pipeline=input.meshPipeline2, .color=color, .params=input.mesh2Param
        };
    }
}

// UITextInput owns its render and hit-test children (see Component::UITextInput).
struct UITextInput {
    explicit UITextInput(flecs::world& world) {
        world.component<Component::UITextInput>();
        world.component<Component::UITextInputState>();
        world.import<ClickBox2D>();

        world.observer<Component::UITextInput, const Component::Transform2D>()
            .event(flecs::OnSet)
            .each([](flecs::entity e, Component::UITextInput& input, const Component::Transform2D& transform) {
                e.children([](flecs::entity child) { child.destruct(); });
                flecs::world w = e.world();

                input.cursor = std::min(input.cursor, input.text.size());
                if (input.maxCharacters > 0 && Detail::characterCount(input.text) > input.maxCharacters) {
                    // Cut the text to the maximum (on a character boundary).
                    size_t pos = 0;
                    for (size_t n = 0; n < input.maxCharacters; ++n) pos = Detail::nextBoundary(input.text, pos);
                    input.text.resize(pos);
                    input.cursor = std::min(input.cursor, input.text.size());
                }

                Component::UITextInputState state;

                // "Background background": optional larger layer for a light surrounding while the field has the focus.
                if (input.mesh2.id() != 0 && input.meshPipeline2.id() != 0) {
                    auto glow = w.entity().set(flecs::Parent{e})
                        .set<Component::Transform2D>({.position=glm::vec2(-input.glowMargin), .positionZ=0,
                                                      .scale=input.size + glm::vec2(2.f * input.glowMargin)})
                        .add<Component::Transform2DGpu>();
                    state.glowMesh = w.entity().set(flecs::Parent{glow}).set(Detail::makeGlow(input, input.focused));
                }

                // Body.
                auto body = w.entity().set(flecs::Parent{e})
                    .set<Component::Transform2D>({.positionZ=1, .scale=input.size})
                    .add<Component::Transform2DGpu>();
                state.bodyMesh = w.entity().set(flecs::Parent{body}).set(Detail::makeBody(input, input.focused));

                // Hit box: a click on it gives the keyboard focus.
                state.hit = w.entity().set(flecs::Parent{e})
                    .set<Component::ClickBox2D>({.size=input.size, .enabled=input.enabled});

                // Clip + text. The clip rectangle lives in world pixels and is kept up to date by "UITextInput update".
                glm::vec2 clipPosition = transform.position;
                glm::vec2 clipScale = transform.scale;
                if (const auto* world2D = e.try_get<Component::WorldTransform2D>()) {
                    clipPosition = world2D->position;
                    clipScale = world2D->scale;
                }
                state.appliedClip = Component::Clip2D{
                    clipPosition + glm::vec2(input.clipInset) * clipScale,
                    glm::max(input.size - glm::vec2(2.f * input.clipInset), glm::vec2(0.f)) * clipScale};
                state.clip = w.entity().set(flecs::Parent{e}).set<Component::Clip2D>(state.appliedClip);

                auto textTransform = w.entity().set(flecs::Parent{state.clip})
                    .set(input.textTransform).add<Component::Transform2DGpu>();
                state.appliedText = input.displayText();
                state.textLeaf = w.entity().set(flecs::Parent{textTransform})
                    .set(Detail::makeText(input, state.appliedText));
                state.appliedFocused = input.focused;

                e.set<Component::UITextInputState>(state);
            });

        // Editing, focus, blinking. Runs after "Update ClickBox2D" (which runs in PostUpdate of the previous frame,
        // exactly like the UIButton systems that read the ClickBox2D tags).
        world.system<const Component::WorldTransform2D, Component::UITextInput,
                     Component::UITextInputState, const Component::InputState>("UITextInput update")
            .each([](flecs::iter& it, size_t row, const Component::WorldTransform2D& world2D,
                     Component::UITextInput& input, Component::UITextInputState& state,
                     const Component::InputState& keys) {
                const flecs::entity e = it.entity(row);
                using Component::ClickBox2DClicked;

                const auto* box = state.hit.id() ? state.hit.try_get<Component::ClickBox2D>() : nullptr;
                const bool clicked = state.hit.id() && state.hit.is_alive() && state.hit.has<ClickBox2DClicked>();

                bool restartBlink = false;
                bool textChanged = false;

                // --- focus ---------------------------------------------------------------------------------------
                bool wantFocus = input.focused;
                if (!input.enabled) wantFocus = false;
                else if (clicked) {
                    if (!input.focused) restartBlink = true;
                    wantFocus = true;
                    input.cursor = input.text.size();     // a click puts the caret at the end of the text
                    restartBlink = true;
                } else if (input.focused && keys.wasMouseButtonPressedThisFrame(MouseButton::mouseLeft) &&
                           !(box && box->hovered)) {
                    wantFocus = false;                    // clicked somewhere else
                }
                if (input.focused && keys.wasKeyPressedThisFrame(KeyCode::keyEsc)) wantFocus = false;

                // --- keyboard (only with the focus) ------------------------------------------------------------
                if (input.focused && wantFocus) {
                    input.cursor = std::min(input.cursor, input.text.size());

                    // Typed characters (control characters are dropped).
                    if (!keys.typedText.empty()) {
                        std::string accepted;
                        size_t count = Detail::characterCount(input.text);
                        for (size_t i = 0; i < keys.typedText.size();) {
                            const size_t next = Detail::nextBoundary(keys.typedText, i);
                            const unsigned char first = static_cast<unsigned char>(keys.typedText[i]);
                            const bool control = first < 0x20 || first == 0x7F;
                            if (!control && (input.maxCharacters == 0 || count < input.maxCharacters)) {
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

                    if (keys.wasKeyPressedOrRepeatedThisFrame(KeyCode::keyBackspace) && input.cursor > 0) {
                        const size_t from = Detail::previousBoundary(input.text, input.cursor);
                        input.text.erase(from, input.cursor - from);
                        input.cursor = from;
                        textChanged = true;
                    }
                    if (keys.wasKeyPressedOrRepeatedThisFrame(KeyCode::keyDelete) && input.cursor < input.text.size()) {
                        const size_t to = Detail::nextBoundary(input.text, input.cursor);
                        input.text.erase(input.cursor, to - input.cursor);
                        textChanged = true;
                    }
                    if (keys.wasKeyPressedOrRepeatedThisFrame(KeyCode::keyLeft)) {
                        input.cursor = Detail::previousBoundary(input.text, input.cursor);
                        restartBlink = true;
                    }
                    if (keys.wasKeyPressedOrRepeatedThisFrame(KeyCode::keyRight)) {
                        input.cursor = Detail::nextBoundary(input.text, input.cursor);
                        restartBlink = true;
                    }
                    if (keys.wasKeyPressedOrRepeatedThisFrame(KeyCode::keyHome)) {
                        input.cursor = 0;
                        restartBlink = true;
                    }
                    if (keys.wasKeyPressedOrRepeatedThisFrame(KeyCode::keyEnd)) {
                        input.cursor = input.text.size();
                        restartBlink = true;
                    }
                    if (keys.wasKeyPressedThisFrame(KeyCode::keyEnter) && input.onSubmit) input.onSubmit(e, input.text);
                    if (textChanged) restartBlink = true;
                }

                // --- focus changes ---------------------------------------------------------------------------
                const bool focusChanged = wantFocus != input.focused;
                input.focused = wantFocus;
                if (focusChanged) {
                    restartBlink = true;
                    if (input.focused && input.onFocus) input.onFocus(e);
                    if (!input.focused && input.onBlur) input.onBlur(e);
                }
                if (textChanged && input.onChanged) input.onChanged(e, input.text);

                // --- blinking ------------------------------------------------------------------------------------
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

                // --- apply to the children (only what changed) -----------------------------------------------
                const std::string shown = input.displayText();
                if (shown != state.appliedText && state.textLeaf.is_alive()) {
                    state.appliedText = shown;
                    state.textLeaf.set<Component::Text2D>(Detail::makeText(input, shown));
                }
                if (input.focused != state.appliedFocused) {
                    state.appliedFocused = input.focused;
                    if (state.glowMesh.id() && state.glowMesh.is_alive())
                        state.glowMesh.set<Component::Mesh2D>(Detail::makeGlow(input, input.focused));
                    if (input.focusedColor.a > 0.f && state.bodyMesh.is_alive())
                        state.bodyMesh.set<Component::Mesh2D>(Detail::makeBody(input, input.focused));
                }
                if (box && box->enabled != input.enabled && state.hit.is_alive()) {
                    auto updated = *box;
                    updated.enabled = input.enabled;
                    state.hit.set<Component::ClickBox2D>(updated);
                }

                // Clip2D lives in world pixels.
                const Component::Clip2D clip{
                    world2D.position + glm::vec2(input.clipInset) * world2D.scale,
                    glm::max(input.size - glm::vec2(2.f * input.clipInset), glm::vec2(0.f)) * world2D.scale};
                if (state.clip.is_alive() && (clip.position != state.appliedClip.position ||
                                              clip.size != state.appliedClip.size)) {
                    state.appliedClip = clip;
                    state.clip.set<Component::Clip2D>(clip);
                }
            });
    }
};

}
}
