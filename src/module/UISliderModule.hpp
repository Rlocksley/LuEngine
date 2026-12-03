#pragma once

#include "flecs.h"
#include "UISlider.hpp"
#include "UIAnchor.hpp"
#include "UIFocus.hpp"
#include "ClickBox2DModule.hpp"
#include "component/Transform2D.hpp"
#include "component/Transform2DGpu.hpp"
#include "component/Mesh2D.hpp"
#include "component/Text2D.hpp"
#include "component/InputState.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace Lu {
namespace Module {

namespace UISliderDetail {
    inline void destroyEntity(flecs::entity& e) {
        if (e.id() != 0 && e.is_alive()) e.destruct();
        e = flecs::entity{};
    }

    inline void destroyParts(Component::UISliderState& s) {
        destroyEntity(s.hit);
        destroyEntity(s.trackTransform);    s.trackMesh = flecs::entity{};
        destroyEntity(s.fillTransform);     s.fillMesh = flecs::entity{};
        destroyEntity(s.knobGlowTransform); s.knobGlowMesh = flecs::entity{};
        destroyEntity(s.knobTransform);     s.knobMesh = flecs::entity{};
        destroyEntity(s.readoutTransform);  s.readoutLeaf = flecs::entity{};
        for (auto& tick : s.tickTransforms) destroyEntity(tick);
        s.tickTransforms.clear();
    }

    inline float clampSnap(const Component::UISlider& s, float v) {
        const float lo = std::min(s.min, s.max);
        const float hi = std::max(s.min, s.max);
        v = std::clamp(v, lo, hi);
        if (s.step > 1e-6f) {
            v = lo + std::round((v - lo) / s.step) * s.step;
            v = std::clamp(v, lo, hi);
        }
        return v;
    }

    inline float normalized(const Component::UISlider& s, const float v) {
        const float span = s.max - s.min;
        if (std::fabs(span) < 1e-6f) return 0.f;
        return std::clamp((v - s.min) / span, 0.f, 1.f);
    }

    inline std::string defaultFormat(const Component::UISlider& s, const float v) {
        if (s.formatValue) return s.formatValue(v);
        char buf[32];
        if (s.step >= 1.f) std::snprintf(buf, sizeof(buf), "%.0f", v);
        else std::snprintf(buf, sizeof(buf), "%.2f", v);
        return std::string(buf);
    }

    inline glm::vec4 resolveFillColor(flecs::world w, const Component::UISlider& s) {
        if (s.fillColor.a > 0.001f) return s.fillColor;
        if (const auto* th = UI::Style::tryGetTheme(w)) return th->accent;
        return {0.22f, 0.74f, 0.96f, 1.f};
    }

    inline void syncVisuals(flecs::world w, const Component::UISlider& s,
                            Component::UISliderState& state, const bool hovered) {
        const float t = normalized(s, s.value);
        const float trackW = state.trackWidth;
        const float trackY = (s.size.y - s.trackHeight) * 0.5f;
        const float knobR = s.knobSize * 0.5f;
        const float travel = std::max(0.f, trackW - s.knobSize);
        const float knobX = travel * t;
        const float fillW = std::max(s.trackHeight, knobX + knobR);
        const glm::vec4 accent = resolveFillColor(w, s);

        if (state.fillTransform.id() != 0 && state.fillTransform.is_alive()) {
            auto ft = state.fillTransform.get<Component::Transform2D>();
            ft.position = {0.f, trackY};
            ft.scale = {fillW, s.trackHeight};
            state.fillTransform.set<Component::Transform2D>(ft);
        }
        if (state.knobTransform.id() != 0 && state.knobTransform.is_alive()) {
            auto kt = state.knobTransform.get<Component::Transform2D>();
            kt.position = {knobX, (s.size.y - s.knobSize) * 0.5f};
            state.knobTransform.set<Component::Transform2D>(kt);
        }
        if (state.knobGlowTransform.id() != 0 && state.knobGlowTransform.is_alive() &&
            state.knobGlowMesh.id() != 0 && state.knobGlowMesh.is_alive()) {
            const float margin = 10.f;
            auto gt = state.knobGlowTransform.get<Component::Transform2D>();
            gt.position = {knobX - margin, (s.size.y - s.knobSize) * 0.5f - margin};
            state.knobGlowTransform.set<Component::Transform2D>(gt);

            auto gm = state.knobGlowMesh.get<Component::Mesh2D>();
            const float glowA = state.dragging ? 0.85f : (hovered ? 0.48f : 0.f);
            gm.color = glm::vec4(accent.r, accent.g, accent.b, glowA);
            state.knobGlowMesh.set<Component::Mesh2D>(gm);
        }
        if (state.readoutLeaf.id() != 0 && state.readoutLeaf.is_alive()) {
            auto tx = state.readoutLeaf.get<Component::Text2D>();
            tx.text = defaultFormat(s, s.value);
            state.readoutLeaf.set<Component::Text2D>(tx);
        }
    }

