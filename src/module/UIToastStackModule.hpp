#pragma once

#include "flecs.h"
#include "UIToastStack.hpp"
#include "UITheme.hpp"
#include "UITween.hpp"
#include "ClickBox2D.hpp"
#include "AssetManager.hpp"
#include "component/Transform2D.hpp"
#include "component/Transform2DGpu.hpp"
#include "component/Mesh2D.hpp"
#include "component/Text2D.hpp"
#include "component/Clip2D.hpp"
#include <algorithm>
#include <cmath>
#include <vector>

namespace Lu {
namespace Module {

namespace UIToastDetail {
    inline void destroyEntity(flecs::entity& e) {
        if (e.id() != 0 && e.is_alive()) e.destruct();
        e = flecs::entity{};
    }

    inline void destroyToast(Component::UIToastItemRuntime& item) {
        destroyEntity(item.root);
        item.clip = {};
        item.shadowT = {}; item.shadowM = {};
        item.bodyT = {};   item.bodyM = {};
        item.accentT = {}; item.accentM = {};
        item.iconT = {};   item.iconM = {};
        item.progressT = {}; item.progressM = {};
        item.hit = {};
        item.titleT = {};    item.titleLeaf = {};
        item.bodyTextT = {}; item.bodyTextLeaf = {};
        item.pillT = {};     item.pillM = {};
        item.pillTitleT = {}; item.pillTitleLeaf = {};
        item.pillBodyT = {};  item.pillBodyLeaf = {};
    }

    inline glm::vec4 resolveSeverityColor(const Component::UITheme* th, const Component::UIToastDef& def) {
        if (def.accentColor.a > 0.001f) return def.accentColor;
        switch (def.severity) {
            case Component::UIToastSeverity::Success: return th ? th->success : UI::srgb(0.22f, 0.82f, 0.48f, 1.f);
            case Component::UIToastSeverity::Warning: return th ? th->warning : UI::srgb(0.96f, 0.74f, 0.20f, 1.f);
            case Component::UIToastSeverity::Danger:  return th ? th->danger  : UI::srgb(0.92f, 0.28f, 0.32f, 1.f);
            default:                                  return th ? th->accent  : UI::srgb(0.24f, 0.76f, 0.98f, 1.f);
        }
    }

