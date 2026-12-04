#pragma once

#include "flecs.h"
#include "UISlider.hpp"
#include "UIFocus.hpp"
#include "ClickBox2D.hpp"
#include "component/Transform2D.hpp"
#include "component/Transform2DGpu.hpp"
#include "component/Mesh2D.hpp"
#include "component/Text2D.hpp"
#include "component/InputState.hpp"
#include <algorithm>
#include <cmath>
#include <iomanip>
#include <sstream>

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
        for (auto& tk : s.tickTransforms) destroyEntity(tk);
        s.tickTransforms.clear();
        destroyEntity(s.knobGlowTransform); s.knobGlowMesh = flecs::entity{};
        destroyEntity(s.knobTransform);     s.knobMesh = flecs::entity{};
        destroyEntity(s.readoutTransform);  s.readoutLeaf = flecs::entity{};
    }

    inline float clampSnap(const Component::UISlider& sl, float v) {
        if (sl.step > 1e-5f) {
            v = sl.min + std::round((v - sl.min) / sl.step) * sl.step;
        }
        return std::clamp(v, sl.min, sl.max);
    }

    inline float normOf(const Component::UISlider& sl, const float v) {
        const float span = sl.max - sl.min;
        return (span > 1e-6f) ? std::clamp((v - sl.min) / span, 0.f, 1.f) : 0.f;
    }

    inline std::string formatReadout(const Component::UISlider& sl, const float v) {
        if (sl.formatValue) return sl.formatValue(v);
        std::ostringstream ss;
        if (sl.step >= 1.f) ss << static_cast<int>(std::round(v));
        else ss << std::fixed << std::setprecision(2) << v;
        return ss.str();
    }

    inline void buildParts(flecs::entity e, const Component::UISlider& sl, Component::UISliderState& state) {
        flecs::world w = e.world();
        const auto* th = UI::Style::tryGetTheme(w);
        state.appliedThemeVersion = th ? th->version : 0u;

        const flecs::entity quad = UI::Style::resolveMesh(w, {});
        const flecs::entity crispPipe = UI::Style::resolveSurfacePipeline(w, {}, 1.f);
        const flecs::entity softPipe = UI::Style::resolveSoftPipeline(w, {});
        const flecs::entity font = UI::Style::resolveFont(w, {});
        const flecs::entity fontPipe = UI::Style::resolveFontPipeline(w, {});

        const float val = clampSnap(sl, sl.value);
        state.appliedValue = val;
        const float t = normOf(sl, val);
        const float trackW = std::max(40.f, sl.size.x - (sl.showReadout ? (sl.readoutWidth + 10.f) : 0.f));
        state.trackWidth = trackW;
        const float trackY = (sl.size.y - sl.trackHeight) * 0.5f;
        const float knobD = sl.knobRadius * 2.f;
        const float knobX = t * trackW - sl.knobRadius;
        const float knobY = sl.size.y * 0.5f - sl.knobRadius;

        const glm::vec4 accent = (sl.fillColor.a > 0.001f)
            ? sl.fillColor : (th ? th->accent : UI::srgb(0.24f, 0.76f, 0.98f, 1.f));
        const glm::vec4 borderCol = th ? th->panel.border : UI::srgb(0.28f, 0.38f, 0.50f, 1.f);

        if (quad.id() != 0 && crispPipe.id() != 0) {
            // Track
            Component::UISurface trkSurf{};
            trkSurf.fill = UI::srgb(0.06f, 0.09f, 0.14f, 1.f);
            trkSurf.border = borderCol;
            trkSurf.cornerRadius = sl.trackHeight * 0.5f;
            trkSurf.borderWidth = 1.f;
            trkSurf.gradient = -0.10f;

            state.trackTransform = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.position = {0.f, trackY}, .positionZ = 1u, .scale = {trackW, sl.trackHeight}})
                .add<Component::Transform2DGpu>();
            state.trackMesh = w.entity().set(flecs::Parent{state.trackTransform})
                .set(Component::Mesh2D{
                    .mesh = quad, .pipeline = crispPipe,
                    .color = trkSurf.fill, .params = UI::Style::encodeSurfaceParams(trkSurf), .extra = trkSurf.border
                });

            // Fill
            Component::UISurface fillSurf{};
            fillSurf.fill = accent;
            fillSurf.cornerRadius = sl.trackHeight * 0.5f;
            fillSurf.borderWidth = 0.f;
            fillSurf.gradient = 0.10f;
            state.fillTransform = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.position = {0.f, trackY}, .positionZ = 2u, .scale = {std::max(0.f, t * trackW), sl.trackHeight}})
                .add<Component::Transform2DGpu>();
            state.fillMesh = w.entity().set(flecs::Parent{state.fillTransform})
                .set(Component::Mesh2D{
                    .mesh = quad, .pipeline = crispPipe,
                    .color = accent, .params = UI::Style::encodeSurfaceParams(fillSurf)
                });

            // Optional stepped tick marks
            if (sl.showTicks && sl.step > 1e-5f && sl.max > sl.min) {
                const int steps = static_cast<int>(std::round((sl.max - sl.min) / sl.step));
                if (steps > 0 && steps <= 40) {
                    state.tickTransforms.reserve(static_cast<size_t>(steps) + 1u);
                    for (int i = 0; i <= steps; ++i) {
                        const float tx = (static_cast<float>(i) / static_cast<float>(steps)) * trackW;
                        auto tk = w.entity().set(flecs::Parent{e})
                            .set<Component::Transform2D>({.position = {tx - 1.f, trackY + sl.trackHeight + 2.f}, .positionZ = 2u, .scale = {2.f, 5.f}})
                            .add<Component::Transform2DGpu>();
                        w.entity().set(flecs::Parent{tk})
                            .set(Component::Mesh2D{.mesh = quad, .pipeline = crispPipe, .color = borderCol});
                        state.tickTransforms.push_back(tk);
                    }
                }
            }

            // Knob glow (Pass 2)
            if (softPipe.id() != 0) {
                constexpr float gm = 8.f;
                Component::UISurface gSurf{};
                gSurf.cornerRadius = sl.knobRadius;
                gSurf.glowMargin = gm;
                gSurf.glowSoftness = 8.f;
                state.knobGlowTransform = w.entity().set(flecs::Parent{e})
                    .set<Component::Transform2D>({
                        .position = {knobX - gm, knobY - gm}, .positionZ = 2u, .scale = glm::vec2(knobD + 2.f * gm)
                    })
                    .add<Component::Transform2DGpu>();
                state.knobGlowMesh = w.entity().set(flecs::Parent{state.knobGlowTransform})
                    .set(Component::Mesh2D{
                        .mesh = quad, .pipeline = softPipe,
                        .color = glm::vec4(glm::vec3(accent), 0.f),
                        .params = UI::Style::encodeSoftParams(gSurf),
                        .extra = UI::Style::encodeSoftExtra(gSurf)
                    });
            }

            // Knob
            Component::UISurface knobSurf{};
            knobSurf.fill = UI::srgb(0.94f, 0.97f, 1.0f, 1.f);
            knobSurf.border = accent;
            knobSurf.cornerRadius = sl.knobRadius;
            knobSurf.borderWidth = 2.f;
            knobSurf.gradient = 0.14f;
            state.knobTransform = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.position = {knobX, knobY}, .positionZ = 3u, .scale = {knobD, knobD}})
                .add<Component::Transform2DGpu>();
            state.knobMesh = w.entity().set(flecs::Parent{state.knobTransform})
                .set(Component::Mesh2D{
                    .mesh = quad, .pipeline = crispPipe,
                    .color = knobSurf.fill, .params = UI::Style::encodeSurfaceParams(knobSurf), .extra = knobSurf.border
                });
        }

        // Formatted value readout
        if (sl.showReadout && font.id() != 0 && fontPipe.id() != 0) {
            state.readoutTransform = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.position = {sl.size.x, (sl.size.y - sl.fontSize) * 0.5f - 1.f}, .positionZ = 3u})
                .add<Component::Transform2DGpu>();
            state.readoutLeaf = w.entity().set(flecs::Parent{state.readoutTransform})
                .set(Component::Text2D{
                    .text = formatReadout(sl, val),
                    .font = font,
                    .pipeline = fontPipe,
                    .color = th ? th->textPrimary : UI::srgb(0.93f, 0.96f, 0.99f, 1.f),
                    .size = sl.fontSize,
                    .lineSpacing = 1.0f,
                    .align = Lu::TextAlign::Right
                });
        }

        state.hit = w.entity().set(flecs::Parent{e})
            .set<Component::ClickBox2D>({.position = {-sl.knobRadius, 0.f}, .size = {trackW + knobD, sl.size.y}, .enabled = sl.enabled});
        e.set<Component::UIRect>({sl.size});
    }
} // namespace UISliderDetail

