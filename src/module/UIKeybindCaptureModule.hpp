#pragma once

#include "flecs.h"
#include "UIKeybindCapture.hpp"
#include "UIAnchor.hpp"
#include "ClickBox2DModule.hpp"
#include "AssetManager.hpp"
#include "component/Transform2D.hpp"
#include "component/Transform2DGpu.hpp"
#include "component/Mesh2D.hpp"
#include "component/Text2D.hpp"
#include "component/InputState.hpp"
#include <algorithm>

namespace Lu {
namespace Module {

namespace UIKeybindDetail {
    inline void destroyEntity(flecs::entity& e) {
        if (e.id() != 0 && e.is_alive()) e.destruct();
        e = flecs::entity{};
    }

    inline void destroyParts(Component::UIKeybindCaptureState& s) {
        destroyEntity(s.glowTransform); s.glowMesh = flecs::entity{};
        destroyEntity(s.bodyTransform); s.bodyMesh = flecs::entity{};
        destroyEntity(s.hit);
        destroyEntity(s.textTransform); s.textLeaf = flecs::entity{};
    }

    inline bool isModifierKey(const int key) {
        return key == GLFW_KEY_LEFT_SHIFT || key == GLFW_KEY_RIGHT_SHIFT ||
               key == GLFW_KEY_LEFT_CONTROL || key == GLFW_KEY_RIGHT_CONTROL ||
               key == GLFW_KEY_LEFT_ALT || key == GLFW_KEY_RIGHT_ALT ||
               key == GLFW_KEY_LEFT_SUPER || key == GLFW_KEY_RIGHT_SUPER;
    }

    inline void applyVisuals(flecs::world w, const Component::UIKeybindCapture& kb,
                             Component::UIKeybindCaptureState& state) {
        const auto* th = UI::Style::tryGetTheme(w);
        const Component::UIStateStyle st = th ? th->buttonSecondary : UI::Themes::ArcaneObsidian().buttonSecondary;
        const glm::vec4 danger = th ? th->danger : glm::vec4(0.88f, 0.22f, 0.28f, 1.f);

        Component::UISurface surf = !kb.enabled ? st.disabled
            : kb.listening ? st.focused
            : st.idle;
        if (kb.conflict && !kb.listening) {
            surf.border = danger;
            surf.glow = glm::vec4(danger.r, danger.g, danger.b, 0.45f);
        }

        if (state.bodyMesh.id() != 0 && state.bodyMesh.is_alive()) {
            auto m = state.bodyMesh.get<Component::Mesh2D>();
            m.color = surf.fill;
            m.params = UI::Style::encodeSurfaceParams(surf);
            m.extra = surf.border;
            state.bodyMesh.set<Component::Mesh2D>(m);
        }
        if (state.glowMesh.id() != 0 && state.glowMesh.is_alive()) {
            auto gm = state.glowMesh.get<Component::Mesh2D>();
            gm.color = (kb.listening || kb.conflict) ? surf.glow : glm::vec4(0.f);
            gm.params = UI::Style::encodeSoftParams(surf);
            gm.extra = UI::Style::encodeSoftExtra(surf);
            state.glowMesh.set<Component::Mesh2D>(gm);
        }

        const std::string shown = kb.listening ? kb.listeningText : kb.binding.displayString();
        if (state.textLeaf.id() != 0 && state.textLeaf.is_alive() && shown != state.appliedText) {
            auto tx = state.textLeaf.get<Component::Text2D>();
            tx.text = shown;
            tx.color = kb.conflict ? danger : (kb.enabled ? st.textColor : st.textDisabledColor);
            state.textLeaf.set<Component::Text2D>(tx);
            state.appliedText = shown;
        }
        state.appliedListening = kb.listening;
        state.appliedConflict = kb.conflict;
    }

    inline void buildParts(flecs::entity e, const Component::UIKeybindCapture& kb,
                           Component::UIKeybindCaptureState& state) {
        flecs::world w = e.world();
        const flecs::entity quad = UI::Style::resolveMesh(w, {});
        const flecs::entity crispPipe = UI::Style::resolveSurfacePipeline(w, {}, 1.0f);
        const flecs::entity softPipe = UI::Style::resolveSoftPipeline(w, {});
        const flecs::entity font = UI::Style::resolveFont(w, {});
        const flecs::entity fontPipe = UI::Style::resolveFontPipeline(w, {});

        if (quad.id() != 0 && softPipe.id() != 0) {
            const float margin = 12.f;
            state.glowTransform = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.position = glm::vec2(-margin), .positionZ = 0u,
                                              .scale = kb.size + glm::vec2(2.f * margin)})
                .add<Component::Transform2DGpu>();
            state.glowMesh = w.entity().set(flecs::Parent{state.glowTransform})
                .set(Component::Mesh2D{.mesh = quad, .pipeline = softPipe, .color = glm::vec4(0.f)});
        }

