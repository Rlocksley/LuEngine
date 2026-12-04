#pragma once

#include "flecs.h"
#include "UIPopup.hpp"
#include "UITheme.hpp"
#include "UIAnchorModule.hpp"
#include "UIStack.hpp"
#include "UIButton.hpp"
#include "UILabel.hpp"
#include "ClickBox2D.hpp"
#include "component/Transform2D.hpp"
#include "component/Transform2DGpu.hpp"
#include "component/Mesh2D.hpp"
#include "component/Text2D.hpp"
#include "component/Clip2D.hpp"
#include "component/InputState.hpp"
#include <algorithm>
#include <cmath>
#include <iomanip>
#include <sstream>
#include <vector>

namespace Lu {
namespace Module {

namespace UIPopupDetail {
    inline void destroyEntity(flecs::entity& e) {
        if (e.id() != 0 && e.is_alive()) e.destruct();
        e = flecs::entity{};
    }

    inline bool isPointInEntityRect(flecs::entity e, const glm::vec2 pt, const float pad = 0.f) {
        if (e.id() == 0 || !e.is_alive()) return false;
        const auto* wt = e.try_get<Component::WorldTransform2D>();
        if (!wt) return false;
        glm::vec2 sz{0.f, 0.f};
        if (const auto* ps = e.try_get<Component::UIPopupState>()) {
            sz = ps->resolvedSize * wt->scale;
        } else if (const auto* r = e.try_get<Component::UIRect>()) {
            sz = r->size * wt->scale;
        } else {
            return false;
        }
        const glm::vec2 p = wt->position;
        return pt.x >= p.x - pad && pt.y >= p.y - pad &&
               pt.x <= p.x + sz.x + pad && pt.y <= p.y + sz.y + pad;
    }

    inline bool isPointInContextMenuTree(flecs::entity menuEnt, const glm::vec2 pt, const float pad = 0.f) {
        if (menuEnt.id() == 0 || !menuEnt.is_alive()) return false;
        const auto* st = menuEnt.try_get<Component::UIContextMenuState>();
        if (!st) return false;
        if (st->popupEntity.is_alive() && isPointInEntityRect(st->popupEntity, pt, pad)) return true;
        if (st->activeSubMenu.is_alive() && isPointInContextMenuTree(st->activeSubMenu, pt, pad)) return true;
        return false;
    }

    inline float computeContextMenuHeight(const std::vector<Component::UIContextMenuItem>& items, const float rowH) {
        float totalH = 12.f;
        for (const auto& mi : items) totalH += mi.isSeparator ? 9.f : (rowH + 2.f);
        return totalH;
    }

    inline void destroyPopupParts(Component::UIPopupState& s) {
        destroyEntity(s.clip);
        s.shadowTransform = flecs::entity{};
        s.shadowMesh = flecs::entity{};
        s.bodyTransform = flecs::entity{};
        s.bodyMesh = flecs::entity{};
        s.blocker = flecs::entity{};
        s.content = flecs::entity{};
    }

    inline void destroyModalParts(Component::UIModalState& s) {
        destroyEntity(s.clip);
        s.scrimTransform = flecs::entity{};
        s.scrimMesh = flecs::entity{};
        s.scrimHit = flecs::entity{};
        s.dialogTransform = flecs::entity{};
        s.dialogShadowT = flecs::entity{};
        s.dialogShadowM = flecs::entity{};
        s.dialogBodyT = flecs::entity{};
        s.dialogBodyM = flecs::entity{};
        s.dialogBlocker = flecs::entity{};
        s.titleTransform = flecs::entity{};
        s.titleLeaf = flecs::entity{};
        s.content = flecs::entity{};
        s.countdownLabel = flecs::entity{};
        s.countdownBarFillT = flecs::entity{};
        s.countdownBarFillM = flecs::entity{};
        s.actionsRow = flecs::entity{};
    }

    inline glm::vec2 clampPopupPosition(const glm::vec2 desired, const glm::vec2 popupSize,
                                        const glm::vec2 viewport, const bool autoFlip,
                                        const glm::vec2 anchorRectSize = {0.f, 0.f}) {
        glm::vec2 pos = desired;
        if (autoFlip && pos.y + popupSize.y > viewport.y - 8.f) {
            if (anchorRectSize.y > 0.f) {
                pos.y = desired.y - anchorRectSize.y - popupSize.y - 4.f;
            } else {
                pos.y = desired.y - popupSize.y;
            }
        }
        if (autoFlip && pos.x + popupSize.x > viewport.x - 8.f) {
            if (anchorRectSize.x > 0.f) {
                pos.x = desired.x + anchorRectSize.x - popupSize.x;
            } else {
                pos.x = desired.x - popupSize.x;
            }
        }
        pos.x = std::clamp(pos.x, 8.f, std::max(8.f, viewport.x - popupSize.x - 8.f));
        pos.y = std::clamp(pos.y, 8.f, std::max(8.f, viewport.y - popupSize.y - 8.f));
        return pos;
    }

