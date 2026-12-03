#pragma once

#include "flecs.h"
#include "UIToggle.hpp"
#include "UIAnchor.hpp"
#include "UIFocus.hpp"
#include "ClickBox2DModule.hpp"
#include "AssetManager.hpp"
#include "component/Transform2D.hpp"
#include "component/Transform2DGpu.hpp"
#include "component/Mesh2D.hpp"
#include "component/Text2D.hpp"
#include "component/InputState.hpp"
#include <algorithm>
#include <cmath>

namespace Lu {
namespace Module {

namespace UIToggleDetail {
    inline void destroyEntity(flecs::entity& e) {
        if (e.id() != 0 && e.is_alive()) e.destruct();
        e = flecs::entity{};
    }

    inline void destroyParts(Component::UIToggleState& s) {
        destroyEntity(s.hit);
        destroyEntity(s.trackTransform);     s.trackMesh = flecs::entity{};
        destroyEntity(s.indicatorTransform); s.indicatorMesh = flecs::entity{};
        destroyEntity(s.labelTransform);     s.labelLeaf = flecs::entity{};
    }

    inline glm::vec2 effectiveBoxSize(const Component::UIToggle& t) {
        if (t.visualStyle == Component::UIToggleStyle::Switch) return t.controlSize;
        const float s = std::min(t.controlSize.x, t.controlSize.y);
        return {s, s};
    }

    inline const Component::UIStateStyle& resolveStyle(flecs::world w, const Component::UIToggle& t,
                                                       Component::UIStateStyle& fallback) {
        if (t.customStyle) return t.style;
        if (const auto* th = UI::Style::tryGetTheme(w)) return th->toggle;
        fallback = UI::Themes::ArcaneObsidian().toggle;
        return fallback;
    }

    inline void applyVisuals(flecs::world w, const Component::UIToggle& t,
                             Component::UIToggleState& state, const bool hovered) {
        Component::UIStateStyle fallback{};
        const Component::UIStateStyle& st = resolveStyle(w, t, fallback);
        const glm::vec2 boxSize = effectiveBoxSize(t);
        const float p = state.animProgress;

        Component::UISurface trackSurf = t.enabled
            ? UI::Style::lerpSurface(hovered ? st.hover : st.idle, st.selected, p)
            : st.disabled;

        if (t.visualStyle == Component::UIToggleStyle::Switch) {
            trackSurf.cornerRadius = boxSize.y * 0.5f;
        } else if (t.visualStyle == Component::UIToggleStyle::Radio) {
            trackSurf.cornerRadius = boxSize.x * 0.5f;
        }

        if (state.trackMesh.id() != 0 && state.trackMesh.is_alive()) {
            auto m = state.trackMesh.get<Component::Mesh2D>();
            m.color = trackSurf.fill;
            m.params = UI::Style::encodeSurfaceParams(trackSurf);
            m.extra = trackSurf.border;
            state.trackMesh.set<Component::Mesh2D>(m);
        }

        if (state.indicatorTransform.id() != 0 && state.indicatorTransform.is_alive() &&
            state.indicatorMesh.id() != 0 && state.indicatorMesh.is_alive()) {
            if (t.visualStyle == Component::UIToggleStyle::Switch) {
                const float pad = 3.f;
                const float knobD = std::max(4.f, boxSize.y - 2.f * pad);
                const float travel = std::max(0.f, boxSize.x - 2.f * pad - knobD);
                auto it = state.indicatorTransform.get<Component::Transform2D>();
                it.position = {pad + travel * p, pad};
                it.scale = {knobD, knobD};
                state.indicatorTransform.set<Component::Transform2D>(it);

                auto im = state.indicatorMesh.get<Component::Mesh2D>();
                im.color = t.indicatorColor;
                im.params = glm::vec4(knobD * 0.5f, 0.f, 0.25f, 0.12f);
                state.indicatorMesh.set<Component::Mesh2D>(im);
            } else if (t.visualStyle == Component::UIToggleStyle::Checkbox) {
                auto im = state.indicatorMesh.get<Component::Mesh2D>();
                im.color = glm::vec4(t.indicatorColor.r, t.indicatorColor.g, t.indicatorColor.b, t.indicatorColor.a * p);
                im.params = glm::vec4(0.f, 2.6f, 0.f, static_cast<float>(UI::ShapeKind::Check) * 4.f);
                state.indicatorMesh.set<Component::Mesh2D>(im);
            } else {
                const float dotD = std::max(2.f, boxSize.x * 0.46f * p);
                auto it = state.indicatorTransform.get<Component::Transform2D>();
                it.position = (boxSize - glm::vec2(dotD)) * 0.5f;
                it.scale = {dotD, dotD};
                state.indicatorTransform.set<Component::Transform2D>(it);

                auto im = state.indicatorMesh.get<Component::Mesh2D>();
                im.color = glm::vec4(t.indicatorColor.r, t.indicatorColor.g, t.indicatorColor.b, t.indicatorColor.a * p);
                im.params = glm::vec4(dotD * 0.5f, 0.f, 0.15f, 0.1f);
                state.indicatorMesh.set<Component::Mesh2D>(im);
            }
        }
    }