        if (quad.id() != 0 && crispPipe.id() != 0) {
            state.bodyTransform = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.positionZ = 1u, .scale = kb.size})
                .add<Component::Transform2DGpu>();
            state.bodyMesh = w.entity().set(flecs::Parent{state.bodyTransform})
                .set(Component::Mesh2D{.mesh = quad, .pipeline = crispPipe});
        }

        state.hit = w.entity().set(flecs::Parent{e})
            .set<Component::ClickBox2D>({.size = kb.size, .enabled = kb.enabled, .blockPointer = true});

        if (font.id() != 0 && fontPipe.id() != 0) {
            const std::string shown = kb.listening ? kb.listeningText : kb.binding.displayString();
            const auto metrics = Core::GetAssetManager().measureText(font, shown, kb.fontSize, 1.f, 0.f);
            state.textTransform = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.position = {kb.size.x * 0.5f, std::max(0.f, (kb.size.y - metrics.size.y) * 0.5f)},
                                              .positionZ = 3u})
                .add<Component::Transform2DGpu>();
            state.textLeaf = w.entity().set(flecs::Parent{state.textTransform})
                .set(Component::Text2D{
                    .text = shown, .font = font, .pipeline = fontPipe,
                    .color = {0.92f, 0.95f, 0.98f, 1.f}, .size = kb.fontSize, .align = Lu::TextAlign::Center
                });
            state.appliedText = shown;
        }

        applyVisuals(w, kb, state);
        e.set<Component::UIRect>({kb.size});
    }
} // namespace UIKeybindDetail

struct UIKeybindCapture {
    explicit UIKeybindCapture(flecs::world& world) {
        world.component<Component::UIKeybindCapture>();
        world.component<Component::UIKeybindCaptureState>();
        world.import<ClickBox2D>();

        world.observer<const Component::UIKeybindCapture>()
            .with<Component::Transform2D>().filter()
            .event(flecs::OnSet)
            .each([](flecs::entity e, const Component::UIKeybindCapture& kb) {
                Component::UIKeybindCaptureState state;
                if (auto* prev = e.try_get_mut<Component::UIKeybindCaptureState>()) {
                    UIKeybindDetail::destroyParts(*prev);
                }
                UIKeybindDetail::buildParts(e, kb, state);
                e.set<Component::UIKeybindCaptureState>(state);
            });

        world.observer<const Component::Transform2D>()
            .with<Component::UIKeybindCapture>().filter()
            .without<Component::UIKeybindCaptureState>()
            .event(flecs::OnAdd)
            .each([](flecs::entity e, const Component::Transform2D&) {
                if (const auto* kb = e.try_get<Component::UIKeybindCapture>()) {
                    Component::UIKeybindCaptureState state;
                    UIKeybindDetail::buildParts(e, *kb, state);
                    e.set<Component::UIKeybindCaptureState>(state);
                }
            });

        world.observer<const Component::UIKeybindCapture>()
            .event(flecs::OnRemove)
            .each([](flecs::entity e, const Component::UIKeybindCapture&) {
                if (auto* state = e.try_get_mut<Component::UIKeybindCaptureState>()) {
                    UIKeybindDetail::destroyParts(*state);
                }
                e.remove<Component::UIKeybindCaptureState>();
            });

        world.system<Component::UIKeybindCapture, Component::UIKeybindCaptureState, const Component::InputState>("UIKeybindCapture update")
            .each([](flecs::iter& it, size_t row, Component::UIKeybindCapture& kb,
                     Component::UIKeybindCaptureState& state, const Component::InputState& input) {
                const flecs::entity e = it.entity(row);
                flecs::world w = e.world();

                const bool clicked = state.hit.id() != 0 && state.hit.is_alive() &&
                                     state.hit.has<Component::ClickBox2DClicked>();

                if (clicked && kb.enabled && !kb.listening) {
                    kb.listening = true;
                    state.skipFirstMouseRelease = true;
                    UIKeybindDetail::applyVisuals(w, kb, state);
                    return;
                }

                if (kb.listening) {
                    if (auto* ictx = w.try_get_mut<Component::UIInputContext>()) {
                        ictx->keyboardCapturedThisFrame = true;
                        ictx->keyboardCapturedByUI = true;
                    }

                    if (input.wasKeyPressedThisFrame(KeyCode::keyEsc)) {
                        kb.listening = false;
                        UIKeybindDetail::applyVisuals(w, kb, state);
                        return;
                    }

                    if (input.wasKeyPressedThisFrame(KeyCode::keyBackspace) ||
                        input.wasKeyPressedThisFrame(KeyCode::keyDelete)) {
                        kb.binding.clear();
                        kb.conflict = false;
                        kb.listening = false;
                        if (kb.onBound) kb.onBound(e, kb.binding);
                        UIKeybindDetail::applyVisuals(w, kb, state);
                        return;
                    }

                    const Component::UIMouseModifiers mods{input.isShiftDown(), input.isCtrlDown(), input.isAltDown()};
                    bool captured = false;
                    Component::UIKeybind nextBind{};

                    for (int k = GLFW_KEY_SPACE; k <= GLFW_KEY_LAST; ++k) {
                        if (UIKeybindDetail::isModifierKey(k)) continue;
                        if (input.wasRawKeyPressedThisFrame(k)) {
                            nextBind = Component::UIKeybind{k, -1, mods};
                            captured = true;
                            break;
                        }
                    }

                    if (!captured && kb.allowMouseBind && !state.skipFirstMouseRelease) {
                        for (int b = 0; b <= GLFW_MOUSE_BUTTON_LAST; ++b) {
                            if (input.wasRawMousePressedThisFrame(b)) {
                                nextBind = Component::UIKeybind{-1, b, mods};
                                captured = true;
                                break;
                            }
                        }
                    }
                    state.skipFirstMouseRelease = false;

                    if (captured) {
                        kb.binding = nextBind;
                        kb.conflict = kb.onConflict ? kb.onConflict(e, kb.binding) : false;
                        kb.listening = false;
                        if (kb.onBound) kb.onBound(e, kb.binding);
                        UIKeybindDetail::applyVisuals(w, kb, state);
                    }
                } else if (kb.listening != state.appliedListening || kb.conflict != state.appliedConflict) {
                    UIKeybindDetail::applyVisuals(w, kb, state);
                }
            });
    }
};

} // namespace Module
} // namespace Lu
