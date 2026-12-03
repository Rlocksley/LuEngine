#pragma once

#include "flecs.h"
#include "UIToastStack.hpp"
#include "UITheme.hpp"
#include "UIAnchor.hpp"
#include "ClickBox2DModule.hpp"
#include "AssetManager.hpp"
#include "component/Transform2D.hpp"
#include "component/Transform2DGpu.hpp"
#include "component/Mesh2D.hpp"
#include "component/Text2D.hpp"
#include "component/Clip2D.hpp"
#include <algorithm>
#include <cmath>

namespace Lu {
namespace Module {

namespace UIToastDetail {
    inline void destroyEntity(flecs::entity& e) {
        if (e.id() != 0 && e.is_alive()) e.destruct();
        e = flecs::entity{};
    }

    inline void destroyParts(Component::UIToastStackState& s) {
        for (auto& v : s.visuals) destroyEntity(v.root);
        s.visuals.clear();
    }

    inline Component::UIToastVisual spawnVisual(flecs::entity stackEnt, const Component::UIToastStack& stack,
                                                const Component::UIToastItem& item, const float initialY) {
        flecs::world w = stackEnt.world();
        const auto* th = UI::Style::tryGetTheme(w);
        const flecs::entity quad = UI::Style::resolveMesh(w, {});
        const flecs::entity crispPipe = UI::Style::resolveSurfacePipeline(w, {}, 1.0f);
        const flecs::entity glassPipe = UI::Style::resolveSurfacePipeline(w, {}, 0.90f);
        const flecs::entity softPipe = UI::Style::resolveSoftPipeline(w, {});
        const flecs::entity font = UI::Style::resolveFont(w, {});
        const flecs::entity fontPipe = UI::Style::resolveFontPipeline(w, {});

        const glm::vec4 accent = item.accentColor.a > 0.01f
            ? item.accentColor : (th ? th->accent : glm::vec4(0.22f, 0.74f, 0.96f, 1.f));
        const Component::UISurface cardSurf = th ? th->panelElevated : UI::Themes::ArcaneObsidian().panelElevated;

        Component::UIToastVisual vis{};
        vis.id = item.id;
        vis.currentY = initialY;
        vis.slideX = 36.f;
        vis.initialized = true;

        vis.root = w.entity().set(flecs::Parent{stackEnt})
            .set<Component::Clip2D>({{0.f, 0.f}, {0.f, 0.f}, Component::Clip2DMode::Unclipped})
            .set<Component::Transform2D>({.position = {vis.slideX, initialY}, .positionZ = 2u})
            .add<Component::Transform2DGpu>();

        if (stack.style == Component::UIToastStyle::Banner) {
            const glm::vec2 sz = stack.itemSize;
            if (quad.id() != 0 && softPipe.id() != 0) {
                const float gm = 14.f;
                auto shT = w.entity().set(flecs::Parent{vis.root})
                    .set<Component::Transform2D>({.position = {-gm, -gm + 4.f}, .positionZ = 0u, .scale = sz + glm::vec2(2.f * gm)})
                    .add<Component::Transform2DGpu>();
                w.entity().set(flecs::Parent{shT})
                    .set(Component::Mesh2D{
                        .mesh = quad, .pipeline = softPipe, .color = cardSurf.glow,
                        .params = UI::Style::encodeSoftParams(cardSurf), .extra = UI::Style::encodeSoftExtra(cardSurf, 4.f)
                    });
            }
            if (quad.id() != 0 && crispPipe.id() != 0) {
                auto bgT = w.entity().set(flecs::Parent{vis.root})
                    .set<Component::Transform2D>({.positionZ = 1u, .scale = sz})
                    .add<Component::Transform2DGpu>();
                w.entity().set(flecs::Parent{bgT})
                    .set(Component::Mesh2D{
                        .mesh = quad, .pipeline = crispPipe, .color = cardSurf.fill,
                        .params = UI::Style::encodeSurfaceParams(cardSurf), .extra = accent
                    });

                // Left accent stripe
                auto stT = w.entity().set(flecs::Parent{vis.root})
                    .set<Component::Transform2D>({.position = {2.f, 6.f}, .positionZ = 2u, .scale = {4.f, sz.y - 12.f}})
                    .add<Component::Transform2DGpu>();
                w.entity().set(flecs::Parent{stT})
                    .set(Component::Mesh2D{.mesh = quad, .pipeline = crispPipe, .color = accent,
                                           .params = glm::vec4(2.f, 0.f, 0.f, 0.f)});

                // Auto-expire timer bar along bottom
                if (item.duration > 0.f) {
                    vis.timerBarTransform = w.entity().set(flecs::Parent{vis.root})
                        .set<Component::Transform2D>({.position = {6.f, sz.y - 5.f}, .positionZ = 3u, .scale = {sz.x - 12.f, 3.f}})
                        .add<Component::Transform2DGpu>();
                    w.entity().set(flecs::Parent{vis.timerBarTransform})
                        .set(Component::Mesh2D{.mesh = quad, .pipeline = crispPipe, .color = accent,
                                               .params = glm::vec4(1.5f, 0.f, 0.f, 0.f)});
                }
            }

            float textX = 16.f;
            if ((item.iconTexture.id() != 0 || item.iconKind != 0u) && quad.id() != 0 && glassPipe.id() != 0) {
                const float icS = 24.f;
                auto icT = w.entity().set(flecs::Parent{vis.root})
                    .set<Component::Transform2D>({.position = {14.f, (sz.y - icS) * 0.5f}, .positionZ = 3u, .scale = {icS, icS}})
                    .add<Component::Transform2DGpu>();
                w.entity().set(flecs::Parent{icT})
                    .set(Component::Mesh2D{
                        .mesh = quad, .pipeline = glassPipe, .texture = item.iconTexture, .color = accent,
                        .params = item.iconKind != 0u
                            ? glm::vec4(0.f, 2.2f, 0.f, static_cast<float>(item.iconKind) * 4.f) : glm::vec4(0.f)
                    });
                textX = 46.f;
            }

            if (font.id() != 0 && fontPipe.id() != 0) {
                const float maxW = std::max(40.f, sz.x - textX - 12.f);
                if (!item.title.empty()) {
                    auto tT = w.entity().set(flecs::Parent{vis.root})
                        .set<Component::Transform2D>({.position = {textX, 10.f}, .positionZ = 4u})
                        .add<Component::Transform2DGpu>();
                    w.entity().set(flecs::Parent{tT})
                        .set(Component::Text2D{
                            .text = item.title, .font = font, .pipeline = fontPipe,
                            .color = {0.96f, 0.98f, 1.f, 1.f}, .size = 15.f, .maxWidth = maxW
                        });
                }
                if (!item.body.empty()) {
                    auto bT = w.entity().set(flecs::Parent{vis.root})
                        .set<Component::Transform2D>({.position = {textX, 32.f}, .positionZ = 4u})
                        .add<Component::Transform2DGpu>();
                    w.entity().set(flecs::Parent{bT})
                        .set(Component::Text2D{
                            .text = item.body, .font = font, .pipeline = fontPipe,
                            .color = {0.75f, 0.82f, 0.90f, 1.f}, .size = 13.f, .maxWidth = maxW
                        });
                }
            }

            vis.hit = w.entity().set(flecs::Parent{vis.root})
                .set<Component::ClickBox2D>({.size = sz, .enabled = true, .blockPointer = true});
        } else {
            // Civ6 CircleBadge: circular badge + left-expanding hover pill
            const float d = stack.badgeRadius * 2.f;
            if (quad.id() != 0 && glassPipe.id() != 0) {
                // Expandable pill sliding out to the left of the circle
                Component::UISurface pillSurf = cardSurf;
                pillSurf.cornerRadius = stack.badgeRadius;
                pillSurf.border = accent;
                vis.pillTransform = w.entity().set(flecs::Parent{vis.root})
                    .set<Component::Transform2D>({.position = {0.f, 0.f}, .positionZ = 1u, .scale = {0.f, d}})
                    .add<Component::Transform2DGpu>();
                w.entity().set(flecs::Parent{vis.pillTransform})
                    .set(Component::Mesh2D{
                        .mesh = quad, .pipeline = crispPipe, .color = pillSurf.fill,
                        .params = UI::Style::encodeSurfaceParams(pillSurf), .extra = pillSurf.border
                    });

                if (font.id() != 0 && fontPipe.id() != 0 && !item.title.empty()) {
                    vis.pillTextTransform = w.entity().set(flecs::Parent{vis.root})
                        .set<Component::Transform2D>({.position = {-stack.badgeExpandedWidth + 14.f, 10.f}, .positionZ = 2u, .scale = {0.f, 0.f}})
                        .add<Component::Transform2DGpu>();
                    w.entity().set(flecs::Parent{vis.pillTextTransform})
                        .set(Component::Text2D{
                            .text = item.title, .font = font, .pipeline = fontPipe,
                            .color = {0.96f, 0.98f, 1.f, 1.f}, .size = 14.f,
                            .maxWidth = std::max(40.f, stack.badgeExpandedWidth - 24.f)
                        });
                }

                // Circular badge disc
                Component::UISurface circSurf = cardSurf;
                circSurf.cornerRadius = stack.badgeRadius;
                circSurf.border = accent;
                circSurf.borderWidth = 2.2f;
                auto discT = w.entity().set(flecs::Parent{vis.root})
                    .set<Component::Transform2D>({.positionZ = 3u, .scale = {d, d}})
                    .add<Component::Transform2DGpu>();
                w.entity().set(flecs::Parent{discT})
                    .set(Component::Mesh2D{
                        .mesh = quad, .pipeline = crispPipe, .color = circSurf.fill,
                        .params = UI::Style::encodeSurfaceParams(circSurf), .extra = circSurf.border
                    });

                const float icS = d * 0.54f;
                const uint8_t kind = (item.iconTexture.id() == 0 && item.iconKind == 0u) ? UI::ShapeKind::Star : item.iconKind;
                auto icT = w.entity().set(flecs::Parent{vis.root})
                    .set<Component::Transform2D>({.position = {(d - icS) * 0.5f, (d - icS) * 0.5f}, .positionZ = 4u, .scale = {icS, icS}})
                    .add<Component::Transform2DGpu>();
                w.entity().set(flecs::Parent{icT})
                    .set(Component::Mesh2D{
                        .mesh = quad, .pipeline = glassPipe, .texture = item.iconTexture, .color = accent,
                        .params = kind != 0u ? glm::vec4(0.f, 2.2f, 0.f, static_cast<float>(kind) * 4.f) : glm::vec4(0.f)
                    });
            }

            vis.hit = w.entity().set(flecs::Parent{vis.root})
                .set<Component::ClickBox2D>({.size = {d, d}, .enabled = true, .blockPointer = true,
                                             .shape = Component::ClickShape::Circle});
        }

        return vis;
    }
} // namespace UIToastDetail

struct UIToastStack {
    explicit UIToastStack(flecs::world& world) {
        world.component<Component::UIToastStack>();
        world.component<Component::UIToastStackState>();
        world.import<ClickBox2D>();

        world.observer<const Component::UIToastStack>()
            .with<Component::Transform2D>().filter()
            .event(flecs::OnSet)
            .each([](flecs::entity e, const Component::UIToastStack& stack) {
                if (!e.has<Component::UIToastStackState>()) {
                    e.set<Component::UIToastStackState>({});
                }
                auto t = e.get<Component::Transform2D>();
                if (t.positionZ < stack.layer) {
                    t.positionZ = stack.layer;
                    e.set<Component::Transform2D>(t);
                }
            });

        world.observer<const Component::UIToastStack>()
            .event(flecs::OnRemove)
            .each([](flecs::entity e, const Component::UIToastStack&) {
                if (auto* st = e.try_get_mut<Component::UIToastStackState>()) {
                    UIToastDetail::destroyParts(*st);
                }
                e.remove<Component::UIToastStackState>();
            });

        world.system<Component::UIToastStack, Component::UIToastStackState>("UIToastStack update")
            .each([](flecs::iter& it, size_t row, Component::UIToastStack& stack, Component::UIToastStackState& state) {
                const flecs::entity e = it.entity(row);
                const float dt = std::clamp(it.delta_time(), 0.f, 0.1f);
                const float itemH = (stack.style == Component::UIToastStyle::Banner)
                    ? stack.itemSize.y : (stack.badgeRadius * 2.f);
                const float stride = itemH + stack.spacing;

                // Ensure IDs on any items pushed manually into stack.items
                for (auto& item : stack.items) {
                    if (item.id == 0u) item.id = stack.nextId++;
                }

                // Step durations and collect expired or clicked/dismissed items
                std::vector<uint64_t> toRemove;
                std::vector<std::function<void()>> deferredCallbacks;

                const size_t visCount = std::min<size_t>(stack.items.size(), stack.maxVisible);
                for (size_t i = 0; i < visCount; ++i) {
                    auto& item = stack.items[i];
                    if (item.duration > 0.f) {
                        item.elapsed += dt;
                        if (item.elapsed >= item.duration) {
                            toRemove.push_back(item.id);
                            if (item.onDismiss) deferredCallbacks.push_back(item.onDismiss);
                            continue;
                        }
                    }

                    // Find or spawn visual
                    Component::UIToastVisual* vis = nullptr;
                    for (auto& v : state.visuals) {
                        if (v.id == item.id) { vis = &v; break; }
                    }
                    const float targetY = stack.growUpward
                        ? (-static_cast<float>(i + 1u) * stride + stack.spacing)
                        : (static_cast<float>(i) * stride);

                    if (!vis) {
                        state.visuals.push_back(UIToastDetail::spawnVisual(e, stack, item, targetY));
                        vis = &state.visuals.back();
                    }

                    // Handle left-click & right-click dismiss
                    bool hovered = false;
                    if (vis->hit.id() != 0 && vis->hit.is_alive()) {
                        const auto* hb = vis->hit.try_get<Component::ClickBox2D>();
                        hovered = hb && hb->hovered;
                        if (vis->hit.has<Component::ClickBox2DClicked>()) {
                            if (item.onClick) deferredCallbacks.push_back(item.onClick);
                        }
                        if (vis->hit.has<Component::ClickBox2DRightClicked>()) {
                            toRemove.push_back(item.id);
                            if (item.onDismiss) deferredCallbacks.push_back(item.onDismiss);
                        }
                    }

                    // Smooth position & entrance slide
                    const float a = stack.smoothTime > 0.f ? (1.f - std::exp(-dt / stack.smoothTime)) : 1.f;
                    vis->currentY += (targetY - vis->currentY) * a;
                    vis->slideX += (0.f - vis->slideX) * a;
                    if (std::fabs(vis->currentY - targetY) < 0.1f) vis->currentY = targetY;
                    if (std::fabs(vis->slideX) < 0.1f) vis->slideX = 0.f;

                    if (vis->root.id() != 0 && vis->root.is_alive()) {
                        auto t = vis->root.get<Component::Transform2D>();
                        if (std::fabs(t.position.x - vis->slideX) > 0.05f || std::fabs(t.position.y - vis->currentY) > 0.05f) {
                            t.position = {vis->slideX, vis->currentY};
                            vis->root.set<Component::Transform2D>(t);
                        }
                    }

                    // Update Banner timer bar
                    if (stack.style == Component::UIToastStyle::Banner && item.duration > 0.f &&
                        vis->timerBarTransform.id() != 0 && vis->timerBarTransform.is_alive()) {
                        const float rem = std::clamp(1.f - item.elapsed / item.duration, 0.f, 1.f);
                        auto bt = vis->timerBarTransform.get<Component::Transform2D>();
                        bt.scale.x = std::max(0.f, (stack.itemSize.x - 12.f) * rem);
                        vis->timerBarTransform.set<Component::Transform2D>(bt);
                    }

                    // Update CircleBadge hover expand pill
                    if (stack.style == Component::UIToastStyle::CircleBadge &&
                        vis->pillTransform.id() != 0 && vis->pillTransform.is_alive()) {
                        const float targetExp = hovered ? 1.f : 0.f;
                        vis->expandT += (targetExp - vis->expandT) * a;
                        if (std::fabs(vis->expandT - targetExp) < 0.005f) vis->expandT = targetExp;
                        const float pillW = stack.badgeExpandedWidth * vis->expandT;
                        auto pt = vis->pillTransform.get<Component::Transform2D>();
                        pt.position.x = -pillW + stack.badgeRadius;
                        pt.scale.x = pillW + stack.badgeRadius;
                        vis->pillTransform.set<Component::Transform2D>(pt);

                        if (vis->pillTextTransform.id() != 0 && vis->pillTextTransform.is_alive()) {
                            auto tt = vis->pillTextTransform.get<Component::Transform2D>();
                            tt.scale = vis->expandT > 0.55f ? glm::vec2(1.f) : glm::vec2(0.f);
                            vis->pillTextTransform.set<Component::Transform2D>(tt);
                        }
                    }
                }

                // Remove expired / dismissed items
                for (uint64_t id : toRemove) {
                    stack.dismiss(id);
                }

                // Destroy visuals no longer in the visible slice
                for (auto vit = state.visuals.begin(); vit != state.visuals.end();) {
                    bool stillVisible = false;
                    const size_t newVis = std::min<size_t>(stack.items.size(), stack.maxVisible);
                    for (size_t i = 0; i < newVis; ++i) {
                        if (stack.items[i].id == vit->id) { stillVisible = true; break; }
                    }
                    if (!stillVisible) {
                        UIToastDetail::destroyEntity(vit->root);
                        vit = state.visuals.erase(vit);
                    } else {
                        ++vit;
                    }
                }

                for (auto& cb : deferredCallbacks) cb();
            });
    }
};

} // namespace Module
} // namespace Lu
