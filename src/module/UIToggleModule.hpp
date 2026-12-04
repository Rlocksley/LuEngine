#pragma once

#include "flecs.h"
#include "UIToggle.hpp"
#include "UIFocus.hpp"
#include "ClickBox2D.hpp"
#include "AssetManager.hpp"
#include "component/Transform2D.hpp"
#include "component/Transform2DGpu.hpp"
#include "component/Mesh2D.hpp"
#include "component/Text2D.hpp"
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

    inline glm::vec2 trackSizeFor(const Component::UIToggleStyle style) {
        return (style == Component::UIToggleStyle::Switch) ? glm::vec2(44.f, 24.f) : glm::vec2(22.f, 22.f);
    }

    inline void triggerToggle(flecs::entity owner, Component::UIToggle& t) {
        if (!t.enabled) return;
        if (t.style == Component::UIToggleStyle::Radio) {
            if (t.checked) return;
            t.checked = true;
            if (t.radioGroup != 0u) {
                owner.world().each([&](flecs::entity other, Component::UIToggle& cand) {
                    if (other != owner && cand.style == Component::UIToggleStyle::Radio &&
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

    inline void buildParts(flecs::entity e, const Component::UIToggle& t, Component::UIToggleState& state) {
        flecs::world w = e.world();
        const auto* th = UI::Style::tryGetTheme(w);
        state.appliedThemeVersion = th ? th->version : 0u;
        state.animT = t.checked ? 1.f : 0.f;

        const flecs::entity quad = UI::Style::resolveMesh(w, {});
        const flecs::entity crispPipe = UI::Style::resolveSurfacePipeline(w, {}, 1.f);
        const flecs::entity glassPipe = UI::Style::resolveSurfacePipeline(w, {}, 0.5f);
        const flecs::entity font = UI::Style::resolveFont(w, t.font);
        const flecs::entity fontPipe = UI::Style::resolveFontPipeline(w, t.fontPipeline);

        const glm::vec2 trkSize = trackSizeFor(t.style);
        const glm::vec4 accent = (t.accentColor.a > 0.001f)
            ? t.accentColor : (th ? th->accent : UI::srgb(0.24f, 0.76f, 0.98f, 1.f));
        const glm::vec4 lblCol = (t.labelColor.a > 0.001f)
            ? t.labelColor : (th ? th->textPrimary : UI::srgb(0.93f, 0.96f, 0.99f, 1.f));

        float totalW = trkSize.x;
        float totalH = trkSize.y;
        float labelY = 0.f;
        if (!t.label.empty() && font.id() != 0 && fontPipe.id() != 0) {
            const auto metrics = Core::GetAssetManager().measureText(font, t.label, t.fontSize, 1.0f, 0.f);
            totalW += 10.f + metrics.size.x;
            totalH = std::max(totalH, metrics.size.y);
            labelY = std::max(0.f, (totalH - metrics.size.y) * 0.5f);
        }
        const float trackY = std::max(0.f, (totalH - trkSize.y) * 0.5f);

        // Track surface
        Component::UISurface trkSurf{};
        trkSurf.fill = t.checked
            ? glm::mix(UI::srgb(0.08f, 0.12f, 0.18f, 1.f), accent, t.style == Component::UIToggleStyle::Switch ? 0.72f : 0.25f)
            : UI::srgb(0.08f, 0.11f, 0.16f, 1.f);
        trkSurf.border = t.checked ? accent : (th ? th->panel.border : UI::srgb(0.32f, 0.42f, 0.54f, 1.f));
        trkSurf.cornerRadius = (t.style == Component::UIToggleStyle::Checkbox) ? 5.f : (trkSize.y * 0.5f);
        trkSurf.borderWidth = 1.6f;
        trkSurf.gradient = -0.06f;

        if (quad.id() != 0 && crispPipe.id() != 0) {
            state.trackTransform = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.position = {0.f, trackY}, .positionZ = 1u, .scale = trkSize})
                .add<Component::Transform2DGpu>();
            state.trackMesh = w.entity().set(flecs::Parent{state.trackTransform})
                .set(Component::Mesh2D{
                    .mesh = quad,
                    .pipeline = crispPipe,
                    .color = trkSurf.fill,
                    .params = UI::Style::encodeSurfaceParams(trkSurf),
                    .extra = trkSurf.border
                });

            // Indicator (SDF Checkmark | Sliding Pill Knob | Radio Dot)
            if (t.style == Component::UIToggleStyle::Checkbox) {
                state.indicatorTransform = w.entity().set(flecs::Parent{e})
                    .set<Component::Transform2D>({.position = {2.f, trackY + 2.f}, .positionZ = 2u, .scale = trkSize - glm::vec2(4.f)})
                    .add<Component::Transform2DGpu>();
                state.indicatorMesh = w.entity().set(flecs::Parent{state.indicatorTransform})
                    .set(Component::Mesh2D{
                        .mesh = quad,
                        .pipeline = glassPipe.id() != 0 ? glassPipe : crispPipe,
                        .color = glm::vec4(glm::vec3(accent), state.animT),
                        .params = {0.f, 2.6f, 0.f, static_cast<float>(UI::IconKind::Check) * 4.f}
                    });
            } else if (t.style == Component::UIToggleStyle::Switch) {
                const float knobD = trkSize.y - 6.f;
                const float kx = 3.f + state.animT * (trkSize.x - knobD - 6.f);
                Component::UISurface knobSurf{};
                knobSurf.fill = UI::srgb(0.95f, 0.97f, 1.0f, 1.f);
                knobSurf.cornerRadius = knobD * 0.5f;
                knobSurf.borderWidth = 0.f;
                knobSurf.gradient = 0.12f;
                state.indicatorTransform = w.entity().set(flecs::Parent{e})
                    .set<Component::Transform2D>({.position = {kx, trackY + 3.f}, .positionZ = 2u, .scale = {knobD, knobD}})
                    .add<Component::Transform2DGpu>();
                state.indicatorMesh = w.entity().set(flecs::Parent{state.indicatorTransform})
                    .set(Component::Mesh2D{
                        .mesh = quad,
                        .pipeline = crispPipe,
                        .color = knobSurf.fill,
                        .params = UI::Style::encodeSurfaceParams(knobSurf)
                    });
            } else {
                // Radio dot
                const float dotD = 10.f * state.animT;
                const float pad = (trkSize.x - dotD) * 0.5f;
                Component::UISurface dotSurf{};
                dotSurf.fill = accent;
                dotSurf.cornerRadius = 6.f;
                dotSurf.borderWidth = 0.f;
                state.indicatorTransform = w.entity().set(flecs::Parent{e})
                    .set<Component::Transform2D>({.position = {pad, trackY + pad}, .positionZ = 2u, .scale = {dotD, dotD}})
                    .add<Component::Transform2DGpu>();
                state.indicatorMesh = w.entity().set(flecs::Parent{state.indicatorTransform})
                    .set(Component::Mesh2D{
                        .mesh = quad,
                        .pipeline = crispPipe,
                        .color = accent,
                        .params = UI::Style::encodeSurfaceParams(dotSurf)
                    });
            }
        }

        if (!t.label.empty() && font.id() != 0 && fontPipe.id() != 0) {
            state.labelTransform = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.position = {trkSize.x + 10.f, labelY}, .positionZ = 3u})
                .add<Component::Transform2DGpu>();
            state.labelLeaf = w.entity().set(flecs::Parent{state.labelTransform})
                .set(Component::Text2D{
                    .text = t.label,
                    .font = font,
                    .pipeline = fontPipe,
                    .color = t.enabled ? lblCol : glm::vec4(glm::vec3(lblCol) * 0.45f, 0.75f),
                    .size = t.fontSize,
                    .lineSpacing = 1.0f,
                    .align = Lu::TextAlign::Left
                });
        }

        state.hit = w.entity().set(flecs::Parent{e})
            .set<Component::ClickBox2D>({.size = {totalW, totalH}, .enabled = t.enabled});
        e.set<Component::UIRect>({{totalW, totalH}});
    }
} // namespace UIToggleDetail

struct UIToggle {
    explicit UIToggle(flecs::world& world) {
        world.component<Component::UIToggle>();
        world.component<Component::UIToggleState>();
        world.component<Component::UIToggleDirty>();

        world.observer<const Component::UIToggle>()
            .with<Component::Transform2D>().filter()
            .event(flecs::OnSet)
            .each([](flecs::entity e, const Component::UIToggle&) {
                e.add<Component::UIToggleDirty>();
            });

        world.observer()
            .with<Component::UIToggle>().filter()
            .with<Component::Transform2D>()
            .event(flecs::OnAdd)
            .each([](flecs::entity e) {
                e.add<Component::UIToggleDirty>();
            });

        world.system<const Component::UIToggle, const Component::Transform2D>("Build UIToggle")
            .with<Component::UIToggleDirty>()
            .kind(flecs::PreUpdate)
            .immediate()
            .run([](flecs::iter& it) {
                struct Pending { flecs::entity e; Component::UIToggle toggle; };
                std::vector<Pending> batch;
                while (it.next()) {
                    auto toggles = it.field<const Component::UIToggle>(0);
                    for (size_t i = 0; i < it.count(); ++i) {
                        batch.push_back({it.entity(i), toggles[i]});
                    }
                }
                for (auto& item : batch) {
                    if (!item.e.is_alive()) continue;
                    Component::UIToggleState state;
                    if (auto* prev = item.e.try_get_mut<Component::UIToggleState>()) {
                        UIToggleDetail::destroyParts(*prev);
                    }
                    UIToggleDetail::buildParts(item.e, item.toggle, state);
                    item.e.set<Component::UIToggleState>(state);
                    item.e.remove<Component::UIToggleDirty>();
                }
            });

        world.observer<const Component::Transform2D, const Component::UIToggle>()
            .event(flecs::OnRemove)
            .each([](flecs::entity e, const Component::Transform2D&, const Component::UIToggle&) {
                if (auto* state = e.try_get_mut<Component::UIToggleState>()) {
                    UIToggleDetail::destroyParts(*state);
                }
                e.remove<Component::UIToggleState>();
                e.remove<Component::UIToggleDirty>();
            });

        world.system<const Component::ClickBox2DClicked, Component::UIToggle>("UIToggle click")
            .term_at(1).up()
            .each([](flecs::entity box, const Component::ClickBox2DClicked&, Component::UIToggle& t) {
                UIToggleDetail::triggerToggle(box.parent(), t);
            });

        world.system<const Component::UIFocusActivated, Component::UIToggle>("UIToggle focus activate")
            .each([](flecs::entity owner, const Component::UIFocusActivated&, Component::UIToggle& t) {
                UIToggleDetail::triggerToggle(owner, t);
            });

        // Smooth animation & theme sync
        world.system<const Component::UIToggle, Component::UIToggleState>("UIToggle Animate")
            .each([](flecs::iter& it, size_t row, const Component::UIToggle& t, Component::UIToggleState& state) {
                flecs::entity e = it.entity(row);
                flecs::world w = e.world();
                const auto* th = UI::Style::tryGetTheme(w);
                const uint32_t themeVer = th ? th->version : 0u;
                const bool hovered = state.hit.is_alive() && state.hit.has<Component::ClickBox2DHovered>();

                const float targetT = t.checked ? 1.f : 0.f;
                const float dt = it.delta_time();
                const float alpha = (t.smoothTime <= 1e-4f) ? 1.f : (1.f - std::exp(-dt / t.smoothTime));
                const float nextT = state.animT + (targetT - state.animT) * alpha;

                const bool changed = std::fabs(nextT - state.animT) > 1e-3f ||
                                     hovered != state.hovered ||
                                     themeVer != state.appliedThemeVersion;
                if (!changed) return;

                state.animT = (std::fabs(targetT - nextT) < 1e-3f) ? targetT : nextT;
                state.hovered = hovered;
                state.appliedThemeVersion = themeVer;

                const glm::vec2 trkSize = UIToggleDetail::trackSizeFor(t.style);
                const glm::vec4 accent = (t.accentColor.a > 0.001f)
                    ? t.accentColor : (th ? th->accent : UI::srgb(0.24f, 0.76f, 0.98f, 1.f));
                const glm::vec4 baseBorder = th ? th->panel.border : UI::srgb(0.32f, 0.42f, 0.54f, 1.f);
                const float totalH = e.try_get<Component::UIRect>() ? e.try_get<Component::UIRect>()->size.y : trkSize.y;
                const float trackY = std::max(0.f, (totalH - trkSize.y) * 0.5f);

                if (state.trackMesh.is_alive()) {
                    if (const auto* cur = state.trackMesh.try_get<Component::Mesh2D>()) {
                        Component::Mesh2D nm = *cur;
                        const glm::vec4 offFill = UI::srgb(0.08f, 0.11f, 0.16f, 1.f);
                        const glm::vec4 onFill = glm::mix(offFill, accent,
                            t.style == Component::UIToggleStyle::Switch ? 0.72f : 0.25f);
                        nm.color = glm::mix(offFill, onFill, state.animT);
                        nm.extra = glm::mix(hovered ? glm::mix(baseBorder, accent, 0.5f) : baseBorder, accent, state.animT);
                        state.trackMesh.set<Component::Mesh2D>(nm);
                    }
                }

                if (t.style == Component::UIToggleStyle::Checkbox && state.indicatorMesh.is_alive()) {
                    if (const auto* cur = state.indicatorMesh.try_get<Component::Mesh2D>()) {
                        Component::Mesh2D nm = *cur;
                        nm.color = glm::vec4(glm::vec3(accent), state.animT);
                        state.indicatorMesh.set<Component::Mesh2D>(nm);
                    }
                } else if (t.style == Component::UIToggleStyle::Switch && state.indicatorTransform.is_alive()) {
                    const float knobD = trkSize.y - 6.f;
                    const float kx = 3.f + state.animT * (trkSize.x - knobD - 6.f);
                    if (auto* tr = state.indicatorTransform.try_get_mut<Component::Transform2D>()) {
                        tr->position = {kx, trackY + 3.f};
                    }
                } else if (t.style == Component::UIToggleStyle::Radio && state.indicatorTransform.is_alive()) {
                    const float dotD = 10.f * state.animT;
                    const float pad = (trkSize.x - dotD) * 0.5f;
                    if (auto* tr = state.indicatorTransform.try_get_mut<Component::Transform2D>()) {
                        tr->position = {pad, trackY + pad};
                        tr->scale = {dotD, dotD};
                    }
                }
            });
    }
};

} // namespace Module
} // namespace Lu
