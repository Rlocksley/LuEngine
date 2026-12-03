#pragma once

#include "flecs.h"
#include "UIPopup.hpp"
#include "UIPanel.hpp"
#include "UILabel.hpp"
#include "UIButton.hpp"
#include "UIGauge.hpp"
#include "UITheme.hpp"
#include "UIAnchor.hpp"
#include "ClickBox2DModule.hpp"
#include "AssetManager.hpp"
#include "Window.hpp"
#include "component/Transform2D.hpp"
#include "component/Transform2DGpu.hpp"
#include "component/Mesh2D.hpp"
#include "component/Text2D.hpp"
#include "component/Clip2D.hpp"
#include "component/InputState.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace Lu {
namespace Module {

namespace UIPopupDetail {
    inline void destroyEntity(flecs::entity& e) {
        if (e.id() != 0 && e.is_alive()) e.destruct();
        e = flecs::entity{};
    }

    inline bool isDescendantOrSelf(flecs::entity cand, flecs::entity root) {
        for (flecs::entity cur = cand; cur.is_valid(); cur = cur.parent()) {
            if (cur == root) return true;
        }
        return false;
    }

    inline glm::vec2 placeOnScreen(const glm::vec2 anchorPoint, const glm::vec4 anchorRect,
                                   const glm::vec2 size, const bool autoFlip) {
        const glm::vec2 screen = Core::getWindowSize();
        const float sw = screen.x > 0.f ? screen.x : 1920.f;
        const float sh = screen.y > 0.f ? screen.y : 1080.f;
        const float margin = 6.f;

        glm::vec2 pos = anchorPoint;
        if (anchorRect.z > 0.f && anchorRect.w > 0.f) {
            pos = {anchorRect.x, anchorRect.y + anchorRect.w + 2.f};
            if (autoFlip && pos.y + size.y + margin > sh && anchorRect.y - size.y - 2.f >= margin) {
                pos.y = anchorRect.y - size.y - 2.f;
            }
            if (autoFlip && pos.x + size.x + margin > sw) {
                pos.x = anchorRect.x + anchorRect.z - size.x;
            }
        } else if (autoFlip) {
            if (pos.x + size.x + margin > sw && pos.x - size.x >= margin) pos.x -= size.x;
            if (pos.y + size.y + margin > sh && pos.y - size.y >= margin) pos.y -= size.y;
        }

        pos.x = std::clamp(pos.x, margin, std::max(margin, sw - size.x - margin));
        pos.y = std::clamp(pos.y, margin, std::max(margin, sh - size.y - margin));
        return pos;
    }

    // ---- UIPopup helpers ----
    inline void destroyPopupParts(Component::UIPopupState& s) {
        destroyEntity(s.panel);
        destroyEntity(s.blocker);
        destroyEntity(s.content);
    }

    inline void buildPopupParts(flecs::entity e, const Component::UIPopup& pop, Component::UIPopupState& state) {
        flecs::world w = e.world();
        state.resolvedPos = placeOnScreen(pop.anchorPoint, pop.anchorRect, pop.size, pop.autoFlip);
        state.armed = false;
        state.dismissed = false;

        // Escape any ancestor Clip2D and position in absolute screen pixels
        e.set<Component::Clip2D>({{0.f, 0.f}, {0.f, 0.f}, Component::Clip2DMode::Unclipped});
        glm::vec2 localPos = state.resolvedPos;
        if (flecs::entity p = e.parent(); p.is_valid()) {
            if (const auto* pw = p.try_get<Component::WorldTransform2D>()) {
                localPos = glm::vec2(glm::inverse(pw->getMatrix()) * glm::vec4(state.resolvedPos, 0.f, 1.f));
            }
        }
        auto t = e.has<Component::Transform2D>() ? e.get<Component::Transform2D>() : Component::Transform2D{};
        t.position = localPos;
        t.positionZ = pop.layer;
        e.set<Component::Transform2D>(t);
        if (!e.has<Component::Transform2DGpu>()) e.add<Component::Transform2DGpu>();

        if (pop.useThemePanel) {
            const auto* th = UI::Style::tryGetTheme(w);
            state.panel = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.positionZ = 0u})
                .add<Component::Transform2DGpu>()
                .set(Component::UIPanel{
                    .size = pop.size,
                    .surface = th ? th->panelElevated : UI::Themes::ArcaneObsidian().panelElevated,
                    .useThemePanel = false,
                    .blockPointer = pop.blockPointer
                });
        } else if (pop.blockPointer) {
            state.blocker = w.entity().set(flecs::Parent{e})
                .set<Component::ClickBox2D>({.size = pop.size, .enabled = true, .blockPointer = true});
        }

