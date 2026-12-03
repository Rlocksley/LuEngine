#pragma once

#include "flecs.h"
#include "UIGauge.hpp"
#include "UIAnchor.hpp"
#include "AssetManager.hpp"
#include "component/Transform2D.hpp"
#include "component/Transform2DGpu.hpp"
#include "component/Mesh2D.hpp"
#include "component/Text2D.hpp"
#include <algorithm>
#include <cmath>

namespace Lu {
namespace Module {

namespace UIGaugeDetail {
    inline void destroyEntity(flecs::entity& e) {
        if (e.id() != 0 && e.is_alive()) e.destruct();
        e = flecs::entity{};
    }

    inline void destroyBarParts(Component::UIProgressBarState& s) {
        destroyEntity(s.bgTransform);    s.bgMesh = flecs::entity{};
        destroyEntity(s.trailTransform); s.trailMesh = flecs::entity{};
        destroyEntity(s.fillTransform);  s.fillMesh = flecs::entity{};
        destroyEntity(s.textTransform);  s.textLeaf = flecs::entity{};
    }

    inline void destroyRadialParts(Component::UIRadialGaugeState& s) {
        destroyEntity(s.backTransform);   s.backMesh = flecs::entity{};
        destroyEntity(s.radialTransform); s.radialMesh = flecs::entity{};
        destroyEntity(s.frameTransform);  s.frameMesh = flecs::entity{};
        destroyEntity(s.textTransform);   s.textLeaf = flecs::entity{};
    }

    inline void buildBarParts(flecs::entity e, const Component::UIProgressBar& bar, Component::UIProgressBarState& state) {
        flecs::world w = e.world();
        const flecs::entity quad = UI::Style::resolveMesh(w, {});
        const flecs::entity crispPipe = UI::Style::resolveSurfacePipeline(w, {}, bar.backgroundColor.a);
        const flecs::entity progPipe = UI::Style::resolveProgressPipeline(w, {});
        const flecs::entity font = UI::Style::resolveFont(w, {});
        const flecs::entity fontPipe = UI::Style::resolveFontPipeline(w, {});

        const float val = std::clamp(bar.value, 0.f, 1.f);
        state.trailValue = val;
        state.appliedValue = val;
        state.appliedTrail = val;
        state.appliedLabel = bar.label;

        const float inset = std::max(bar.borderWidth, 1.f);
        const glm::vec2 innerSize = glm::max(bar.size - glm::vec2(2.f * inset), glm::vec2(1.f));
        const float innerR = std::max(0.f, bar.cornerRadius - inset * 0.5f);

        if (quad.id() != 0 && crispPipe.id() != 0) {
            state.bgTransform = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.positionZ = 1u, .scale = bar.size})
                .add<Component::Transform2DGpu>();
            state.bgMesh = w.entity().set(flecs::Parent{state.bgTransform})
                .set(Component::Mesh2D{
                    .mesh = quad, .pipeline = crispPipe, .color = bar.backgroundColor,
                    .params = glm::vec4(bar.cornerRadius, bar.borderWidth, 0.10f, -0.14f),
                    .extra = bar.borderColor
                });
        }