    inline void buildParts(flecs::entity e, const Component::UIToggle& t, Component::UIToggleState& state) {
        flecs::world w = e.world();
        const glm::vec2 boxSize = effectiveBoxSize(t);
        const flecs::entity quad = UI::Style::resolveMesh(w, {});
        const flecs::entity crispPipe = UI::Style::resolveSurfacePipeline(w, {}, 1.0f);
        const flecs::entity glassPipe = UI::Style::resolveSurfacePipeline(w, {}, 0.5f);
        const flecs::entity font = UI::Style::resolveFont(w, {});
        const flecs::entity fontPipe = UI::Style::resolveFontPipeline(w, {});

        state.animProgress = t.checked ? 1.f : 0.f;
        state.appliedChecked = t.checked;

        glm::vec2 totalSize = boxSize;
        if (!t.label.empty() && font.id() != 0 && fontPipe.id() != 0) {
            const auto metrics = Core::GetAssetManager().measureText(font, t.label, t.fontSize, 1.f, 0.f);
            totalSize.x = boxSize.x + t.labelSpacing + metrics.size.x;
            totalSize.y = std::max(boxSize.y, metrics.size.y);

            const float ly = std::max(0.f, (totalSize.y - metrics.size.y) * 0.5f);
            Component::UIStateStyle fb{};
            const auto& st = resolveStyle(w, t, fb);
            state.labelTransform = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.position = {boxSize.x + t.labelSpacing, ly}, .positionZ = 3u})
                .add<Component::Transform2DGpu>();
            state.labelLeaf = w.entity().set(flecs::Parent{state.labelTransform})
                .set(Component::Text2D{
                    .text = t.label, .font = font, .pipeline = fontPipe,
                    .color = t.enabled ? st.textColor : st.textDisabledColor, .size = t.fontSize
                });
        }

        const float boxY = std::max(0.f, (totalSize.y - boxSize.y) * 0.5f);
        if (quad.id() != 0 && crispPipe.id() != 0) {
            state.trackTransform = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.position = {0.f, boxY}, .positionZ = 1u, .scale = boxSize})
                .add<Component::Transform2DGpu>();
            state.trackMesh = w.entity().set(flecs::Parent{state.trackTransform})
                .set(Component::Mesh2D{.mesh = quad, .pipeline = crispPipe});

            const flecs::entity indPipe = (t.visualStyle == Component::UIToggleStyle::Switch)
                ? crispPipe
                : (glassPipe.id() != 0 ? glassPipe : crispPipe);
            state.indicatorTransform = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.position = {0.f, boxY}, .positionZ = 2u, .scale = boxSize})
                .add<Component::Transform2DGpu>();
            state.indicatorMesh = w.entity().set(flecs::Parent{state.indicatorTransform})
                .set(Component::Mesh2D{.mesh = quad, .pipeline = indPipe});
        }

        state.hit = w.entity().set(flecs::Parent{e})
            .set<Component::ClickBox2D>({.size = totalSize, .enabled = t.enabled, .blockPointer = true});

        applyVisuals(w, t, state, false);
        e.set<Component::UIRect>({totalSize});
    }

    inline void flipToggle(flecs::entity owner, Component::UIToggle& t) {
        if (!t.enabled) return;
        if (t.visualStyle == Component::UIToggleStyle::Radio) {
            if (t.checked) return;
            t.checked = true;
            if (t.radioGroup != 0u) {
                owner.world().each([&](flecs::entity other, Component::UIToggle& cand) {
                    if (other != owner && cand.visualStyle == Component::UIToggleStyle::Radio &&
                        cand.radioGroup == t.radioGroup && cand.checked) {
                        cand.checked = false;
                        if (cand.onChanged) cand.onChanged(other, false);
                    }
                });
            }
        } else {
            t.checked = !t.checked;
        }
        if (t.onChanged) t.onChanged(owner, t.checked);
    }
} // namespace UIToggleDetail

