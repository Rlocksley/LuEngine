#pragma once

#include "flecs.h"
#include "UIWindow.hpp"
#include "UIButton.hpp"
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

namespace Lu {
namespace Module {

namespace UIWindowDetail {
    inline void destroyEntity(flecs::entity& e) {
        if (e.id() != 0 && e.is_alive()) e.destruct();
        e = flecs::entity{};
    }

    inline void destroyParts(Component::UIWindowState& s) {
        destroyEntity(s.shadowTransform);     s.shadowMesh = flecs::entity{};
        destroyEntity(s.frameTransform);      s.frameMesh = flecs::entity{};
        destroyEntity(s.blocker);
        destroyEntity(s.titleBarTransform);   s.titleBarMesh = flecs::entity{};
        destroyEntity(s.titleBarHit);
        destroyEntity(s.titleTextTransform);  s.titleTextLeaf = flecs::entity{};
        destroyEntity(s.collapseBtn);
        destroyEntity(s.closeBtn);
        destroyEntity(s.contentClip);         s.content = flecs::entity{};
        destroyEntity(s.resizeGripTransform); s.resizeGripMesh = flecs::entity{};
        destroyEntity(s.resizeGripHit);
    }

    inline bool isDescendantOrSelf(flecs::entity cand, flecs::entity root) {
        for (flecs::entity cur = cand; cur.is_valid(); cur = cur.parent()) {
            if (cur == root) return true;
        }
        return false;
    }

    inline void applyStackOrder(Component::UIWindowManager& mgr) {
        // Prune dead windows
        mgr.stackOrder.erase(
            std::remove_if(mgr.stackOrder.begin(), mgr.stackOrder.end(),
                           [](flecs::entity e) { return e.id() == 0 || !e.is_alive() || !e.has<Component::UIWindow>(); }),
            mgr.stackOrder.end());

        const size_t n = mgr.stackOrder.size();
        for (size_t i = 0; i < n; ++i) {
            flecs::entity win = mgr.stackOrder[i];
            const bool isTop = (i + 1 == n);
            const uint32_t targetZ = isTop
                ? UI::Layer::ActiveWindow
                : (UI::Layer::Window + static_cast<uint32_t>(i) * UI::Layer::WindowStride);
            if (const auto* t = win.try_get<Component::Transform2D>(); t && t->positionZ != targetZ) {
                auto nt = *t;
                nt.positionZ = targetZ;
                win.set<Component::Transform2D>(nt);
            }
        }
        mgr.activeWindow = n > 0 ? mgr.stackOrder.back() : flecs::entity{};
    }

    inline void bringToFront(flecs::world w, flecs::entity win) {
        auto* mgr = w.try_get_mut<Component::UIWindowManager>();
        if (!mgr || win.id() == 0 || !win.is_alive()) return;
        const bool wasTop = (!mgr->stackOrder.empty() && mgr->stackOrder.back() == win);
        mgr->stackOrder.erase(std::remove(mgr->stackOrder.begin(), mgr->stackOrder.end(), win), mgr->stackOrder.end());
        mgr->stackOrder.push_back(win);
        applyStackOrder(*mgr);
        if (!wasTop) {
            if (const auto* wc = win.try_get<Component::UIWindow>(); wc && wc->onFocused) {
                wc->onFocused(win);
            }
        }
    }