        if (quad.id() != 0 && progPipe.id() != 0) {
            if (bar.trailSmoothTime > 0.f) {
                state.trailTransform = w.entity().set(flecs::Parent{e})
                    .set<Component::Transform2D>({.position = {inset, inset}, .positionZ = 2u, .scale = innerSize})
                    .add<Component::Transform2DGpu>();
                state.trailMesh = w.entity().set(flecs::Parent{state.trailTransform})
                    .set(Component::Mesh2D{
                        .mesh = quad, .pipeline = progPipe, .color = bar.trailColor,
                        .uvRect = bar.trailColor,
                        .params = glm::vec4(val, innerR, 0.f, 0.f),
                        .extra = glm::vec4(0.f, 0.f, 1.f, 0.f)
                    });
            }

            state.fillTransform = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.position = {inset, inset}, .positionZ = 3u, .scale = innerSize})
                .add<Component::Transform2DGpu>();
            state.fillMesh = w.entity().set(flecs::Parent{state.fillTransform})
                .set(Component::Mesh2D{
                    .mesh = quad, .pipeline = progPipe, .color = bar.fillColor,
                    .uvRect = bar.fillEndColor,
                    .params = glm::vec4(val, innerR, static_cast<float>(bar.segments), 0.f),
                    .extra = glm::vec4(bar.shimmerSpeed, bar.leadingGlow, 1.f, 0.f)
                });
        }

        if (!bar.label.empty() && font.id() != 0 && fontPipe.id() != 0) {
            const auto metrics = Core::GetAssetManager().measureText(font, bar.label, bar.fontSize, 1.f, 0.f);
            const float ty = std::max(0.f, (bar.size.y - metrics.size.y) * 0.5f);
            state.textTransform = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.position = {bar.size.x * 0.5f, ty}, .positionZ = 4u})
                .add<Component::Transform2DGpu>();
            state.textLeaf = w.entity().set(flecs::Parent{state.textTransform})
                .set(Component::Text2D{
                    .text = bar.label, .font = font, .pipeline = fontPipe,
                    .color = bar.textColor, .size = bar.fontSize, .align = Lu::TextAlign::Center
                });
        }

        e.set<Component::UIRect>({bar.size});
    }

    inline void buildRadialParts(flecs::entity e, const Component::UIRadialGauge& g, Component::UIRadialGaugeState& state) {
        flecs::world w = e.world();
        const flecs::entity quad = UI::Style::resolveMesh(w, {});
        const flecs::entity glassPipe = UI::Style::resolveSurfacePipeline(w, {}, 0.5f);
        const flecs::entity progPipe = UI::Style::resolveProgressPipeline(w, {});
        const flecs::entity font = UI::Style::resolveFont(w, {});
        const flecs::entity fontPipe = UI::Style::resolveFontPipeline(w, {});

        const glm::vec2 sz(g.radius * 2.f, g.radius * 2.f);
        const float val = std::clamp(g.value, 0.f, 1.f);
        const uint32_t baseZ = g.layerOffset;

        if (quad.id() != 0 && glassPipe.id() != 0 && g.backColor.a > 0.001f &&
            g.mode != Component::UIRadialMode::CooldownSweep) {
            state.backTransform = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.positionZ = baseZ + 1u, .scale = sz})
                .add<Component::Transform2DGpu>();
            state.backMesh = w.entity().set(flecs::Parent{state.backTransform})
                .set(Component::Mesh2D{
                    .mesh = quad, .pipeline = glassPipe, .color = g.backColor,
                    .params = glm::vec4(g.radius, 0.f, 0.05f, -0.10f)
                });
        }

        if (quad.id() != 0 && progPipe.id() != 0) {
            const float paramY = (g.mode == Component::UIRadialMode::LiquidOrb) ? g.waveAmplitude : g.thickness;
            state.radialTransform = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.positionZ = baseZ + 2u, .scale = sz})
                .add<Component::Transform2DGpu>();
            state.radialMesh = w.entity().set(flecs::Parent{state.radialTransform})
                .set(Component::Mesh2D{
                    .mesh = quad, .pipeline = progPipe,
                    .color = g.color, .uvRect = g.secondaryColor,
                    .params = glm::vec4(val, paramY, g.startAngle, static_cast<float>(g.mode)),
                    .extra = glm::vec4(g.animSpeed, g.glowIntensity, g.clockwise ? 1.f : -1.f, g.frameWidth)
                });
        }

        if (quad.id() != 0 && glassPipe.id() != 0 && g.frameWidth > 0.01f && g.frameColor.a > 0.001f &&
            g.mode != Component::UIRadialMode::CooldownSweep) {
            state.frameTransform = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.positionZ = baseZ + 3u, .scale = sz})
                .add<Component::Transform2DGpu>();
            state.frameMesh = w.entity().set(flecs::Parent{state.frameTransform})
                .set(Component::Mesh2D{
                    .mesh = quad, .pipeline = glassPipe,
                    .color = glm::vec4(0.f, 0.f, 0.f, 0.f),
                    .params = glm::vec4(g.radius, g.frameWidth, 0.25f, 0.f),
                    .extra = g.frameColor
                });
        }

        if (!g.text.empty() && font.id() != 0 && fontPipe.id() != 0) {
            const auto metrics = Core::GetAssetManager().measureText(font, g.text, g.fontSize, 1.f, 0.f);
            state.textTransform = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.position = {g.radius, std::max(0.f, g.radius - metrics.size.y * 0.5f)},
                                              .positionZ = baseZ + 4u})
                .add<Component::Transform2DGpu>();
            state.textLeaf = w.entity().set(flecs::Parent{state.textTransform})
                .set(Component::Text2D{
                    .text = g.text, .font = font, .pipeline = fontPipe,
                    .color = g.textColor, .size = g.fontSize, .align = Lu::TextAlign::Center
                });
        }

        state.appliedValue = val;
        state.appliedText = g.text;
        if (!e.has<Component::UIRect>()) e.set<Component::UIRect>({sz});
    }
} // namespace UIGaugeDetail

