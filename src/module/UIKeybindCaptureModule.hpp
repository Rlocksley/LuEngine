#pragma once

#include "flecs.h"
#include "UIKeybindCapture.hpp"
#include "ClickBox2D.hpp"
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

    inline bool isModifierKey(const int k) {
        return k == GLFW_KEY_LEFT_SHIFT || k == GLFW_KEY_RIGHT_SHIFT ||
               k == GLFW_KEY_LEFT_CONTROL || k == GLFW_KEY_RIGHT_CONTROL ||
               k == GLFW_KEY_LEFT_ALT || k == GLFW_KEY_RIGHT_ALT ||
               k == GLFW_KEY_LEFT_SUPER || k == GLFW_KEY_RIGHT_SUPER;
    }

    inline void buildParts(flecs::entity e, const Component::UIKeybindCapture& kb,
                           Component::UIKeybindCaptureState& state) {
        flecs::world w = e.world();
        const auto* th = UI::Style::tryGetTheme(w);
        state.appliedThemeVersion = th ? th->version : 0u;

        const flecs::entity quad = UI::Style::resolveMesh(w, {});
        const flecs::entity crispPipe = UI::Style::resolveSurfacePipeline(w, {}, 1.f);
        const flecs::entity softPipe = UI::Style::resolveSoftPipeline(w, {});
        const flecs::entity font = UI::Style::resolveFont(w, {});
        const flecs::entity fontPipe = UI::Style::resolveFontPipeline(w, {});

        const glm::vec4 accent = th ? th->accent : UI::srgb(0.24f, 0.76f, 0.98f, 1.f);
        const glm::vec4 danger = th ? th->danger : UI::srgb(0.92f, 0.28f, 0.32f, 1.f);

        Component::UISurface bodySurf = th ? th->slot.idle : Component::UISurface{};
        bodySurf.cornerRadius = 6.f;
        bodySurf.borderWidth = 1.5f;
        if (kb.listening) bodySurf.border = accent;
        else if (kb.conflict) bodySurf.border = danger;

        if (quad.id() != 0 && softPipe.id() != 0) {
            constexpr float gm = 10.f;
            Component::UISurface gSurf = bodySurf;
            gSurf.glowMargin = gm;
            gSurf.glowSoftness = 10.f;
            gSurf.pulseSpeed = kb.listening ? 1.4f : 0.f;
            state.glowTransform = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.position = glm::vec2(-gm), .positionZ = 0u, .scale = kb.size + glm::vec2(2.f * gm)})
                .add<Component::Transform2DGpu>();
            state.glowMesh = w.entity().set(flecs::Parent{state.glowTransform})
                .set(Component::Mesh2D{
                    .mesh = quad, .pipeline = softPipe,
                    .color = kb.listening ? glm::vec4(glm::vec3(accent), 0.55f)
                           : (kb.conflict ? glm::vec4(glm::vec3(danger), 0.45f) : glm::vec4(0.f)),
                    .params = UI::Style::encodeSoftParams(gSurf),
                    .extra = UI::Style::encodeSoftExtra(gSurf)
                });
        }

        if (quad.id() != 0 && crispPipe.id() != 0) {
            state.bodyTransform = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.positionZ = 1u, .scale = kb.size})
                .add<Component::Transform2DGpu>();
            state.bodyMesh = w.entity().set(flecs::Parent{state.bodyTransform})
                .set(Component::Mesh2D{
                    .mesh = quad, .pipeline = crispPipe,
                    .color = bodySurf.fill,
                    .params = UI::Style::encodeSurfaceParams(bodySurf),
                    .extra = bodySurf.border
                });
        }

        state.appliedLabel = kb.listening ? "Press any key..." : kb.binding.toString();
        state.appliedListening = kb.listening;
        state.appliedConflict = kb.conflict;

        if (font.id() != 0 && fontPipe.id() != 0) {
            state.textTransform = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.position = {kb.size.x * 0.5f, (kb.size.y - kb.fontSize) * 0.5f - 1.f}, .positionZ = 3u})
                .add<Component::Transform2DGpu>();
            state.textLeaf = w.entity().set(flecs::Parent{state.textTransform})
                .set(Component::Text2D{
                    .text = state.appliedLabel,
                    .font = font, .pipeline = fontPipe,
                    .color = kb.conflict ? danger : (th ? th->textPrimary : UI::srgb(0.93f, 0.96f, 0.99f, 1.f)),
                    .size = kb.fontSize, .lineSpacing = 1.0f, .align = Lu::TextAlign::Center
                });
        }

        state.hit = w.entity().set(flecs::Parent{e})
            .set<Component::ClickBox2D>({.size = kb.size, .enabled = kb.enabled});
        e.set<Component::UIRect>({kb.size});
    }
} // namespace UIKeybindDetail

