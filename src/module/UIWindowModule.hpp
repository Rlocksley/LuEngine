#pragma once

#include "flecs.h"
#include "UIWindow.hpp"
#include "UITheme.hpp"
#include "UIButton.hpp"
#include "UIAnchorModule.hpp"
#include "ClickBox2D.hpp"
#include "AssetManager.hpp"
#include "component/Transform2D.hpp"
#include "component/Transform2DGpu.hpp"
#include "component/Mesh2D.hpp"
#include "component/Text2D.hpp"
#include "component/Clip2D.hpp"
#include "component/InputState.hpp"
#include <algorithm>
#include <cmath>
#include <vector>

namespace Lu {
namespace Module {

namespace UIWindowDetail {
    inline void destroyEntity(flecs::entity& e) {
        if (e.id() != 0 && e.is_alive()) e.destruct();
        e = flecs::entity{};
    }

    inline void destroyParts(Component::UIWindowState& s) {
        destroyEntity(s.shadowT);        s.shadowM = flecs::entity{};
        destroyEntity(s.focusAuraT);     s.focusAuraM = flecs::entity{};
        destroyEntity(s.frameT);         s.frameM = flecs::entity{};
        destroyEntity(s.blockerHit);
        destroyEntity(s.titleBarT);      s.titleBarM = flecs::entity{};
        destroyEntity(s.titleAccentT);   s.titleAccentM = flecs::entity{};
        destroyEntity(s.titleIconT);     s.titleIconM = flecs::entity{};
        destroyEntity(s.titleLabelT);    s.titleLabelLeaf = flecs::entity{};
        destroyEntity(s.subtitleBgT);    s.subtitleBgM = flecs::entity{};
        destroyEntity(s.subtitleLabelT); s.subtitleLabelLeaf = flecs::entity{};
        destroyEntity(s.titleDragHit);
        destroyEntity(s.headerActions);
        destroyEntity(s.collapseBtn);
        destroyEntity(s.closeBtn);
        destroyEntity(s.headerDividerT); s.headerDividerM = flecs::entity{};
        destroyEntity(s.contentClip);    s.content = flecs::entity{};
        destroyEntity(s.footerDividerT); s.footerDividerM = flecs::entity{};
        destroyEntity(s.footer);
        destroyEntity(s.resizeGripT);    s.resizeGripM = flecs::entity{};
        destroyEntity(s.resizeHit);
    }

    inline Component::Clip2D hiddenClip() {
        return Component::Clip2D{{-1e6f, -1e6f}, {0.f, 0.f}, Component::Clip2DMode::Override};
    }

    inline flecs::entity findWindowAncestor(flecs::entity e) {
        while (e.is_valid()) {
            if (e.has<Component::UIWindow>()) return e;
            e = e.parent();
        }
        return flecs::entity{};
    }

    inline float effectiveWindowHeight(const Component::UIWindow& win) {
        return win.collapsed ? win.titleBarHeight : win.size.y;
    }

    inline glm::vec2 computeContentSize(const Component::UIWindow& win) {
        const float footerH = (win.footerHeight > 0.f) ? win.footerHeight : 0.f;
        const float w = std::max(40.f, win.size.x - 2.f * win.contentPadding.x);
        const float h = std::max(20.f, win.size.y - win.titleBarHeight - footerH - 2.f * win.contentPadding.y);
        return {w, h};
    }

    inline glm::vec2 computeContentOrigin(const Component::UIWindow& win) {
        return {win.contentPadding.x, win.titleBarHeight + win.contentPadding.y};
    }

    inline void restackWindows(flecs::world w, Component::UIWindowManager& mgr) {
        // Prune dead or removed windows
        mgr.stack.erase(std::remove_if(mgr.stack.begin(), mgr.stack.end(), [](flecs::entity e) {
            return e.id() == 0 || !e.is_alive() || !e.has<Component::UIWindow>();
        }), mgr.stack.end());

        if (mgr.stack.empty()) {
            mgr.activeWindow = flecs::entity{};
            return;
        }

        mgr.activeWindow = mgr.stack.back();
        const size_t n = mgr.stack.size();
        for (size_t i = 0; i < n; ++i) {
            flecs::entity we = mgr.stack[i];
            const bool isActive = (i + 1 == n);
            const uint32_t targetZ = isActive
                ? UI::Layer::ActiveWindow
                : (UI::Layer::Window + static_cast<uint32_t>(i) * UI::Layer::WindowStride);
            if (auto* tr = we.try_get_mut<Component::Transform2D>()) {
                if (tr->positionZ != targetZ) {
                    tr->positionZ = targetZ;
                }
            }
        }
    }

    inline void focusWindow(flecs::world w, flecs::entity win) {
        if (win.id() == 0 || !win.is_alive() || !win.has<Component::UIWindow>()) return;
        auto* mgr = w.try_get_mut<Component::UIWindowManager>();
        if (!mgr) return;

        const bool wasActive = (mgr->activeWindow == win);
        mgr->stack.erase(std::remove(mgr->stack.begin(), mgr->stack.end(), win), mgr->stack.end());
        mgr->stack.push_back(win);
        restackWindows(w, *mgr);

        if (!wasActive) {
            if (const auto* wc = win.try_get<Component::UIWindow>(); wc && wc->onFocused) {
                wc->onFocused(win);
            }
        }
    }

