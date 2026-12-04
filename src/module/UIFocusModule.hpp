#pragma once

#include "flecs.h"
#include "UIFocus.hpp"
#include "UITheme.hpp"
#include "ClickBox2D.hpp"
#include "component/Transform2D.hpp"
#include "component/Transform2DGpu.hpp"
#include "component/Mesh2D.hpp"
#include "component/Clip2D.hpp"
#include "component/InputState.hpp"
#include <algorithm>
#include <vector>

namespace Lu {
namespace Module {

namespace UIFocusDetail {
    inline flecs::entity findFocusableOwner(flecs::entity e) {
        while (e.is_valid()) {
            if (e.has<Component::UIFocusable>()) return e;
            e = e.parent();
        }
        return flecs::entity{};
    }

    inline void setFocusedEntity(flecs::world w, Component::UIInputContext& ctx, flecs::entity next) {
        if (ctx.focusedEntity == next) return;
        if (ctx.focusedEntity.id() != 0 && ctx.focusedEntity.is_alive()) {
            ctx.focusedEntity.remove<Component::UIFocused>();
        }
        ctx.focusedEntity = next;
        if (next.id() != 0 && next.is_alive()) {
            next.add<Component::UIFocused>();
        }
    }
} // namespace UIFocusDetail

struct UIFocus {
    explicit UIFocus(flecs::world& world) {
        world.component<Component::UIFocusable>();
        world.component<Component::UIFocused>();
        world.component<Component::UIFocusActivated>();
        world.component<Component::UIFocusState>().add(flecs::Singleton);
        world.set<Component::UIFocusState>({});

        auto focusQuery = world.query_builder<const Component::UIFocusable, const Component::WorldTransform2D>()
            .build();
        auto activatedQuery = world.query_builder<const Component::UIFocusActivated>().build();

        // Runs after ClickBox2D in PostUpdate so clicks, Tab, Escape, and Enter/Space settle cleanly.
        world.system<const Component::InputState, Component::UIInputContext, Component::UIFocusState>("UIFocus Update")
            .kind(flecs::PostUpdate)
            .each([focusQuery, activatedQuery](flecs::iter& it, size_t,
                                               const Component::InputState& input,
                                               Component::UIInputContext& ctx,
                                               Component::UIFocusState& fstate) {
                flecs::world w = it.world();

                // Clear one-frame activation tags
                activatedQuery.each([](flecs::entity e, const Component::UIFocusActivated&) {
                    e.remove<Component::UIFocusActivated>();
                });

                // Validate currently focused entity
                if (ctx.focusedEntity.id() != 0 &&
                    (!ctx.focusedEntity.is_alive() || !ctx.focusedEntity.has<Component::UIFocusable>() ||
                     !ctx.focusedEntity.try_get<Component::UIFocusable>()->enabled)) {
                    UIFocusDetail::setFocusedEntity(w, ctx, flecs::entity{});
                }

                // Clicking a ClickBox2D focuses its UIFocusable owner (or blurs if clicking non-focusable background)
                if (input.wasMouseButtonPressedThisFrame(MouseButton::mouseLeft)) {
                    flecs::entity clickedFocusable;
                    if (ctx.capturedEntity.id() != 0 && ctx.capturedEntity.is_alive()) {
                        clickedFocusable = UIFocusDetail::findFocusableOwner(ctx.capturedEntity);
                    }
                    if (clickedFocusable.id() != 0) {
                        if (const auto* f = clickedFocusable.try_get<Component::UIFocusable>(); f && f->enabled) {
                            UIFocusDetail::setFocusedEntity(w, ctx, clickedFocusable);
                        }
                    } else if (ctx.focusedEntity.id() != 0) {
                        UIFocusDetail::setFocusedEntity(w, ctx, flecs::entity{});
                    }
                }

                // Escape blurs focus
                if (input.wasKeyPressedThisFrame(KeyCode::keyEsc) && ctx.focusedEntity.id() != 0) {
                    UIFocusDetail::setFocusedEntity(w, ctx, flecs::entity{});
                }

                // Tab / Shift+Tab cycling
                if (input.wasKeyPressedThisFrame(KeyCode::keyTab)) {
                    uint32_t modalMinZ = 0u;
                    if (ctx.activeModal.id() != 0 && ctx.activeModal.is_alive()) {
                        if (const auto* mt = ctx.activeModal.try_get<Component::WorldTransform2D>()) {
                            modalMinZ = mt->positionZ;
                        }
                    }

                    struct Candidate { flecs::entity e; int32_t order; };
                    std::vector<Candidate> list;
                    focusQuery.each([&](flecs::entity e, const Component::UIFocusable& f, const Component::WorldTransform2D& wt) {
                        if (!f.enabled) return;
                        if (modalMinZ > 0u && wt.positionZ < modalMinZ) return;
                        list.push_back({e, f.tabOrder});
                    });

                    if (!list.empty()) {
                        std::sort(list.begin(), list.end(), [](const Candidate& a, const Candidate& b) {
                            if (a.order != b.order) return a.order < b.order;
                            return a.e.id() < b.e.id();
                        });

                        const bool reverse = ctx.modifiers.shift;
                        int idx = -1;
                        for (int i = 0; i < static_cast<int>(list.size()); ++i) {
                            if (list[i].e == ctx.focusedEntity) { idx = i; break; }
                        }
                        int nextIdx = 0;
                        if (idx < 0) {
                            nextIdx = reverse ? static_cast<int>(list.size()) - 1 : 0;
                        } else {
                            nextIdx = (idx + (reverse ? -1 : 1) + static_cast<int>(list.size())) % static_cast<int>(list.size());
                        }
                        UIFocusDetail::setFocusedEntity(w, ctx, list[nextIdx].e);
                    }
                }

                // Enter / Space activation on focused entity
                if (ctx.focusedEntity.id() != 0 &&
                    (input.wasKeyPressedThisFrame(KeyCode::keyEnter) || input.wasKeyPressedThisFrame(KeyCode::keySpace))) {
                    ctx.focusedEntity.add<Component::UIFocusActivated>();
                }

                // Update animated Pass 2 SDF focus ring overlay
                bool showRing = false;
                glm::vec2 ringPos{0.f};
                glm::vec2 ringSize{0.f};
                uint32_t ringZ = UI::Layer::HUD;
                if (ctx.focusedEntity.id() != 0 && ctx.focusedEntity.is_alive()) {
                    const auto* f = ctx.focusedEntity.try_get<Component::UIFocusable>();
                    const auto* wt = ctx.focusedEntity.try_get<Component::WorldTransform2D>();
                    const auto* rect = ctx.focusedEntity.try_get<Component::UIRect>();
                    if (f && f->showFocusRing && wt && rect && rect->size.x > 0.f && rect->size.y > 0.f) {
                        showRing = true;
                        ringPos = wt->position;
                        ringSize = rect->size * wt->scale;
                        ringZ = wt->positionZ + 4u;
                    }
                }

                if (showRing) {
                    const flecs::entity quad = UI::Style::resolveMesh(w, {});
                    const flecs::entity softPipe = UI::Style::resolveSoftPipeline(w, {});
                    const auto* theme = UI::Style::tryGetTheme(w);
                    const glm::vec4 accent = theme ? theme->accent : UI::srgb(0.24f, 0.76f, 0.98f, 1.f);

                    constexpr float margin = 10.f;
                    Component::UISurface ringSurf{};
                    ringSurf.cornerRadius = 10.f;
                    ringSurf.glowMargin = margin;
                    ringSurf.glowSoftness = 8.f;
                    ringSurf.pulseSpeed = 0.9f;
                    ringSurf.glow = glm::vec4(glm::vec3(accent), 0.72f);

                    if (fstate.ringTransform.id() == 0 || !fstate.ringTransform.is_alive()) {
                        if (quad.id() != 0 && softPipe.id() != 0) {
                            fstate.ringTransform = w.entity("UIFocusRingTransform")
                                .set<Component::Transform2D>({
                                    .position = ringPos - glm::vec2(margin),
                                    .positionZ = ringZ,
                                    .scale = ringSize + glm::vec2(2.f * margin)
                                })
                                .add<Component::Transform2DGpu>();
                            fstate.ringMesh = w.entity("UIFocusRingMesh").set(flecs::Parent{fstate.ringTransform})
                                .set(Component::Mesh2D{
                                    .mesh = quad,
                                    .pipeline = softPipe,
                                    .color = ringSurf.glow,
                                    .params = UI::Style::encodeSoftParams(ringSurf),
                                    .extra = UI::Style::encodeSoftExtra(ringSurf)
                                });
                        }
                    } else {
                        fstate.ringTransform.set<Component::Transform2D>({
                            .position = ringPos - glm::vec2(margin),
                            .positionZ = ringZ,
                            .scale = ringSize + glm::vec2(2.f * margin)
                        });
                        if (fstate.ringMesh.id() != 0 && fstate.ringMesh.is_alive()) {
                            if (const auto* cur = fstate.ringMesh.try_get<Component::Mesh2D>()) {
                                if (cur->color != ringSurf.glow) {
                                    Component::Mesh2D next = *cur;
                                    next.color = ringSurf.glow;
                                    fstate.ringMesh.set<Component::Mesh2D>(next);
                                }
                            }
                        }
                    }
                    fstate.ringVisible = true;
                } else if (fstate.ringVisible) {
                    if (fstate.ringTransform.id() != 0 && fstate.ringTransform.is_alive()) {
                        fstate.ringTransform.destruct();
                    }
                    fstate.ringTransform = flecs::entity{};
                    fstate.ringMesh = flecs::entity{};
                    fstate.ringVisible = false;
                }
            });
    }
};

} // namespace Module
} // namespace Lu