struct UIKeybindCapture {
    explicit UIKeybindCapture(flecs::world& world) {
        world.component<Component::UIKeybindCapture>();
        world.component<Component::UIKeybindCaptureState>();
        world.component<Component::UIKeybindCaptureDirty>();

        world.observer<const Component::UIKeybindCapture>()
            .with<Component::Transform2D>().filter()
            .event(flecs::OnSet)
            .each([](flecs::entity e, const Component::UIKeybindCapture&) {
                e.add<Component::UIKeybindCaptureDirty>();
            });

        world.observer()
            .with<Component::UIKeybindCapture>().filter()
            .with<Component::Transform2D>()
            .event(flecs::OnAdd)
            .each([](flecs::entity e) {
                e.add<Component::UIKeybindCaptureDirty>();
            });

        world.system<const Component::UIKeybindCapture, const Component::Transform2D>("Build UIKeybindCapture")
            .with<Component::UIKeybindCaptureDirty>()
            .kind(flecs::PreUpdate)
            .immediate()
            .run([](flecs::iter& it) {
                struct Pending { flecs::entity e; Component::UIKeybindCapture kb; };
                std::vector<Pending> batch;
                while (it.next()) {
                    auto kbs = it.field<const Component::UIKeybindCapture>(0);
                    for (size_t i = 0; i < it.count(); ++i) {
                        batch.push_back({it.entity(i), kbs[i]});
                    }
                }
                for (auto& item : batch) {
                    if (!item.e.is_alive()) continue;
                    Component::UIKeybindCaptureState state;
                    if (auto* prev = item.e.try_get_mut<Component::UIKeybindCaptureState>()) {
                        UIKeybindDetail::destroyParts(*prev);
                    }
                    UIKeybindDetail::buildParts(item.e, item.kb, state);
                    item.e.set<Component::UIKeybindCaptureState>(state);
                    item.e.remove<Component::UIKeybindCaptureDirty>();
                }
            });

        world.observer<const Component::Transform2D, const Component::UIKeybindCapture>()
            .event(flecs::OnRemove)
            .each([](flecs::entity e, const Component::Transform2D&, const Component::UIKeybindCapture&) {
                if (auto* state = e.try_get_mut<Component::UIKeybindCaptureState>()) {
                    UIKeybindDetail::destroyParts(*state);
                }
                e.remove<Component::UIKeybindCaptureState>();
                e.remove<Component::UIKeybindCaptureDirty>();
            });

        world.system<Component::UIKeybindCapture, Component::UIKeybindCaptureState, const Component::InputState>("UIKeybindCapture Update")
            .each([](flecs::iter& it, size_t row, Component::UIKeybindCapture& kb,
                     Component::UIKeybindCaptureState& state, const Component::InputState& input) {
                flecs::entity e = it.entity(row);
                flecs::world w = e.world();
                auto* ctx = w.try_get_mut<Component::UIInputContext>();

                const bool clicked = state.hit.is_alive() && state.hit.has<Component::ClickBox2DClicked>();
                if (kb.enabled && clicked && !kb.listening) {
                    kb.listening = true;
                    state.ignoreClickThisFrame = true;
                }

                if (kb.listening) {
                    if (ctx) ctx->keyboardCapturedByUI = true;

                    if (state.ignoreClickThisFrame) {
                        state.ignoreClickThisFrame = false;
                    } else if (input.wasKeyPressedThisFrame(KeyCode::keyEsc)) {
                        kb.listening = false;
                        if (ctx) ctx->keyboardCapturedByUI = false;
                    } else if (input.wasKeyPressedThisFrame(KeyCode::keyBackspace) ||
                               input.wasKeyPressedThisFrame(KeyCode::keyDelete)) {
                        kb.binding = Component::UIKeyBinding{};
                        kb.conflict = false;
                        kb.listening = false;
                        if (ctx) ctx->keyboardCapturedByUI = false;
                        if (kb.onBound) kb.onBound(e, kb.binding);
                    } else {
                        const Component::UIMouseModifiers mods = ctx ? ctx->modifiers : Component::UIMouseModifiers{};
                        bool captured = false;
                        Component::UIKeyBinding next{};

                        for (int k = 32; k <= GLFW_KEY_LAST; ++k) {
                            if (UIKeybindDetail::isModifierKey(k)) continue;
                            if (input.keys[static_cast<size_t>(k)].pressedThisFrame) {
                                next = Component::UIKeyBinding{.key = k, .mouseButton = -1, .modifiers = mods};
                                captured = true;
                                break;
                            }
                        }
                        if (!captured) {
                            for (int b = 0; b <= GLFW_MOUSE_BUTTON_MIDDLE; ++b) {
                                if (input.mouseButtons[static_cast<size_t>(b)].pressedThisFrame) {
                                    next = Component::UIKeyBinding{.key = 0, .mouseButton = b, .modifiers = mods};
                                    captured = true;
                                    break;
                                }
                            }
                        }

                        if (captured) {
                            kb.binding = next;
                            kb.listening = false;
                            kb.conflict = kb.onConflict ? kb.onConflict(e, next) : false;
                            if (ctx) ctx->keyboardCapturedByUI = false;
                            if (kb.onBound) kb.onBound(e, next);
                        }
                    }
                }

                // Sync visuals with zero rebuilds
                const auto* th = UI::Style::tryGetTheme(w);
                const uint32_t themeVer = th ? th->version : 0u;
                const std::string label = kb.listening ? "Press any key..." : kb.binding.toString();
                if (label == state.appliedLabel && kb.listening == state.appliedListening &&
                    kb.conflict == state.appliedConflict && themeVer == state.appliedThemeVersion) {
                    return;
                }
                state.appliedLabel = label;
                state.appliedListening = kb.listening;
                state.appliedConflict = kb.conflict;
                state.appliedThemeVersion = themeVer;

                const glm::vec4 accent = th ? th->accent : UI::srgb(0.24f, 0.76f, 0.98f, 1.f);
                const glm::vec4 danger = th ? th->danger : UI::srgb(0.92f, 0.28f, 0.32f, 1.f);
                const glm::vec4 baseBorder = th ? th->slot.idle.border : UI::srgb(0.28f, 0.38f, 0.50f, 1.f);

                if (state.bodyMesh.is_alive()) {
                    if (const auto* cur = state.bodyMesh.try_get<Component::Mesh2D>()) {
                        Component::Mesh2D nm = *cur;
                        nm.extra = kb.listening ? accent : (kb.conflict ? danger : baseBorder);
                        state.bodyMesh.set<Component::Mesh2D>(nm);
                    }
                }
                if (state.glowMesh.is_alive()) {
                    if (const auto* cur = state.glowMesh.try_get<Component::Mesh2D>()) {
                        Component::Mesh2D ng = *cur;
                        ng.color = kb.listening ? glm::vec4(glm::vec3(accent), 0.55f)
                                 : (kb.conflict ? glm::vec4(glm::vec3(danger), 0.45f) : glm::vec4(0.f));
                        ng.extra.x = kb.listening ? 1.4f : 0.f;
                        state.glowMesh.set<Component::Mesh2D>(ng);
                    }
                }
                if (state.textLeaf.is_alive()) {
                    if (const auto* cur = state.textLeaf.try_get<Component::Text2D>()) {
                        Component::Text2D nt = *cur;
                        nt.text = label;
                        nt.color = kb.conflict ? danger : (kb.listening ? accent : (th ? th->textPrimary : UI::srgb(0.93f, 0.96f, 0.99f, 1.f)));
                        state.textLeaf.set<Component::Text2D>(nt);
                    }
                }
            });
    }
};

} // namespace Module
} // namespace Lu