    inline void applyWindowVisualGeometry(flecs::entity e, const Component::UIWindow& win,
                                          Component::UIWindowState& state,
                                          const glm::vec2 winWorldPos, const glm::vec2 winScale) {
        const float visH = effectiveWindowHeight(win);
        const glm::vec2 visSize{win.size.x, visH};
        const glm::vec2 cSize = computeContentSize(win);
        const glm::vec2 cOrigin = computeContentOrigin(win);
        state.contentSize = cSize;
        state.appliedSize = win.size;
        state.appliedCollapsed = win.collapsed;

        const float shadowM = 16.f;
        if (state.shadowT.is_alive()) {
            if (auto* t = state.shadowT.try_get_mut<Component::Transform2D>()) {
                t->position = {-shadowM, -shadowM};
                t->scale = visSize + glm::vec2(2.f * shadowM);
            }
        }
        if (state.focusAuraT.is_alive()) {
            const float auraM = 10.f;
            if (auto* t = state.focusAuraT.try_get_mut<Component::Transform2D>()) {
                t->position = {-auraM, -auraM};
                t->scale = visSize + glm::vec2(2.f * auraM);
            }
        }
        if (state.frameT.is_alive()) {
            if (auto* t = state.frameT.try_get_mut<Component::Transform2D>()) {
                t->scale = visSize;
            }
        }
        if (state.blockerHit.is_alive()) {
            if (auto* cb = state.blockerHit.try_get_mut<Component::ClickBox2D>()) {
                cb->size = visSize;
                cb->enabled = win.visible;
            }
        }
        if (state.titleBarT.is_alive()) {
            if (auto* t = state.titleBarT.try_get_mut<Component::Transform2D>()) {
                t->scale = {win.size.x, win.titleBarHeight};
            }
        }
        if (state.titleAccentT.is_alive()) {
            if (auto* t = state.titleAccentT.try_get_mut<Component::Transform2D>()) {
                t->scale = {std::max(0.f, win.size.x - 16.f), 2.f};
            }
        }
        if (state.headerDividerT.is_alive()) {
            if (auto* t = state.headerDividerT.try_get_mut<Component::Transform2D>()) {
                t->position = {1.f, win.titleBarHeight};
                t->scale = {std::max(0.f, win.size.x - 2.f), win.collapsed ? 0.f : 1.f};
            }
        }

        // Right-aligned header controls (close + collapse)
        const float btnSz = 24.f;
        const float btnY = std::floor((win.titleBarHeight - btnSz) * 0.5f);
        float rightX = win.size.x - 8.f;
        if (state.closeBtn.is_alive()) {
            rightX -= btnSz;
            if (auto* t = state.closeBtn.try_get_mut<Component::Transform2D>()) {
                t->position = {rightX, btnY};
            }
            rightX -= 4.f;
        }
        if (state.collapseBtn.is_alive()) {
            rightX -= btnSz;
            if (auto* t = state.collapseBtn.try_get_mut<Component::Transform2D>()) {
                t->position = {rightX, btnY};
            }
            if (auto* b = state.collapseBtn.try_get_mut<Component::UIButton>()) {
                b->iconKind = win.collapsed ? UI::IconKind::ChevronDown : UI::IconKind::ChevronUp;
            }
            rightX -= 4.f;
        }
        if (state.titleDragHit.is_alive()) {
            if (auto* cb = state.titleDragHit.try_get_mut<Component::ClickBox2D>()) {
                cb->size = {std::max(24.f, rightX), win.titleBarHeight};
                cb->enabled = win.visible && win.movable;
            }
        }

        // Content clip
        if (state.contentClip.is_alive()) {
            Component::Clip2D clip = win.collapsed
                ? hiddenClip()
                : (win.clipContent
                    ? Component::Clip2D{winWorldPos + cOrigin * winScale, cSize * winScale, Component::Clip2DMode::Intersect}
                    : Component::Clip2D{.mode = Component::Clip2DMode::Unclipped});
            state.appliedContentClip = clip;
            state.contentClip.set<Component::Clip2D>(clip);
        }
        if (state.content.is_alive()) {
            state.content.set<Component::UIRect>({cSize});
        }

        // Footer
        if (win.footerHeight > 0.f && state.footer.is_alive()) {
            const float footerY = win.size.y - win.footerHeight;
            if (state.footerDividerT.is_alive()) {
                if (auto* t = state.footerDividerT.try_get_mut<Component::Transform2D>()) {
                    t->position = {1.f, footerY};
                    t->scale = {std::max(0.f, win.size.x - 2.f), win.collapsed ? 0.f : 1.f};
                }
            }
            if (auto* t = state.footer.try_get_mut<Component::Transform2D>()) {
                t->position = {win.contentPadding.x, footerY + 4.f};
            }
            state.footer.set<Component::Clip2D>(win.collapsed
                ? hiddenClip()
                : Component::Clip2D{
                    winWorldPos + glm::vec2(0.f, footerY) * winScale,
                    glm::vec2(win.size.x, win.footerHeight) * winScale,
                    Component::Clip2DMode::Intersect
                });
            state.footer.set<Component::UIRect>({{std::max(20.f, win.size.x - 2.f * win.contentPadding.x - (win.resizable ? 18.f : 0.f)), std::max(16.f, win.footerHeight - 8.f)}});
        }

        // Resize grip (bottom-right corner)
        const float gripSz = 16.f;
        if (state.resizeGripT.is_alive()) {
            if (auto* t = state.resizeGripT.try_get_mut<Component::Transform2D>()) {
                t->position = {win.size.x - gripSz - 3.f, win.size.y - gripSz - 3.f};
                t->scale = (win.resizable && !win.collapsed) ? glm::vec2(gripSz) : glm::vec2(0.f);
            }
        }
        if (state.resizeHit.is_alive()) {
            if (auto* cb = state.resizeHit.try_get_mut<Component::ClickBox2D>()) {
                cb->position = {win.size.x - 20.f, win.size.y - 20.f};
                cb->size = {20.f, 20.f};
                cb->enabled = win.visible && win.resizable && !win.collapsed;
            }
        }

        e.set<Component::UIRect>({visSize});
    }