    inline Component::UIToastItemRuntime spawnToastItem(flecs::entity stackEntity,
                                                        const Component::UIToastStack& stack,
                                                        const Component::UIToastDef& def,
                                                        const float initialY) {
        flecs::world w = stackEntity.world();
        const auto* th = UI::Style::tryGetTheme(w);
        const glm::vec4 accent = resolveSeverityColor(th, def);

        const flecs::entity quad = UI::Style::resolveMesh(w, {});
        const flecs::entity surfPipe = UI::Style::resolveSurfacePipeline(w, {}, 1.f);
        const flecs::entity glassPipe = UI::Style::resolveSurfacePipeline(w, {}, 0.5f);
        const flecs::entity softPipe = UI::Style::resolveSoftPipeline(w, {});
        const flecs::entity progPipe = (th && th->progressPipeline.id() != 0)
            ? th->progressPipeline : w.lookup(UI::DefaultAsset::ProgressPipe);
        const flecs::entity font = UI::Style::resolveFont(w, {});
        const flecs::entity fontPipe = UI::Style::resolveFontPipeline(w, {});

        Component::UIToastItemRuntime item{};
        item.def = def;
        item.currentY = initialY;
        item.initializedY = true;

        if (def.style == Component::UIToastStyle::StrategyBadge) {
            const float d = std::max(36.f, stack.badgeDiameter);
            item.itemWidth = d;
            item.itemHeight = d;

            // Spawn positioned at right edge of stack (x = -d) with slide-in tween
            item.root = w.entity().set(flecs::Parent{stackEntity})
                .set<Component::Transform2D>({.position = {48.f, initialY}, .positionZ = 2u})
                .add<Component::Transform2DGpu>()
                .set(Component::UITween{
                    .property = Component::UITweenProperty::Position,
                    .ease = Component::UIEase::EaseOutBack,
                    .from = {48.f, initialY, 0.f, 0.f},
                    .to = {-d, initialY, 0.f, 0.f},
                    .duration = 0.28f
                });

            item.clip = w.entity().set(flecs::Parent{item.root})
                .set<Component::Clip2D>({.mode = Component::Clip2DMode::Unclipped});

            // Hover-expand pill to the left of the circular badge (starts hidden at width 0 / alpha 0)
            const float pillW = stack.badgePillWidth;
            const float pillH = d - 4.f;
            if (quad.id() != 0 && glassPipe.id() != 0) {
                Component::UISurface pillSurf = th ? th->panelElevated : Component::UISurface{};
                pillSurf.fill.a = 0.0f;
                pillSurf.border = glm::vec4(glm::vec3(accent), 0.0f);
                pillSurf.cornerRadius = pillH * 0.5f;
                pillSurf.borderWidth = 1.5f;

                item.pillT = w.entity().set(flecs::Parent{item.clip})
                    .set<Component::Transform2D>({.position = {0.f, 2.f}, .positionZ = 0u, .scale = {pillW, pillH}})
                    .add<Component::Transform2DGpu>();
                item.pillM = w.entity().set(flecs::Parent{item.pillT})
                    .set(Component::Mesh2D{
                        .mesh = quad, .pipeline = glassPipe, .color = pillSurf.fill,
                        .params = UI::Style::encodeSurfaceParams(pillSurf), .extra = pillSurf.border
                    });

                if (font.id() != 0 && fontPipe.id() != 0) {
                    item.pillTitleT = w.entity().set(flecs::Parent{item.pillT})
                        .set<Component::Transform2D>({.position = {16.f / std::max(pillW, 1.f), 6.f / std::max(pillH, 1.f)}, .positionZ = 2u, .scale = {1.f / std::max(pillW, 1.f), 1.f / std::max(pillH, 1.f)}})
                        .add<Component::Transform2DGpu>();
                    item.pillTitleLeaf = w.entity().set(flecs::Parent{item.pillTitleT})
                        .set(Component::Text2D{
                            .text = def.title, .font = font, .pipeline = fontPipe,
                            .color = glm::vec4(glm::vec3(accent), 0.f),
                            .size = 13.f, .lineSpacing = 1.0f, .align = Lu::TextAlign::Left
                        });
                    if (!def.body.empty()) {
                        item.pillBodyT = w.entity().set(flecs::Parent{item.pillT})
                            .set<Component::Transform2D>({.position = {16.f / std::max(pillW, 1.f), 24.f / std::max(pillH, 1.f)}, .positionZ = 2u, .scale = {1.f / std::max(pillW, 1.f), 1.f / std::max(pillH, 1.f)}})
                            .add<Component::Transform2DGpu>();
                        item.pillBodyLeaf = w.entity().set(flecs::Parent{item.pillBodyT})
                            .set(Component::Text2D{
                                .text = def.body, .font = font, .pipeline = fontPipe,
                                .color = glm::vec4(glm::vec3(th ? th->textPrimary : UI::srgb(0.92f, 0.95f, 0.99f, 1.f)), 0.f),
                                .size = 11.f, .lineSpacing = 1.0f, .align = Lu::TextAlign::Left
                            });
                    }
                }
            }

            // Pulsing outer glow
            if (quad.id() != 0 && softPipe.id() != 0) {
                Component::UISurface glowSurf{};
                glowSurf.cornerRadius = d * 0.5f;
                glowSurf.glowMargin = 12.f;
                glowSurf.glowSoftness = 12.f;
                glowSurf.pulseSpeed = 1.1f;
                glowSurf.glow = glm::vec4(glm::vec3(accent), 0.55f);

                item.shadowT = w.entity().set(flecs::Parent{item.clip})
                    .set<Component::Transform2D>({.position = glm::vec2(-12.f), .positionZ = 1u, .scale = {d + 24.f, d + 24.f}})
                    .add<Component::Transform2DGpu>();
                item.shadowM = w.entity().set(flecs::Parent{item.shadowT})
                    .set(Component::Mesh2D{
                        .mesh = quad, .pipeline = softPipe, .color = glowSurf.glow,
                        .params = UI::Style::encodeSoftParams(glowSurf),
                        .extra = UI::Style::encodeSoftExtra(glowSurf, 0.f)
                    });
            }

            // Circular badge body
            if (quad.id() != 0 && surfPipe.id() != 0) {
                Component::UISurface bodySurf = th ? th->panelElevated : Component::UISurface{};
                bodySurf.fill = glm::mix(bodySurf.fill, accent, 0.18f);
                bodySurf.fill.a = 1.f;
                bodySurf.border = accent;
                bodySurf.cornerRadius = d * 0.5f;
                bodySurf.borderWidth = 2.f;
                bodySurf.bevelStrength = 0.30f;

                item.bodyT = w.entity().set(flecs::Parent{item.clip})
                    .set<Component::Transform2D>({.positionZ = 2u, .scale = {d, d}})
                    .add<Component::Transform2DGpu>();
                item.bodyM = w.entity().set(flecs::Parent{item.bodyT})
                    .set(Component::Mesh2D{
                        .mesh = quad, .pipeline = surfPipe, .color = bodySurf.fill,
                        .params = UI::Style::encodeSurfaceParams(bodySurf), .extra = bodySurf.border
                    });
            }

            // Centered SDF icon
            if (quad.id() != 0 && glassPipe.id() != 0 && def.iconKind != UI::IconKind::None) {
                const float isz = d * 0.44f;
                item.iconT = w.entity().set(flecs::Parent{item.clip})
                    .set<Component::Transform2D>({.position = {(d - isz) * 0.5f, (d - isz) * 0.5f}, .positionZ = 3u, .scale = {isz, isz}})
                    .add<Component::Transform2DGpu>();
                item.iconM = w.entity().set(flecs::Parent{item.iconT})
                    .set(Component::Mesh2D{
                        .mesh = quad, .pipeline = glassPipe, .color = accent,
                        .params = {0.f, 2.4f, 0.f, static_cast<float>(def.iconKind) * 4.f}
                    });
            }

            item.hit = w.entity().set(flecs::Parent{item.clip})
                .set<Component::ClickBox2D>({
                    .size = {d, d}, .enabled = true, .shape = Component::ClickShape::Circle, .blockPointer = true
                });

            return item;
        }

        // ---- Banner Toast ----
        const float wPx = std::max(180.f, stack.width);
        const float textMaxW = wPx - 54.f;
        float hPx = 56.f;
        if (!def.body.empty() && font.id() != 0) {
            const auto m = Core::GetAssetManager().measureText(font, def.body, 12.f, 1.2f, textMaxW);
            hPx = std::max(60.f, 32.f + m.size.y + 14.f);
        }
        item.itemWidth = wPx;
        item.itemHeight = hPx;

        item.root = w.entity().set(flecs::Parent{stackEntity})
            .set<Component::Transform2D>({.position = {48.f, initialY}, .positionZ = 2u})
            .add<Component::Transform2DGpu>()
            .set(Component::UITween{
                .property = Component::UITweenProperty::Position,
                .ease = Component::UIEase::EaseOutCubic,
                .from = {48.f, initialY, 0.f, 0.f},
                .to = {-wPx, initialY, 0.f, 0.f},
                .duration = 0.24f
            });

        item.clip = w.entity().set(flecs::Parent{item.root})
            .set<Component::Clip2D>({.mode = Component::Clip2DMode::Unclipped});

        if (quad.id() != 0 && softPipe.id() != 0) {
            Component::UISurface sh = th ? th->panelElevated : Component::UISurface{};
            sh.glowMargin = 12.f;
            sh.glowSoftness = 12.f;
            sh.glow = UI::srgb(0.01f, 0.02f, 0.04f, 0.60f);
            item.shadowT = w.entity().set(flecs::Parent{item.clip})
                .set<Component::Transform2D>({.position = glm::vec2(-12.f), .positionZ = 0u, .scale = {wPx + 24.f, hPx + 24.f}})
                .add<Component::Transform2DGpu>();
            item.shadowM = w.entity().set(flecs::Parent{item.shadowT})
                .set(Component::Mesh2D{
                    .mesh = quad, .pipeline = softPipe, .color = sh.glow,
                    .params = UI::Style::encodeSoftParams(sh), .extra = UI::Style::encodeSoftExtra(sh, 3.f)
                });
        }

        if (quad.id() != 0 && glassPipe.id() != 0) {
            Component::UISurface bodySurf = th ? th->panelElevated : Component::UISurface{};
            bodySurf.fill.a = 0.94f;
            bodySurf.border = glm::mix(bodySurf.border, accent, 0.65f);
            bodySurf.cornerRadius = 8.f;
            bodySurf.borderWidth = 1.5f;

            item.bodyT = w.entity().set(flecs::Parent{item.clip})
                .set<Component::Transform2D>({.positionZ = 1u, .scale = {wPx, hPx}})
                .add<Component::Transform2DGpu>();
            item.bodyM = w.entity().set(flecs::Parent{item.bodyT})
                .set(Component::Mesh2D{
                    .mesh = quad, .pipeline = glassPipe, .color = bodySurf.fill,
                    .params = UI::Style::encodeSurfaceParams(bodySurf), .extra = bodySurf.border
                });

            // Left severity accent stripe
            item.accentT = w.entity().set(flecs::Parent{item.clip})
                .set<Component::Transform2D>({.position = {2.f, 6.f}, .positionZ = 2u, .scale = {4.f, std::max(8.f, hPx - 14.f)}})
                .add<Component::Transform2DGpu>();
            item.accentM = w.entity().set(flecs::Parent{item.accentT})
                .set(Component::Mesh2D{.mesh = quad, .pipeline = glassPipe, .color = accent, .params = {2.f, 0.f, 0.f, 0.f}});

            // Leading SDF icon
            if (def.iconKind != UI::IconKind::None) {
                item.iconT = w.entity().set(flecs::Parent{item.clip})
                    .set<Component::Transform2D>({.position = {14.f, 12.f}, .positionZ = 2u, .scale = {18.f, 18.f}})
                    .add<Component::Transform2DGpu>();
                item.iconM = w.entity().set(flecs::Parent{item.iconT})
                    .set(Component::Mesh2D{
                        .mesh = quad, .pipeline = glassPipe, .color = accent,
                        .params = {0.f, 2.2f, 0.f, static_cast<float>(def.iconKind) * 4.f}
                    });
            }
        }

        // Bottom SDF auto-expire progress bar
        if (def.duration > 0.f && quad.id() != 0 && progPipe.id() != 0) {
            item.progressT = w.entity().set(flecs::Parent{item.clip})
                .set<Component::Transform2D>({.position = {6.f, hPx - 5.f}, .positionZ = 3u, .scale = {wPx - 12.f, 3.f}})
                .add<Component::Transform2DGpu>();
            item.progressM = w.entity().set(flecs::Parent{item.progressT})
                .set(Component::Mesh2D{
                    .mesh = quad, .pipeline = progPipe,
                    .color = accent, .uvRect = accent,
                    .params = {1.f, 0.f, 1.5f, 0.f},
                    .extra = {0.f, 0.35f, 0.f, 0.f}
                });
        }

        if (font.id() != 0 && fontPipe.id() != 0) {
            const float textX = (def.iconKind != UI::IconKind::None) ? 40.f : 16.f;
            if (!def.title.empty()) {
                item.titleT = w.entity().set(flecs::Parent{item.clip})
                    .set<Component::Transform2D>({.position = {textX, 10.f}, .positionZ = 3u})
                    .add<Component::Transform2DGpu>();
                item.titleLeaf = w.entity().set(flecs::Parent{item.titleT})
                    .set(Component::Text2D{
                        .text = def.title, .font = font, .pipeline = fontPipe,
                        .color = accent, .size = 14.f, .lineSpacing = 1.1f,
                        .align = Lu::TextAlign::Left, .maxWidth = textMaxW
                    });
            }
            if (!def.body.empty()) {
                item.bodyTextT = w.entity().set(flecs::Parent{item.clip})
                    .set<Component::Transform2D>({.position = {textX, 30.f}, .positionZ = 3u})
                    .add<Component::Transform2DGpu>();
                item.bodyTextLeaf = w.entity().set(flecs::Parent{item.bodyTextT})
                    .set(Component::Text2D{
                        .text = def.body, .font = font, .pipeline = fontPipe,
                        .color = th ? th->textPrimary : UI::srgb(0.92f, 0.95f, 0.99f, 1.f),
                        .size = 12.f, .lineSpacing = 1.2f,
                        .align = Lu::TextAlign::Left, .maxWidth = textMaxW
                    });
            }
        }

        item.hit = w.entity().set(flecs::Parent{item.clip})
            .set<Component::ClickBox2D>({.size = {wPx, hPx}, .enabled = true, .blockPointer = true});

        return item;
    }
} // namespace UIToastDetail

struct UIToastStack {
    explicit UIToastStack(flecs::world& world) {
        world.component<Component::UIToastStack>();
        world.component<Component::UIToastStackState>();

        world.observer<const Component::UIToastStack>()
            .event(flecs::OnAdd)
            .each([](flecs::entity e, const Component::UIToastStack&) {
                if (!e.has<Component::UIToastStackState>()) {
                    e.set<Component::UIToastStackState>({});
                }
            });

        world.observer<const Component::UIToastStack>()
            .event(flecs::OnRemove)
            .each([](flecs::entity e, const Component::UIToastStack&) {
                if (auto* st = e.try_get_mut<Component::UIToastStackState>()) {
                    for (auto& item : st->active) UIToastDetail::destroyToast(item);
                    st->active.clear();
                }
                e.remove<Component::UIToastStackState>();
            });

        world.system<Component::UIToastStack, Component::UIToastStackState>("UIToastStack Update")
            .each([](flecs::iter& it, size_t row, Component::UIToastStack& stack,
                     Component::UIToastStackState& state) {
                flecs::entity e = it.entity(row);
                const float dt = it.delta_time();
                const auto* th = UI::Style::tryGetTheme(e.world());

                // 1. Drain pending queue into active list
                while (!stack.pendingQueue.empty()) {
                    Component::UIToastDef def = std::move(stack.pendingQueue.front());
                    stack.pendingQueue.erase(stack.pendingQueue.begin());

                    // Enforce maxVisible by evicting oldest toast
                    if (stack.maxVisible > 0u && state.active.size() >= stack.maxVisible) {
                        auto onDis = state.active.front().def.onDismiss;
                        UIToastDetail::destroyToast(state.active.front());
                        state.active.erase(state.active.begin());
                        if (onDis) onDis();
                    }

                    // Initial Y slot at the end of the stack
                    float slotY = 0.f;
                    for (const auto& existing : state.active) {
                        slotY += stack.growUpward ? -(existing.itemHeight + stack.spacing) : (existing.itemHeight + stack.spacing);
                    }
                    if (stack.growUpward) slotY -= (def.style == Component::UIToastStyle::StrategyBadge ? stack.badgeDiameter : 64.f);

                    state.active.push_back(UIToastDetail::spawnToastItem(e, stack, def, slotY));
                }

                // 2. Update timers, clicks, hover-expand pills, and expire/dismiss
                for (size_t i = 0; i < state.active.size();) {
                    auto& item = state.active[i];
                    const bool hovered = item.hit.is_alive() && item.hit.has<Component::ClickBox2DHovered>();
                    const bool clicked = item.hit.is_alive() && item.hit.has<Component::ClickBox2DClicked>();
                    const bool rightClicked = item.hit.is_alive() && item.hit.has<Component::ClickBox2DRightClicked>();

                    bool removeNow = false;
                    if (clicked) {
                        if (item.def.onClick) item.def.onClick();
                        if (item.def.dismissOnClick) removeNow = true;
                    } else if (rightClicked) {
                        removeNow = true;
                    }

                    if (!removeNow && item.def.duration > 0.f) {
                        if (!(stack.pauseOnHover && hovered)) {
                            item.elapsed += dt;
                        }
                        const float rem = std::clamp(1.f - item.elapsed / item.def.duration, 0.f, 1.f);
                        if (item.progressM.is_alive()) {
                            if (const auto* cur = item.progressM.try_get<Component::Mesh2D>()) {
                                Component::Mesh2D nm = *cur;
                                nm.params.x = rem;
                                item.progressM.set<Component::Mesh2D>(nm);
                            }
                        }
                        if (item.elapsed >= item.def.duration) removeNow = true;
                    }

                    if (removeNow) {
                        auto onDis = item.def.onDismiss;
                        UIToastDetail::destroyToast(item);
                        state.active.erase(state.active.begin() + static_cast<ptrdiff_t>(i));
                        if (onDis) onDis();
                        continue;
                    }

                    // Smooth hover-expand pill animation for StrategyBadge
                    if (item.def.style == Component::UIToastStyle::StrategyBadge && item.pillT.is_alive()) {
                        const float targetH = hovered ? 1.f : 0.f;
                        const float alpha = 1.f - std::exp(-dt / 0.08f);
                        const float nextT = item.hoverExpandT + (targetH - item.hoverExpandT) * alpha;
                        if (std::fabs(nextT - item.hoverExpandT) > 1e-3f) {
                            item.hoverExpandT = (std::fabs(targetH - nextT) < 1e-3f) ? targetH : nextT;
                            const float pillW = stack.badgePillWidth;
                            const float slideX = -pillW + 18.f * (1.f - item.hoverExpandT) + 12.f;
                            if (auto* pt = item.pillT.try_get_mut<Component::Transform2D>()) {
                                pt->position.x = slideX;
                            }
                            const glm::vec4 accent = UIToastDetail::resolveSeverityColor(th, item.def);
                            if (item.pillM.is_alive()) {
                                if (const auto* cur = item.pillM.try_get<Component::Mesh2D>()) {
                                    Component::Mesh2D nm = *cur;
                                    nm.color.a = 0.94f * item.hoverExpandT;
                                    nm.extra = glm::vec4(glm::vec3(accent), 0.9f * item.hoverExpandT);
                                    item.pillM.set<Component::Mesh2D>(nm);
                                }
                            }
                            if (item.pillTitleLeaf.is_alive()) {
                                if (const auto* cur = item.pillTitleLeaf.try_get<Component::Text2D>()) {
                                    Component::Text2D nt = *cur;
                                    nt.color.a = item.hoverExpandT;
                                    item.pillTitleLeaf.set<Component::Text2D>(nt);
                                }
                            }
                            if (item.pillBodyLeaf.is_alive()) {
                                if (const auto* cur = item.pillBodyLeaf.try_get<Component::Text2D>()) {
                                    Component::Text2D nt = *cur;
                                    nt.color.a = item.hoverExpandT;
                                    item.pillBodyLeaf.set<Component::Text2D>(nt);
                                }
                            }
                        }
                    }

                    ++i;
                }

                // 3. Smoothly reflow Y positions of active items
                float cursorY = 0.f;
                const float yAlpha = 1.f - std::exp(-dt / 0.09f);
                for (auto& item : state.active) {
                    const float targetY = stack.growUpward ? (cursorY - item.itemHeight) : cursorY;
                    cursorY += stack.growUpward ? -(item.itemHeight + stack.spacing) : (item.itemHeight + stack.spacing);

                    item.currentY += (targetY - item.currentY) * yAlpha;
                    if (std::fabs(targetY - item.currentY) < 0.25f) item.currentY = targetY;

                    if (item.root.is_alive()) {
                        // Keep Y in sync with both Transform2D and any active slide-in UITween
                        if (auto* tw = item.root.try_get_mut<Component::UITween>()) {
                            tw->from.y = item.currentY;
                            tw->to.y = item.currentY;
                        }
                        if (auto* t = item.root.try_get_mut<Component::Transform2D>()) {
                            t->position.y = std::round(item.currentY);
                        }
                    }
                }
            });
    }
};

} // namespace Module

namespace UI {

// Convenience helper to push a notification banner or circular strategy badge into a UIToastStack entity.
inline void pushToast(flecs::entity stackEntity, Component::UIToastDef def) {
    if (stackEntity.id() == 0 || !stackEntity.is_alive()) return;
    if (auto* stack = stackEntity.try_get_mut<Component::UIToastStack>()) {
        stack->pendingQueue.push_back(std::move(def));
    }
}

} // namespace UI
} // namespace Lu
