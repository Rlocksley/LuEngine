#pragma once

#include "flecs.h"
#include "UIGauge.hpp"
#include "UITheme.hpp"
#include "component/Transform2D.hpp"
#include "component/Transform2DGpu.hpp"
#include "component/Mesh2D.hpp"
#include "component/Text2D.hpp"
#include <algorithm>
#include <cmath>
#include <vector>

namespace Lu {
namespace Module {

namespace UIGaugeDetail {
    inline void destroyEntity(flecs::entity& e) {
        if (e.id() != 0 && e.is_alive()) e.destruct();
        e = flecs::entity{};
    }

    inline void destroyProgressParts(Component::UIProgressBarState& s) {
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

    inline flecs::entity resolveProgressPipeline(flecs::world w, const flecs::entity overridePipe) {
        if (overridePipe.id() != 0) return overridePipe;
        if (const auto* th = UI::Style::tryGetTheme(w)) {
            if (th->progressPipeline.id() != 0) return th->progressPipeline;
        }
        return w.lookup(UI::DefaultAsset::ProgressPipe);
    }

    inline std::string resolveBarLabel(const Component::UIProgressBar& bar, const float val) {
        if (bar.formatLabel) return bar.formatLabel(val);
        return bar.label;
    }

    inline std::string resolveRadialLabel(const Component::UIRadialGauge& g, const float val) {
        if (g.formatLabel) return g.formatLabel(val);
        return g.label;
    }

    inline glm::vec2 resolveRadialSize(const Component::UIRadialGauge& g) {
        if (g.size.x > 0.f && g.size.y > 0.f) return g.size;
        const float d = std::max(8.f, g.radius * 2.f);
        return {d, d};
    }

    inline void buildProgressParts(flecs::entity e, const Component::UIProgressBar& bar,
                                   Component::UIProgressBarState& state) {
        flecs::world w = e.world();
        const auto* th = UI::Style::tryGetTheme(w);
        state.appliedThemeVersion = th ? th->version : 0u;
        const float v = std::clamp(bar.value, 0.f, 1.f);
        state.displayedValue = v;
        state.trailValue = v;
        state.appliedValue = v;
        state.appliedTrail = v;

        const flecs::entity quad = UI::Style::resolveMesh(w, bar.mesh);
        const flecs::entity surfPipe = UI::Style::resolveSurfacePipeline(w, bar.surfacePipeline, 1.f);
        const flecs::entity progPipe = resolveProgressPipeline(w, bar.progressPipeline);
        const flecs::entity font = UI::Style::resolveFont(w, bar.font);
        const flecs::entity fontPipe = UI::Style::resolveFontPipeline(w, bar.fontPipeline);

        const glm::vec4 bgCol = (bar.backgroundColor.a > 0.001f)
            ? bar.backgroundColor : (th ? th->slot.idle.fill : UI::srgb(0.05f, 0.08f, 0.12f, 1.f));
        const glm::vec4 bdrCol = (bar.borderColor.a > 0.001f)
            ? bar.borderColor : (th ? th->slot.idle.border : UI::srgb(0.24f, 0.34f, 0.46f, 1.f));
        const glm::vec4 fillA = (bar.fillColor.a > 0.001f)
            ? bar.fillColor : (th ? th->accent : UI::srgb(0.24f, 0.76f, 0.98f, 1.f));
        const glm::vec4 fillB = (bar.fillEndColor.a > 0.001f) ? bar.fillEndColor : fillA;

        if (quad.id() != 0 && surfPipe.id() != 0) {
            Component::UISurface bgSurf{};
            bgSurf.fill = bgCol;
            bgSurf.border = bdrCol;
            bgSurf.cornerRadius = bar.cornerRadius;
            bgSurf.borderWidth = bar.showBorder ? 1.5f : 0.f;
            bgSurf.gradient = -0.08f;
            bgSurf.bevelStrength = 0.10f;

            state.bgTransform = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.positionZ = 1u, .scale = bar.size})
                .add<Component::Transform2DGpu>();
            state.bgMesh = w.entity().set(flecs::Parent{state.bgTransform})
                .set(Component::Mesh2D{
                    .mesh = quad, .pipeline = surfPipe, .color = bgSurf.fill,
                    .params = UI::Style::encodeSurfaceParams(bgSurf), .extra = bgSurf.border
                });
        }