    inline void applyFocusAndThemeColors(flecs::world w, const Component::UIWindow& win,
                                         Component::UIWindowState& state, const bool focused) {
        const auto* th = UI::Style::tryGetTheme(w);
        const Component::UISurface frameSurf = th
            ? (win.glass ? th->panelGlass : th->windowFrame)
            : Component::UISurface{};
        const glm::vec4 accent = (win.accentColor.a > 0.01f)
            ? win.accentColor
            : (th ? th->accent : UI::srgb(0.24f, 0.76f, 0.98f, 1.f));

        if (state.frameM.is_alive()) {
            if (const auto* cur = state.frameM.try_get<Component::Mesh2D>()) {
                Component::Mesh2D nm = *cur;
                nm.pipeline = UI::Style::resolveSurfacePipeline(w, {}, frameSurf.fill.a);
                nm.color = frameSurf.fill;
                nm.params = UI::Style::encodeSurfaceParams(frameSurf);
                nm.extra = focused ? glm::mix(frameSurf.border, accent, 0.45f) : frameSurf.border;
                state.frameM.set<Component::Mesh2D>(nm);
            }
        }
        if (state.focusAuraM.is_alive()) {
            if (const auto* cur = state.focusAuraM.try_get<Component::Mesh2D>()) {
                Component::Mesh2D nm = *cur;
                nm.color = focused ? glm::vec4(accent.r, accent.g, accent.b, 0.22f) : glm::vec4(0.f);
                state.focusAuraM.set<Component::Mesh2D>(nm);
            }
        }
        if (state.titleBarM.is_alive()) {
            if (const auto* cur = state.titleBarM.try_get<Component::Mesh2D>()) {
                Component::Mesh2D nm = *cur;
                Component::UISurface hdr = frameSurf;
                hdr.shapeKind = (frameSurf.shapeKind == UI::ShapeKind::RoundRect)
                    ? UI::ShapeKind::TopRoundRect : frameSurf.shapeKind;
                hdr.borderWidth = 0.f;
                hdr.gradient = focused ? 0.14f : 0.06f;
                hdr.bevelStrength = focused ? 0.28f : 0.14f;
                const glm::vec4 hdrFill = glm::vec4(
                    glm::clamp(glm::vec3(frameSurf.fill) * (focused ? 1.45f : 1.18f) + glm::vec3(0.015f), glm::vec3(0.f), glm::vec3(1.f)),
                    std::min(1.f, frameSurf.fill.a + 0.08f));
                nm.pipeline = UI::Style::resolveSurfacePipeline(w, {}, hdrFill.a);
                nm.color = hdrFill;
                nm.params = UI::Style::encodeSurfaceParams(hdr);
                state.titleBarM.set<Component::Mesh2D>(nm);
            }
        }
        if (state.titleAccentM.is_alive()) {
            if (const auto* cur = state.titleAccentM.try_get<Component::Mesh2D>()) {
                Component::Mesh2D nm = *cur;
                nm.color = focused ? glm::vec4(accent.r, accent.g, accent.b, 0.92f)
                                   : glm::vec4(accent.r, accent.g, accent.b, 0.28f);
                state.titleAccentM.set<Component::Mesh2D>(nm);
            }
        }
        if (state.titleLabelLeaf.is_alive()) {
            if (const auto* cur = state.titleLabelLeaf.try_get<Component::Text2D>()) {
                Component::Text2D nt = *cur;
                const glm::vec4 tp = th ? th->textPrimary : UI::srgb(0.92f, 0.95f, 0.98f, 1.f);
                const glm::vec4 tm = th ? th->textMuted : UI::srgb(0.55f, 0.62f, 0.70f, 1.f);
                nt.color = focused ? tp : glm::mix(tm, tp, 0.45f);
                state.titleLabelLeaf.set<Component::Text2D>(nt);
            }
        }
        if (state.headerDividerM.is_alive()) {
            if (const auto* cur = state.headerDividerM.try_get<Component::Mesh2D>()) {
                Component::Mesh2D nm = *cur;
                nm.color = focused ? glm::vec4(accent.r, accent.g, accent.b, 0.35f)
                                   : glm::vec4(frameSurf.border.r, frameSurf.border.g, frameSurf.border.b, 0.55f);
                state.headerDividerM.set<Component::Mesh2D>(nm);
            }
        }
    }