struct UISlider {
    explicit UISlider(flecs::world& world) {
        world.component<Component::UISlider>();
        world.component<Component::UISliderState>();
        world.component<Component::UISliderDirty>();

        world.observer<const Component::UISlider>()
            .with<Component::Transform2D>().filter()
            .event(flecs::OnSet)
            .each([](flecs::entity e, const Component::UISlider&) {
                e.add<Component::UISliderDirty>();
            });

        world.observer()
            .with<Component::UISlider>().filter()
            .with<Component::Transform2D>()
            .event(flecs::OnAdd)
            .each([](flecs::entity e) {
                e.add<Component::UISliderDirty>();
            });

        world.system<const Component::UISlider, const Component::Transform2D>("Build UISlider")
            .with<Component::UISliderDirty>()
            .kind(flecs::PreUpdate)
            .immediate()
            .run([](flecs::iter& it) {
                struct Pending { flecs::entity e; Component::UISlider slider; };
                std::vector<Pending> batch;
                while (it.next()) {
                    auto sliders = it.field<const Component::UISlider>(0);
                    for (size_t i = 0; i < it.count(); ++i) {
                        batch.push_back({it.entity(i), sliders[i]});
                    }
                }
                for (auto& item : batch) {
                    if (!item.e.is_alive()) continue;
                    Component::UISliderState state;
                    if (auto* prev = item.e.try_get_mut<Component::UISliderState>()) {
                        UISliderDetail::destroyParts(*prev);
                    }
                    UISliderDetail::buildParts(item.e, item.slider, state);
                    item.e.set<Component::UISliderState>(state);
                    item.e.remove<Component::UISliderDirty>();
                }
            });

        world.observer<const Component::Transform2D, const Component::UISlider>()
            .event(flecs::OnRemove)
            .each([](flecs::entity e, const Component::Transform2D&, const Component::UISlider&) {
                if (auto* state = e.try_get_mut<Component::UISliderState>()) {
                    UISliderDetail::destroyParts(*state);
                }
                e.remove<Component::UISliderState>();
                e.remove<Component::UISliderDirty>();
            });

        world.system<const Component::WorldTransform2D, Component::UISlider, Component::UISliderState, const Component::InputState>("UISlider Update")
            .each([](flecs::iter& it, size_t row, const Component::WorldTransform2D& world2D,
                     Component::UISlider& sl, Component::UISliderState& state,
                     const Component::InputState& input) {
                flecs::entity e = it.entity(row);
                flecs::world w = e.world();
                const bool hovered = state.hit.is_alive() && state.hit.has<Component::ClickBox2DHovered>();
                const bool clicked = state.hit.is_alive() && state.hit.has<Component::ClickBox2DClicked>();

                bool changed = false;
                bool committed = false;

                if (!sl.enabled) {
                    state.dragging = false;
                } else {
                    if (clicked) state.dragging = true;
                    if (state.dragging && !input.isMouseButtonDown(MouseButton::mouseLeft)) {
                        state.dragging = false;
                        committed = true;
                    }

                    if (state.dragging) {
                        const glm::vec2 mouse = input.getCursorPosition();
                        const glm::vec2 local = glm::vec2(glm::inverse(world2D.getMatrix()) * glm::vec4(mouse, 0.f, 1.f));
                        const float norm = std::clamp(local.x / std::max(state.trackWidth, 1.f), 0.f, 1.f);
                        const float nextV = UISliderDetail::clampSnap(sl, sl.min + norm * (sl.max - sl.min));
                        if (std::fabs(nextV - sl.value) > 1e-5f) {
                            sl.value = nextV;
                            changed = true;
                        }
                    } else if (hovered && std::fabs(input.scroll.deltaScroll.y) > 0.01f) {
                        const float delta = (sl.step > 1e-5f) ? sl.step : (sl.wheelStep * (sl.max - sl.min));
                        const float nextV = UISliderDetail::clampSnap(sl, sl.value + (input.scroll.deltaScroll.y > 0.f ? delta : -delta));
                        if (std::fabs(nextV - sl.value) > 1e-5f) {
                            sl.value = nextV;
                            changed = true;
                            committed = true;
                        }
                    } else if (e.has<Component::UIFocused>()) {
                        const float delta = (sl.step > 1e-5f) ? sl.step : (sl.wheelStep * (sl.max - sl.min));
                        if (input.wasKeyPressedOrRepeatedThisFrame(KeyCode::keyLeft)) {
                            const float nextV = UISliderDetail::clampSnap(sl, sl.value - delta);
                            if (std::fabs(nextV - sl.value) > 1e-5f) { sl.value = nextV; changed = true; committed = true; }
                        }
                        if (input.wasKeyPressedOrRepeatedThisFrame(KeyCode::keyRight)) {
                            const float nextV = UISliderDetail::clampSnap(sl, sl.value + delta);
                            if (std::fabs(nextV - sl.value) > 1e-5f) { sl.value = nextV; changed = true; committed = true; }
                        }
                    }
                }

                if (changed && sl.onChanged) sl.onChanged(e, sl.value);
                if (committed && sl.onChangeCommitted) sl.onChangeCommitted(e, sl.value);

                const auto* th = UI::Style::tryGetTheme(w);
                const uint32_t themeVer = th ? th->version : 0u;
                const bool visualDirty = std::fabs(sl.value - state.appliedValue) > 1e-5f ||
                                         hovered != state.hovered ||
                                         themeVer != state.appliedThemeVersion;
                if (!visualDirty) return;

                state.appliedValue = sl.value;
                state.hovered = hovered;
                state.appliedThemeVersion = themeVer;

                const float t = UISliderDetail::normOf(sl, sl.value);
                const float knobX = t * state.trackWidth - sl.knobRadius;
                const float knobY = sl.size.y * 0.5f - sl.knobRadius;
                const glm::vec4 accent = (sl.fillColor.a > 0.001f)
                    ? sl.fillColor : (th ? th->accent : UI::srgb(0.24f, 0.76f, 0.98f, 1.f));

                if (state.fillTransform.is_alive()) {
                    if (auto* tr = state.fillTransform.try_get_mut<Component::Transform2D>()) {
                        tr->scale.x = std::max(0.f, t * state.trackWidth);
                    }
                }
                if (state.fillMesh.is_alive()) {
                    if (const auto* cur = state.fillMesh.try_get<Component::Mesh2D>()) {
                        if (cur->color != accent) {
                            Component::Mesh2D nm = *cur; nm.color = accent; state.fillMesh.set<Component::Mesh2D>(nm);
                        }
                    }
                }
                if (state.knobTransform.is_alive()) {
                    if (auto* tr = state.knobTransform.try_get_mut<Component::Transform2D>()) {
                        tr->position = {knobX, knobY};
                    }
                }
                if (state.knobGlowTransform.is_alive()) {
                    if (auto* tr = state.knobGlowTransform.try_get_mut<Component::Transform2D>()) {
                        tr->position = {knobX - 8.f, knobY - 8.f};
                    }
                }
                if (state.knobGlowMesh.is_alive()) {
                    if (const auto* cur = state.knobGlowMesh.try_get<Component::Mesh2D>()) {
                        Component::Mesh2D ng = *cur;
                        ng.color = glm::vec4(glm::vec3(accent), (state.dragging ? 0.65f : (hovered ? 0.40f : 0.f)));
                        state.knobGlowMesh.set<Component::Mesh2D>(ng);
                    }
                }
                if (state.readoutLeaf.is_alive()) {
                    if (const auto* cur = state.readoutLeaf.try_get<Component::Text2D>()) {
                        Component::Text2D nt = *cur;
                        nt.text = UISliderDetail::formatReadout(sl, sl.value);
                        if (th) nt.color = th->textPrimary;
                        state.readoutLeaf.set<Component::Text2D>(nt);
                    }
                }
            });
    }
};

} // namespace Module
} // namespace Lu