    inline void buildPopupParts(flecs::entity e, const Component::UIPopup& pop, Component::UIPopupState& state) {
        flecs::world w = e.world();
        const auto* th = UI::Style::tryGetTheme(w);
        state.appliedThemeVersion = th ? th->version : 0u;
        state.ignoreClickThisFrame = true;

        const glm::vec2 viewport = UIAnchorDetail::getViewportSize();
        const glm::vec2 sz = glm::max(pop.size, glm::vec2(60.f, 36.f));
        state.resolvedSize = sz;

        glm::vec2 desiredPos = pop.anchorPos;
        glm::vec2 anchorSz{0.f, 0.f};
        if (pop.anchorEntity.id() != 0 && pop.anchorEntity.is_alive()) {
            if (const auto* wt = pop.anchorEntity.try_get<Component::WorldTransform2D>()) {
                desiredPos = wt->position;
                if (const auto* r = pop.anchorEntity.try_get<Component::UIRect>()) {
                    anchorSz = r->size * wt->scale;
                    desiredPos.y += anchorSz.y + 4.f;
                }
            }
        }
        const glm::vec2 finalPos = clampPopupPosition(desiredPos, sz, viewport, pop.autoFlip, anchorSz);

        // Position the popup entity itself at clamped screen coordinates & high Z
        e.set<Component::Transform2D>({.position = finalPos, .positionZ = pop.layerZ});

        // Escape any ancestor Clip2D via Unclipped root
        state.clip = w.entity().set(flecs::Parent{e})
            .set<Component::Clip2D>({.mode = Component::Clip2DMode::Unclipped});

        Component::UISurface surf = th ? (pop.glass ? th->panelGlass : th->panelElevated) : Component::UISurface{};
        if (surf.glow.a < 0.25f) surf.glow = UI::srgb(0.01f, 0.02f, 0.05f, 0.55f);
        const flecs::entity quad = UI::Style::resolveMesh(w, {});
        const flecs::entity bodyPipe = UI::Style::resolveSurfacePipeline(w, {}, surf.fill.a);
        const flecs::entity softPipe = UI::Style::resolveSoftPipeline(w, {});

        if (quad.id() != 0 && softPipe.id() != 0) {
            const float m = surf.glowMargin;
            state.shadowTransform = w.entity().set(flecs::Parent{state.clip})
                .set<Component::Transform2D>({.position = glm::vec2(-m), .positionZ = 0u, .scale = sz + glm::vec2(2.f * m)})
                .add<Component::Transform2DGpu>();
            state.shadowMesh = w.entity().set(flecs::Parent{state.shadowTransform})
                .set(Component::Mesh2D{
                    .mesh = quad, .pipeline = softPipe, .color = surf.glow,
                    .params = UI::Style::encodeSoftParams(surf), .extra = UI::Style::encodeSoftExtra(surf, 4.f)
                });
        }

        if (quad.id() != 0 && bodyPipe.id() != 0) {
            state.bodyTransform = w.entity().set(flecs::Parent{state.clip})
                .set<Component::Transform2D>({.positionZ = 1u, .scale = sz})
                .add<Component::Transform2DGpu>();
            state.bodyMesh = w.entity().set(flecs::Parent{state.bodyTransform})
                .set(Component::Mesh2D{
                    .mesh = quad, .pipeline = bodyPipe, .color = surf.fill,
                    .params = UI::Style::encodeSurfaceParams(surf), .extra = surf.border
                });
        }

        state.blocker = w.entity().set(flecs::Parent{state.clip})
            .set<Component::ClickBox2D>({.size = sz, .enabled = true, .blockPointer = true});

        state.content = w.entity().set(flecs::Parent{state.clip})
            .set<Component::Transform2D>({.position = {0.f, 0.f}, .positionZ = 2u})
            .add<Component::Transform2DGpu>();

        if (pop.createContent) {
            pop.createContent(state.content, sz);
        }

        e.set<Component::UIRect>({sz});
    }