    inline void buildParts(flecs::entity e, const Component::UIWindow& win,
                           const Component::Transform2D& tr, Component::UIWindowState& state) {
        flecs::world w = e.world();
        const auto* th = UI::Style::tryGetTheme(w);
        state.appliedThemeVersion = th ? th->version : 0u;
        state.appliedVisible = win.visible;
        state.appliedTitle = win.title;
        state.appliedSubtitle = win.subtitle;

        const flecs::entity quad = UI::Style::resolveMesh(w, {});
        const flecs::entity font = UI::Style::resolveFont(w, {});
        const flecs::entity fontPipe = UI::Style::resolveFontPipeline(w, {});
        const flecs::entity softPipe = UI::Style::resolveSoftPipeline(w, {});
        const Component::UISurface frameSurf = th
            ? (win.glass ? th->panelGlass : th->windowFrame)
            : Component::UISurface{};
        const flecs::entity bodyPipe = UI::Style::resolveSurfacePipeline(w, {}, frameSurf.fill.a);
        const flecs::entity glassPipe = UI::Style::resolveSurfacePipeline(w, {}, 0.5f);
        const glm::vec4 accent = (win.accentColor.a > 0.01f)
            ? win.accentColor
            : (th ? th->accent : UI::srgb(0.24f, 0.76f, 0.98f, 1.f));

        // Register in UIWindowManager if not present
        if (auto* mgr = w.try_get_mut<Component::UIWindowManager>()) {
            if (std::find(mgr->stack.begin(), mgr->stack.end(), e) == mgr->stack.end()) {
                mgr->stack.push_back(e);
                restackWindows(w, *mgr);
            }
            state.appliedFocused = (mgr->activeWindow == e);
        }

        const float visH = effectiveWindowHeight(win);
        const glm::vec2 visSize{win.size.x, visH};

        // Hide entire window subtree cleanly when visible == false
        if (!win.visible) {
            e.set<Component::Clip2D>(hiddenClip());
        } else if (e.has<Component::Clip2D>()) {
            e.remove<Component::Clip2D>();
        }

        // 1. Pass 2 soft elevation shadow + focus aura
        if (quad.id() != 0 && softPipe.id() != 0) {
            Component::UISurface sh = frameSurf;
            sh.glowMargin = 16.f;
            sh.glowSoftness = 16.f;
            sh.glow = UI::srgb(0.01f, 0.02f, 0.05f, 0.62f);
            state.shadowT = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.position = {-16.f, -16.f}, .positionZ = 0u, .scale = visSize + glm::vec2(32.f)})
                .add<Component::Transform2DGpu>();
            state.shadowM = w.entity().set(flecs::Parent{state.shadowT})
                .set(Component::Mesh2D{
                    .mesh = quad, .pipeline = softPipe, .color = sh.glow,
                    .params = UI::Style::encodeSoftParams(sh), .extra = UI::Style::encodeSoftExtra(sh, 6.f)
                });

