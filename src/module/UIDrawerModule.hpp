#pragma once

#include "flecs.h"
#include "UIDrawer.hpp"
#include "UITheme.hpp"
#include "UIButton.hpp"
#include "UIAnchorModule.hpp"
#include "ClickBox2D.hpp"
#include "component/Transform2D.hpp"
#include "component/Transform2DGpu.hpp"
#include "component/Mesh2D.hpp"
#include "component/Text2D.hpp"
#include "component/Clip2D.hpp"
#include "component/InputState.hpp"
#include <GLFW/glfw3.h>
#include <algorithm>
#include <cmath>
#include <vector>

namespace Lu {
namespace Module {

namespace UIDrawerDetail {

    inline void destroyIfAlive(flecs::entity& e) {
        if (e.id() != 0 && e.is_alive()) e.destruct();
        e = flecs::entity{};
    }

    inline void destroyParts(Component::UIDrawerState& s) {
        destroyIfAlive(s.scrimHit);
        destroyIfAlive(s.scrimM);
        destroyIfAlive(s.scrimT);
        destroyIfAlive(s.panelRoot); // destructs all owned children inside panelRoot
        s = Component::UIDrawerState{};
    }

    inline glm::vec2 computePanelSize(const Component::UIDrawer& d, const glm::vec2 vp) {
        const bool horizEdge = (d.edge == Component::UIDrawerEdge::Left || d.edge == Component::UIDrawerEdge::Right);
        if (horizEdge) {
            const float h = (d.crossLength > 0.f)
                ? d.crossLength
                : std::max(120.f, vp.y - d.marginStart - d.marginEnd);
            return {std::max(160.f, d.extent), h};
        }
        const float w = (d.crossLength > 0.f)
            ? d.crossLength
            : std::max(160.f, vp.x - d.marginStart - d.marginEnd);
        return {w, std::max(120.f, d.extent)};
    }

    inline glm::vec2 computePanelPos(const Component::UIDrawer& d,
                                     const glm::vec2 vp,
                                     const glm::vec2 panelSz,
                                     const float progress) {
        const float hiddenPad = 24.f;
        switch (d.edge) {
            case Component::UIDrawerEdge::Left: {
                const float xClosed = -panelSz.x - hiddenPad;
                const float xOpen = 0.f;
                return {glm::mix(xClosed, xOpen, progress), d.marginStart};
            }
            case Component::UIDrawerEdge::Right: {
                const float xClosed = vp.x + hiddenPad;
                const float xOpen = vp.x - panelSz.x;
                return {glm::mix(xClosed, xOpen, progress), d.marginStart};
            }
            case Component::UIDrawerEdge::Top: {
                const float yClosed = -panelSz.y - hiddenPad;
                const float yOpen = 0.f;
                return {d.marginStart, glm::mix(yClosed, yOpen, progress)};
            }
            case Component::UIDrawerEdge::Bottom: {
                const float yClosed = vp.y + hiddenPad;
                const float yOpen = vp.y - panelSz.y;
                return {d.marginStart, glm::mix(yClosed, yOpen, progress)};
            }
        }
        return {0.f, 0.f};
    }

    inline glm::vec2 computeContentSize(const Component::UIDrawer& d, const glm::vec2 panelSz) {
        const float hdrH = (d.headerHeight > 0.f) ? d.headerHeight : 0.f;
        return glm::max(
            glm::vec2(panelSz.x - d.contentPadding.x * 2.f,
                      panelSz.y - hdrH - d.contentPadding.y * 2.f),
            glm::vec2(40.f, 40.f)
        );
    }