    inline void syncGeometry(flecs::entity e, const Component::UIWindow& win, Component::UIWindowState& state) {
        const glm::vec2 activeSize = win.collapsed ? glm::vec2(win.size.x, win.titleBarHeight) : win.size;
        const float glowMargin = win.useThemeFrame ? 18.f : win.surface.glowMargin;

        if (state.shadowTransform.id() != 0 && state.shadowTransform.is_alive()) {
            auto t = state.shadowTransform.get<Component::Transform2D>();
            t.position = {-glowMargin, -glowMargin + 6.f};
            t.scale = activeSize + glm::vec2(2.f * glowMargin);
            state.shadowTransform.set<Component::Transform2D>(t);
        }
        if (state.frameTransform.id() != 0 && state.frameTransform.is_alive()) {
            auto t = state.frameTransform.get<Component::Transform2D>();
            t.scale = activeSize;
            state.frameTransform.set<Component::Transform2D>(t);
        }
        if (state.blocker.id() != 0 && state.blocker.is_alive()) {
            if (auto* cb = state.blocker.try_get_mut<Component::ClickBox2D>()) {
                cb->size = activeSize;
                cb->enabled = win.visible;
            }
        }
        if (state.titleBarTransform.id() != 0 && state.titleBarTransform.is_alive()) {
            auto t = state.titleBarTransform.get<Component::Transform2D>();
            t.scale = {win.size.x, win.titleBarHeight};
            state.titleBarTransform.set<Component::Transform2D>(t);
        }

        const float btnSize = std::max(20.f, win.titleBarHeight - 10.f);
        float rightCursor = win.size.x - 6.f;
        if (state.closeBtn.id() != 0 && state.closeBtn.is_alive()) {
            rightCursor -= btnSize;
            auto t = state.closeBtn.get<Component::Transform2D>();
            t.position = {rightCursor, (win.titleBarHeight - btnSize) * 0.5f};
            state.closeBtn.set<Component::Transform2D>(t);
            rightCursor -= 4.f;
        }
        if (state.collapseBtn.id() != 0 && state.collapseBtn.is_alive()) {
            rightCursor -= btnSize;
            auto t = state.collapseBtn.get<Component::Transform2D>();
            t.position = {rightCursor, (win.titleBarHeight - btnSize) * 0.5f};
            state.collapseBtn.set<Component::Transform2D>(t);
            rightCursor -= 4.f;
        }
        if (state.titleBarHit.id() != 0 && state.titleBarHit.is_alive()) {
            if (auto* cb = state.titleBarHit.try_get_mut<Component::ClickBox2D>()) {
                cb->size = {std::max(16.f, rightCursor), win.titleBarHeight};
                cb->enabled = win.visible && win.movable;
            }
        }
        if (state.resizeGripTransform.id() != 0 && state.resizeGripTransform.is_alive()) {
            const float gripS = 18.f;
            auto t = state.resizeGripTransform.get<Component::Transform2D>();
            t.position = {win.size.x - gripS - 2.f, win.size.y - gripS - 2.f};
            state.resizeGripTransform.set<Component::Transform2D>(t);
        }
        if (state.resizeGripHit.id() != 0 && state.resizeGripHit.is_alive()) {
            const float gripS = 20.f;
            if (auto* cb = state.resizeGripHit.try_get_mut<Component::ClickBox2D>()) {
                cb->position = {win.size.x - gripS, win.size.y - gripS};
                cb->size = {gripS, gripS};
                cb->enabled = win.visible && win.resizable && !win.collapsed;
            }
        }
        if (state.resizeGripMesh.id() != 0 && state.resizeGripMesh.is_alive()) {
            auto m = state.resizeGripMesh.get<Component::Mesh2D>();
            m.color.a = (win.resizable && !win.collapsed) ? 0.65f : 0.f;
            state.resizeGripMesh.set<Component::Mesh2D>(m);
        }

        e.set<Component::UIRect>({activeSize});
        state.appliedSize = win.size;
        state.appliedCollapsed = win.collapsed;
    }

    inline void syncVisibility(flecs::entity e, const Component::UIWindow& win, Component::UIWindowState& state) {
        if (!win.visible) {
            e.set<Component::Clip2D>({{-1e6f, -1e6f}, {0.f, 0.f}, Component::Clip2DMode::Override});
        } else {
            if (e.has<Component::Clip2D>()) {
                e.remove<Component::Clip2D>();
            }
        }
        state.appliedVisible = win.visible;
    }