            Component::UISurface aura = frameSurf;
            aura.glowMargin = 10.f;
            aura.glowSoftness = 10.f;
            const glm::vec4 auraCol = state.appliedFocused
                ? glm::vec4(accent.r, accent.g, accent.b, 0.22f)
                : glm::vec4(0.f);
            state.focusAuraT = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.position = {-10.f, -10.f}, .positionZ = 0u, .scale = visSize + glm::vec2(20.f)})
                .add<Component::Transform2DGpu>();
            state.focusAuraM = w.entity().set(flecs::Parent{state.focusAuraT})
                .set(Component::Mesh2D{
                    .mesh = quad, .pipeline = softPipe, .color = auraCol,
                    .params = UI::Style::encodeSoftParams(aura), .extra = UI::Style::encodeSoftExtra(aura, 0.f)
                });
        }

        // 2. Main window chassis frame + pointer blocker
        if (quad.id() != 0 && bodyPipe.id() != 0) {
            state.frameT = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.positionZ = 1u, .scale = visSize})
                .add<Component::Transform2DGpu>();
            state.frameM = w.entity().set(flecs::Parent{state.frameT})
                .set(Component::Mesh2D{
                    .mesh = quad, .pipeline = bodyPipe, .color = frameSurf.fill,
                    .params = UI::Style::encodeSurfaceParams(frameSurf),
                    .extra = state.appliedFocused ? glm::mix(frameSurf.border, accent, 0.45f) : frameSurf.border
                });
        }

        state.blockerHit = w.entity().set(flecs::Parent{e})
            .set<Component::ClickBox2D>({
                .position = {0.f, 0.f}, .size = visSize,
                .enabled = win.visible, .blockPointer = true, .passThroughHover = false
            });

        // 3. Integrated Title Bar
        if (quad.id() != 0 && bodyPipe.id() != 0) {
            Component::UISurface hdr = frameSurf;
            hdr.shapeKind = (frameSurf.shapeKind == UI::ShapeKind::RoundRect)
                ? UI::ShapeKind::TopRoundRect : frameSurf.shapeKind;
            hdr.borderWidth = 0.f;
            hdr.gradient = state.appliedFocused ? 0.14f : 0.06f;
            hdr.bevelStrength = state.appliedFocused ? 0.28f : 0.14f;
            const glm::vec4 hdrFill = glm::vec4(
                glm::clamp(glm::vec3(frameSurf.fill) * (state.appliedFocused ? 1.45f : 1.18f) + glm::vec3(0.015f), glm::vec3(0.f), glm::vec3(1.f)),
                std::min(1.f, frameSurf.fill.a + 0.08f));
            const flecs::entity hdrPipe = UI::Style::resolveSurfacePipeline(w, {}, hdrFill.a);

            state.titleBarT = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.position = {0.f, 0.f}, .positionZ = 2u, .scale = {win.size.x, win.titleBarHeight}})
                .add<Component::Transform2DGpu>();
            state.titleBarM = w.entity().set(flecs::Parent{state.titleBarT})
                .set(Component::Mesh2D{
                    .mesh = quad, .pipeline = hdrPipe, .color = hdrFill,
                    .params = UI::Style::encodeSurfaceParams(hdr)
                });

            // Thin top glowing accent hairline
            state.titleAccentT = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.position = {8.f, 1.f}, .positionZ = 3u, .scale = {std::max(0.f, win.size.x - 16.f), 2.f}})
                .add<Component::Transform2DGpu>();
            state.titleAccentM = w.entity().set(flecs::Parent{state.titleAccentT})
                .set(Component::Mesh2D{
                    .mesh = quad, .pipeline = glassPipe.id() != 0 ? glassPipe : bodyPipe,
                    .color = state.appliedFocused ? glm::vec4(accent.r, accent.g, accent.b, 0.92f)
                                                  : glm::vec4(accent.r, accent.g, accent.b, 0.28f),
                    .params = {1.f, 0.f, 0.f, 0.f}
                });

            // Header bottom 1px hairline divider
            state.headerDividerT = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.position = {1.f, win.titleBarHeight}, .positionZ = 3u, .scale = {std::max(0.f, win.size.x - 2.f), win.collapsed ? 0.f : 1.f}})
                .add<Component::Transform2DGpu>();
            state.headerDividerM = w.entity().set(flecs::Parent{state.headerDividerT})
                .set(Component::Mesh2D{
                    .mesh = quad, .pipeline = glassPipe.id() != 0 ? glassPipe : bodyPipe,
                    .color = state.appliedFocused ? glm::vec4(accent.r, accent.g, accent.b, 0.35f)
                                                  : glm::vec4(frameSurf.border.r, frameSurf.border.g, frameSurf.border.b, 0.55f)
                });
        }

        // Title icon + label + optional subtitle badge
        float textX = 14.f;
        if (win.titleIconKind != UI::IconKind::None && quad.id() != 0 && glassPipe.id() != 0) {
            const float iconSz = 16.f;
            state.titleIconT = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({
                    .position = {textX, std::floor((win.titleBarHeight - iconSz) * 0.5f)},
                    .positionZ = 4u, .scale = {iconSz, iconSz}
                })
                .add<Component::Transform2DGpu>();
            state.titleIconM = w.entity().set(flecs::Parent{state.titleIconT})
                .set(Component::Mesh2D{
                    .mesh = quad, .pipeline = glassPipe, .color = accent,
                    .params = {0.f, 1.6f, static_cast<float>(win.titleIconKind), 0.f}
                });
            textX += iconSz + 8.f;
        }

        float titleWidth = 0.f;
        if (!win.title.empty() && font.id() != 0 && fontPipe.id() != 0) {
            const auto metrics = Core::GetAssetManager().measureText(font, win.title, 15.f, 1.0f, 0.f);
            titleWidth = metrics.size.x;
            const float ty = std::floor((win.titleBarHeight - std::max(15.f, metrics.size.y)) * 0.5f);
            state.titleLabelT = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.position = {textX, ty}, .positionZ = 4u})
                .add<Component::Transform2DGpu>();
            state.titleLabelLeaf = w.entity().set(flecs::Parent{state.titleLabelT})
                .set(Component::Text2D{
                    .text = win.title, .font = font, .pipeline = fontPipe,
                    .color = th ? th->textPrimary : UI::srgb(0.92f, 0.95f, 0.98f, 1.f),
                    .size = 15.f, .lineSpacing = 1.0f, .align = Lu::TextAlign::Left
                });
        }

        if (!win.subtitle.empty() && font.id() != 0 && fontPipe.id() != 0 && quad.id() != 0) {
            const auto sm = Core::GetAssetManager().measureText(font, win.subtitle, 11.5f, 1.0f, 0.f);
            const float pillW = sm.size.x + 14.f;
            const float pillH = 20.f;
            const float pillX = textX + titleWidth + 10.f;
            const float pillY = std::floor((win.titleBarHeight - pillH) * 0.5f);

            state.subtitleBgT = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.position = {pillX, pillY}, .positionZ = 4u, .scale = {pillW, pillH}})
                .add<Component::Transform2DGpu>();
            state.subtitleBgM = w.entity().set(flecs::Parent{state.subtitleBgT})
                .set(Component::Mesh2D{
                    .mesh = quad, .pipeline = glassPipe.id() != 0 ? glassPipe : bodyPipe,
                    .color = glm::vec4(accent.r, accent.g, accent.b, 0.16f),
                    .params = {10.f, 1.f, 0.f, 0.f},
                    .extra = glm::vec4(accent.r, accent.g, accent.b, 0.45f)
                });

            state.subtitleLabelT = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.position = {pillX + 7.f, pillY + std::floor((pillH - std::max(11.5f, sm.size.y)) * 0.5f)}, .positionZ = 5u})
                .add<Component::Transform2DGpu>();
            state.subtitleLabelLeaf = w.entity().set(flecs::Parent{state.subtitleLabelT})
                .set(Component::Text2D{
                    .text = win.subtitle, .font = font, .pipeline = fontPipe,
                    .color = glm::mix(accent, UI::srgb(0.96f, 0.98f, 1.f, 1.f), 0.45f),
                    .size = 11.5f, .lineSpacing = 1.0f, .align = Lu::TextAlign::Left
                });
        }

        // Right-aligned header buttons (collapse & close)
        const float btnSz = 24.f;
        const float btnY = std::floor((win.titleBarHeight - btnSz) * 0.5f);
        float rightX = win.size.x - 8.f;
        if (win.closable) {
            rightX -= btnSz;
            state.closeBtn = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.position = {rightX, btnY}, .positionZ = 6u})
                .add<Component::Transform2DGpu>()
                .set(Component::UIButton{
                    .variant = Component::UIButtonVariant::Ghost,
                    .iconKind = UI::IconKind::Cross,
                    .iconSize = {12.f, 12.f},
                    .size = {btnSz, btnSz},
                    .onClicked = [owner = e](flecs::entity) {
                        if (!owner.is_alive()) return;
                        if (auto* wc = owner.try_get_mut<Component::UIWindow>()) {
                            wc->visible = false;
                            if (wc->onClose) wc->onClose(owner);
                        }
                    }
                });
            rightX -= 4.f;
        }
        if (win.collapsible) {
            rightX -= btnSz;
            state.collapseBtn = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.position = {rightX, btnY}, .positionZ = 6u})
                .add<Component::Transform2DGpu>()
                .set(Component::UIButton{
                    .variant = Component::UIButtonVariant::Ghost,
                    .iconKind = win.collapsed ? UI::IconKind::ChevronDown : UI::IconKind::ChevronUp,
                    .iconSize = {12.f, 12.f},
                    .size = {btnSz, btnSz},
                    .onClicked = [owner = e](flecs::entity) {
                        if (!owner.is_alive()) return;
                        if (auto* wc = owner.try_get_mut<Component::UIWindow>()) {
                            wc->collapsed = !wc->collapsed;
                            if (wc->onCollapseChanged) wc->onCollapseChanged(owner, wc->collapsed);
                        }
                    }
                });
            rightX -= 4.f;
        }

        if (win.createHeaderActions) {
            const float actionsW = std::max(0.f, rightX - (textX + titleWidth + 16.f));
            state.headerActions = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.position = {textX + titleWidth + 12.f, 4.f}, .positionZ = 6u})
                .add<Component::Transform2DGpu>();
            win.createHeaderActions(state.headerActions, {actionsW, win.titleBarHeight - 8.f});
        }

        // Title bar drag hit region (below close/collapse buttons in Z so buttons always win)
        state.titleDragHit = w.entity().set(flecs::Parent{e})
            .set<Component::Transform2D>({.positionZ = 5u})
            .set<Component::ClickBox2D>({
                .position = {0.f, 0.f}, .size = {std::max(24.f, rightX), win.titleBarHeight},
                .enabled = win.visible && win.movable, .blockPointer = true, .passThroughHover = false
            });

        // 4. Content Clip + Content Slot
        glm::vec2 winWorldPos = tr.position;
        glm::vec2 winScale = tr.scale;
        if (const auto* wt = e.try_get<Component::WorldTransform2D>()) {
            winWorldPos = wt->position;
            winScale = wt->scale;
        }
        const glm::vec2 cOrigin = computeContentOrigin(win);
        const glm::vec2 cSize = computeContentSize(win);
        state.contentSize = cSize;
        state.appliedSize = win.size;
        state.appliedCollapsed = win.collapsed;

        state.appliedContentClip = win.collapsed
            ? hiddenClip()
            : (win.clipContent
                ? Component::Clip2D{winWorldPos + cOrigin * winScale, cSize * winScale, Component::Clip2DMode::Intersect}
                : Component::Clip2D{.mode = Component::Clip2DMode::Unclipped});

        state.contentClip = w.entity().set(flecs::Parent{e})
            .set<Component::Transform2D>({.position = cOrigin, .positionZ = 4u})
            .add<Component::Transform2DGpu>()
            .set<Component::Clip2D>(state.appliedContentClip);

        state.content = w.entity().set(flecs::Parent{state.contentClip})
            .set<Component::Transform2D>({.position = {0.f, 0.f}, .positionZ = 1u})
            .add<Component::Transform2DGpu>()
            .set<Component::UIRect>({cSize});

        if (win.createContent) {
            win.createContent(state.content, cSize);
        }

        // 5. Optional Docked Footer Bar
        if (win.footerHeight > 0.f) {
            const float footerY = win.size.y - win.footerHeight;
            if (quad.id() != 0 && (glassPipe.id() != 0 || bodyPipe.id() != 0)) {
                state.footerDividerT = w.entity().set(flecs::Parent{e})
                    .set<Component::Transform2D>({.position = {1.f, footerY}, .positionZ = 4u, .scale = {std::max(0.f, win.size.x - 2.f), win.collapsed ? 0.f : 1.f}})
                    .add<Component::Transform2DGpu>();
                state.footerDividerM = w.entity().set(flecs::Parent{state.footerDividerT})
                    .set(Component::Mesh2D{
                        .mesh = quad, .pipeline = glassPipe.id() != 0 ? glassPipe : bodyPipe,
                        .color = glm::vec4(frameSurf.border.r, frameSurf.border.g, frameSurf.border.b, 0.45f)
                    });
            }
            const glm::vec2 fSize{
                std::max(20.f, win.size.x - 2.f * win.contentPadding.x - (win.resizable ? 18.f : 0.f)),
                std::max(16.f, win.footerHeight - 8.f)
            };
            state.footer = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.position = {win.contentPadding.x, footerY + 4.f}, .positionZ = 5u})
                .add<Component::Transform2DGpu>()
                .set<Component::Clip2D>(win.collapsed
                    ? hiddenClip()
                    : Component::Clip2D{
                        winWorldPos + glm::vec2(0.f, footerY) * winScale,
                        glm::vec2(win.size.x, win.footerHeight) * winScale,
                        Component::Clip2DMode::Intersect
                    })
                .set<Component::UIRect>({fSize});
            if (win.createFooter) {
                win.createFooter(state.footer, fSize);
            }
        }

        // 6. Corner Resize Grip (SDF GripDots)
        if (win.resizable) {
            const float gripSz = 16.f;
            if (quad.id() != 0 && (glassPipe.id() != 0 || bodyPipe.id() != 0)) {
                state.resizeGripT = w.entity().set(flecs::Parent{e})
                    .set<Component::Transform2D>({
                        .position = {win.size.x - gripSz - 3.f, win.size.y - gripSz - 3.f},
                        .positionZ = 20u,
                        .scale = win.collapsed ? glm::vec2(0.f) : glm::vec2(gripSz)
                    })
                    .add<Component::Transform2DGpu>();
                state.resizeGripM = w.entity().set(flecs::Parent{state.resizeGripT})
                    .set(Component::Mesh2D{
                        .mesh = quad, .pipeline = glassPipe.id() != 0 ? glassPipe : bodyPipe,
                        .color = glm::vec4(frameSurf.border.r, frameSurf.border.g, frameSurf.border.b, 0.78f),
                        .params = {0.f, 1.4f, static_cast<float>(UI::IconKind::GripDots), 0.f}
                    });
            }
            state.resizeHit = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.positionZ = 21u})
                .set<Component::ClickBox2D>({
                    .position = {win.size.x - 20.f, win.size.y - 20.f},
                    .size = {20.f, 20.f},
                    .enabled = win.visible && !win.collapsed,
                    .blockPointer = true, .passThroughHover = false
                });
        }

        e.set<Component::UIRect>({visSize});
    }
} // namespace UIWindowDetail