    inline void syncLayout(const Component::UIDrawer& d,
                           Component::UIDrawerState& s,
                           const glm::vec2 vp) {
        s.panelSize = computePanelSize(d, vp);
        s.contentSize = computeContentSize(d, s.panelSize);
        const glm::vec2 pos = computePanelPos(d, vp, s.panelSize, s.openProgress);
        const bool visible = (s.openProgress > 0.005f);

        if (s.panelRoot.is_alive()) {
            if (auto* t = s.panelRoot.try_get_mut<Component::Transform2D>()) {
                t->position = glm::round(pos);
            }
            const auto desiredMode = visible ? Component::Clip2DMode::Unclipped : Component::Clip2DMode::Override;
            const auto* curClip = s.panelRoot.try_get<Component::Clip2D>();
            if (!curClip || curClip->mode != desiredMode) {
                if (!visible) {
                    s.panelRoot.set<Component::Clip2D>({.position = {0.f, 0.f}, .size = {0.f, 0.f}, .mode = Component::Clip2DMode::Override});
                } else {
                    s.panelRoot.set<Component::Clip2D>({.mode = Component::Clip2DMode::Unclipped});
                }
            }
        }

        const float m = 16.f;
        if (s.shadowT.is_alive()) {
            if (auto* t = s.shadowT.try_get_mut<Component::Transform2D>()) {
                t->position = glm::vec2(-m);
                t->scale = s.panelSize + glm::vec2(2.f * m);
            }
        }
        if (s.frameT.is_alive()) {
            if (auto* t = s.frameT.try_get_mut<Component::Transform2D>()) t->scale = s.panelSize;
        }
        if (s.blockerHit.is_alive()) {
            if (auto* cb = s.blockerHit.try_get_mut<Component::ClickBox2D>()) {
                cb->size = s.panelSize;
                cb->enabled = visible;
            }
        }
        if (s.accentStripT.is_alive()) {
            if (auto* t = s.accentStripT.try_get_mut<Component::Transform2D>()) {
                if (d.edge == Component::UIDrawerEdge::Right) {
                    t->position = {0.f, 0.f};
                    t->scale = {3.f, s.panelSize.y};
                } else if (d.edge == Component::UIDrawerEdge::Left) {
                    t->position = {s.panelSize.x - 3.f, 0.f};
                    t->scale = {3.f, s.panelSize.y};
                } else if (d.edge == Component::UIDrawerEdge::Bottom) {
                    t->position = {0.f, 0.f};
                    t->scale = {s.panelSize.x, 3.f};
                } else {
                    t->position = {0.f, s.panelSize.y - 3.f};
                    t->scale = {s.panelSize.x, 3.f};
                }
            }
        }

        const float hdrH = (d.headerHeight > 0.f) ? d.headerHeight : 0.f;
        if (hdrH > 0.f) {
            if (s.headerT.is_alive()) {
                if (auto* t = s.headerT.try_get_mut<Component::Transform2D>()) t->scale = {s.panelSize.x, hdrH};
            }
            if (s.headerDividerT.is_alive()) {
                if (auto* t = s.headerDividerT.try_get_mut<Component::Transform2D>()) {
                    t->position = {8.f, hdrH};
                    t->scale = {std::max(0.f, s.panelSize.x - 16.f), 1.f};
                }
            }
            float rightX = s.panelSize.x - 8.f;
            if (s.closeBtn.is_alive()) {
                rightX -= 28.f;
                if (auto* t = s.closeBtn.try_get_mut<Component::Transform2D>()) {
                    t->position = {rightX, (hdrH - 26.f) * 0.5f};
                }
                rightX -= 6.f;
            }
            if (s.pinBtn.is_alive()) {
                rightX -= 28.f;
                if (auto* t = s.pinBtn.try_get_mut<Component::Transform2D>()) {
                    t->position = {rightX, (hdrH - 26.f) * 0.5f};
                }
            }
        }

        const glm::vec2 contentOrigin{d.contentPadding.x, hdrH + d.contentPadding.y};
        if (s.content.is_alive()) {
            if (auto* t = s.content.try_get_mut<Component::Transform2D>()) t->position = contentOrigin;
            if (const auto* r = s.content.try_get<Component::UIRect>()) {
                if (r->size != s.contentSize) s.content.set<Component::UIRect>({s.contentSize});
            } else {
                s.content.set<Component::UIRect>({s.contentSize});
            }
        }
        if (s.contentClip.is_alive()) {
            const Component::Clip2D clip{
                .position = glm::round(pos) + contentOrigin,
                .size = visible ? s.contentSize : glm::vec2(0.f),
                .mode = Component::Clip2DMode::Intersect
            };
            if (clip.position != s.appliedContentClip.position || clip.size != s.appliedContentClip.size) {
                s.appliedContentClip = clip;
                if (auto* c = s.contentClip.try_get_mut<Component::Clip2D>()) {
                    c->position = clip.position;
                    c->size = clip.size;
                } else {
                    s.contentClip.set<Component::Clip2D>(clip);
                }
            }
        }

        if (s.scrimT.is_alive()) {
            if (auto* t = s.scrimT.try_get_mut<Component::Transform2D>()) {
                t->scale = (d.showScrim && visible) ? vp : glm::vec2(0.f);
            }
            if (s.scrimM.is_alive()) {
                if (auto* sm = s.scrimM.try_get_mut<Component::Mesh2D>()) {
                    sm->color.a = 0.52f * s.openProgress;
                    s.scrimM.add<Component::Mesh2DGpuDirty>();
                }
            }
            if (s.scrimHit.is_alive()) {
                if (auto* cb = s.scrimHit.try_get_mut<Component::ClickBox2D>()) {
                    cb->size = vp;
                    cb->enabled = d.showScrim && visible;
                }
            }
        }
    }