        const float inset = bar.showBorder ? 2.f : 0.f;
        const glm::vec2 innerSz = glm::max(bar.size - glm::vec2(inset * 2.f), glm::vec2(2.f));
        const float innerRad = std::max(0.f, bar.cornerRadius - inset * 0.75f);

        if (quad.id() != 0 && progPipe.id() != 0) {
            // Damage / delta lag trail bar (z = 2)
            if (bar.trailSmoothTime > 1e-4f) {
                state.trailTransform = w.entity().set(flecs::Parent{e})
                    .set<Component::Transform2D>({.position = {inset, inset}, .positionZ = 2u, .scale = innerSz})
                    .add<Component::Transform2DGpu>();
                state.trailMesh = w.entity().set(flecs::Parent{state.trailTransform})
                    .set(Component::Mesh2D{
                        .mesh = quad, .pipeline = progPipe,
                        .color = bar.trailColor,
                        .uvRect = bar.trailColor,
                        .params = {v, 0.f, innerRad, 0.f},
                        .extra = {0.f, 0.f, 0.f, 0.f}
                    });
            }

            // Primary fill bar (z = 3)
            state.fillTransform = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.position = {inset, inset}, .positionZ = 3u, .scale = innerSz})
                .add<Component::Transform2DGpu>();
            state.fillMesh = w.entity().set(flecs::Parent{state.fillTransform})
                .set(Component::Mesh2D{
                    .mesh = quad, .pipeline = progPipe,
                    .color = fillA,
                    .uvRect = fillB,
                    .params = {v, 0.f, innerRad, static_cast<float>(bar.segments)},
                    .extra = {bar.shimmerSpeed, bar.leadingSpark, 0.f, 0.f}
                });
        }

        // Centered label (z = 4) — always allocate so runtime label mutations work with zero rebuilds
        const std::string txt = resolveBarLabel(bar, v);
        state.appliedLabel = txt;
        if (font.id() != 0 && fontPipe.id() != 0) {
            const glm::vec4 lblCol = (bar.labelColor.a > 0.001f)
                ? bar.labelColor : (th ? th->textPrimary : UI::srgb(0.95f, 0.97f, 1.f, 1.f));
            state.textTransform = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({
                    .position = {bar.size.x * 0.5f, (bar.size.y - bar.fontSize) * 0.5f - 1.f},
                    .positionZ = 4u
                })
                .add<Component::Transform2DGpu>();
            state.textLeaf = w.entity().set(flecs::Parent{state.textTransform})
                .set(Component::Text2D{
                    .text = txt, .font = font, .pipeline = fontPipe,
                    .color = lblCol, .size = bar.fontSize, .lineSpacing = 1.0f, .align = Lu::TextAlign::Center
                });
        }