struct UIToggle {
    explicit UIToggle(flecs::world& world) {
        world.component<Component::UIToggle>();
        world.component<Component::UIToggleState>();
        world.import<ClickBox2D>();

        world.observer<const Component::UIToggle>()
            .with<Component::Transform2D>().filter()
            .event(flecs::OnSet)
            .each([](flecs::entity e, const Component::UIToggle& toggle) {
                Component::UIToggleState state;
                if (auto* prev = e.try_get_mut<Component::UIToggleState>()) {
                    UIToggleDetail::destroyParts(*prev);
                }
                UIToggleDetail::buildParts(e, toggle, state);
                e.set<Component::UIToggleState>(state);
            });

        world.observer<const Component::Transform2D>()
            .with<Component::UIToggle>().filter()
            .without<Component::UIToggleState>()
            .event(flecs::OnAdd)
            .each([](flecs::entity e, const Component::Transform2D&) {
                if (const auto* toggle = e.try_get<Component::UIToggle>()) {
                    Component::UIToggleState state;
                    UIToggleDetail::buildParts(e, *toggle, state);
                    e.set<Component::UIToggleState>(state);
                }
            });

        world.observer<const Component::UIToggle>()
            .event(flecs::OnRemove)
            .each([](flecs::entity e, const Component::UIToggle&) {
                if (auto* state = e.try_get_mut<Component::UIToggleState>()) {
                    UIToggleDetail::destroyParts(*state);
                }
                e.remove<Component::UIToggleState>();
            });

        world.system<Component::UIToggle, Component::UIToggleState, const Component::InputState>("UIToggle update")
            .each([](flecs::iter& it, size_t row, Component::UIToggle& t,
                     Component::UIToggleState& state, const Component::InputState& input) {
                const flecs::entity e = it.entity(row);
                flecs::world w = e.world();

                bool clicked = state.hit.id() != 0 && state.hit.is_alive() && state.hit.has<Component::ClickBox2DClicked>();
                const auto* focusCtx = w.try_get<Component::UIFocusContext>();
                if (focusCtx && focusCtx->focused == e &&
                    (input.wasKeyPressedThisFrame(KeyCode::keySpace) || input.wasKeyPressedThisFrame(KeyCode::keyEnter))) {
                    clicked = true;
                }
                if (clicked) {
                    UIToggleDetail::flipToggle(e, t);
                }

                const auto* hitBox = (state.hit.id() != 0 && state.hit.is_alive())
                    ? state.hit.try_get<Component::ClickBox2D>() : nullptr;
                const bool hovered = hitBox && hitBox->hovered;

                const float target = t.checked ? 1.f : 0.f;
                const float dt = std::clamp(it.delta_time(), 0.f, 0.1f);
                const float alpha = t.smoothTime > 0.f ? (1.f - std::exp(-dt / t.smoothTime)) : 1.f;
                const float nextP = std::fabs(state.animProgress - target) < 1e-3f
                    ? target
                    : state.animProgress + (target - state.animProgress) * alpha;

                if (nextP != state.animProgress || hovered != state.appliedHovered || t.checked != state.appliedChecked) {
                    state.animProgress = nextP;
                    state.appliedHovered = hovered;
                    state.appliedChecked = t.checked;
                    UIToggleDetail::applyVisuals(w, t, state, hovered);
                }
            });
    }
};

} // namespace Module
} // namespace Lu