    inline void buildParts(flecs::entity e, const Component::UIDrawer& d) {
        if (auto* prev = e.try_get_mut<Component::UIDrawerState>()) {
            destroyParts(*prev);
        }

        flecs::world w = e.world();
        const auto* th = UI::Style::tryGetTheme(w);
        const flecs::entity quad = UI::Style::resolveMesh(w, {});
        const flecs::entity font = UI::Style::resolveFont(w, {});
        const flecs::entity fontPipe = UI::Style::resolveFontPipeline(w, {});
        const flecs::entity softPipe = UI::Style::resolveSoftPipeline(w, {});

        Component::UISurface surf = th ? (d.glass ? th->panelGlass : th->windowFrame) : Component::UISurface{};
        surf.cornerRadius = 6.f;
        const flecs::entity bodyPipe = UI::Style::resolveSurfacePipeline(w, {}, surf.fill.a);
        const flecs::entity glassPipe = UI::Style::resolveSurfacePipeline(w, {}, 0.5f);
        const glm::vec4 accent = (d.accentColor.a > 0.001f) ? d.accentColor : (th ? th->accent : UI::srgb(0.84f, 0.68f, 0.30f, 1.f));

        const glm::vec2 vp = UIAnchorDetail::getViewportSize();
        Component::UIDrawerState s{};
        s.openProgress = d.open ? 1.f : 0.f;
        s.appliedOpen = d.open;
        s.appliedPinned = d.pinned;
        s.notifiedOpen = d.open;
        s.appliedViewport = vp;
        s.appliedThemeVersion = th ? th->version : 0u;
        s.appliedTitle = d.title;
        s.appliedSubtitle = d.subtitle;
        s.panelSize = computePanelSize(d, vp);
        s.contentSize = computeContentSize(d, s.panelSize);
        const glm::vec2 pos = computePanelPos(d, vp, s.panelSize, s.openProgress);

        // Optional backdrop scrim
        if (d.showScrim && quad.id() != 0 && glassPipe.id() != 0) {
            s.scrimT = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.position = {0.f, 0.f}, .positionZ = d.layerZ, .scale = d.open ? vp : glm::vec2(0.f)})
                .add<Component::Transform2DGpu>();
            s.scrimM = w.entity().set(flecs::Parent{s.scrimT})
                .set(Component::Mesh2D{
                    .mesh = quad, .pipeline = glassPipe,
                    .color = UI::srgb(0.02f, 0.03f, 0.06f, d.open ? 0.52f : 0.f)
                });
            s.scrimHit = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.positionZ = d.layerZ})
                .set<Component::ClickBox2D>({.size = vp, .enabled = d.open, .blockPointer = true});
        }

        // Sliding panel root (unclipped when open, zero-clipped when fully closed)
        s.panelRoot = w.entity().set(flecs::Parent{e})
            .set<Component::Transform2D>({.position = glm::round(pos), .positionZ = d.layerZ + 2u})
            .add<Component::Transform2DGpu>()
            .set<Component::Clip2D>(d.open
                ? Component::Clip2D{.mode = Component::Clip2DMode::Unclipped}
                : Component::Clip2D{.position = {0.f, 0.f}, .size = {0.f, 0.f}, .mode = Component::Clip2DMode::Override});

        // Shadow
        if (quad.id() != 0 && softPipe.id() != 0) {
            const float m = 16.f;
            Component::UISurface sh = surf;
            sh.glowMargin = m;
            sh.glowSoftness = 16.f;
            sh.glow = UI::srgb(0.01f, 0.02f, 0.04f, 0.65f);
            s.shadowT = w.entity().set(flecs::Parent{s.panelRoot})
                .set<Component::Transform2D>({.position = glm::vec2(-m), .positionZ = 0u, .scale = s.panelSize + glm::vec2(2.f * m)})
                .add<Component::Transform2DGpu>();
            s.shadowM = w.entity().set(flecs::Parent{s.shadowT})
                .set(Component::Mesh2D{
                    .mesh = quad, .pipeline = softPipe, .color = sh.glow,
                    .params = UI::Style::encodeSoftParams(sh), .extra = UI::Style::encodeSoftExtra(sh, 3.f)
                });
        }

        // Body frame
        if (quad.id() != 0 && bodyPipe.id() != 0) {
            s.frameT = w.entity().set(flecs::Parent{s.panelRoot})
                .set<Component::Transform2D>({.positionZ = 1u, .scale = s.panelSize})
                .add<Component::Transform2DGpu>();
            s.frameM = w.entity().set(flecs::Parent{s.frameT})
                .set(Component::Mesh2D{
                    .mesh = quad, .pipeline = bodyPipe, .color = surf.fill,
                    .params = UI::Style::encodeSurfaceParams(surf), .extra = surf.border
                });

            // Edge accent strip
            s.accentStripT = w.entity().set(flecs::Parent{s.panelRoot})
                .set<Component::Transform2D>({.positionZ = 2u, .scale = {3.f, s.panelSize.y}})
                .add<Component::Transform2DGpu>();
            s.accentStripM = w.entity().set(flecs::Parent{s.accentStripT})
                .set(Component::Mesh2D{.mesh = quad, .pipeline = bodyPipe, .color = accent});
        }

        // Pointer blocker behind content
        s.blockerHit = w.entity().set(flecs::Parent{s.panelRoot})
            .set<Component::Transform2D>({.positionZ = 1u})
            .set<Component::ClickBox2D>({.size = s.panelSize, .enabled = d.open, .blockPointer = true});

        // Header bar
        const float hdrH = (d.headerHeight > 0.f) ? d.headerHeight : 0.f;
        if (hdrH > 0.f) {
            if (quad.id() != 0 && glassPipe.id() != 0) {
                s.headerT = w.entity().set(flecs::Parent{s.panelRoot})
                    .set<Component::Transform2D>({.position = {0.f, 0.f}, .positionZ = 2u, .scale = {s.panelSize.x, hdrH}})
                    .add<Component::Transform2DGpu>();
                s.headerM = w.entity().set(flecs::Parent{s.headerT})
                    .set(Component::Mesh2D{
                        .mesh = quad, .pipeline = glassPipe,
                        .color = glm::vec4(glm::vec3(accent) * 0.25f, 0.22f)
                    });

                s.headerDividerT = w.entity().set(flecs::Parent{s.panelRoot})
                    .set<Component::Transform2D>({.position = {8.f, hdrH}, .positionZ = 3u, .scale = {std::max(0.f, s.panelSize.x - 16.f), 1.f}})
                    .add<Component::Transform2DGpu>();
                s.headerDividerM = w.entity().set(flecs::Parent{s.headerDividerT})
                    .set(Component::Mesh2D{
                        .mesh = quad, .pipeline = glassPipe,
                        .color = glm::vec4(glm::vec3(accent), 0.45f)
                    });
            }

            float titleX = 14.f;
            if (d.titleIconKind != UI::IconKind::None && quad.id() != 0 && glassPipe.id() != 0) {
                s.titleIconT = w.entity().set(flecs::Parent{s.panelRoot})
                    .set<Component::Transform2D>({.position = {12.f, (hdrH - 16.f) * 0.5f}, .positionZ = 4u, .scale = {16.f, 16.f}})
                    .add<Component::Transform2DGpu>();
                s.titleIconM = w.entity().set(flecs::Parent{s.titleIconT})
                    .set(Component::Mesh2D{
                        .mesh = quad, .pipeline = glassPipe, .color = accent,
                        .params = UI::Style::encodeIconParams(d.titleIconKind, 2.2f)
                    });
                titleX = 34.f;
            }

            if (font.id() != 0 && fontPipe.id() != 0) {
                s.titleLabelT = w.entity().set(flecs::Parent{s.panelRoot})
                    .set<Component::Transform2D>({.position = {titleX, d.subtitle.empty() ? (hdrH - 16.f) * 0.5f : 5.f}, .positionZ = 4u})
                    .add<Component::Transform2DGpu>();
                s.titleLabelLeaf = w.entity().set(flecs::Parent{s.titleLabelT})
                    .set(Component::Text2D{
                        .text = d.title, .font = font, .pipeline = fontPipe,
                        .color = th ? th->textPrimary : UI::srgb(0.95f, 0.94f, 0.88f, 1.f),
                        .size = 15.f, .align = Lu::TextAlign::Left
                    });

                if (!d.subtitle.empty()) {
                    s.subtitleLabelT = w.entity().set(flecs::Parent{s.panelRoot})
                        .set<Component::Transform2D>({.position = {titleX, 23.f}, .positionZ = 4u})
                        .add<Component::Transform2DGpu>();
                    s.subtitleLabelLeaf = w.entity().set(flecs::Parent{s.subtitleLabelT})
                        .set(Component::Text2D{
                            .text = d.subtitle, .font = font, .pipeline = fontPipe,
                            .color = th ? th->textMuted : UI::srgb(0.68f, 0.64f, 0.56f, 1.f),
                            .size = 11.f, .align = Lu::TextAlign::Left
                        });
                }
            }

            float rightX = s.panelSize.x - 8.f;
            if (d.showCloseButton) {
                rightX -= 28.f;
                s.closeBtn = w.entity().set(flecs::Parent{s.panelRoot})
                    .set<Component::Transform2D>({.position = {rightX, (hdrH - 26.f) * 0.5f}, .positionZ = 5u})
                    .add<Component::Transform2DGpu>()
                    .set(Component::UIButton{
                        .useStyle = true,
                        .variant = Component::UIButtonVariant::Ghost,
                        .iconKind = UI::IconKind::Cross,
                        .iconSize = {14.f, 14.f},
                        .size = {26.f, 26.f},
                        .onClicked = [e](flecs::entity) {
                            if (e.is_alive()) {
                                if (auto* dr = e.try_get_mut<Component::UIDrawer>()) dr->open = false;
                            }
                        }
                    });
                rightX -= 6.f;
            }
            if (d.showPinButton) {
                rightX -= 28.f;
                s.pinBtn = w.entity().set(flecs::Parent{s.panelRoot})
                    .set<Component::Transform2D>({.position = {rightX, (hdrH - 26.f) * 0.5f}, .positionZ = 5u})
                    .add<Component::Transform2DGpu>()
                    .set(Component::UIButton{
                        .useStyle = true,
                        .variant = Component::UIButtonVariant::Ghost,
                        .iconKind = UI::IconKind::Lock,
                        .iconSize = {14.f, 14.f},
                        .selected = d.pinned,
                        .mode = Component::UIButtonMode::Toggle,
                        .size = {26.f, 26.f},
                        .onClicked = [e](flecs::entity btn) {
                            if (!e.is_alive()) return;
                            const auto* b = btn.try_get<Component::UIButton>();
                            if (auto* dr = e.try_get_mut<Component::UIDrawer>()) {
                                dr->pinned = b ? b->selected : !dr->pinned;
                                if (dr->onPinChanged) dr->onPinChanged(e, dr->pinned);
                            }
                        }
                    });
            }
        }

        // Clipped content host
        const glm::vec2 contentOrigin{d.contentPadding.x, hdrH + d.contentPadding.y};
        s.appliedContentClip = Component::Clip2D{
            .position = glm::round(pos) + contentOrigin,
            .size = d.open ? s.contentSize : glm::vec2(0.f),
            .mode = Component::Clip2DMode::Intersect
        };
        s.contentClip = w.entity().set(flecs::Parent{s.panelRoot})
            .set<Component::Clip2D>(s.appliedContentClip);

        s.content = w.entity().set(flecs::Parent{s.contentClip})
            .set<Component::Transform2D>({.position = contentOrigin, .positionZ = 6u})
            .add<Component::Transform2DGpu>()
            .set<Component::UIRect>({s.contentSize});

        if (d.createContent) {
            d.createContent(s.content, s.contentSize);
        }

        syncLayout(d, s, vp);
        e.set<Component::UIDrawerState>(std::move(s));
        e.set<Component::UIRect>({s.panelSize});
    }

} // namespace UIDrawerDetail