struct UIGauge {
    explicit UIGauge(flecs::world& world) {
        world.component<Component::UIProgressBar>();
        world.component<Component::UIProgressBarState>();
        world.component<Component::UIRadialGauge>();
        world.component<Component::UIRadialGaugeState>();

        // ---- UIProgressBar lifecycle ----
        world.observer<const Component::UIProgressBar>()
            .with<Component::Transform2D>().filter()
            .event(flecs::OnSet)
            .each([](flecs::entity e, const Component::UIProgressBar& bar) {
                Component::UIProgressBarState state;
                if (auto* prev = e.try_get_mut<Component::UIProgressBarState>()) {
                    const float prevTrail = prev->trailValue;
                    UIGaugeDetail::destroyBarParts(*prev);
                    UIGaugeDetail::buildBarParts(e, bar, state);
                    state.trailValue = prevTrail;
                } else {
                    UIGaugeDetail::buildBarParts(e, bar, state);
                }
                e.set<Component::UIProgressBarState>(state);
            });

        world.observer<const Component::Transform2D>()
            .with<Component::UIProgressBar>().filter()
            .without<Component::UIProgressBarState>()
            .event(flecs::OnAdd)
            .each([](flecs::entity e, const Component::Transform2D&) {
                if (const auto* bar = e.try_get<Component::UIProgressBar>()) {
                    Component::UIProgressBarState state;
                    UIGaugeDetail::buildBarParts(e, *bar, state);
                    e.set<Component::UIProgressBarState>(state);
                }
            });

        world.observer<const Component::UIProgressBar>()
            .event(flecs::OnRemove)
            .each([](flecs::entity e, const Component::UIProgressBar&) {
                if (auto* state = e.try_get_mut<Component::UIProgressBarState>()) {
                    UIGaugeDetail::destroyBarParts(*state);
                }
                e.remove<Component::UIProgressBarState>();
            });

        // Zero-rebuild live updates for UIProgressBar (value, damage-lag trail, label)
        world.system<const Component::UIProgressBar, Component::UIProgressBarState>("UIProgressBar update")
            .kind(flecs::OnUpdate)
            .each([](flecs::iter& it, size_t, const Component::UIProgressBar& bar, Component::UIProgressBarState& state) {
                const float val = std::clamp(bar.value, 0.f, 1.f);
                const float dt = std::clamp(it.delta_time(), 0.f, 0.1f);

                if (bar.trailSmoothTime > 0.f) {
                    if (val > state.trailValue) {
                        state.trailValue = val;
                    } else {
                        const float alpha = 1.f - std::exp(-dt / bar.trailSmoothTime);
                        state.trailValue = std::fabs(state.trailValue - val) < 1e-4f
                            ? val
                            : state.trailValue + (val - state.trailValue) * alpha;
                    }
                } else {
                    state.trailValue = val;
                }

                if (std::fabs(val - state.appliedValue) > 1e-4f && state.fillMesh.id() != 0 && state.fillMesh.is_alive()) {
                    auto m = state.fillMesh.get<Component::Mesh2D>();
                    m.params.x = val;
                    state.fillMesh.set<Component::Mesh2D>(m);
                    state.appliedValue = val;
                }
                if (std::fabs(state.trailValue - state.appliedTrail) > 1e-4f &&
                    state.trailMesh.id() != 0 && state.trailMesh.is_alive()) {
                    auto m = state.trailMesh.get<Component::Mesh2D>();
                    m.params.x = state.trailValue;
                    state.trailMesh.set<Component::Mesh2D>(m);
                    state.appliedTrail = state.trailValue;
                }
                if (bar.label != state.appliedLabel && state.textLeaf.id() != 0 && state.textLeaf.is_alive()) {
                    auto tx = state.textLeaf.get<Component::Text2D>();
                    tx.text = bar.label.empty() ? std::string(" ") : bar.label;
                    state.textLeaf.set<Component::Text2D>(tx);
                    state.appliedLabel = bar.label;
                }
            });

        // ---- UIRadialGauge lifecycle ----
        world.observer<const Component::UIRadialGauge>()
            .with<Component::Transform2D>().filter()
            .event(flecs::OnSet)
            .each([](flecs::entity e, const Component::UIRadialGauge& g) {
                Component::UIRadialGaugeState state;
                if (auto* prev = e.try_get_mut<Component::UIRadialGaugeState>()) {
                    UIGaugeDetail::destroyRadialParts(*prev);
                }
                UIGaugeDetail::buildRadialParts(e, g, state);
                e.set<Component::UIRadialGaugeState>(state);
            });

        world.observer<const Component::Transform2D>()
            .with<Component::UIRadialGauge>().filter()
            .without<Component::UIRadialGaugeState>()
            .event(flecs::OnAdd)
            .each([](flecs::entity e, const Component::Transform2D&) {
                if (const auto* g = e.try_get<Component::UIRadialGauge>()) {
                    Component::UIRadialGaugeState state;
                    UIGaugeDetail::buildRadialParts(e, *g, state);
                    e.set<Component::UIRadialGaugeState>(state);
                }
            });

        world.observer<const Component::UIRadialGauge>()
            .event(flecs::OnRemove)
            .each([](flecs::entity e, const Component::UIRadialGauge&) {
                if (auto* state = e.try_get_mut<Component::UIRadialGaugeState>()) {
                    UIGaugeDetail::destroyRadialParts(*state);
                }
                e.remove<Component::UIRadialGaugeState>();
            });

        // Zero-rebuild live updates for UIRadialGauge (value & cooldown text)
        world.system<const Component::UIRadialGauge, Component::UIRadialGaugeState>("UIRadialGauge update")
            .kind(flecs::OnUpdate)
            .each([](const Component::UIRadialGauge& g, Component::UIRadialGaugeState& state) {
                const float val = std::clamp(g.value, 0.f, 1.f);
                if (std::fabs(val - state.appliedValue) > 1e-4f &&
                    state.radialMesh.id() != 0 && state.radialMesh.is_alive()) {
                    auto m = state.radialMesh.get<Component::Mesh2D>();
                    m.params.x = val;
                    state.radialMesh.set<Component::Mesh2D>(m);
                    state.appliedValue = val;
                }
                if (g.text != state.appliedText && state.textLeaf.id() != 0 && state.textLeaf.is_alive()) {
                    auto tx = state.textLeaf.get<Component::Text2D>();
                    tx.text = g.text.empty() ? std::string(" ") : g.text;
                    state.textLeaf.set<Component::Text2D>(tx);
                    state.appliedText = g.text;
                }
            });
    }
};

} // namespace Module
} // namespace Lu