    inline void buildParts(flecs::entity e, const Component::UIWindow& win,
                           const Component::Transform2D& transform, Component::UIWindowState& state) {
        flecs::world w = e.world();
        const auto* th = UI::Style::tryGetTheme(w);
        const flecs::entity quad = UI::Style::resolveMesh(w, {});
        const flecs::entity softPipe = UI::Style::resolveSoftPipeline(w, {});
        const flecs::entity font = UI::Style::resolveFont(w, {});
        const flecs::entity fontPipe = UI::Style::resolveFontPipeline(w, {});

        Component::UISurface frameSurf = win.useThemeFrame
            ? (th ? (win.glass ? th->panelGlass : th->windowFrame)
                  : (win.glass ? UI::Themes::ArcaneObsidian().panelGlass : UI::Themes::ArcaneObsidian().windowFrame))
            : win.surface;
        const flecs::entity framePipe = UI::Style::resolveSurfacePipeline(w, {}, frameSurf.fill.a);
        const flecs::entity iconPipe = UI::Style::resolveSurfacePipeline(w, {}, 0.85f);

        // Elevation shadow
        if (quad.id() != 0 && softPipe.id() != 0 && frameSurf.glow.a > 0.001f) {
            const float gm = std::max(14.f, frameSurf.glowMargin);
            state.shadowTransform = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.position = {-gm, -gm + 6.f}, .positionZ = 0u,
                                              .scale = win.size + glm::vec2(2.f * gm)})
                .add<Component::Transform2DGpu>();
            state.shadowMesh = w.entity().set(flecs::Parent{state.shadowTransform})
                .set(Component::Mesh2D{
                    .mesh = quad, .pipeline = softPipe, .color = frameSurf.glow,
                    .params = UI::Style::encodeSoftParams(frameSurf),
                    .extra = UI::Style::encodeSoftExtra(frameSurf, 6.f)
                });
        }