        e.set<Component::UIRect>({bar.size});
    }

    inline void buildRadialParts(flecs::entity e, const Component::UIRadialGauge& g,
                                 Component::UIRadialGaugeState& state) {
        flecs::world w = e.world();
        const auto* th = UI::Style::tryGetTheme(w);
        state.appliedThemeVersion = th ? th->version : 0u;
        const float v = std::clamp(g.value, 0.f, 1.f);
        state.displayedValue = v;
        state.appliedValue = v;

        const glm::vec2 sz = resolveRadialSize(g);
        const bool isSweep = (g.mode == Component::UIRadialMode::CooldownSweep);
        const uint32_t baseZ = (g.localZOffset > 0u) ? g.localZOffset : (isSweep ? 5u : 1u);

        const flecs::entity quad = UI::Style::resolveMesh(w, g.mesh);
        const flecs::entity surfPipe = UI::Style::resolveSurfacePipeline(w, g.surfacePipeline, 1.f);
        const flecs::entity glassPipe = UI::Style::resolveSurfacePipeline(w, g.surfacePipeline, 0.5f);
        const flecs::entity progPipe = resolveProgressPipeline(w, g.progressPipeline);
        const flecs::entity font = UI::Style::resolveFont(w, g.font);
        const flecs::entity fontPipe = UI::Style::resolveFontPipeline(w, g.fontPipeline);

        const glm::vec4 accent = th ? th->accent : UI::srgb(0.24f, 0.76f, 0.98f, 1.f);
        const glm::vec4 fillA = (g.fillColor.a > 0.001f)
            ? g.fillColor
            : (isSweep ? UI::srgb(0.01f, 0.02f, 0.04f, 0.72f) : accent);
        const glm::vec4 fillB = (g.fillEndColor.a > 0.001f)
            ? g.fillEndColor
            : (isSweep ? accent : fillA);

        // Background track for Ring / LiquidOrb
        if (!isSweep && g.showBack && quad.id() != 0) {
            if (g.mode == Component::UIRadialMode::Ring && progPipe.id() != 0) {
                const glm::vec4 trackCol = (g.backColor.a > 0.001f)
                    ? g.backColor : UI::srgb(0.06f, 0.09f, 0.14f, 0.85f);
                state.backTransform = w.entity().set(flecs::Parent{e})
                    .set<Component::Transform2D>({.positionZ = baseZ, .scale = sz})
                    .add<Component::Transform2DGpu>();
                state.backMesh = w.entity().set(flecs::Parent{state.backTransform})
                    .set(Component::Mesh2D{
                        .mesh = quad, .pipeline = progPipe,
                        .color = trackCol, .uvRect = trackCol,
                        .params = {1.f, 1.f, g.thickness, 0.f},
                        .extra = {1.f, 0.f, 0.f, 0.f}
                    });
            } else if (g.mode == Component::UIRadialMode::LiquidOrb && surfPipe.id() != 0) {
                Component::UISurface orbBack{};
                orbBack.fill = (g.backColor.a > 0.001f) ? g.backColor : UI::srgb(0.04f, 0.06f, 0.10f, 1.f);
                orbBack.border = (g.frameColor.a > 0.001f) ? g.frameColor : (th ? th->panelElevated.border : UI::srgb(0.32f, 0.44f, 0.58f, 1.f));
                orbBack.cornerRadius = std::min(sz.x, sz.y) * 0.5f;
                orbBack.borderWidth = g.showFrame ? 2.5f : 0.f;
                orbBack.gradient = -0.10f;
                orbBack.bevelStrength = 0.25f;

                state.backTransform = w.entity().set(flecs::Parent{e})
                    .set<Component::Transform2D>({.positionZ = baseZ, .scale = sz})
                    .add<Component::Transform2DGpu>();
                state.backMesh = w.entity().set(flecs::Parent{state.backTransform})
                    .set(Component::Mesh2D{
                        .mesh = quad, .pipeline = surfPipe,
                        .color = orbBack.fill,
                        .params = UI::Style::encodeSurfaceParams(orbBack),
                        .extra = orbBack.border
                    });
            }
        }

        // Primary SDF progress layer (mode 1 = Ring, 2 = LiquidOrb, 3 = CooldownSweep)
        if (quad.id() != 0 && progPipe.id() != 0) {
            const float orbInset = (g.mode == Component::UIRadialMode::LiquidOrb && g.showFrame) ? 3.f : 0.f;
            const glm::vec2 radSz = glm::max(sz - glm::vec2(orbInset * 2.f), glm::vec2(2.f));

            glm::vec4 params{v, 1.f, g.thickness, g.startAngle};
            glm::vec4 extra{g.clockwise ? 1.f : -1.f, 0.f, 0.f, 0.f};
            if (g.mode == Component::UIRadialMode::LiquidOrb) {
                params = {v, 2.f, g.waveAmplitude, g.waveSpeed};
                extra = {g.rimGlowStrength, 0.f, 0.f, 0.f};
            } else if (isSweep) {
                params = {v, 3.f, g.clockwise ? 1.f : -1.f, g.startAngle};
                extra = {g.rimGlowStrength, 0.f, 0.f, 0.f};
            }

            state.radialTransform = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.position = {orbInset, orbInset}, .positionZ = baseZ + 1u, .scale = radSz})
                .add<Component::Transform2DGpu>();
            state.radialMesh = w.entity().set(flecs::Parent{state.radialTransform})
                .set(Component::Mesh2D{
                    .mesh = quad, .pipeline = progPipe,
                    .color = fillA,
                    .uvRect = fillB,
                    .params = params,
                    .extra = extra
                });
        }

        // Subtle outer glossy glass rim for LiquidOrb
        if (g.mode == Component::UIRadialMode::LiquidOrb && g.showFrame && quad.id() != 0 && glassPipe.id() != 0) {
            Component::UISurface rim{};
            rim.fill = {0.f, 0.f, 0.f, 0.005f};
            rim.border = (g.frameColor.a > 0.001f) ? g.frameColor : (th ? th->panelElevated.border : UI::srgb(0.45f, 0.56f, 0.70f, 0.9f));
            rim.cornerRadius = std::min(sz.x, sz.y) * 0.5f;
            rim.borderWidth = 2.5f;
            rim.bevelStrength = 0.35f;

            state.frameTransform = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.positionZ = baseZ + 2u, .scale = sz})
                .add<Component::Transform2DGpu>();
            state.frameMesh = w.entity().set(flecs::Parent{state.frameTransform})
                .set(Component::Mesh2D{
                    .mesh = quad, .pipeline = glassPipe,
                    .color = rim.fill,
                    .params = UI::Style::encodeSurfaceParams(rim),
                    .extra = rim.border
                });
        }

        // Centered label — always allocate so runtime label mutations (e.g. CooldownSweep countdown) work with zero rebuilds
        const std::string txt = resolveRadialLabel(g, v);
        state.appliedLabel = txt;
        if (font.id() != 0 && fontPipe.id() != 0) {
            const glm::vec4 lblCol = (g.labelColor.a > 0.001f)
                ? g.labelColor : (th ? th->textPrimary : UI::srgb(0.96f, 0.98f, 1.f, 1.f));
            state.textTransform = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({
                    .position = {sz.x * 0.5f, (sz.y - g.fontSize) * 0.5f - 1.f},
                    .positionZ = baseZ + 3u
                })
                .add<Component::Transform2DGpu>();
            state.textLeaf = w.entity().set(flecs::Parent{state.textTransform})
                .set(Component::Text2D{
                    .text = txt, .font = font, .pipeline = fontPipe,
                    .color = lblCol, .size = g.fontSize, .lineSpacing = 1.0f, .align = Lu::TextAlign::Center
                });
        }

        // Only publish UIRect when standalone (preserve UIButton's UIRect when composed as CooldownSweep)
        if (!isSweep || !e.has<Component::UIRect>()) {
            e.set<Component::UIRect>({sz});
        }
    }
} // namespace UIGaugeDetail