    inline void buildParts(flecs::entity e, Component::UISlider& s, Component::UISliderState& state) {
        flecs::world w = e.world();
        s.value = clampSnap(s, s.value);
        const flecs::entity quad = UI::Style::resolveMesh(w, {});
        const flecs::entity crispPipe = UI::Style::resolveSurfacePipeline(w, {}, 1.0f);
        const flecs::entity softPipe = UI::Style::resolveSoftPipeline(w, {});
        const flecs::entity font = UI::Style::resolveFont(w, {});
        const flecs::entity fontPipe = UI::Style::resolveFontPipeline(w, {});

        const float readoutGap = s.showReadout ? 8.f : 0.f;
        const float readoutW = s.showReadout ? s.readoutWidth : 0.f;
        const float trackW = std::max(32.f, s.size.x - readoutW - readoutGap);
        state.trackWidth = trackW;
        const float trackY = (s.size.y - s.trackHeight) * 0.5f;
        const glm::vec4 accent = resolveFillColor(w, s);

        if (quad.id() != 0 && crispPipe.id() != 0) {
            state.trackTransform = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.position = {0.f, trackY}, .positionZ = 1u, .scale = {trackW, s.trackHeight}})
                .add<Component::Transform2DGpu>();
            state.trackMesh = w.entity().set(flecs::Parent{state.trackTransform})
                .set(Component::Mesh2D{
                    .mesh = quad, .pipeline = crispPipe, .color = s.trackColor,
                    .params = glm::vec4(s.trackHeight * 0.5f, 1.f, 0.08f, -0.14f),
                    .extra = glm::vec4(0.20f, 0.28f, 0.38f, 1.f)
                });

            if (s.showTicks && s.step > 1e-6f && s.max > s.min) {
                const uint32_t tickCount = std::min<uint32_t>(32u, static_cast<uint32_t>(std::round((s.max - s.min) / s.step)) + 1u);
                const float travel = std::max(0.f, trackW - s.knobSize);
                for (uint32_t i = 0; i < tickCount; ++i) {
                    const float frac = tickCount > 1 ? static_cast<float>(i) / static_cast<float>(tickCount - 1) : 0.f;
                    const float tx = s.knobSize * 0.5f + travel * frac - 1.f;
                    auto tickT = w.entity().set(flecs::Parent{e})
                        .set<Component::Transform2D>({.position = {tx, trackY + s.trackHeight + 2.f}, .positionZ = 1u, .scale = {2.f, 5.f}})
                        .add<Component::Transform2DGpu>();
                    w.entity().set(flecs::Parent{tickT})
                        .set(Component::Mesh2D{.mesh = quad, .pipeline = crispPipe, .color = {0.45f, 0.54f, 0.66f, 1.f}});
                    state.tickTransforms.push_back(tickT);
                }
            }

            state.fillTransform = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.position = {0.f, trackY}, .positionZ = 2u, .scale = {s.trackHeight, s.trackHeight}})
                .add<Component::Transform2DGpu>();
            state.fillMesh = w.entity().set(flecs::Parent{state.fillTransform})
                .set(Component::Mesh2D{
                    .mesh = quad, .pipeline = crispPipe, .color = accent,
                    .params = glm::vec4(s.trackHeight * 0.5f, 0.f, 0.20f, 0.12f)
                });

            if (softPipe.id() != 0) {
                const float margin = 10.f;
                state.knobGlowTransform = w.entity().set(flecs::Parent{e})
                    .set<Component::Transform2D>({.positionZ = 2u, .scale = glm::vec2(s.knobSize + 2.f * margin)})
                    .add<Component::Transform2DGpu>();
                state.knobGlowMesh = w.entity().set(flecs::Parent{state.knobGlowTransform})
                    .set(Component::Mesh2D{
                        .mesh = quad, .pipeline = softPipe,
                        .color = glm::vec4(accent.r, accent.g, accent.b, 0.f),
                        .params = glm::vec4(s.knobSize * 0.5f + margin * 0.4f, margin, 8.f, 0.f)
                    });
            }

            state.knobTransform = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.positionZ = 3u, .scale = glm::vec2(s.knobSize)})
                .add<Component::Transform2DGpu>();
            state.knobMesh = w.entity().set(flecs::Parent{state.knobTransform})
                .set(Component::Mesh2D{
                    .mesh = quad, .pipeline = crispPipe, .color = s.knobColor,
                    .params = glm::vec4(s.knobSize * 0.5f, 1.5f, 0.28f, 0.14f),
                    .extra = accent
                });
        }

        state.hit = w.entity().set(flecs::Parent{e})
            .set<Component::ClickBox2D>({.size = {trackW, s.size.y}, .enabled = s.enabled, .blockPointer = true});

        if (s.showReadout && font.id() != 0 && fontPipe.id() != 0) {
            const float ty = std::max(0.f, (s.size.y - s.readoutFontSize) * 0.5f);
            state.readoutTransform = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.position = {s.size.x, ty}, .positionZ = 3u})
                .add<Component::Transform2DGpu>();
            state.readoutLeaf = w.entity().set(flecs::Parent{state.readoutTransform})
                .set(Component::Text2D{
                    .text = defaultFormat(s, s.value), .font = font, .pipeline = fontPipe,
                    .color = s.textColor, .size = s.readoutFontSize, .align = Lu::TextAlign::Right
                });
        }

        state.appliedValue = s.value;
        syncVisuals(w, s, state, false);
        e.set<Component::UIRect>({s.size});
    }
} // namespace UISliderDetail