        // Main window frame
        if (quad.id() != 0 && framePipe.id() != 0) {
            state.frameTransform = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.positionZ = 1u, .scale = win.size})
                .add<Component::Transform2DGpu>();
            state.frameMesh = w.entity().set(flecs::Parent{state.frameTransform})
                .set(Component::Mesh2D{
                    .mesh = quad, .pipeline = framePipe, .color = frameSurf.fill,
                    .params = UI::Style::encodeSurfaceParams(frameSurf), .extra = frameSurf.border
                });
        }

        // Pointer blocker (prevents clicks/scroll/hover reaching lower windows or 3D world)
        state.blocker = w.entity().set(flecs::Parent{e})
            .set<Component::ClickBox2D>({.size = win.size, .enabled = win.visible, .blockPointer = true});

        // Title bar strip
        if (quad.id() != 0 && framePipe.id() != 0) {
            Component::UISurface tbSurf = frameSurf;
            tbSurf.fill = glm::vec4(glm::min(glm::vec3(frameSurf.fill) * 1.35f + glm::vec3(0.03f), glm::vec3(1.f)),
                                    std::min(1.f, frameSurf.fill.a + 0.08f));
            tbSurf.shapeKind = UI::ShapeKind::TopRound;
            tbSurf.borderWidth = 1.f;
            tbSurf.gradient = 0.08f;
            const flecs::entity tbPipe = UI::Style::resolveSurfacePipeline(w, {}, tbSurf.fill.a);
            state.titleBarTransform = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.positionZ = 2u, .scale = {win.size.x, win.titleBarHeight}})
                .add<Component::Transform2DGpu>();
            state.titleBarMesh = w.entity().set(flecs::Parent{state.titleBarTransform})
                .set(Component::Mesh2D{
                    .mesh = quad, .pipeline = tbPipe, .color = tbSurf.fill,
                    .params = UI::Style::encodeSurfaceParams(tbSurf), .extra = tbSurf.border
                });
        }

        // Title bar drag hit area
        state.titleBarHit = w.entity().set(flecs::Parent{e})
            .set<Component::Transform2D>({.positionZ = 3u})
            .add<Component::Transform2DGpu>()
            .set<Component::ClickBox2D>({.size = {win.size.x, win.titleBarHeight}, .enabled = win.visible && win.movable, .blockPointer = true});

        // Title label
        if (font.id() != 0 && fontPipe.id() != 0) {
            const auto metrics = Core::GetAssetManager().measureText(font, win.title, win.titleFontSize, 1.f, 0.f);
            state.titleTextTransform = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({
                    .position = {14.f, std::max(0.f, (win.titleBarHeight - metrics.size.y) * 0.5f)},
                    .positionZ = 4u
                })
                .add<Component::Transform2DGpu>();
            state.titleTextLeaf = w.entity().set(flecs::Parent{state.titleTextTransform})
                .set(Component::Text2D{
                    .text = win.title, .font = font, .pipeline = fontPipe,
                    .color = th ? th->buttonPrimary.textColor : glm::vec4(0.95f, 0.97f, 1.f, 1.f),
                    .size = win.titleFontSize, .align = Lu::TextAlign::Left
                });
            state.appliedTitle = win.title;
        }

        // Title bar control buttons (collapse & close)
        const float btnSize = std::max(20.f, win.titleBarHeight - 10.f);
        if (win.closable) {
            Component::UIButton closeBtn{};
            closeBtn.size = {btnSize, btnSize};
            closeBtn.iconKind = UI::ShapeKind::Cross;
            closeBtn.iconSize = {12.f, 12.f};
            closeBtn.useStyle = true;
            closeBtn.customStyle = true;
            closeBtn.style = th ? th->buttonDanger : UI::Themes::ArcaneObsidian().buttonDanger;
            closeBtn.onClicked = [e](flecs::entity) {
                if (!e.is_alive()) return;
                if (auto* wc = e.try_get_mut<Component::UIWindow>()) {
                    wc->visible = false;
                    if (wc->onClose) wc->onClose(e);
                }
            };
            state.closeBtn = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.positionZ = 5u})
                .add<Component::Transform2DGpu>()
                .set<Component::UIButton>(closeBtn);
        }
        if (win.collapsible) {
            Component::UIButton colBtn{};
            colBtn.size = {btnSize, btnSize};
            colBtn.iconKind = win.collapsed ? UI::ShapeKind::ChevronDown : UI::ShapeKind::ChevronUp;
            colBtn.iconSize = {12.f, 12.f};
            colBtn.useStyle = true;
            colBtn.customStyle = true;
            colBtn.style = th ? th->buttonSecondary : UI::Themes::ArcaneObsidian().buttonSecondary;
            colBtn.onClicked = [e](flecs::entity) {
                if (!e.is_alive()) return;
                if (auto* wc = e.try_get_mut<Component::UIWindow>()) {
                    wc->collapsed = !wc->collapsed;
                }
            };
            state.collapseBtn = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.positionZ = 5u})
                .add<Component::Transform2DGpu>()
                .set<Component::UIButton>(colBtn);
        }

        // Content Clip2D(Intersect) + content slot
        glm::vec2 worldPos = transform.position;
        glm::vec2 worldScale = transform.scale;
        if (const auto* w2d = e.try_get<Component::WorldTransform2D>()) {
            worldPos = w2d->position;
            worldScale = w2d->scale;
        }
        const glm::vec2 contentOrigin{win.contentPadding, win.titleBarHeight + win.contentPadding};
        const glm::vec2 contentSize{
            std::max(0.f, win.size.x - 2.f * win.contentPadding),
            std::max(0.f, win.size.y - win.titleBarHeight - 2.f * win.contentPadding)
        };
        state.appliedContentClip = Component::Clip2D{
            worldPos + glm::vec2(0.f, win.titleBarHeight) * worldScale,
            win.collapsed ? glm::vec2(0.f) : glm::vec2(win.size.x, std::max(0.f, win.size.y - win.titleBarHeight)) * worldScale,
            Component::Clip2DMode::Intersect
        };
        state.contentClip = w.entity().set(flecs::Parent{e}).set<Component::Clip2D>(state.appliedContentClip);

        state.content = w.entity().set(flecs::Parent{state.contentClip})
            .set<Component::Transform2D>({.position = contentOrigin, .positionZ = 3u})
            .add<Component::Transform2DGpu>()
            .set<Component::UIRect>({contentSize});

        if (win.createContent) {
            win.createContent(state.content, contentSize);
        }

        // Bottom-right resize grip
        if (win.resizable) {
            const float gripS = 18.f;
            if (quad.id() != 0 && iconPipe.id() != 0) {
                state.resizeGripTransform = w.entity().set(flecs::Parent{e})
                    .set<Component::Transform2D>({.positionZ = 20u, .scale = {gripS, gripS}})
                    .add<Component::Transform2DGpu>();
                state.resizeGripMesh = w.entity().set(flecs::Parent{state.resizeGripTransform})
                    .set(Component::Mesh2D{
                        .mesh = quad, .pipeline = iconPipe,
                        .color = glm::vec4(glm::vec3(frameSurf.border), 0.65f),
                        .params = glm::vec4(0.f, 2.f, 0.f, static_cast<float>(UI::ShapeKind::GripDots) * 4.f)
                    });
            }
            state.resizeGripHit = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.positionZ = 21u})
                .add<Component::Transform2DGpu>()
                .set<Component::ClickBox2D>({.size = {20.f, 20.f}, .enabled = win.visible && !win.collapsed, .blockPointer = true});
        }

        syncGeometry(e, win, state);
        syncVisibility(e, win, state);
        bringToFront(w, e);
    }
} // namespace UIWindowDetail