struct UIWindow {
    explicit UIWindow(flecs::world& world) {
        world.component<Component::UIFillParent>();
        world.component<Component::UIWindow>();
        world.component<Component::UIWindowState>();
        world.component<Component::UIWindowDirty>();
        world.component<Component::UIWindowManager>().add(flecs::Singleton);
        world.set<Component::UIWindowManager>({});

        world.import<ClickBox2D>();

        world.observer<const Component::UIWindow>()
            .with<Component::Transform2D>().filter()
            .event(flecs::OnSet)
            .each([](flecs::entity e, const Component::UIWindow&) { e.add<Component::UIWindowDirty>(); });

        world.observer()
            .with<Component::UIWindow>().filter()
            .with<Component::Transform2D>()
            .event(flecs::OnAdd)
            .each([](flecs::entity e) { e.add<Component::UIWindowDirty>(); });

        world.system<const Component::UIWindow, const Component::Transform2D>("Build UIWindow")
            .with<Component::UIWindowDirty>()
            .kind(flecs::PreUpdate)
            .immediate()
            .run([](flecs::iter& it) {
                struct Pending { flecs::entity e; Component::UIWindow win; Component::Transform2D tr; };
                std::vector<Pending> batch;
                while (it.next()) {
                    auto wins = it.field<const Component::UIWindow>(0);
                    auto trs = it.field<const Component::Transform2D>(1);
                    for (size_t i = 0; i < it.count(); ++i) {
                        batch.push_back({it.entity(i), wins[i], trs[i]});
                    }
                }
                for (auto& item : batch) {
                    if (!item.e.is_alive()) continue;
                    Component::UIWindowState state;
                    if (auto* prev = item.e.try_get_mut<Component::UIWindowState>()) {
                        UIWindowDetail::destroyParts(*prev);
                    }
                    UIWindowDetail::buildParts(item.e, item.win, item.tr, state);
                    item.e.set<Component::UIWindowState>(state);
                    item.e.remove<Component::UIWindowDirty>();
                }
            });

        world.observer<const Component::Transform2D, const Component::UIWindow>()
            .event(flecs::OnRemove)
            .each([](flecs::entity e, const Component::Transform2D&, const Component::UIWindow&) {
                if (auto* st = e.try_get_mut<Component::UIWindowState>()) UIWindowDetail::destroyParts(*st);
                if (auto* mgr = e.world().try_get_mut<Component::UIWindowManager>()) {
                    mgr->stack.erase(std::remove(mgr->stack.begin(), mgr->stack.end(), e), mgr->stack.end());
                    UIWindowDetail::restackWindows(e.world(), *mgr);
                }
                e.remove<Component::UIWindowState>();
                e.remove<Component::UIWindowDirty>();
            });

        // Click anywhere inside a window (or its children) promotes it via UIWindowManager; Escape closes top closeOnEscape window.
        world.system<const Component::InputState, const Component::UIInputContext, Component::UIWindowManager>("UIWindow Manager Focus")
            .kind(flecs::PostUpdate)
            .each([](flecs::iter& it, size_t,
                     const Component::InputState& input,
                     const Component::UIInputContext& ctx,
                     Component::UIWindowManager& mgr) {
                flecs::world w = it.world();
                if (ctx.activeModal.id() != 0 && ctx.activeModal.is_alive()) return;

                if (input.wasMouseButtonPressedThisFrame(MouseButton::mouseLeft) ||
                    input.wasMouseButtonPressedThisFrame(MouseButton::mouseRight)) {
                    flecs::entity candidate = ctx.capturedEntity.id() != 0 ? ctx.capturedEntity : ctx.topHoverEntity;
                    if (candidate.id() != 0 && candidate.is_alive()) {
                        flecs::entity win = UIWindowDetail::findWindowAncestor(candidate);
                        if (win.id() != 0) {
                            UIWindowDetail::focusWindow(w, win);
                        }
                    }
                }

                if (input.wasKeyPressedThisFrame(KeyCode::keyEsc) && !ctx.keyboardCapturedByUI) {
                    if (mgr.activeWindow.id() != 0 && mgr.activeWindow.is_alive()) {
                        if (auto* wc = mgr.activeWindow.try_get_mut<Component::UIWindow>()) {
                            if (wc->visible && wc->closeOnEscape) {
                                wc->visible = false;
                                if (wc->onClose) wc->onClose(mgr.activeWindow);
                            }
                        }
                    }
                }
            });

        // Runtime move, resize, collapse, visibility, focus/theme refresh, and clip sync.
        world.system<Component::Transform2D, const Component::WorldTransform2D,
                     Component::UIWindow, Component::UIWindowState>("UIWindow Update")
            .each([](flecs::iter& it, size_t row,
                     Component::Transform2D& tr,
                     const Component::WorldTransform2D& wt,
                     Component::UIWindow& win,
                     Component::UIWindowState& state) {
                flecs::entity e = it.entity(row);
                flecs::world w = e.world();
                const auto* input = w.try_get<Component::InputState>();
                const auto* th = UI::Style::tryGetTheme(w);
                const auto* mgr = w.try_get<Component::UIWindowManager>();
                if (!input) return;

                const glm::vec2 mouse = input->getCursorPosition();
                const glm::vec2 vp = UIAnchorDetail::getViewportSize();

                // 1. Visibility toggle
                if (win.visible != state.appliedVisible) {
                    state.appliedVisible = win.visible;
                    if (!win.visible) {
                        e.set<Component::Clip2D>(UIWindowDetail::hiddenClip());
                    } else if (e.has<Component::Clip2D>()) {
                        e.remove<Component::Clip2D>();
                    }
                    UIWindowDetail::applyWindowVisualGeometry(e, win, state, wt.position, wt.scale);
                }
                if (!win.visible) return;

                // 2. Title bar drag-to-move
                if (win.movable && state.titleDragHit.is_alive()) {
                    const auto* hit = state.titleDragHit.try_get<Component::ClickBox2D>();
                    if (state.titleDragHit.has<Component::ClickBox2DClicked>()) {
                        state.draggingMove = true;
                        state.moveGrabOffset = mouse - tr.position;
                        UIWindowDetail::focusWindow(w, e);
                    }
                    if (!input->isMouseButtonDown(MouseButton::mouseLeft) || !hit || !hit->pressed) {
                        state.draggingMove = false;
                    }
                    if (state.draggingMove) {
                        glm::vec2 nextPos = mouse - state.moveGrabOffset;
                        if (win.clampToScreen && vp.x > 0.f && vp.y > 0.f) {
                            const float visH = UIWindowDetail::effectiveWindowHeight(win);
                            nextPos.x = std::clamp(nextPos.x, 4.f, std::max(4.f, vp.x - win.size.x - 4.f));
                            nextPos.y = std::clamp(nextPos.y, 4.f, std::max(4.f, vp.y - visH - 4.f));
                        }
                        tr.position = glm::round(nextPos);
                    }
                }

                // 3. Corner resize grip drag
                bool resizedThisFrame = false;
                if (win.resizable && !win.collapsed && state.resizeHit.is_alive()) {
                    const auto* hit = state.resizeHit.try_get<Component::ClickBox2D>();
                    if (state.resizeHit.has<Component::ClickBox2DClicked>()) {
                        state.draggingResize = true;
                        state.resizeStartMouse = mouse;
                        state.resizeStartSize = win.size;
                        UIWindowDetail::focusWindow(w, e);
                    }
                    if (!input->isMouseButtonDown(MouseButton::mouseLeft) || !hit || !hit->pressed) {
                        state.draggingResize = false;
                    }
                    if (state.draggingResize) {
                        glm::vec2 target = state.resizeStartSize + (mouse - state.resizeStartMouse);
                        target.x = std::clamp(target.x, win.minSize.x, win.maxSize.x);
                        target.y = std::clamp(target.y, win.minSize.y, win.maxSize.y);
                        if (win.clampToScreen && vp.x > 0.f && vp.y > 0.f) {
                            target.x = std::min(target.x, std::max(win.minSize.x, vp.x - tr.position.x - 4.f));
                            target.y = std::min(target.y, std::max(win.minSize.y, vp.y - tr.position.y - 4.f));
                        }
                        target = glm::round(target);
                        if (target != win.size) {
                            win.size = target;
                            resizedThisFrame = true;
                        }
                    }
                }

                // 4. Sync geometry if resized or collapsed/expanded
                const bool sizeChanged = (win.size != state.appliedSize);
                const bool collapseChanged = (win.collapsed != state.appliedCollapsed);
                if (sizeChanged || collapseChanged || resizedThisFrame) {
                    UIWindowDetail::applyWindowVisualGeometry(e, win, state, tr.position, wt.scale);
                    if (sizeChanged && win.onResize) {
                        win.onResize(e, state.contentSize);
                    }
                } else if (state.contentClip.is_alive() && !win.collapsed && win.clipContent) {
                    const glm::vec2 cOrigin = UIWindowDetail::computeContentOrigin(win);
                    const Component::Clip2D curClip{wt.position + cOrigin * wt.scale, state.contentSize * wt.scale, Component::Clip2DMode::Intersect};
                    if (curClip.position != state.appliedContentClip.position || curClip.size != state.appliedContentClip.size) {
                        state.appliedContentClip = curClip;
                        state.contentClip.set<Component::Clip2D>(curClip);
                        if (win.footerHeight > 0.f && state.footer.is_alive()) {
                            const float footerY = win.size.y - win.footerHeight;
                            state.footer.set<Component::Clip2D>({
                                wt.position + glm::vec2(0.f, footerY) * wt.scale,
                                glm::vec2(win.size.x, win.footerHeight) * wt.scale,
                                Component::Clip2DMode::Intersect
                            });
                        }
                    }
                }

                // 5. Live subtitle text update without rebuild
                if (win.subtitle != state.appliedSubtitle && state.subtitleLabelLeaf.is_alive()) {
                    state.appliedSubtitle = win.subtitle;
                    if (const auto* cur = state.subtitleLabelLeaf.try_get<Component::Text2D>()) {
                        Component::Text2D nt = *cur;
                        nt.text = win.subtitle;
                        state.subtitleLabelLeaf.set<Component::Text2D>(nt);
                    }
                    if (state.subtitleBgT.is_alive() && state.subtitleLabelLeaf.try_get<Component::Text2D>()) {
                        const auto* cur = state.subtitleLabelLeaf.try_get<Component::Text2D>();
                        const auto sm = Core::GetAssetManager().measureText(cur->font, win.subtitle, cur->size, 1.0f, 0.f);
                        if (auto* bt = state.subtitleBgT.try_get_mut<Component::Transform2D>()) {
                            bt->scale.x = sm.size.x + 14.f;
                        }
                    }
                }

                // 6. Focus aura & theme version refresh
                const bool isFocused = (mgr && mgr->activeWindow == e);
                const uint32_t themeVer = th ? th->version : 0u;
                if (isFocused != state.appliedFocused || themeVer != state.appliedThemeVersion) {
                    state.appliedFocused = isFocused;
                    state.appliedThemeVersion = themeVer;
                    UIWindowDetail::applyFocusAndThemeColors(w, win, state, isFocused);
                }
            });
    }
};

} // namespace Module
} // namespace Lu