    inline void buildModalParts(flecs::entity e, const Component::UIModal& modal, Component::UIModalState& state) {
        flecs::world w = e.world();
        const auto* th = UI::Style::tryGetTheme(w);
        state.appliedThemeVersion = th ? th->version : 0u;
        state.ignoreClickThisFrame = true;
        state.hasCountdown = (modal.countdownSeconds > 0.f);
        state.remainingSeconds = modal.countdownSeconds;

        const glm::vec2 viewport = UIAnchorDetail::getViewportSize();
        state.lastViewport = viewport;

        e.set<Component::Transform2D>({.position = {0.f, 0.f}, .positionZ = UI::Layer::ModalScrim});

        state.clip = w.entity().set(flecs::Parent{e})
            .set<Component::Clip2D>({.mode = Component::Clip2DMode::Unclipped});

        const flecs::entity quad = UI::Style::resolveMesh(w, {});
        const flecs::entity glassPipe = UI::Style::resolveSurfacePipeline(w, {}, 0.5f);
        const flecs::entity softPipe = UI::Style::resolveSoftPipeline(w, {});
        const flecs::entity font = UI::Style::resolveFont(w, {});
        const flecs::entity fontPipe = UI::Style::resolveFontPipeline(w, {});

        // 1. Full-screen Pass 2 translucent scrim (z = ModalScrim)
        const Component::UISurface scrimSurf = th ? th->modalScrim : Component::UISurface{
            .fill = UI::srgb(0.02f, 0.03f, 0.06f, 0.68f), .cornerRadius = 0.f, .borderWidth = 0.f
        };
        if (quad.id() != 0 && glassPipe.id() != 0) {
            state.scrimTransform = w.entity().set(flecs::Parent{state.clip})
                .set<Component::Transform2D>({.position = {0.f, 0.f}, .positionZ = 0u, .scale = viewport})
                .add<Component::Transform2DGpu>();
            state.scrimMesh = w.entity().set(flecs::Parent{state.scrimTransform})
                .set(Component::Mesh2D{
                    .mesh = quad, .pipeline = glassPipe, .color = scrimSurf.fill,
                    .params = UI::Style::encodeSurfaceParams(scrimSurf)
                });
        }
        state.scrimHit = w.entity().set(flecs::Parent{state.clip})
            .set<Component::ClickBox2D>({.size = viewport, .enabled = true, .blockPointer = true});

        // 2. Centered modal dialog panel (z = ModalScrim + 100 = Layer::Modal)
        const glm::vec2 dsz = modal.size;
        const glm::vec2 dpos = (viewport - dsz) * 0.5f;
        const uint32_t localModalZ = UI::Layer::Modal - UI::Layer::ModalScrim;

        state.dialogTransform = w.entity().set(flecs::Parent{state.clip})
            .set<Component::Transform2D>({.position = dpos, .positionZ = localModalZ})
            .add<Component::Transform2DGpu>();

        const Component::UISurface dialogSurf = th ? th->windowFrame : Component::UISurface{};
        const flecs::entity bodyPipe = UI::Style::resolveSurfacePipeline(w, {}, dialogSurf.fill.a);

        if (quad.id() != 0 && softPipe.id() != 0) {
            const float m = std::max(dialogSurf.glowMargin, 18.f);
            Component::UISurface sh = dialogSurf;
            sh.glowMargin = m;
            sh.glowSoftness = 20.f;
            sh.glow = UI::srgb(0.01f, 0.02f, 0.04f, 0.75f);
            state.dialogShadowT = w.entity().set(flecs::Parent{state.dialogTransform})
                .set<Component::Transform2D>({.position = glm::vec2(-m), .positionZ = 0u, .scale = dsz + glm::vec2(2.f * m)})
                .add<Component::Transform2DGpu>();
            state.dialogShadowM = w.entity().set(flecs::Parent{state.dialogShadowT})
                .set(Component::Mesh2D{
                    .mesh = quad, .pipeline = softPipe, .color = sh.glow,
                    .params = UI::Style::encodeSoftParams(sh), .extra = UI::Style::encodeSoftExtra(sh, 6.f)
                });
        }
        if (quad.id() != 0 && bodyPipe.id() != 0) {
            state.dialogBodyT = w.entity().set(flecs::Parent{state.dialogTransform})
                .set<Component::Transform2D>({.positionZ = 1u, .scale = dsz})
                .add<Component::Transform2DGpu>();
            state.dialogBodyM = w.entity().set(flecs::Parent{state.dialogBodyT})
                .set(Component::Mesh2D{
                    .mesh = quad, .pipeline = bodyPipe, .color = dialogSurf.fill,
                    .params = UI::Style::encodeSurfaceParams(dialogSurf), .extra = dialogSurf.border
                });
        }

        state.dialogBlocker = w.entity().set(flecs::Parent{state.dialogTransform})
            .set<Component::ClickBox2D>({.size = dsz, .enabled = true, .blockPointer = true});

        // Title
        if (!modal.title.empty() && font.id() != 0 && fontPipe.id() != 0) {
            state.titleTransform = w.entity().set(flecs::Parent{state.dialogTransform})
                .set<Component::Transform2D>({.position = {22.f, 18.f}, .positionZ = 3u})
                .add<Component::Transform2DGpu>();
            state.titleLeaf = w.entity().set(flecs::Parent{state.titleTransform})
                .set(Component::Text2D{
                    .text = modal.title, .font = font, .pipeline = fontPipe,
                    .color = th ? th->textPrimary : UI::srgb(0.95f, 0.97f, 1.f, 1.f),
                    .size = 19.f, .lineSpacing = 1.0f, .align = Lu::TextAlign::Left
                });
        }

        // Content slot
        const float topY = modal.title.empty() ? 20.f : 54.f;
        const float bottomReserve = (modal.actions.empty() ? 20.f : 68.f) + (state.hasCountdown ? 34.f : 0.f);
        const glm::vec2 contentSz = {std::max(40.f, dsz.x - 44.f), std::max(24.f, dsz.y - topY - bottomReserve)};
        state.content = w.entity().set(flecs::Parent{state.dialogTransform})
            .set<Component::Transform2D>({.position = {22.f, topY}, .positionZ = 3u})
            .add<Component::Transform2DGpu>();

        if (modal.createContent) {
            modal.createContent(state.content, contentSz);
        } else if (!modal.message.empty()) {
            state.content.set(Component::UILabel{
                .text = modal.message,
                .fontSize = 15.f,
                .maxWidth = contentSz.x,
                .lineSpacing = 1.25f
            });
        }

        // Optional countdown bar + label
        if (state.hasCountdown) {
            const float barY = dsz.y - (modal.actions.empty() ? 42.f : 92.f);
            const float barW = dsz.x - 44.f;
            state.countdownLabel = w.entity().set(flecs::Parent{state.dialogTransform})
                .set<Component::Transform2D>({.position = {22.f, barY - 22.f}, .positionZ = 4u})
                .add<Component::Transform2DGpu>()
                .set(Component::UILabel{
                    .text = "Reverting in " + std::to_string(static_cast<int>(std::ceil(modal.countdownSeconds))) + "s...",
                    .fontSize = 13.f,
                    .color = th ? th->warning : UI::srgb(0.96f, 0.74f, 0.20f, 1.f)
                });

            if (quad.id() != 0 && bodyPipe.id() != 0) {
                auto trackT = w.entity().set(flecs::Parent{state.dialogTransform})
                    .set<Component::Transform2D>({.position = {22.f, barY}, .positionZ = 3u, .scale = {barW, 8.f}})
                    .add<Component::Transform2DGpu>();
                w.entity().set(flecs::Parent{trackT}).set(Component::Mesh2D{
                    .mesh = quad, .pipeline = bodyPipe, .color = UI::srgb(0.05f, 0.08f, 0.12f, 1.f),
                    .params = {4.f, 0.f, 0.f, 0.f}
                });
                state.countdownBarFillT = w.entity().set(flecs::Parent{state.dialogTransform})
                    .set<Component::Transform2D>({.position = {22.f, barY}, .positionZ = 4u, .scale = {barW, 8.f}})
                    .add<Component::Transform2DGpu>();
                state.countdownBarFillM = w.entity().set(flecs::Parent{state.countdownBarFillT}).set(Component::Mesh2D{
                    .mesh = quad, .pipeline = bodyPipe,
                    .color = th ? th->warning : UI::srgb(0.96f, 0.74f, 0.20f, 1.f),
                    .params = {4.f, 0.f, 0.f, 0.f}
                });
            }
        }

        // Action buttons row
        if (!modal.actions.empty()) {
            Component::UIStack row{};
            row.direction = Component::UIStackDirection::Horizontal;
            row.size = {dsz.x - 44.f, 40.f};
            row.spacing = {12.f, 0.f};
            row.justifyContent = Component::UIJustify::End;
            row.alignItems = Component::UIAlign::Center;

            for (const auto& act : modal.actions) {
                row.addItem([act, modalEntity = e](flecs::entity slot, uint32_t) {
                    const Component::UIButtonVariant var = act.isDanger
                        ? Component::UIButtonVariant::Danger
                        : (act.isPrimary ? Component::UIButtonVariant::Primary : Component::UIButtonVariant::Secondary);
                    slot.set(Component::UIButton{
                        .text = act.label,
                        .variant = var,
                        .size = {116.f, 38.f},
                        .onClicked = [act, modalEntity](flecs::entity) {
                            if (act.onClick) act.onClick(modalEntity);
                            if (act.dismissOnClick && modalEntity.is_alive()) {
                                const auto* m = modalEntity.try_get<Component::UIModal>();
                                const bool destroy = !m || m->destroyOnDismiss;
                                auto onDis = m ? m->onDismissed : std::function<void(flecs::entity)>{};
                                if (auto* ctx = modalEntity.world().try_get_mut<Component::UIInputContext>()) {
                                    if (ctx->activeModal == modalEntity) ctx->activeModal = flecs::entity{};
                                }
                                if (onDis) onDis(modalEntity);
                                if (destroy) modalEntity.destruct();
                                else modalEntity.remove<Component::UIModal>();
                            }
                        }
                    });
                });
            }

            state.actionsRow = w.entity().set(flecs::Parent{state.dialogTransform})
                .set<Component::Transform2D>({.position = {22.f, dsz.y - 56.f}, .positionZ = 4u})
                .add<Component::Transform2DGpu>()
                .set(row);
        }

        // Activate modal in UIInputContext
        if (auto* ctx = w.try_get_mut<Component::UIInputContext>()) {
            ctx->activeModal = e;
        }
        e.set<Component::UIRect>({viewport});
    }
} // namespace UIPopupDetail

struct UIPopup {
    explicit UIPopup(flecs::world& world) {
        world.component<Component::UIPopup>();
        world.component<Component::UIPopupState>();
        world.component<Component::UIPopupDirty>();
        world.component<Component::UIContextMenu>();
        world.component<Component::UIContextMenuState>();
        world.component<Component::UIContextMenuDirty>();
        world.component<Component::UIModal>();
        world.component<Component::UIModalState>();
        world.component<Component::UIModalDirty>();

        // ---- UIPopup Lifecycle (Dirty-Tag Observer Pair + immediate PreUpdate Build + Single Multi-Term OnRemove) ----
        world.observer<const Component::UIPopup>()
            .with<Component::Transform2D>().filter()
            .event(flecs::OnSet)
            .each([](flecs::entity e, const Component::UIPopup&) { e.add<Component::UIPopupDirty>(); });

        world.observer()
            .with<Component::UIPopup>().filter()
            .with<Component::Transform2D>()
            .event(flecs::OnAdd)
            .each([](flecs::entity e) { e.add<Component::UIPopupDirty>(); });

        world.system<const Component::UIPopup, const Component::Transform2D>("Build UIPopup")
            .with<Component::UIPopupDirty>()
            .kind(flecs::PreUpdate)
            .immediate()
            .run([](flecs::iter& it) {
                struct Pending { flecs::entity e; Component::UIPopup pop; };
                std::vector<Pending> batch;
                while (it.next()) {
                    auto pops = it.field<const Component::UIPopup>(0);
                    for (size_t i = 0; i < it.count(); ++i) batch.push_back({it.entity(i), pops[i]});
                }
                for (auto& item : batch) {
                    if (!item.e.is_alive()) continue;
                    Component::UIPopupState state;
                    if (auto* prev = item.e.try_get_mut<Component::UIPopupState>()) {
                        UIPopupDetail::destroyPopupParts(*prev);
                    }
                    UIPopupDetail::buildPopupParts(item.e, item.pop, state);
                    item.e.set<Component::UIPopupState>(state);
                    item.e.remove<Component::UIPopupDirty>();
                }
            });

        world.observer<const Component::Transform2D, const Component::UIPopup>()
            .event(flecs::OnRemove)
            .each([](flecs::entity e, const Component::Transform2D&, const Component::UIPopup&) {
                if (auto* st = e.try_get_mut<Component::UIPopupState>()) {
                    UIPopupDetail::destroyPopupParts(*st);
                }
                e.remove<Component::UIPopupState>();
                e.remove<Component::UIPopupDirty>();
            });

        // UIPopup outside-click & Escape dismissal
        world.system<const Component::UIPopup, Component::UIPopupState, const Component::InputState>("UIPopup Update")
            .each([](flecs::iter& it, size_t row, const Component::UIPopup& pop,
                     Component::UIPopupState& state, const Component::InputState& input) {
                flecs::entity e = it.entity(row);
                if (state.ignoreClickThisFrame) {
                    state.ignoreClickThisFrame = false;
                    return;
                }

                bool dismiss = false;
                if (pop.dismissOnEscape && input.wasKeyPressedThisFrame(KeyCode::keyEsc)) {
                    dismiss = true;
                }
                if (!dismiss && pop.dismissOnOutsideClick &&
                    (input.wasMouseButtonPressedThisFrame(MouseButton::mouseLeft) ||
                     input.wasMouseButtonPressedThisFrame(MouseButton::mouseRight))) {
                    const glm::vec2 mouse = input.getCursorPosition();
                    if (const auto* wt = e.try_get<Component::WorldTransform2D>()) {
                        const glm::vec2 p = wt->position;
                        const glm::vec2 sz = state.resolvedSize * wt->scale;
                        bool inside = (mouse.x >= p.x && mouse.y >= p.y &&
                                       mouse.x <= p.x + sz.x && mouse.y <= p.y + sz.y);
                        if (!inside && pop.ignoreAnchorOutsideClick && pop.anchorEntity.is_alive()) {
                            inside = UIPopupDetail::isPointInEntityRect(pop.anchorEntity, mouse);
                        }
                        if (!inside && pop.isPointInsideExtra) {
                            inside = pop.isPointInsideExtra(mouse);
                        }
                        if (!inside) dismiss = true;
                    }
                }

                if (dismiss) {
                    auto cb = pop.onDismissed;
                    const bool destroy = pop.destroyOnDismiss;
                    if (cb) cb(e);
                    if (destroy) e.destruct();
                    else e.remove<Component::UIPopup>();
                }
            });

        // ---- UIContextMenu Lifecycle ----
        world.observer<const Component::UIContextMenu>()
            .event(flecs::OnSet)
            .each([](flecs::entity e, const Component::UIContextMenu&) { e.add<Component::UIContextMenuDirty>(); });

        world.system<const Component::UIContextMenu>("Build UIContextMenu")
            .with<Component::UIContextMenuDirty>()
            .kind(flecs::PreUpdate)
            .immediate()
            .run([](flecs::iter& it) {
                struct Pending { flecs::entity e; Component::UIContextMenu menu; };
                std::vector<Pending> batch;
                while (it.next()) {
                    auto menus = it.field<const Component::UIContextMenu>(0);
                    for (size_t i = 0; i < it.count(); ++i) batch.push_back({it.entity(i), menus[i]});
                }
                for (auto& item : batch) {
                    if (!item.e.is_alive()) continue;
                    if (auto* prev = item.e.try_get_mut<Component::UIContextMenuState>()) {
                        UIPopupDetail::destroyEntity(prev->activeSubMenu);
                        UIPopupDetail::destroyEntity(prev->popupEntity);
                    }
                    Component::UIContextMenuState st{};
                    const float totalH = UIPopupDetail::computeContextMenuHeight(item.menu.items, item.menu.rowHeight);

                    flecs::world w = item.e.world();
                    flecs::entity menuOwner = item.e;
                    auto itemsCopy = item.menu.items;
                    const float menuW = item.menu.width;
                    const float rowH = item.menu.rowHeight;
                    const uint32_t layerZ = item.menu.layerZ;

                    st.popupEntity = w.entity()
                        .set<Component::Transform2D>({.position = item.menu.cursorPos, .positionZ = layerZ})
                        .add<Component::Transform2DGpu>()
                        .set(Component::UIPopup{
                            .anchorPos = item.menu.cursorPos,
                            .size = {menuW, totalH},
                            .autoFlip = item.menu.autoFlip,
                            .dismissOnOutsideClick = true,
                            .dismissOnEscape = true,
                            .destroyOnDismiss = true,
                            .layerZ = layerZ,
                            .isPointInsideExtra = [menuOwner](const glm::vec2 mouse) {
                                if (!menuOwner.is_alive()) return false;
                                const auto* mst = menuOwner.try_get<Component::UIContextMenuState>();
                                return mst && mst->activeSubMenu.is_alive() &&
                                       UIPopupDetail::isPointInContextMenuTree(mst->activeSubMenu, mouse);
                            },
                            .createContent = [menuOwner, itemsCopy, menuW, rowH, layerZ](flecs::entity contentSlot, glm::vec2) {
                                Component::UIStack list{};
                                list.direction = Component::UIStackDirection::Vertical;
                                list.size = {menuW, 0.f};
                                list.padding = {6.f, 6.f, 6.f, 6.f};
                                list.spacing = {0.f, 2.f};

                                for (size_t idx = 0; idx < itemsCopy.size(); ++idx) {
                                    const auto& mi = itemsCopy[idx];
                                    if (mi.isSeparator) {
                                        list.addItem([menuW](flecs::entity s, uint32_t) {
                                            Component::UISurface sep{};
                                            sep.fill = UI::srgb(0.28f, 0.36f, 0.46f, 0.65f);
                                            sep.cornerRadius = 0.f;
                                            sep.borderWidth = 0.f;
                                            s.set(Component::UILayoutItem{.size = {menuW - 12.f, 7.f}, .margin = {3.f, 0.f, 3.f, 0.f}})
                                             .set(Component::UIPanel{.size = {menuW - 12.f, 1.f}, .useThemeSurface = false, .surface = sep, .blockPointer = false});
                                        });
                                        continue;
                                    }

                                    const bool hasSub = !mi.subItems.empty();
                                    list.addItem([menuOwner, mi, hasSub, idx, menuW, rowH, layerZ](flecs::entity s, uint32_t) {
                                        s.set(Component::UIButton{
                                            .text = mi.label,
                                            .fontSize = 14.f,
                                            .align = Lu::TextAlign::Left,
                                            .variant = Component::UIButtonVariant::Ghost,
                                            .iconKind = mi.iconKind,
                                            .iconSize = {15.f, 15.f},
                                            .hotkeyText = hasSub ? ">" : mi.shortcutHint,
                                            .enabled = mi.enabled,
                                            .size = {menuW - 12.f, rowH},
                                            .onClicked = [menuOwner, mi, hasSub](flecs::entity) {
                                                if (hasSub) return;
                                                if (mi.onSelect) mi.onSelect();
                                                if (menuOwner.is_alive()) {
                                                    if (const auto* cm = menuOwner.try_get<Component::UIContextMenu>(); cm && cm->onClosed) {
                                                        cm->onClosed();
                                                    }
                                                    if (menuOwner.is_alive()) menuOwner.destruct();
                                                }
                                            },
                                            .onHoverEnter = [menuOwner, mi, hasSub, idx, menuW, rowH, layerZ](flecs::entity btnEnt) {
                                                if (!menuOwner.is_alive()) return;
                                                auto* mst = menuOwner.try_get_mut<Component::UIContextMenuState>();
                                                if (!mst) return;
                                                if (!hasSub) {
                                                    if (mst->activeSubIndex != -1) {
                                                        UIPopupDetail::destroyEntity(mst->activeSubMenu);
                                                        mst->activeSubTrigger = flecs::entity{};
                                                        mst->activeSubIndex = -1;
                                                    }
                                                    return;
                                                }
                                                if (mst->activeSubIndex == static_cast<int>(idx) && mst->activeSubMenu.is_alive()) return;
                                                UIPopupDetail::destroyEntity(mst->activeSubMenu);
                                                mst->activeSubIndex = static_cast<int>(idx);
                                                mst->activeSubTrigger = btnEnt;

                                                const float subW = menuW - 10.f;
                                                const float subH = UIPopupDetail::computeContextMenuHeight(mi.subItems, rowH);
                                                const glm::vec2 vp = UIAnchorDetail::getViewportSize();

                                                float parentX = 0.f;
                                                float btnY = 0.f;
                                                if (const auto* wt = btnEnt.try_get<Component::WorldTransform2D>()) {
                                                    parentX = wt->position.x - 6.f;
                                                    btnY = wt->position.y;
                                                }
                                                if (mst->popupEntity.is_alive()) {
                                                    if (const auto* pwt = mst->popupEntity.try_get<Component::WorldTransform2D>()) {
                                                        parentX = pwt->position.x;
                                                    }
                                                }

                                                // Open to the right when space exists (touching trigger row right edge), else flip left
                                                const float rightX = parentX + menuW - 6.f;
                                                const float subX = (rightX + subW <= vp.x - 8.f)
                                                    ? rightX
                                                    : (parentX - subW + 6.f);

                                                // Align first row flush with trigger row if it fits below; otherwise align last row flush with trigger row
                                                const float firstRowY = btnY - 6.f;
                                                const float lastRowY = btnY - (subH - 8.f - rowH);
                                                const float subY = (firstRowY + subH <= vp.y - 8.f) ? firstRowY : lastRowY;

                                                mst->activeSubMenu = menuOwner.world().entity()
                                                    .set(Component::UIContextMenu{
                                                        .cursorPos = {subX, subY},
                                                        .width = subW,
                                                        .rowHeight = rowH,
                                                        .layerZ = layerZ + 50u,
                                                        .autoFlip = false,
                                                        .items = mi.subItems,
                                                        .onClosed = [menuOwner]() {
                                                            if (menuOwner.is_alive()) {
                                                                if (const auto* cm = menuOwner.try_get<Component::UIContextMenu>(); cm && cm->onClosed) {
                                                                    cm->onClosed();
                                                                }
                                                                if (menuOwner.is_alive()) menuOwner.destruct();
                                                            }
                                                        }
                                                    });
                                            }
                                        });
                                    });
                                }
                                contentSlot.set(list);
                            },
                            .onDismissed = [menuOwner](flecs::entity) {
                                if (menuOwner.is_alive()) {
                                    if (const auto* cm = menuOwner.try_get<Component::UIContextMenu>(); cm && cm->onClosed) {
                                        cm->onClosed();
                                    }
                                    menuOwner.destruct();
                                }
                            }
                        });

                    st.built = true;
                    item.e.set<Component::UIContextMenuState>(st);
                    item.e.remove<Component::UIContextMenuDirty>();
                }
            });

        world.observer<const Component::UIContextMenu>()
            .event(flecs::OnRemove)
            .each([](flecs::entity e, const Component::UIContextMenu&) {
                if (auto* st = e.try_get_mut<Component::UIContextMenuState>()) {
                    UIPopupDetail::destroyEntity(st->activeSubMenu);
                    UIPopupDetail::destroyEntity(st->popupEntity);
                    st->activeSubTrigger = flecs::entity{};
                }
                e.remove<Component::UIContextMenuState>();
                e.remove<Component::UIContextMenuDirty>();
            });

        // Hover-out dismissal for cascading submenus: closes activeSubMenu as soon as the cursor leaves
        // both the trigger row and the submenu tree.
        world.system<Component::UIContextMenuState, const Component::InputState>("UIContextMenu Submenu Hover")
            .each([](Component::UIContextMenuState& st, const Component::InputState& input) {
                if (st.activeSubMenu.id() == 0 || !st.activeSubMenu.is_alive()) {
                    st.activeSubMenu = flecs::entity{};
                    st.activeSubTrigger = flecs::entity{};
                    st.activeSubIndex = -1;
                    return;
                }
                // Wait until the submenu has finished its initial PreUpdate build
                if (!st.activeSubMenu.has<Component::UIContextMenuState>()) return;

                const glm::vec2 mouse = input.getCursorPosition();
                const bool inTrigger = st.activeSubTrigger.is_alive() &&
                    UIPopupDetail::isPointInEntityRect(st.activeSubTrigger, mouse, 2.f);
                const bool inSub = UIPopupDetail::isPointInContextMenuTree(st.activeSubMenu, mouse, 2.f);
                if (!inTrigger && !inSub) {
                    UIPopupDetail::destroyEntity(st.activeSubMenu);
                    st.activeSubTrigger = flecs::entity{};
                    st.activeSubIndex = -1;
                }
            });

        // ---- UIModal Lifecycle (Dirty-Tag Observer Pair + immediate PreUpdate Build + Single Multi-Term OnRemove) ----
        world.observer<const Component::UIModal>()
            .with<Component::Transform2D>().filter()
            .event(flecs::OnSet)
            .each([](flecs::entity e, const Component::UIModal&) { e.add<Component::UIModalDirty>(); });

        world.observer()
            .with<Component::UIModal>().filter()
            .with<Component::Transform2D>()
            .event(flecs::OnAdd)
            .each([](flecs::entity e) { e.add<Component::UIModalDirty>(); });

        world.system<const Component::UIModal, const Component::Transform2D>("Build UIModal")
            .with<Component::UIModalDirty>()
            .kind(flecs::PreUpdate)
            .immediate()
            .run([](flecs::iter& it) {
                struct Pending { flecs::entity e; Component::UIModal modal; };
                std::vector<Pending> batch;
                while (it.next()) {
                    auto modals = it.field<const Component::UIModal>(0);
                    for (size_t i = 0; i < it.count(); ++i) batch.push_back({it.entity(i), modals[i]});
                }
                for (auto& item : batch) {
                    if (!item.e.is_alive()) continue;
                    Component::UIModalState state;
                    if (auto* prev = item.e.try_get_mut<Component::UIModalState>()) {
                        UIPopupDetail::destroyModalParts(*prev);
                    }
                    UIPopupDetail::buildModalParts(item.e, item.modal, state);
                    item.e.set<Component::UIModalState>(state);
                    item.e.remove<Component::UIModalDirty>();
                }
            });

        world.observer<const Component::Transform2D, const Component::UIModal>()
            .event(flecs::OnRemove)
            .each([](flecs::entity e, const Component::Transform2D&, const Component::UIModal&) {
                if (auto* ctx = e.world().try_get_mut<Component::UIInputContext>()) {
                    if (ctx->activeModal == e) ctx->activeModal = flecs::entity{};
                }
                if (auto* st = e.try_get_mut<Component::UIModalState>()) {
                    UIPopupDetail::destroyModalParts(*st);
                }
                e.remove<Component::UIModalState>();
                e.remove<Component::UIModalDirty>();
            });

        // UIModal runtime update: viewport resize centering, Escape/scrim dismissal, countdown timer
        world.system<const Component::UIModal, Component::UIModalState, const Component::InputState>("UIModal Update")
            .each([](flecs::iter& it, size_t row, const Component::UIModal& modal,
                     Component::UIModalState& state, const Component::InputState& input) {
                flecs::entity e = it.entity(row);
                flecs::world w = e.world();

                // Keep activeModal set
                if (auto* ctx = w.try_get_mut<Component::UIInputContext>()) {
                    ctx->activeModal = e;
                }

                // Re-center on viewport resize
                const glm::vec2 vp = UIAnchorDetail::getViewportSize();
                if (std::fabs(vp.x - state.lastViewport.x) > 0.5f || std::fabs(vp.y - state.lastViewport.y) > 0.5f) {
                    state.lastViewport = vp;
                    if (state.scrimTransform.is_alive()) {
                        if (auto* t = state.scrimTransform.try_get_mut<Component::Transform2D>()) t->scale = vp;
                    }
                    if (state.scrimHit.is_alive()) {
                        if (auto* cb = state.scrimHit.try_get_mut<Component::ClickBox2D>()) cb->size = vp;
                    }
                    if (state.dialogTransform.is_alive()) {
                        if (auto* t = state.dialogTransform.try_get_mut<Component::Transform2D>()) {
                            t->position = (vp - modal.size) * 0.5f;
                        }
                    }
                }

                // Countdown auto-revert timer
                bool timedOut = false;
                if (state.hasCountdown && modal.countdownSeconds > 0.f) {
                    state.remainingSeconds = std::max(0.f, state.remainingSeconds - it.delta_time());
                    const float frac = std::clamp(state.remainingSeconds / modal.countdownSeconds, 0.f, 1.f);
                    if (state.countdownBarFillT.is_alive()) {
                        if (auto* t = state.countdownBarFillT.try_get_mut<Component::Transform2D>()) {
                            t->scale.x = std::max(0.f, (modal.size.x - 44.f) * frac);
                        }
                    }
                    if (state.countdownLabel.is_alive()) {
                        if (auto* lbl = state.countdownLabel.try_get_mut<Component::UILabel>()) {
                            lbl->text = "Auto-reverting in " + std::to_string(static_cast<int>(std::ceil(state.remainingSeconds))) + "s...";
                        }
                    }
                    if (state.remainingSeconds <= 0.f) timedOut = true;
                }

                if (state.ignoreClickThisFrame) {
                    state.ignoreClickThisFrame = false;
                    return;
                }

                bool dismiss = false;
                if (modal.dismissOnEscape && input.wasKeyPressedThisFrame(KeyCode::keyEsc)) dismiss = true;
                if (modal.dismissOnScrimClick && state.scrimHit.is_alive() && state.scrimHit.has<Component::ClickBox2DClicked>()) {
                    dismiss = true;
                }

                if (timedOut || dismiss) {
                    auto onTo = modal.onTimeout;
                    auto onDis = modal.onDismissed;
                    const bool destroy = modal.destroyOnDismiss;
                    if (auto* ctx = w.try_get_mut<Component::UIInputContext>()) {
                        if (ctx->activeModal == e) ctx->activeModal = flecs::entity{};
                    }
                    if (timedOut && onTo) onTo(e);
                    if (onDis) onDis(e);
                    if (destroy) e.destruct();
                    else e.remove<Component::UIModal>();
                }
            });
    }
};

} // namespace Module

namespace UI {

// Convenience helper to spawn a right-click context menu at the cursor.
inline flecs::entity openContextMenu(flecs::world world, const glm::vec2 cursorPos,
                                     std::vector<Component::UIContextMenuItem> items,
                                     const float width = 210.f) {
    return world.entity()
        .set(Component::UIContextMenu{
            .cursorPos = cursorPos,
            .width = width,
            .items = std::move(items)
        });
}

} // namespace UI
} // namespace Lu