struct UIWindow {
    explicit UIWindow(flecs::world& world) {
        world.component<Component::UIWindow>();
        world.component<Component::UIWindowState>();
        world.component<Component::UIWindowManager>().add(flecs::Singleton);
        world.set<Component::UIWindowManager>({});
        world.import<ClickBox2D>();

        world.observer<const Component::UIWindow>()
            .with<Component::Transform2D>().filter()
            .event(flecs::OnSet)
            .each([](flecs::entity e, const Component::UIWindow& win) {
                Component::UIWindowState state;
                if (auto* prev = e.try_get_mut<Component::UIWindowState>()) {
                    UIWindowDetail::destroyParts(*prev);
                }
                UIWindowDetail::buildParts(e, win, e.get<Component::Transform2D>(), state);
                e.set<Component::UIWindowState>(state);
            });

        world.observer<const Component::Transform2D>()
            .with<Component::UIWindow>().filter()
            .without<Component::UIWindowState>()
            .event(flecs::OnAdd)
            .each([](flecs::entity e, const Component::Transform2D& t) {
                if (const auto* win = e.try_get<Component::UIWindow>()) {
                    Component::UIWindowState state;
                    UIWindowDetail::buildParts(e, *win, t, state);
                    e.set<Component::UIWindowState>(state);
                }
            });

        world.observer<const Component::UIWindow>()
            .event(flecs::OnRemove)
            .each([](flecs::entity e, const Component::UIWindow&) {
                flecs::world w = e.world();
                if (auto* mgr = w.try_get_mut<Component::UIWindowManager>()) {
                    mgr->stackOrder.erase(std::remove(mgr->stackOrder.begin(), mgr->stackOrder.end(), e), mgr->stackOrder.end());
                    UIWindowDetail::applyStackOrder(*mgr);
                }
                if (auto* state = e.try_get_mut<Component::UIWindowState>()) {
                    UIWindowDetail::destroyParts(*state);
                }
                e.remove<Component::UIWindowState>();
            });

        world.system<const Component::WorldTransform2D, Component::Transform2D, Component::UIWindow,
                     Component::UIWindowState, const Component::InputState>("UIWindow update")
            .each([](flecs::iter& it, size_t row, const Component::WorldTransform2D& world2D,
                     Component::Transform2D& transform, Component::UIWindow& win,
                     Component::UIWindowState& state, const Component::InputState& input) {
                const flecs::entity e = it.entity(row);
                flecs::world w = e.world();

                if (win.visible != state.appliedVisible) {
                    UIWindowDetail::syncVisibility(e, win, state);
                    UIWindowDetail::syncGeometry(e, win, state);
                    if (win.visible) UIWindowDetail::bringToFront(w, e);
                }
                if (!win.visible) return;

                // Click-to-raise Z-order when any ClickBox2D inside this window is pressed
                if (const auto* ictx = w.try_get<Component::UIInputContext>()) {
                    if (input.wasMouseButtonPressedThisFrame(MouseButton::mouseLeft) ||
                        input.wasMouseButtonPressedThisFrame(MouseButton::mouseRight)) {
                        const flecs::entity cap = ictx->capturedEntity.id() != 0 ? ictx->capturedEntity : ictx->rightCapturedEntity;
                        if (cap.id() != 0 && UIWindowDetail::isDescendantOrSelf(cap, e)) {
                            UIWindowDetail::bringToFront(w, e);
                        }
                    }
                }

                // Close on Escape if this is the active top window
                if (win.closeOnEscape && input.wasKeyPressedThisFrame(KeyCode::keyEsc)) {
                    const auto* mgr = w.try_get<Component::UIWindowManager>();
                    const auto* ictx = w.try_get<Component::UIInputContext>();
                    const bool noModal = (!ictx || ictx->activeModal.id() == 0);
                    if (noModal && (!mgr || mgr->activeWindow == e)) {
                        win.visible = false;
                        UIWindowDetail::syncVisibility(e, win, state);
                        if (win.onClose) win.onClose(e);
                        return;
                    }
                }

                const glm::vec2 mouse = input.getCursorPosition();
                const glm::vec2 winScreen = Core::getWindowSize();

                // Title bar drag-move
                if (win.movable && state.titleBarHit.id() != 0 && state.titleBarHit.is_alive()) {
                    const auto* tb = state.titleBarHit.try_get<Component::ClickBox2D>();
                    if (state.titleBarHit.has<Component::ClickBox2DClicked>()) {
                        state.draggingMove = true;
                        state.dragOffset = mouse - transform.position;
                    }
                    if (!tb || !tb->pressed || !input.isMouseButtonDown(MouseButton::mouseLeft)) {
                        state.draggingMove = false;
                    }
                    if (state.draggingMove) {
                        glm::vec2 nextPos = mouse - state.dragOffset;
                        if (win.clampToScreen && winScreen.x > 0.f && winScreen.y > 0.f) {
                            const float maxX = std::max(0.f, winScreen.x - win.size.x);
                            const float maxY = std::max(0.f, winScreen.y - win.titleBarHeight);
                            nextPos.x = std::clamp(nextPos.x, 0.f, maxX);
                            nextPos.y = std::clamp(nextPos.y, 0.f, maxY);
                        }
                        transform.position = nextPos;
                    }
                }

                // Bottom-right drag-resize
                bool resized = false;
                if (win.resizable && !win.collapsed && state.resizeGripHit.id() != 0 && state.resizeGripHit.is_alive()) {
                    const auto* rg = state.resizeGripHit.try_get<Component::ClickBox2D>();
                    if (state.resizeGripHit.has<Component::ClickBox2DClicked>()) {
                        state.draggingResize = true;
                        state.resizeStartMouse = mouse;
                        state.resizeStartSize = win.size;
                    }
                    if (!rg || !rg->pressed || !input.isMouseButtonDown(MouseButton::mouseLeft)) {
                        state.draggingResize = false;
                    }
                    if (state.draggingResize) {
                        glm::vec2 nextSize = state.resizeStartSize + (mouse - state.resizeStartMouse) / glm::max(world2D.scale, glm::vec2(1e-4f));
                        nextSize = glm::max(nextSize, win.minSize);
                        if (win.maxSize.x > 0.f) nextSize.x = std::min(nextSize.x, win.maxSize.x);
                        if (win.maxSize.y > 0.f) nextSize.y = std::min(nextSize.y, win.maxSize.y);
                        if (nextSize != win.size) {
                            win.size = nextSize;
                            resized = true;
                        }
                    }
                }

                // Sync title text change
                if (win.title != state.appliedTitle && state.titleTextLeaf.id() != 0 && state.titleTextLeaf.is_alive()) {
                    state.appliedTitle = win.title;
                    auto t = state.titleTextLeaf.get<Component::Text2D>();
                    t.text = win.title;
                    state.titleTextLeaf.set<Component::Text2D>(t);
                }

                // Sync collapsed icon or geometry change
                if (win.collapsed != state.appliedCollapsed && state.collapseBtn.id() != 0 && state.collapseBtn.is_alive()) {
                    if (const auto* b = state.collapseBtn.try_get<Component::UIButton>()) {
                        auto ub = *b;
                        ub.iconKind = win.collapsed ? UI::ShapeKind::ChevronDown : UI::ShapeKind::ChevronUp;
                        state.collapseBtn.set<Component::UIButton>(ub);
                    }
                }
                if (win.size != state.appliedSize || win.collapsed != state.appliedCollapsed) {
                    UIWindowDetail::syncGeometry(e, win, state);
                    if (resized && win.onResized) win.onResized(e, win.size);
                }

                // Sync contentClip in world pixels
                const Component::Clip2D clip{
                    world2D.position + glm::vec2(0.f, win.titleBarHeight) * world2D.scale,
                    win.collapsed ? glm::vec2(0.f)
                                  : glm::vec2(win.size.x, std::max(0.f, win.size.y - win.titleBarHeight)) * world2D.scale,
                    Component::Clip2DMode::Intersect
                };
                if (state.contentClip.id() != 0 && state.contentClip.is_alive() &&
                    (clip.position != state.appliedContentClip.position || clip.size != state.appliedContentClip.size)) {
                    state.appliedContentClip = clip;
                    state.contentClip.set<Component::Clip2D>(clip);
                }
            });
    }
};

} // namespace Module
} // namespace Lu