struct UISlider {
    explicit UISlider(flecs::world& world) {
        world.component<Component::UISlider>();
        world.component<Component::UISliderState>();
        world.import<ClickBox2D>();

        world.observer<Component::UISlider>()
            .with<Component::Transform2D>().filter()
            .event(flecs::OnSet)
            .each([](flecs::entity e, Component::UISlider& slider) {
                Component::UISliderState state;
                if (auto* prev = e.try_get_mut<Component::UISliderState>()) {
                    UISliderDetail::destroyParts(*prev);
                }
                UISliderDetail::buildParts(e, slider, state);
                e.set<Component::UISliderState>(state);
            });

        world.observer<const Component::Transform2D>()
            .with<Component::UISlider>().filter()
            .without<Component::UISliderState>()
            .event(flecs::OnAdd)
            .each([](flecs::entity e, const Component::Transform2D&) {
                if (auto* slider = e.try_get_mut<Component::UISlider>()) {
                    Component::UISliderState state;
                    UISliderDetail::buildParts(e, *slider, state);
                    e.set<Component::UISliderState>(state);
                }
            });

        world.observer<const Component::UISlider>()
            .event(flecs::OnRemove)
            .each([](flecs::entity e, const Component::UISlider&) {
                if (auto* state = e.try_get_mut<Component::UISliderState>()) {
                    UISliderDetail::destroyParts(*state);
                }
                e.remove<Component::UISliderState>();
            });

        world.system<const Component::WorldTransform2D, Component::UISlider,
                     Component::UISliderState, const Component::InputState>("UISlider update")
            .each([](flecs::iter& it, size_t row, const Component::WorldTransform2D& wt,
                     Component::UISlider& s, Component::UISliderState& state,
                     const Component::InputState& input) {
                const flecs::entity e = it.entity(row);
                flecs::world w = e.world();
                const auto* hitBox = (state.hit.id() != 0 && state.hit.is_alive())
                    ? state.hit.try_get<Component::ClickBox2D>() : nullptr;
                const bool hovered = hitBox && hitBox->hovered;
                const bool pressed = hitBox && hitBox->pressed;
                const bool wasDragging = state.dragging;
                state.dragging = s.enabled && pressed;

                float nextVal = s.value;
                bool committed = false;

                if (state.dragging) {
                    const glm::vec2 local = glm::vec2(glm::inverse(wt.getMatrix()) *
                        glm::vec4(input.getCursorPosition(), 0.f, 1.f));
                    const float travel = std::max(1.f, state.trackWidth - s.knobSize);
                    const float frac = std::clamp((local.x - s.knobSize * 0.5f) / travel, 0.f, 1.f);
                    nextVal = UISliderDetail::clampSnap(s, s.min + frac * (s.max - s.min));
                } else if (wasDragging) {
                    committed = true;
                }

                // Wheel nudge while hovered
                if (s.enabled && hovered && input.scroll.deltaScroll.y != 0.f) {
                    const float delta = s.step > 1e-6f ? s.step : (s.max - s.min) * s.wheelStep;
                    nextVal = UISliderDetail::clampSnap(s, nextVal + (input.scroll.deltaScroll.y > 0.f ? delta : -delta));
                    committed = true;
                }

                // Keyboard arrows while focused via UIFocus
                const auto* focusCtx = w.try_get<Component::UIFocusContext>();
                if (s.enabled && focusCtx && focusCtx->focused == e) {
                    const float delta = s.step > 1e-6f ? s.step : (s.max - s.min) * s.wheelStep;
                    if (input.wasKeyPressedOrRepeatedThisFrame(KeyCode::keyLeft)) {
                        nextVal = UISliderDetail::clampSnap(s, nextVal - delta);
                        committed = true;
                    } else if (input.wasKeyPressedOrRepeatedThisFrame(KeyCode::keyRight)) {
                        nextVal = UISliderDetail::clampSnap(s, nextVal + delta);
                        committed = true;
                    }
                }

                const bool changed = std::fabs(nextVal - s.value) > 1e-5f;
                if (changed) {
                    s.value = nextVal;
                    if (s.onChanged) s.onChanged(e, s.value);
                }
                if (committed && s.onChangeCommitted) {
                    s.onChangeCommitted(e, s.value);
                }

                if (changed || std::fabs(s.value - state.appliedValue) > 1e-5f ||
                    hovered != state.appliedHovered || wasDragging != state.dragging) {
                    state.appliedValue = s.value;
                    state.appliedHovered = hovered;
                    UISliderDetail::syncVisuals(w, s, state, hovered);
                }
            });
    }
};

} // namespace Module
} // namespace Lu
