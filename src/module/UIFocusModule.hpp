#pragma once

#include "flecs.h"
#include "UIFocus.hpp"
#include "UITheme.hpp"
#include "UIAnchor.hpp"
#include "UIWindow.hpp"
#include "ClickBox2DModule.hpp"
#include "component/Transform2D.hpp"
#include "component/Transform2DGpu.hpp"
#include "component/Mesh2D.hpp"
#include "component/InputState.hpp"
#include <algorithm>
#include <vector>

namespace Lu {
namespace Module {

struct UIFocus {
    explicit UIFocus(flecs::world& world) {
        world.component<Component::UIFocusable>();
        world.component<Component::UIFocusContext>().add(flecs::Singleton);
        world.set<Component::UIFocusContext>({});

        auto focusableQuery = world.query_builder<
            const Component::UIFocusable,
            const Component::WorldTransform2D>()
            .build();

        world.system<const Component::InputState, Component::UIInputContext, Component::UIFocusContext>("UIFocus update")
            .kind(flecs::PostUpdate)
            .each([focusableQuery](flecs::iter& it, size_t, const Component::InputState& input,
                                   Component::UIInputContext& inputCtx, Component::UIFocusContext& focusCtx) {
                flecs::world w = it.world();

                if (focusCtx.focused.id() != 0 &&
                    (!focusCtx.focused.is_alive() || !focusCtx.focused.has<Component::UIFocusable>() ||
                     !focusCtx.focused.get<Component::UIFocusable>().enabled)) {
                    focusCtx.focused = flecs::entity{};
                    focusCtx.navigatedByKeyboard = false;
                }

                // Sync when another widget (e.g. UITextInput click) updates inputCtx.focusedEntity
                if (inputCtx.focusedEntity.id() != 0 && inputCtx.focusedEntity.is_alive() &&
                    inputCtx.focusedEntity != focusCtx.focused) {
                    focusCtx.focused = inputCtx.focusedEntity;
                    focusCtx.navigatedByKeyboard = false;
                }

                // Escape clears keyboard focus
                if (input.wasKeyPressedThisFrame(KeyCode::keyEsc) && focusCtx.focused.id() != 0) {
                    focusCtx.focused = flecs::entity{};
                    focusCtx.navigatedByKeyboard = false;
                    inputCtx.focusedEntity = flecs::entity{};
                }

                // Tab / Shift+Tab cycles through enabled UIFocusable entities
                // (scoped to active modal if present, else active visible UIWindow if it has focusables)
                if (input.wasKeyPressedThisFrame(KeyCode::keyTab)) {
                    struct Entry {
                        flecs::entity e;
                        int32_t order;
                    };
                    auto isDescendantOrSelf = [](flecs::entity cand, flecs::entity root) {
                        for (flecs::entity cur = cand; cur.is_valid(); cur = cur.parent()) {
                            if (cur == root) return true;
                        }
                        return false;
                    };

                    const bool modalActive = inputCtx.activeModal.id() != 0 && inputCtx.activeModal.is_alive();
                    flecs::entity activeWin;
                    if (!modalActive) {
                        if (const auto* wm = w.try_get<Component::UIWindowManager>()) {
                            if (wm->activeWindow.id() != 0 && wm->activeWindow.is_alive()) {
                                const auto* wc = wm->activeWindow.try_get<Component::UIWindow>();
                                if (wc && wc->visible && !wc->collapsed) activeWin = wm->activeWindow;
                            }
                        }
                    }

                    std::vector<Entry> windowList;
                    std::vector<Entry> allList;
                    focusableQuery.each([&](flecs::entity e, const Component::UIFocusable& f,
                                            const Component::WorldTransform2D& wt) {
                        if (!f.enabled) return;
                        if (modalActive && wt.positionZ < inputCtx.activeModalMinZ) return;
                        allList.push_back(Entry{e, f.tabOrder});
                        if (activeWin.id() != 0 && isDescendantOrSelf(e, activeWin)) {
                            windowList.push_back(Entry{e, f.tabOrder});
                        }
                    });
                    auto& list = !windowList.empty() ? windowList : allList;

                    if (!list.empty()) {
                        std::stable_sort(list.begin(), list.end(), [](const Entry& a, const Entry& b) {
                            if (a.order != b.order) return a.order < b.order;
                            return a.e.id() < b.e.id();
                        });

                        const bool backwards = input.isShiftDown();
                        size_t curIdx = list.size();
                        for (size_t i = 0; i < list.size(); ++i) {
                            if (list[i].e == focusCtx.focused) {
                                curIdx = i;
                                break;
                            }
                        }

                        size_t nextIdx = 0;
                        if (curIdx == list.size()) {
                            nextIdx = backwards ? (list.size() - 1) : 0;
                        } else if (backwards) {
                            nextIdx = (curIdx == 0) ? (list.size() - 1) : (curIdx - 1);
                        } else {
                            nextIdx = (curIdx + 1) % list.size();
                        }

                        focusCtx.focused = list[nextIdx].e;
                        focusCtx.navigatedByKeyboard = true;
                        inputCtx.focusedEntity = focusCtx.focused;
                    }
                }

                // Render pulsing SDF focus ring when navigated via keyboard
                const bool showRing = focusCtx.navigatedByKeyboard && focusCtx.focused.id() != 0 &&
                                      focusCtx.focused.is_alive() &&
                                      focusCtx.focused.get<Component::UIFocusable>().showFocusRing;

                if (!showRing) {
                    if (focusCtx.ringTransform.id() != 0 && focusCtx.ringTransform.is_alive()) {
                        focusCtx.ringTransform.destruct();
                    }
                    focusCtx.ringTransform = flecs::entity{};
                    focusCtx.ringMesh = flecs::entity{};
                    return;
                }

                const auto& focusable = focusCtx.focused.get<Component::UIFocusable>();
                glm::vec2 ringSize = focusable.ringSize;
                if (ringSize.x <= 0.f || ringSize.y <= 0.f) {
                    if (const auto* rect = focusCtx.focused.try_get<Component::UIRect>()) {
                        ringSize = rect->size;
                    }
                }
                if (ringSize.x <= 0.f || ringSize.y <= 0.f) return;

                const flecs::entity quad = UI::Style::resolveMesh(w, {});
                const flecs::entity softPipe = UI::Style::resolveSoftPipeline(w, {});
                if (quad.id() == 0 || softPipe.id() == 0) return;

                const auto* wt = focusCtx.focused.try_get<Component::WorldTransform2D>();
                if (!wt) return;

                const float margin = 10.f;
                const glm::vec4 accent = UI::Style::tryGetTheme(w) ? UI::Style::tryGetTheme(w)->accent
                                                                   : glm::vec4(0.22f, 0.74f, 0.96f, 1.f);
                const Component::Transform2D ringT{
                    .position = wt->position - glm::vec2(margin) * wt->scale,
                    .positionZ = std::min<uint32_t>(wt->positionZ + 4u, 65534u),
                    .rotation = wt->rotation,
                    .scale = (ringSize + glm::vec2(2.f * margin)) * wt->scale
                };
                const Component::Mesh2D ringM{
                    .mesh = quad,
                    .pipeline = softPipe,
                    .color = glm::vec4(accent.r, accent.g, accent.b, 0.65f),
                    .params = glm::vec4(10.f, margin, 7.f, 0.f),
                    .extra = glm::vec4(3.6f, 0.28f, 0.f, 0.f)
                };

                if (focusCtx.ringTransform.id() == 0 || !focusCtx.ringTransform.is_alive()) {
                    focusCtx.ringTransform = w.entity()
                        .set<Component::Transform2D>(ringT)
                        .add<Component::Transform2DGpu>();
                    focusCtx.ringMesh = w.entity()
                        .set(flecs::Parent{focusCtx.ringTransform})
                        .set<Component::Mesh2D>(ringM);
                } else {
                    focusCtx.ringTransform.set<Component::Transform2D>(ringT);
                    if (focusCtx.ringMesh.is_alive()) focusCtx.ringMesh.set<Component::Mesh2D>(ringM);
                }
            });
    }
};

} // namespace Module
} // namespace Lu