        state.content = w.entity().set(flecs::Parent{e})
            .set<Component::Transform2D>({.positionZ = 2u})
            .add<Component::Transform2DGpu>()
            .set<Component::UIRect>({pop.size});

        if (pop.createContent) {
            pop.createContent(state.content, pop.size);
        }
        e.set<Component::UIRect>({pop.size});
    }

    // ---- UIContextMenu helpers ----
    inline void destroyContextMenuParts(Component::UIContextMenuState& s) {
        destroyEntity(s.activeSubmenu);
        for (auto& r : s.rowEntities) destroyEntity(r);
        s.rowEntities.clear();
        s.rowHits.clear();
        s.rowBgMeshes.clear();
        s.rowItemIndices.clear();
        destroyEntity(s.panel);
        destroyEntity(s.blocker);
        s.activeSubmenuIndex = -1;
    }

    inline void closeContextMenuChain(flecs::entity menu) {
        flecs::entity root = menu;
        while (root.id() != 0 && root.is_alive()) {
            const auto* cm = root.try_get<Component::UIContextMenu>();
            if (cm && cm->parentMenu.id() != 0 && cm->parentMenu.is_alive()) {
                root = cm->parentMenu;
            } else {
                break;
            }
        }
        if (root.id() != 0 && root.is_alive()) {
            std::function<void()> cb;
            if (const auto* cm = root.try_get<Component::UIContextMenu>()) cb = cm->onDismiss;
            root.destruct();
            if (cb) cb();
        }
    }

    inline bool isPointInsideMenuChain(flecs::entity menu, const glm::vec2 pt) {
        flecs::entity cur = menu;
        while (cur.id() != 0 && cur.is_alive()) {
            const auto* st = cur.try_get<Component::UIContextMenuState>();
            if (!st) break;
            if (pt.x >= st->resolvedPos.x && pt.y >= st->resolvedPos.y &&
                pt.x <= st->resolvedPos.x + st->resolvedSize.x &&
                pt.y <= st->resolvedPos.y + st->resolvedSize.y) {
                return true;
            }
            cur = st->activeSubmenu;
        }
        return false;
    }

    inline void buildContextMenuParts(flecs::entity e, const Component::UIContextMenu& menu,
                                      Component::UIContextMenuState& state) {
        flecs::world w = e.world();
        const auto* th = UI::Style::tryGetTheme(w);
        const flecs::entity quad = UI::Style::resolveMesh(w, {});
        const flecs::entity glassPipe = UI::Style::resolveSurfacePipeline(w, {}, 0.85f);
        const flecs::entity font = UI::Style::resolveFont(w, {});
        const flecs::entity fontPipe = UI::Style::resolveFontPipeline(w, {});

        float totalH = 2.f * menu.padding;
        for (const auto& item : menu.items) {
            totalH += item.isSeparator ? menu.separatorHeight : menu.itemHeight;
        }
        state.resolvedSize = {menu.width, std::max(totalH, 24.f)};
        state.resolvedPos = placeOnScreen(menu.position, glm::vec4(0.f), state.resolvedSize, true);
        state.armed = false;

        e.set<Component::Clip2D>({{0.f, 0.f}, {0.f, 0.f}, Component::Clip2DMode::Unclipped});
        auto t = e.has<Component::Transform2D>() ? e.get<Component::Transform2D>() : Component::Transform2D{};
        t.position = state.resolvedPos;
        t.positionZ = menu.layer;
        e.set<Component::Transform2D>(t);
        if (!e.has<Component::Transform2DGpu>()) e.add<Component::Transform2DGpu>();

        const Component::UISurface surf = th ? th->panelElevated : UI::Themes::ArcaneObsidian().panelElevated;
        state.panel = w.entity().set(flecs::Parent{e})
            .set<Component::Transform2D>({.positionZ = 0u})
            .add<Component::Transform2DGpu>()
            .set(Component::UIPanel{.size = state.resolvedSize, .surface = surf, .useThemePanel = false, .blockPointer = true});

        const glm::vec4 textCol = th ? th->buttonPrimary.textColor : glm::vec4(0.92f, 0.95f, 0.98f, 1.f);
        const glm::vec4 disCol = th ? th->buttonPrimary.textDisabledColor : glm::vec4(0.48f, 0.52f, 0.58f, 1.f);
        const glm::vec4 hintCol = glm::vec4(0.58f, 0.65f, 0.75f, 0.9f);
        const float innerW = std::max(16.f, menu.width - 2.f * menu.padding);

        float y = menu.padding;
        for (uint32_t i = 0; i < menu.items.size(); ++i) {
            const auto& item = menu.items[i];
            if (item.isSeparator) {
                if (quad.id() != 0 && glassPipe.id() != 0) {
                    auto sepT = w.entity().set(flecs::Parent{e})
                        .set<Component::Transform2D>({
                            .position = {menu.padding + 6.f, y + menu.separatorHeight * 0.5f},
                            .positionZ = 2u,
                            .scale = {std::max(1.f, innerW - 12.f), 1.f}
                        })
                        .add<Component::Transform2DGpu>();
                    w.entity().set(flecs::Parent{sepT})
                        .set(Component::Mesh2D{.mesh = quad, .pipeline = glassPipe,
                                               .color = glm::vec4(glm::vec3(surf.border), 0.5f)});
                    state.rowEntities.push_back(sepT);
                }
                y += menu.separatorHeight;
                continue;
            }

            auto rowT = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.position = {menu.padding, y}, .positionZ = 3u})
                .add<Component::Transform2DGpu>();
            state.rowEntities.push_back(rowT);

            flecs::entity bgMesh;
            if (quad.id() != 0 && glassPipe.id() != 0) {
                auto bgT = w.entity().set(flecs::Parent{rowT})
                    .set<Component::Transform2D>({.positionZ = 0u, .scale = {innerW, menu.itemHeight}})
                    .add<Component::Transform2DGpu>();
                bgMesh = w.entity().set(flecs::Parent{bgT})
                    .set(Component::Mesh2D{
                        .mesh = quad, .pipeline = glassPipe, .color = glm::vec4(0.f),
                        .params = glm::vec4(5.f, 0.f, 0.f, 0.f)
                    });
            }

            auto hit = w.entity().set(flecs::Parent{rowT})
                .set<Component::ClickBox2D>({.size = {innerW, menu.itemHeight}, .enabled = item.enabled, .blockPointer = true});

            float labelX = 10.f;
            if ((item.iconTexture.id() != 0 || item.iconKind != 0u) && quad.id() != 0 && glassPipe.id() != 0) {
                const float iconS = 16.f;
                auto icT = w.entity().set(flecs::Parent{rowT})
                    .set<Component::Transform2D>({.position = {8.f, (menu.itemHeight - iconS) * 0.5f}, .positionZ = 2u, .scale = {iconS, iconS}})
                    .add<Component::Transform2DGpu>();
                w.entity().set(flecs::Parent{icT})
                    .set(Component::Mesh2D{
                        .mesh = quad, .pipeline = glassPipe, .texture = item.iconTexture,
                        .color = item.enabled ? textCol : disCol,
                        .params = item.iconKind != 0u
                            ? glm::vec4(0.f, 2.f, 0.f, static_cast<float>(item.iconKind) * 4.f)
                            : glm::vec4(0.f)
                    });
                labelX = 30.f;
            }

            if (font.id() != 0 && fontPipe.id() != 0) {
                const float fs = 14.f;
                const auto m = Core::GetAssetManager().measureText(font, item.label, fs, 1.f, 0.f);
                auto lT = w.entity().set(flecs::Parent{rowT})
                    .set<Component::Transform2D>({.position = {labelX, std::max(0.f, (menu.itemHeight - m.size.y) * 0.5f)}, .positionZ = 2u})
                    .add<Component::Transform2DGpu>();
                w.entity().set(flecs::Parent{lT})
                    .set(Component::Text2D{
                        .text = item.label, .font = font, .pipeline = fontPipe,
                        .color = item.enabled ? textCol : disCol, .size = fs, .align = Lu::TextAlign::Left
                    });

                if (!item.shortcutHint.empty() && item.subItems.empty()) {
                    const float hs = 12.f;
                    const auto hm = Core::GetAssetManager().measureText(font, item.shortcutHint, hs, 1.f, 0.f);
                    auto hT = w.entity().set(flecs::Parent{rowT})
                        .set<Component::Transform2D>({.position = {innerW - 10.f, std::max(0.f, (menu.itemHeight - hm.size.y) * 0.5f)}, .positionZ = 2u})
                        .add<Component::Transform2DGpu>();
                    w.entity().set(flecs::Parent{hT})
                        .set(Component::Text2D{
                            .text = item.shortcutHint, .font = font, .pipeline = fontPipe,
                            .color = hintCol, .size = hs, .align = Lu::TextAlign::Right
                        });
                }
            }

            if (!item.subItems.empty() && quad.id() != 0 && glassPipe.id() != 0) {
                const float cs = 12.f;
                auto cT = w.entity().set(flecs::Parent{rowT})
                    .set<Component::Transform2D>({.position = {innerW - cs - 8.f, (menu.itemHeight - cs) * 0.5f}, .positionZ = 2u, .scale = {cs, cs}})
                    .add<Component::Transform2DGpu>();
                w.entity().set(flecs::Parent{cT})
                    .set(Component::Mesh2D{
                        .mesh = quad, .pipeline = glassPipe, .color = item.enabled ? textCol : disCol,
                        .params = glm::vec4(0.f, 2.f, 0.f, static_cast<float>(UI::ShapeKind::ChevronRight) * 4.f)
                    });
            }

            state.rowHits.push_back(hit);
            state.rowBgMeshes.push_back(bgMesh);
            state.rowItemIndices.push_back(i);
            y += menu.itemHeight;
        }
        e.set<Component::UIRect>({state.resolvedSize});
    }

    // ---- UIModal helpers ----
    inline void destroyModalParts(flecs::entity e, Component::UIModalState& s) {
        flecs::world w = e.world();
        if (auto* ictx = w.try_get_mut<Component::UIInputContext>()) {
            if (ictx->activeModal == e) {
                ictx->activeModal = flecs::entity{};
                ictx->activeModalMinZ = 0u;
            }
        }
        for (auto& b : s.actionButtons) destroyEntity(b);
        s.actionButtons.clear();
        destroyEntity(s.scrimTransform); s.scrimMesh = flecs::entity{};
        destroyEntity(s.scrimHit);
        destroyEntity(s.cardRoot);       s.cardPanel = flecs::entity{}; s.titleTransform = flecs::entity{};
        s.titleLeaf = flecs::entity{};   s.contentSlot = flecs::entity{}; s.countdownBar = flecs::entity{};
    }

    inline void closeModal(flecs::entity e, const Component::UIModal& modal, Component::UIModalState& state) {
        if (state.closed) return;
        state.closed = true;
        auto onClosed = modal.onClosed;
        const bool destroy = modal.destroyOnClose;
        destroyModalParts(e, state);
        if (onClosed) onClosed(e);
        if (destroy && e.is_alive()) {
            e.destruct();
        }
    }

    inline void buildModalParts(flecs::entity e, const Component::UIModal& modal, Component::UIModalState& state) {
        flecs::world w = e.world();
        const auto* th = UI::Style::tryGetTheme(w);
        const flecs::entity quad = UI::Style::resolveMesh(w, {});
        const flecs::entity font = UI::Style::resolveFont(w, {});
        const flecs::entity fontPipe = UI::Style::resolveFontPipeline(w, {});

        const glm::vec2 screen = Core::getWindowSize();
        const glm::vec2 sw{screen.x > 0.f ? screen.x : 1920.f, screen.y > 0.f ? screen.y : 1080.f};
        state.appliedScreenSize = sw;
        state.remainingSeconds = std::max(0.f, modal.countdownSeconds);
        state.armed = false;
        state.closed = false;

        // Root covers entire viewport unclipped at Layer::ModalScrim
        e.set<Component::Clip2D>({{0.f, 0.f}, {0.f, 0.f}, Component::Clip2DMode::Unclipped});
        e.set<Component::Transform2D>({.position = {0.f, 0.f}, .positionZ = UI::Layer::ModalScrim});
        if (!e.has<Component::Transform2DGpu>()) e.add<Component::Transform2DGpu>();

        if (auto* ictx = w.try_get_mut<Component::UIInputContext>()) {
            ictx->activeModal = e;
            ictx->activeModalMinZ = UI::Layer::ModalScrim;
        }

        const Component::UISurface scrimSurf = th ? th->modalScrim : UI::Themes::ArcaneObsidian().modalScrim;
        const flecs::entity scrimPipe = UI::Style::resolveSurfacePipeline(w, {}, scrimSurf.fill.a);
        if (quad.id() != 0 && scrimPipe.id() != 0) {
            state.scrimTransform = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.positionZ = 0u, .scale = sw})
                .add<Component::Transform2DGpu>();
            state.scrimMesh = w.entity().set(flecs::Parent{state.scrimTransform})
                .set(Component::Mesh2D{.mesh = quad, .pipeline = scrimPipe, .color = scrimSurf.fill});
        }
        state.scrimHit = w.entity().set(flecs::Parent{e})
            .set<Component::Transform2D>({.positionZ = 1u})
            .add<Component::Transform2DGpu>()
            .set<Component::ClickBox2D>({.size = sw, .enabled = true, .blockPointer = true});

        // Centered modal card
        const glm::vec2 cardPos = glm::max((sw - modal.size) * 0.5f, glm::vec2(8.f));
        state.cardRoot = w.entity().set(flecs::Parent{e})
            .set<Component::Transform2D>({.position = cardPos, .positionZ = UI::Layer::Modal - UI::Layer::ModalScrim})
            .add<Component::Transform2DGpu>()
            .set<Component::UIRect>({modal.size});

        const Component::UISurface cardSurf = th ? th->windowFrame : UI::Themes::ArcaneObsidian().windowFrame;
        state.cardPanel = w.entity().set(flecs::Parent{state.cardRoot})
            .set<Component::Transform2D>({.positionZ = 0u})
            .add<Component::Transform2DGpu>()
            .set(Component::UIPanel{.size = modal.size, .surface = cardSurf, .useThemePanel = false, .blockPointer = true});

        float cursorY = modal.padding;
        if (!modal.title.empty() && font.id() != 0 && fontPipe.id() != 0) {
            state.titleTransform = w.entity().set(flecs::Parent{state.cardRoot})
                .set<Component::Transform2D>({.position = {modal.padding, cursorY}, .positionZ = 3u})
                .add<Component::Transform2DGpu>();
            state.titleLeaf = w.entity().set(flecs::Parent{state.titleTransform})
                .set(Component::Text2D{
                    .text = modal.title, .font = font, .pipeline = fontPipe,
                    .color = th ? th->buttonPrimary.textColor : glm::vec4(0.95f, 0.97f, 1.f, 1.f),
                    .size = modal.titleFontSize, .align = Lu::TextAlign::Left
                });
            cursorY += modal.titleFontSize + 14.f;
        }

        const float actionRowH = modal.actions.empty() ? 0.f : 44.f;
        const float countdownH = modal.countdownSeconds > 0.f ? 28.f : 0.f;
        const glm::vec2 contentSize{
            std::max(16.f, modal.size.x - 2.f * modal.padding),
            std::max(16.f, modal.size.y - cursorY - modal.padding - actionRowH - countdownH - 8.f)
        };

        state.contentSlot = w.entity().set(flecs::Parent{state.cardRoot})
            .set<Component::Transform2D>({.position = {modal.padding, cursorY}, .positionZ = 3u})
            .add<Component::Transform2DGpu>()
            .set<Component::UIRect>({contentSize});

        if (modal.createContent) {
            modal.createContent(state.contentSlot, contentSize);
        } else if (!modal.message.empty()) {
            w.entity().set(flecs::Parent{state.contentSlot})
                .set<Component::Transform2D>({.positionZ = 1u})
                .add<Component::Transform2DGpu>()
                .set(Component::UILabel{
                    .text = modal.message,
                    .color = {0.82f, 0.87f, 0.93f, 1.f},
                    .fontSize = modal.messageFontSize,
                    .maxWidth = contentSize.x
                });
        }

        // Optional countdown auto-revert bar
        if (modal.countdownSeconds > 0.f) {
            const float barY = modal.size.y - modal.padding - actionRowH - countdownH;
            const glm::vec4 warn = th ? th->warning : glm::vec4(0.96f, 0.72f, 0.20f, 1.f);
            state.countdownBar = w.entity().set(flecs::Parent{state.cardRoot})
                .set<Component::Transform2D>({.position = {modal.padding, barY}, .positionZ = 4u})
                .add<Component::Transform2DGpu>()
                .set(Component::UIProgressBar{
                    .value = 1.f,
                    .trailSmoothTime = 0.f,
                    .size = {contentSize.x, 18.f},
                    .fillColor = warn,
                    .fillEndColor = th ? th->accent : glm::vec4(0.22f, 0.74f, 0.96f, 1.f),
                    .label = modal.countdownPrefix + std::to_string(static_cast<int>(std::ceil(modal.countdownSeconds))) + "s"
                });
        }

        // Bottom-right action buttons
        if (!modal.actions.empty()) {
            const float btnH = 36.f;
            const float btnW = 112.f;
            const float gap = 10.f;
            const float btnY = modal.size.y - modal.padding - btnH;
            float x = modal.size.x - modal.padding;

            for (int i = static_cast<int>(modal.actions.size()) - 1; i >= 0; --i) {
                const auto& act = modal.actions[static_cast<size_t>(i)];
                x -= btnW;
                Component::UIButton btn{};
                btn.size = {btnW, btnH};
                btn.text = act.label;
                btn.fontSize = 15.f;
                btn.useStyle = true;
                btn.customStyle = true;
                btn.style = act.danger
                    ? (th ? th->buttonDanger : UI::Themes::ArcaneObsidian().buttonDanger)
                    : act.primary
                        ? (th ? th->buttonPrimary : UI::Themes::ArcaneObsidian().buttonPrimary)
                        : (th ? th->buttonSecondary : UI::Themes::ArcaneObsidian().buttonSecondary);
                auto clickCb = act.onClick;
                const bool closeAfter = act.closeOnClick;
                btn.onClicked = [e, clickCb, closeAfter](flecs::entity) {
                    if (!e.is_alive()) return;
                    if (clickCb) clickCb(e);
                    if (closeAfter && e.is_alive()) {
                        if (auto* st = e.try_get_mut<Component::UIModalState>()) {
                            if (const auto* m = e.try_get<Component::UIModal>()) {
                                closeModal(e, *m, *st);
                            }
                        }
                    }
                };

                auto bEnt = w.entity().set(flecs::Parent{state.cardRoot})
                    .set<Component::Transform2D>({.position = {x, btnY}, .positionZ = 5u})
                    .add<Component::Transform2DGpu>()
                    .set<Component::UIButton>(btn);
                state.actionButtons.push_back(bEnt);
                x -= gap;
            }
        }
    }
} // namespace UIPopupDetail