struct UIGauge {
    explicit UIGauge(flecs::world& world) {
        world.component<Component::UIProgressBar>();
        world.component<Component::UIProgressBarState>();
        world.component<Component::UIProgressBarDirty>();
        world.component<Component::UIRadialGauge>();
        world.component<Component::UIRadialGaugeState>();
        world.component<Component::UIRadialGaugeDirty>();

        // ---- 1. UIProgressBar Lifecycle (Dirty-Tag Observer Pair + immediate PreUpdate Build + Single OnRemove) ----
        world.observer<const Component::UIProgressBar>()
            .with<Component::Transform2D>().filter()
            .event(flecs::OnSet)
            .each([](flecs::entity e, const Component::UIProgressBar&) { e.add<Component::UIProgressBarDirty>(); });

        world.observer()
            .with<Component::UIProgressBar>().filter()
            .with<Component::Transform2D>()
            .event(flecs::OnAdd)
            .each([](flecs::entity e) { e.add<Component::UIProgressBarDirty>(); });

        world.system<const Component::UIProgressBar, const Component::Transform2D>("Build UIProgressBar")
            .with<Component::UIProgressBarDirty>()
            .kind(flecs::PreUpdate)
            .immediate()
            .run([](flecs::iter& it) {
                struct Pending { flecs::entity e; Component::UIProgressBar bar; };
                std::vector<Pending> batch;
                while (it.next()) {
                    auto bars = it.field<const Component::UIProgressBar>(0);
                    for (size_t i = 0; i < it.count(); ++i) batch.push_back({it.entity(i), bars[i]});
                }
                for (auto& item : batch) {
                    if (!item.e.is_alive()) continue;
                    Component::UIProgressBarState state;
                    if (auto* prev = item.e.try_get_mut<Component::UIProgressBarState>()) {
                        UIGaugeDetail::destroyProgressParts(*prev);
                    }
                    UIGaugeDetail::buildProgressParts(item.e, item.bar, state);
                    item.e.set<Component::UIProgressBarState>(state);
                    item.e.remove<Component::UIProgressBarDirty>();
                }
            });

        world.observer<const Component::Transform2D, const Component::UIProgressBar>()
            .event(flecs::OnRemove)
            .each([](flecs::entity e, const Component::Transform2D&, const Component::UIProgressBar&) {
                if (auto* st = e.try_get_mut<Component::UIProgressBarState>()) {
                    UIGaugeDetail::destroyProgressParts(*st);
                }
                e.remove<Component::UIProgressBarState>();
                e.remove<Component::UIProgressBarDirty>();
            });

        // Zero-rebuild smooth value + damage-trail + label + theme update
        world.system<const Component::UIProgressBar, Component::UIProgressBarState>("UIProgressBar Update")
            .each([](flecs::iter& it, size_t row, const Component::UIProgressBar& bar,
                     Component::UIProgressBarState& state) {
                flecs::entity e = it.entity(row);
                flecs::world w = e.world();
                const float dt = it.delta_time();
                const float target = std::clamp(bar.value, 0.f, 1.f);

                // Primary bar smoothing
                const float valAlpha = (bar.valueSmoothTime <= 1e-4f) ? 1.f : (1.f - std::exp(-dt / bar.valueSmoothTime));
                state.displayedValue += (target - state.displayedValue) * valAlpha;
                if (std::fabs(target - state.displayedValue) < 1e-4f) state.displayedValue = target;

                // Trail bar: snaps upward immediately on heal, eases down slowly on damage
                if (bar.trailSmoothTime > 1e-4f) {
                    if (target > state.trailValue) {
                        state.trailValue = state.displayedValue;
                    } else {
                        const float trailAlpha = 1.f - std::exp(-dt / bar.trailSmoothTime);
                        state.trailValue += (target - state.trailValue) * trailAlpha;
                        if (std::fabs(target - state.trailValue) < 1e-4f) state.trailValue = target;
                    }
                } else {
                    state.trailValue = state.displayedValue;
                }

                const auto* th = UI::Style::tryGetTheme(w);
                const uint32_t themeVer = th ? th->version : 0u;
                const bool themeChanged = (themeVer != state.appliedThemeVersion);

                if ((std::fabs(state.displayedValue - state.appliedValue) > 1e-4f || themeChanged) &&
                    state.fillMesh.is_alive()) {
                    state.appliedValue = state.displayedValue;
                    if (const auto* cur = state.fillMesh.try_get<Component::Mesh2D>()) {
                        Component::Mesh2D nm = *cur;
                        nm.params.x = state.displayedValue;
                        if (themeChanged && th && bar.fillColor.a <= 0.001f) {
                            nm.color = th->accent;
                            if (bar.fillEndColor.a <= 0.001f) nm.uvRect = th->accent;
                        }
                        state.fillMesh.set<Component::Mesh2D>(nm);
                    }
                }

                if ((std::fabs(state.trailValue - state.appliedTrail) > 1e-4f) && state.trailMesh.is_alive()) {
                    state.appliedTrail = state.trailValue;
                    if (const auto* cur = state.trailMesh.try_get<Component::Mesh2D>()) {
                        Component::Mesh2D nm = *cur;
                        nm.params.x = state.trailValue;
                        state.trailMesh.set<Component::Mesh2D>(nm);
                    }
                }

                if (themeChanged && th && state.bgMesh.is_alive()) {
                    if (const auto* cur = state.bgMesh.try_get<Component::Mesh2D>()) {
                        Component::Mesh2D nm = *cur;
                        if (bar.backgroundColor.a <= 0.001f) nm.color = th->slot.idle.fill;
                        if (bar.borderColor.a <= 0.001f) nm.extra = th->slot.idle.border;
                        state.bgMesh.set<Component::Mesh2D>(nm);
                    }
                }

                const std::string wantTxt = UIGaugeDetail::resolveBarLabel(bar, target);
                if ((wantTxt != state.appliedLabel || themeChanged) && state.textLeaf.is_alive()) {
                    state.appliedLabel = wantTxt;
                    if (const auto* cur = state.textLeaf.try_get<Component::Text2D>()) {
                        Component::Text2D nt = *cur;
                        nt.text = wantTxt;
                        if (th && bar.labelColor.a <= 0.001f) nt.color = th->textPrimary;
                        state.textLeaf.set<Component::Text2D>(nt);
                    }
                }
                state.appliedThemeVersion = themeVer;
            });

        // ---- 2. UIRadialGauge Lifecycle ----
        world.observer<const Component::UIRadialGauge>()
            .with<Component::Transform2D>().filter()
            .event(flecs::OnSet)
            .each([](flecs::entity e, const Component::UIRadialGauge&) { e.add<Component::UIRadialGaugeDirty>(); });

        world.observer()
            .with<Component::UIRadialGauge>().filter()
            .with<Component::Transform2D>()
            .event(flecs::OnAdd)
            .each([](flecs::entity e) { e.add<Component::UIRadialGaugeDirty>(); });

        world.system<const Component::UIRadialGauge, const Component::Transform2D>("Build UIRadialGauge")
            .with<Component::UIRadialGaugeDirty>()
            .kind(flecs::PreUpdate)
            .immediate()
            .run([](flecs::iter& it) {
                struct Pending { flecs::entity e; Component::UIRadialGauge gauge; };
                std::vector<Pending> batch;
                while (it.next()) {
                    auto gauges = it.field<const Component::UIRadialGauge>(0);
                    for (size_t i = 0; i < it.count(); ++i) batch.push_back({it.entity(i), gauges[i]});
                }
                for (auto& item : batch) {
                    if (!item.e.is_alive()) continue;
                    Component::UIRadialGaugeState state;
                    if (auto* prev = item.e.try_get_mut<Component::UIRadialGaugeState>()) {
                        UIGaugeDetail::destroyRadialParts(*prev);
                    }
                    UIGaugeDetail::buildRadialParts(item.e, item.gauge, state);
                    item.e.set<Component::UIRadialGaugeState>(state);
                    item.e.remove<Component::UIRadialGaugeDirty>();
                }
            });

        world.observer<const Component::Transform2D, const Component::UIRadialGauge>()
            .event(flecs::OnRemove)
            .each([](flecs::entity e, const Component::Transform2D&, const Component::UIRadialGauge&) {
                if (auto* st = e.try_get_mut<Component::UIRadialGaugeState>()) {
                    UIGaugeDetail::destroyRadialParts(*st);
                }
                e.remove<Component::UIRadialGaugeState>();
                e.remove<Component::UIRadialGaugeDirty>();
            });

        // Zero-rebuild smooth value + label + theme update
        world.system<const Component::UIRadialGauge, Component::UIRadialGaugeState>("UIRadialGauge Update")
            .each([](flecs::iter& it, size_t row, const Component::UIRadialGauge& g,
                     Component::UIRadialGaugeState& state) {
                flecs::entity e = it.entity(row);
                flecs::world w = e.world();
                const float dt = it.delta_time();
                const float target = std::clamp(g.value, 0.f, 1.f);

                const float alpha = (g.smoothTime <= 1e-4f) ? 1.f : (1.f - std::exp(-dt / g.smoothTime));
                state.displayedValue += (target - state.displayedValue) * alpha;
                if (std::fabs(target - state.displayedValue) < 1e-4f) state.displayedValue = target;

                const auto* th = UI::Style::tryGetTheme(w);
                const uint32_t themeVer = th ? th->version : 0u;
                const bool themeChanged = (themeVer != state.appliedThemeVersion);

                if ((std::fabs(state.displayedValue - state.appliedValue) > 1e-4f || themeChanged) &&
                    state.radialMesh.is_alive()) {
                    state.appliedValue = state.displayedValue;
                    if (const auto* cur = state.radialMesh.try_get<Component::Mesh2D>()) {
                        Component::Mesh2D nm = *cur;
                        nm.params.x = state.displayedValue;
                        if (themeChanged && th) {
                            if (g.mode == Component::UIRadialMode::CooldownSweep) {
                                if (g.fillEndColor.a <= 0.001f) nm.uvRect = th->accent;
                            } else if (g.fillColor.a <= 0.001f) {
                                nm.color = th->accent;
                                if (g.fillEndColor.a <= 0.001f) nm.uvRect = th->accent;
                            }
                        }
                        state.radialMesh.set<Component::Mesh2D>(nm);
                    }
                }

                const std::string wantTxt = UIGaugeDetail::resolveRadialLabel(g, target);
                if ((wantTxt != state.appliedLabel || themeChanged) && state.textLeaf.is_alive()) {
                    state.appliedLabel = wantTxt;
                    if (const auto* cur = state.textLeaf.try_get<Component::Text2D>()) {
                        Component::Text2D nt = *cur;
                        nt.text = wantTxt;
                        if (th && g.labelColor.a <= 0.001f) nt.color = th->textPrimary;
                        state.textLeaf.set<Component::Text2D>(nt);
                    }
                }
                state.appliedThemeVersion = themeVer;
            });
    }
};

} // namespace Module
} // namespace Lu