struct UIDrawer {
    explicit UIDrawer(flecs::world& world) {
        world.component<Component::UIDrawer>();
        world.component<Component::UIDrawerState>();
        world.component<Component::UIDrawerDirty>();
        world.import<ClickBox2D>();

        world.observer<const Component::UIDrawer>()
            .with<Component::Transform2D>().filter()
            .event(flecs::OnSet)
            .each([](flecs::entity e, const Component::UIDrawer&) {
                if (!e.has<Component::UIDrawerState>()) {
                    e.add<Component::UIDrawerDirty>();
                }
            });

        world.observer()
            .with<Component::UIDrawer>().filter()
            .with<Component::Transform2D>()
            .event(flecs::OnAdd)
            .each([](flecs::entity e) {
                e.add<Component::UIDrawerDirty>();
            });

        world.system<const Component::UIDrawer, const Component::Transform2D>("Build UIDrawer")
            .with<Component::UIDrawerDirty>()
            .kind(flecs::PreUpdate)
            .immediate()
            .run([](flecs::iter& it) {
                struct Pending {
                    flecs::entity e;
                    Component::UIDrawer drawer;
                };
                std::vector<Pending> batch;
                while (it.next()) {
                    auto drawers = it.field<const Component::UIDrawer>(0);
                    for (auto i : it) {
                        batch.push_back({it.entity(i), drawers[i]});
                    }
                }
                for (auto& item : batch) {
                    if (!item.e.is_alive() || !item.e.has<Component::UIDrawer>() || !item.e.has<Component::Transform2D>()) {
                        continue;
                    }
                    UIDrawerDetail::buildParts(item.e, item.drawer);
                    item.e.remove<Component::UIDrawerDirty>();
                }
            });

        world.observer<const Component::Transform2D, const Component::UIDrawer>()
            .event(flecs::OnRemove)
            .each([](flecs::entity e, const Component::Transform2D&, const Component::UIDrawer&) {
                if (auto* state = e.try_get_mut<Component::UIDrawerState>()) {
                    UIDrawerDetail::destroyParts(*state);
                }
                e.remove<Component::UIDrawerState>();
                e.remove<Component::UIDrawerDirty>();
            });

        // Runtime slide animation, exclusiveGroup coordination, Escape/scrim dismissal, and theme sync
        world.system<Component::UIDrawer, Component::UIDrawerState, const Component::InputState>("UIDrawer update")
            .run([](flecs::iter& it) {
                struct Row {
                    flecs::entity e;
                    Component::UIDrawer* d;
                    Component::UIDrawerState* s;
                };
                std::vector<Row> rows;
                const Component::InputState* inputPtr = nullptr;
                const float dt = std::clamp(it.delta_time(), 0.f, 0.1f);
                while (it.next()) {
                    auto drawers = it.field<Component::UIDrawer>(0);
                    auto states = it.field<Component::UIDrawerState>(1);
                    auto inputs = it.field<const Component::InputState>(2);
                    inputPtr = &inputs[0];
                    for (auto i : it) {
                        rows.push_back({it.entity(i), &drawers[i], &states[i]});
                    }
                }
                if (rows.empty() || !inputPtr) return;

                flecs::world w = it.world();
                const auto* th = UI::Style::tryGetTheme(w);
                const glm::vec2 vp = UIAnchorDetail::getViewportSize();
                const bool escPressed = inputPtr->wasKeyPressedThisFrame(Lu::KeyCode::keyEsc);

                // First pass: detect newly opened drawers and enforce exclusiveGroup
                for (auto& r : rows) {
                    if (r.d->open && !r.s->appliedOpen && !r.d->exclusiveGroup.empty()) {
                        for (auto& other : rows) {
                            if (other.e == r.e) continue;
                            if (other.d->exclusiveGroup == r.d->exclusiveGroup && !other.d->pinned && other.d->open) {
                                other.d->open = false;
                            }
                        }
                    }
                }

                // Second pass: handle dismissal, animation, theme, and layout
                for (auto& r : rows) {
                    auto& d = *r.d;
                    auto& s = *r.s;

                    if (d.open && !d.pinned && d.dismissOnEscape && escPressed) {
                        d.open = false;
                    }
                    if (d.open && !d.pinned && d.showScrim && s.scrimHit.is_alive()) {
                        if (s.scrimHit.has<Component::ClickBox2DClicked>()) {
                            d.open = false;
                        }
                    }

                    if (d.open != s.notifiedOpen) {
                        s.notifiedOpen = d.open;
                        if (d.onOpenChanged) d.onOpenChanged(r.e, d.open);
                    }
                    s.appliedOpen = d.open;

                    // Sync pin button state if changed in code
                    if (d.pinned != s.appliedPinned) {
                        s.appliedPinned = d.pinned;
                        if (s.pinBtn.is_alive()) {
                            if (auto* b = s.pinBtn.try_get_mut<Component::UIButton>()) b->selected = d.pinned;
                        }
                    }

                    // Live title/subtitle sync
                    if (d.title != s.appliedTitle && s.titleLabelLeaf.is_alive()) {
                        s.appliedTitle = d.title;
                        if (const auto* t = s.titleLabelLeaf.try_get<Component::Text2D>()) {
                            auto nextT = *t;
                            nextT.text = d.title;
                            s.titleLabelLeaf.set<Component::Text2D>(nextT);
                        }
                    }
                    if (d.subtitle != s.appliedSubtitle && s.subtitleLabelLeaf.is_alive()) {
                        s.appliedSubtitle = d.subtitle;
                        if (const auto* t = s.subtitleLabelLeaf.try_get<Component::Text2D>()) {
                            auto nextT = *t;
                            nextT.text = d.subtitle;
                            s.subtitleLabelLeaf.set<Component::Text2D>(nextT);
                        }
                    }

                    // Theme live sync
                    if (th && th->version != s.appliedThemeVersion) {
                        s.appliedThemeVersion = th->version;
                        Component::UISurface surf = d.glass ? th->panelGlass : th->windowFrame;
                        surf.cornerRadius = 6.f;
                        const glm::vec4 accent = (d.accentColor.a > 0.001f) ? d.accentColor : th->accent;
                        if (s.frameM.is_alive()) {
                            if (const auto* m = s.frameM.try_get<Component::Mesh2D>()) {
                                auto nextM = *m;
                                nextM.color = surf.fill;
                                nextM.params = UI::Style::encodeSurfaceParams(surf);
                                nextM.extra = surf.border;
                                s.frameM.set<Component::Mesh2D>(nextM);
                            }
                        }
                        if (s.accentStripM.is_alive()) {
                            if (const auto* m = s.accentStripM.try_get<Component::Mesh2D>()) {
                                auto nextM = *m;
                                nextM.color = accent;
                                s.accentStripM.set<Component::Mesh2D>(nextM);
                            }
                        }
                        if (s.titleLabelLeaf.is_alive()) {
                            if (const auto* t = s.titleLabelLeaf.try_get<Component::Text2D>()) {
                                auto nextT = *t;
                                nextT.color = th->textPrimary;
                                s.titleLabelLeaf.set<Component::Text2D>(nextT);
                            }
                        }
                    }

                    // Smooth slide transition
                    const float targetP = d.open ? 1.f : 0.f;
                    const float prevP = s.openProgress;
                    if (d.smoothTime <= 0.f) {
                        s.openProgress = targetP;
                    } else {
                        const float alpha = 1.f - std::exp(-dt / d.smoothTime);
                        s.openProgress += (targetP - s.openProgress) * alpha;
                        if (std::fabs(s.openProgress - targetP) < 0.002f) s.openProgress = targetP;
                    }

                    const bool vpChanged = (vp != s.appliedViewport);
                    if (vpChanged || std::fabs(s.openProgress - prevP) > 1e-4f) {
                        s.appliedViewport = vp;
                        UIDrawerDetail::syncLayout(d, s, vp);
                        r.e.set<Component::UIRect>({s.panelSize});
                    }
                }
            });
    }
};

} // namespace Module
} // namespace Lu