struct UIPopup {
    explicit UIPopup(flecs::world& world) {
        world.component<Component::UIPopup>();
        world.component<Component::UIPopupState>();
        world.component<Component::UIContextMenu>();
        world.component<Component::UIContextMenuState>();
        world.component<Component::UIModal>();
        world.component<Component::UIModalState>();
        world.import<ClickBox2D>();

        // ---- UIPopup lifecycle ----
        world.observer<const Component::UIPopup>()
            .event(flecs::OnSet)
            .each([](flecs::entity e, const Component::UIPopup& pop) {
                Component::UIPopupState state;
                if (auto* prev = e.try_get_mut<Component::UIPopupState>()) {
                    UIPopupDetail::destroyPopupParts(*prev);
                }
                UIPopupDetail::buildPopupParts(e, pop, state);
                e.set<Component::UIPopupState>(state);
            });

        world.observer<const Component::UIPopup>()
            .event(flecs::OnRemove)
            .each([](flecs::entity e, const Component::UIPopup&) {
                if (auto* st = e.try_get_mut<Component::UIPopupState>()) {
                    UIPopupDetail::destroyPopupParts(*st);
                }
                e.remove<Component::UIPopupState>();
            });

        world.system<const Component::UIPopup, Component::UIPopupState, const Component::InputState>("UIPopup update")
            .each([](flecs::iter& it, size_t row, const Component::UIPopup& pop,
                     Component::UIPopupState& state, const Component::InputState& input) {
                const flecs::entity e = it.entity(row);
                if (state.dismissed) return;
                if (!state.armed) {
                    state.armed = true;
                    return;
                }

                bool shouldDismiss = false;
                if (pop.dismissOnEscape && input.wasKeyPressedThisFrame(KeyCode::keyEsc)) {
                    shouldDismiss = true;
                }
                if (!shouldDismiss && pop.dismissOnOutsideClick &&
                    (input.wasMouseButtonPressedThisFrame(MouseButton::mouseLeft) ||
                     input.wasMouseButtonPressedThisFrame(MouseButton::mouseRight))) {
                    const glm::vec2 mouse = input.getCursorPosition();
                    const bool inside = (mouse.x >= state.resolvedPos.x && mouse.y >= state.resolvedPos.y &&
                                         mouse.x <= state.resolvedPos.x + pop.size.x &&
                                         mouse.y <= state.resolvedPos.y + pop.size.y);
                    if (!inside) shouldDismiss = true;
                }

                if (shouldDismiss) {
                    state.dismissed = true;
                    auto cb = pop.onDismiss;
                    const bool destroy = pop.destroyOnDismiss;
                    if (cb) cb(e);
                    if (destroy && e.is_alive()) e.destruct();
                }
            });

        // ---- UIContextMenu lifecycle ----
        world.observer<const Component::UIContextMenu>()
            .event(flecs::OnSet)
            .each([](flecs::entity e, const Component::UIContextMenu& menu) {
                Component::UIContextMenuState state;
                if (auto* prev = e.try_get_mut<Component::UIContextMenuState>()) {
                    UIPopupDetail::destroyContextMenuParts(*prev);
                }
                UIPopupDetail::buildContextMenuParts(e, menu, state);
                e.set<Component::UIContextMenuState>(state);
            });

        world.observer<const Component::UIContextMenu>()
            .event(flecs::OnRemove)
            .each([](flecs::entity e, const Component::UIContextMenu&) {
                if (auto* st = e.try_get_mut<Component::UIContextMenuState>()) {
                    UIPopupDetail::destroyContextMenuParts(*st);
                }
                e.remove<Component::UIContextMenuState>();
            });

        world.system<const Component::UIContextMenu, Component::UIContextMenuState, const Component::InputState>("UIContextMenu update")
            .each([](flecs::iter& it, size_t row, const Component::UIContextMenu& menu,
                     Component::UIContextMenuState& state, const Component::InputState& input) {
                const flecs::entity e = it.entity(row);
                flecs::world w = e.world();
                if (!state.armed) {
                    state.armed = true;
                    return;
                }

                if (input.wasKeyPressedThisFrame(KeyCode::keyEsc)) {
                    UIPopupDetail::closeContextMenuChain(e);
                    return;
                }

                // Root menu checks outside-click across the entire cascading chain
                if (menu.parentMenu.id() == 0 &&
                    (input.wasMouseButtonPressedThisFrame(MouseButton::mouseLeft) ||
                     input.wasMouseButtonPressedThisFrame(MouseButton::mouseRight))) {
                    if (!UIPopupDetail::isPointInsideMenuChain(e, input.getCursorPosition())) {
                        UIPopupDetail::closeContextMenuChain(e);
                        return;
                    }
                }

                const auto* th = UI::Style::tryGetTheme(w);
                const glm::vec4 hoverFill = th ? glm::vec4(glm::vec3(th->accent), 0.24f)
                                               : glm::vec4(0.22f, 0.74f, 0.96f, 0.24f);

                for (size_t idx = 0; idx < state.rowHits.size(); ++idx) {
                    flecs::entity hit = state.rowHits[idx];
                    if (hit.id() == 0 || !hit.is_alive()) continue;
                    const uint32_t itemIdx = state.rowItemIndices[idx];
                    if (itemIdx >= menu.items.size()) continue;
                    const auto& item = menu.items[itemIdx];
                    const auto* cb = hit.try_get<Component::ClickBox2D>();
                    const bool hovered = cb && cb->hovered;
                    const bool isOpenSub = (state.activeSubmenuIndex == static_cast<int32_t>(itemIdx));

                    if (idx < state.rowBgMeshes.size() && state.rowBgMeshes[idx].id() != 0 && state.rowBgMeshes[idx].is_alive()) {
                        auto m = state.rowBgMeshes[idx].get<Component::Mesh2D>();
                        const glm::vec4 targetCol = (hovered || isOpenSub) ? hoverFill : glm::vec4(0.f);
                        if (m.color != targetCol) {
                            m.color = targetCol;
                            state.rowBgMeshes[idx].set<Component::Mesh2D>(m);
                        }
                    }

                    // Hovering an item with subItems spawns cascading submenu
                    if (hovered && !item.subItems.empty() && state.activeSubmenuIndex != static_cast<int32_t>(itemIdx)) {
                        UIPopupDetail::destroyEntity(state.activeSubmenu);
                        state.activeSubmenuIndex = static_cast<int32_t>(itemIdx);
                        float rowY = state.resolvedPos.y + menu.padding;
                        for (uint32_t k = 0; k < itemIdx; ++k) {
                            rowY += menu.items[k].isSeparator ? menu.separatorHeight : menu.itemHeight;
                        }
                        const glm::vec2 screen = Core::getWindowSize();
                        const float sw = screen.x > 0.f ? screen.x : 1920.f;
                        float subX = state.resolvedPos.x + state.resolvedSize.x - 2.f;
                        if (subX + menu.width > sw - 6.f) {
                            subX = std::max(6.f, state.resolvedPos.x - menu.width + 2.f);
                        }
                        state.activeSubmenu = w.entity()
                            .set<Component::Transform2D>({.position = {subX, rowY}, .positionZ = menu.layer + 50u})
                            .add<Component::Transform2DGpu>()
                            .set<Component::UIContextMenu>({
                                .position = {subX, rowY},
                                .width = menu.width,
                                .itemHeight = menu.itemHeight,
                                .separatorHeight = menu.separatorHeight,
                                .padding = menu.padding,
                                .layer = menu.layer + 50u,
                                .items = item.subItems,
                                .parentMenu = e
                            });
                    } else if (hovered && item.subItems.empty() && state.activeSubmenu.id() != 0) {
                        UIPopupDetail::destroyEntity(state.activeSubmenu);
                        state.activeSubmenuIndex = -1;
                    }

                    if (hit.has<Component::ClickBox2DClicked>() && item.enabled && item.subItems.empty()) {
                        auto cbFn = item.onSelect;
                        UIPopupDetail::closeContextMenuChain(e);
                        if (cbFn) cbFn();
                        return;
                    }
                }
            });

        // ---- UIModal lifecycle ----
        world.observer<const Component::UIModal>()
            .event(flecs::OnSet)
            .each([](flecs::entity e, const Component::UIModal& modal) {
                Component::UIModalState state;
                if (auto* prev = e.try_get_mut<Component::UIModalState>()) {
                    UIPopupDetail::destroyModalParts(e, *prev);
                }
                UIPopupDetail::buildModalParts(e, modal, state);
                e.set<Component::UIModalState>(state);
            });

        world.observer<const Component::UIModal>()
            .event(flecs::OnRemove)
            .each([](flecs::entity e, const Component::UIModal&) {
                if (auto* st = e.try_get_mut<Component::UIModalState>()) {
                    UIPopupDetail::destroyModalParts(e, *st);
                }
                e.remove<Component::UIModalState>();
            });

        world.system<const Component::UIModal, Component::UIModalState, const Component::InputState>("UIModal update")
            .each([](flecs::iter& it, size_t row, const Component::UIModal& modal,
                     Component::UIModalState& state, const Component::InputState& input) {
                const flecs::entity e = it.entity(row);
                if (state.closed) return;

                // Keep scrim & centered card synced on window resize
                const glm::vec2 screen = Core::getWindowSize();
                if (screen.x > 0.f && screen.y > 0.f && screen != state.appliedScreenSize) {
                    state.appliedScreenSize = screen;
                    if (state.scrimTransform.id() != 0 && state.scrimTransform.is_alive()) {
                        auto t = state.scrimTransform.get<Component::Transform2D>();
                        t.scale = screen;
                        state.scrimTransform.set<Component::Transform2D>(t);
                    }
                    if (state.scrimHit.id() != 0 && state.scrimHit.is_alive()) {
                        if (auto* cb = state.scrimHit.try_get_mut<Component::ClickBox2D>()) {
                            cb->size = screen;
                        }
                    }
                    if (state.cardRoot.id() != 0 && state.cardRoot.is_alive()) {
                        auto t = state.cardRoot.get<Component::Transform2D>();
                        t.position = glm::max((screen - modal.size) * 0.5f, glm::vec2(8.f));
                        state.cardRoot.set<Component::Transform2D>(t);
                    }
                }

                if (!state.armed) {
                    state.armed = true;
                    return;
                }

                if (modal.dismissOnEscape && input.wasKeyPressedThisFrame(KeyCode::keyEsc)) {
                    UIPopupDetail::closeModal(e, modal, state);
                    return;
                }

                if (modal.dismissOnScrimClick && state.scrimHit.id() != 0 && state.scrimHit.is_alive() &&
                    state.scrimHit.has<Component::ClickBox2DClicked>()) {
                    UIPopupDetail::closeModal(e, modal, state);
                    return;
                }

                // Auto-revert countdown progress bar
                if (modal.countdownSeconds > 0.f) {
                    const float dt = std::clamp(it.delta_time(), 0.f, 0.1f);
                    state.remainingSeconds = std::max(0.f, state.remainingSeconds - dt);
                    if (state.countdownBar.id() != 0 && state.countdownBar.is_alive()) {
                        if (auto* bar = state.countdownBar.try_get_mut<Component::UIProgressBar>()) {
                            bar->value = state.remainingSeconds / modal.countdownSeconds;
                            char buf[64];
                            std::snprintf(buf, sizeof(buf), "%s%ds", modal.countdownPrefix.c_str(),
                                          static_cast<int>(std::ceil(state.remainingSeconds)));
                            bar->label = buf;
                        }
                    }
                    if (state.remainingSeconds <= 0.f) {
                        auto timeoutCb = modal.onTimeout;
                        if (timeoutCb) timeoutCb(e);
                        if (e.is_alive()) UIPopupDetail::closeModal(e, modal, state);
                    }
                }
            });
    }
};

} // namespace Module
} // namespace Lu
