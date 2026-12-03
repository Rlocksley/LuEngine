#pragma once

#include "flecs.h"
#include "UITooltip.hpp"
#include "UIPanel.hpp"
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

namespace UITooltipDetail {
    inline void destroyEntity(flecs::entity& e) {
        if (e.id() != 0 && e.is_alive()) e.destruct();
        e = flecs::entity{};
    }

    inline void destroyCard(Component::UITooltipHost::CardInstance& card) {
        destroyEntity(card.root);
        destroyEntity(card.compareRoot);
        card = Component::UITooltipHost::CardInstance{};
    }

    inline bool isDescendantOrSelf(flecs::entity cand, flecs::entity ancestor) {
        for (flecs::entity cur = cand; cur.is_valid(); cur = cur.parent()) {
            if (cur == ancestor) return true;
        }
        return false;
    }

    inline flecs::entity findTooltipTargetFromHover(flecs::entity hovered) {
        for (flecs::entity cur = hovered; cur.is_valid(); cur = cur.parent()) {
            if (const auto* tt = cur.try_get<Component::UITooltip>()) {
                if (tt->enabled) return cur;
            }
        }
        return flecs::entity{};
    }

    inline glm::vec2 measureSlotBounds(flecs::entity slot, glm::vec2 fallback) {
        if (slot.id() == 0 || !slot.is_alive()) return fallback;
        glm::vec2 sz{0.f, 0.f};
        if (const auto* r = slot.try_get<Component::UIRect>(); r && (r->size.x > 0.f || r->size.y > 0.f)) {
            sz = r->size;
        }
        slot.children([&](flecs::entity ch) {
            glm::vec2 pos{0.f, 0.f};
            if (const auto* t = ch.try_get<Component::Transform2D>()) pos = t->position;
            glm::vec2 cs{0.f, 0.f};
            if (const auto* r = ch.try_get<Component::UIRect>()) cs = r->size;
            else if (const auto* li = ch.try_get<Component::UILayoutItem>()) cs = li->size;
            sz = glm::max(sz, pos + cs);
        });
        return (sz.x > 4.f && sz.y > 4.f) ? sz : fallback;
    }

    inline glm::vec2 placeTooltip(const glm::vec2 cursor, const glm::vec2 cardSize) {
        const glm::vec2 screen = Core::getWindowSize();
        const float sw = screen.x > 0.f ? screen.x : 1920.f;
        const float sh = screen.y > 0.f ? screen.y : 1080.f;
        const float margin = 8.f;
        const glm::vec2 offset{16.f, 18.f};

        glm::vec2 pos = cursor + offset;
        if (pos.x + cardSize.x + margin > sw) {
            pos.x = cursor.x - cardSize.x - 14.f;
        }
        if (pos.y + cardSize.y + margin > sh) {
            pos.y = cursor.y - cardSize.y - 14.f;
        }
        pos.x = std::clamp(pos.x, margin, std::max(margin, sw - cardSize.x - margin));
        pos.y = std::clamp(pos.y, margin, std::max(margin, sh - cardSize.y - margin));
        return pos;
    }

    inline glm::vec2 placeCompareCard(const glm::vec2 mainPos, const glm::vec2 mainSize, const glm::vec2 cmpSize) {
        const glm::vec2 screen = Core::getWindowSize();
        const float sw = screen.x > 0.f ? screen.x : 1920.f;
        const float sh = screen.y > 0.f ? screen.y : 1080.f;
        const float gap = 8.f;
        const float margin = 8.f;

        float x = mainPos.x + mainSize.x + gap;
        if (x + cmpSize.x + margin > sw) {
            x = mainPos.x - cmpSize.x - gap;
        }
        x = std::clamp(x, margin, std::max(margin, sw - cmpSize.x - margin));
        const float y = std::clamp(mainPos.y, margin, std::max(margin, sh - cmpSize.y - margin));
        return {x, y};
    }

    inline void spawnCard(flecs::world w, flecs::entity target, const Component::UITooltip& tt,
                          const glm::vec2 cursor, const uint32_t layer,
                          Component::UITooltipHost::CardInstance& card) {
        destroyCard(card);
        const auto* th = UI::Style::tryGetTheme(w);
        const flecs::entity quad = UI::Style::resolveMesh(w, {});
        const flecs::entity crispPipe = UI::Style::resolveSurfacePipeline(w, {}, 1.0f);
        const flecs::entity font = UI::Style::resolveFont(w, {});
        const flecs::entity fontPipe = UI::Style::resolveFontPipeline(w, {});

        const glm::vec4 accent = tt.accentColor.a > 0.01f
            ? tt.accentColor : (th ? th->accent : glm::vec4(0.22f, 0.74f, 0.96f, 1.f));
        const float pad = 12.f;

        card.target = target;
        card.layer = layer;
        card.locked = false;
        card.lockProgress = 0.f;

        card.root = w.entity()
            .set<Component::Clip2D>({{0.f, 0.f}, {0.f, 0.f}, Component::Clip2DMode::Unclipped})
            .set<Component::Transform2D>({.position = cursor, .positionZ = layer})
            .add<Component::Transform2DGpu>();

        Component::UISurface surf = th ? th->tooltip : UI::Themes::ArcaneObsidian().tooltip;
        if (tt.accentColor.a > 0.01f) surf.border = tt.accentColor;

        glm::vec2 cardSize = tt.customSize;
        if (!tt.createContent) {
            // Simple text mode: exact measurement via FontPackage::measureText
            const float wrapW = std::max(100.f, tt.maxWidth - 2.f * pad);
            auto& am = Core::GetAssetManager();
            float maxTextW = 0.f;
            float y = pad + 3.f; // room for top lock bar

            struct LineInfo { std::string text; float size; glm::vec4 color; float y; };
            std::vector<LineInfo> lines;

            if (!tt.title.empty()) {
                const auto m = am.measureText(font, tt.title, tt.titleFontSize, 1.1f, wrapW);
                lines.push_back({tt.title, tt.titleFontSize, accent, y});
                maxTextW = std::max(maxTextW, m.size.x);
                y += m.size.y + 4.f;
            }
            if (!tt.subtitle.empty()) {
                const float subSz = std::max(11.f, tt.bodyFontSize - 1.f);
                const auto m = am.measureText(font, tt.subtitle, subSz, 1.1f, wrapW);
                lines.push_back({tt.subtitle, subSz, {0.62f, 0.70f, 0.80f, 1.f}, y});
                maxTextW = std::max(maxTextW, m.size.x);
                y += m.size.y + 6.f;
            }
            if (!tt.body.empty()) {
                const auto m = am.measureText(font, tt.body, tt.bodyFontSize, 1.15f, wrapW);
                lines.push_back({tt.body, tt.bodyFontSize, {0.88f, 0.92f, 0.96f, 1.f}, y});
                maxTextW = std::max(maxTextW, m.size.x);
                y += m.size.y;
            }

            cardSize = {std::max(140.f, std::min(tt.maxWidth, maxTextW + 2.f * pad)), std::max(44.f, y + pad)};

            card.panel = w.entity().set(flecs::Parent{card.root})
                .set<Component::Transform2D>({.positionZ = 0u})
                .add<Component::Transform2DGpu>()
                .set(Component::UIPanel{.size = cardSize, .surface = surf, .useThemePanel = false, .blockPointer = false});

            if (font.id() != 0 && fontPipe.id() != 0) {
                for (const auto& ln : lines) {
                    auto lT = w.entity().set(flecs::Parent{card.root})
                        .set<Component::Transform2D>({.position = {pad, ln.y}, .positionZ = 3u})
                        .add<Component::Transform2DGpu>();
                    w.entity().set(flecs::Parent{lT})
                        .set(Component::Text2D{
                            .text = ln.text, .font = font, .pipeline = fontPipe,
                            .color = ln.color, .size = ln.size, .lineSpacing = 1.12f,
                            .align = Lu::TextAlign::Left, .maxWidth = wrapW
                        });
                }
            }
        } else {
            // Rich generic mode
            if (cardSize.x <= 0.f || cardSize.y <= 0.f) cardSize = {260.f, 120.f};
            card.panel = w.entity().set(flecs::Parent{card.root})
                .set<Component::Transform2D>({.positionZ = 0u})
                .add<Component::Transform2DGpu>()
                .set(Component::UIPanel{.size = cardSize, .surface = surf, .useThemePanel = false, .blockPointer = false});

            card.contentSlot = w.entity().set(flecs::Parent{card.root})
                .set<Component::Transform2D>({.position = {pad, pad + 3.f}, .positionZ = 3u})
                .add<Component::Transform2DGpu>();
            tt.createContent(card.contentSlot);

            if (tt.customSize.x <= 0.f || tt.customSize.y <= 0.f) {
                const glm::vec2 measured = measureSlotBounds(card.contentSlot, cardSize - glm::vec2(2.f * pad));
                cardSize = measured + glm::vec2(2.f * pad, 2.f * pad + 3.f);
                if (auto* p = card.panel.try_get_mut<Component::UIPanel>()) {
                    p->size = cardSize;
                    card.panel.set<Component::UIPanel>(*p);
                }
            }
        }

        // Top SDF lock-progress bar (visible when lockAfterSeconds > 0)
        if (quad.id() != 0 && crispPipe.id() != 0 && tt.lockAfterSeconds > 0.f) {
            card.lockBarTransform = w.entity().set(flecs::Parent{card.root})
                .set<Component::Transform2D>({.position = {4.f, 2.f}, .positionZ = 6u, .scale = {0.f, 3.f}})
                .add<Component::Transform2DGpu>();
            card.lockBarMesh = w.entity().set(flecs::Parent{card.lockBarTransform})
                .set(Component::Mesh2D{.mesh = quad, .pipeline = crispPipe, .color = accent,
                                       .params = glm::vec4(1.5f, 0.f, 0.f, 0.f)});
        }

        card.size = cardSize;
        card.pos = placeTooltip(cursor, cardSize);
        auto rt = card.root.get<Component::Transform2D>();
        rt.position = card.pos;
        card.root.set<Component::Transform2D>(rt);
    }

    inline void syncCompareCard(flecs::world w, const Component::UITooltip& tt,
                                Component::UITooltipHost::CardInstance& card, const bool wantCompare) {
        if (!wantCompare || !tt.createCompareContent) {
            if (card.compareActive) {
                destroyEntity(card.compareRoot);
                card.comparePanel = flecs::entity{};
                card.compareSlot = flecs::entity{};
                card.compareActive = false;
            }
            return;
        }
        if (card.compareActive && card.compareRoot.is_alive()) {
            const glm::vec2 cmpPos = placeCompareCard(card.pos, card.size, card.compareSize);
            auto t = card.compareRoot.get<Component::Transform2D>();
            if (std::fabs(t.position.x - cmpPos.x) > 0.5f || std::fabs(t.position.y - cmpPos.y) > 0.5f) {
                t.position = cmpPos;
                card.compareRoot.set<Component::Transform2D>(t);
            }
            return;
        }

        const auto* th = UI::Style::tryGetTheme(w);
        const float pad = 12.f;
        glm::vec2 cmpSize = (tt.compareSize.x > 0.f && tt.compareSize.y > 0.f) ? tt.compareSize : glm::vec2(240.f, 120.f);

        card.compareRoot = w.entity()
            .set<Component::Clip2D>({{0.f, 0.f}, {0.f, 0.f}, Component::Clip2DMode::Unclipped})
            .set<Component::Transform2D>({.position = placeCompareCard(card.pos, card.size, cmpSize), .positionZ = card.layer})
            .add<Component::Transform2DGpu>();

        const Component::UISurface surf = th ? th->tooltip : UI::Themes::ArcaneObsidian().tooltip;
        card.comparePanel = w.entity().set(flecs::Parent{card.compareRoot})
            .set<Component::Transform2D>({.positionZ = 0u})
            .add<Component::Transform2DGpu>()
            .set(Component::UIPanel{.size = cmpSize, .surface = surf, .useThemePanel = false, .blockPointer = false});

        card.compareSlot = w.entity().set(flecs::Parent{card.compareRoot})
            .set<Component::Transform2D>({.position = {pad, pad}, .positionZ = 3u})
            .add<Component::Transform2DGpu>();
        tt.createCompareContent(card.compareSlot);

        if (tt.compareSize.x <= 0.f || tt.compareSize.y <= 0.f) {
            const glm::vec2 m = measureSlotBounds(card.compareSlot, cmpSize - glm::vec2(2.f * pad));
            cmpSize = m + glm::vec2(2.f * pad);
            if (auto* p = card.comparePanel.try_get_mut<Component::UIPanel>()) {
                p->size = cmpSize;
                card.comparePanel.set<Component::UIPanel>(*p);
            }
        }
        card.compareSize = cmpSize;
        card.compareActive = true;
        auto t = card.compareRoot.get<Component::Transform2D>();
        t.position = placeCompareCard(card.pos, card.size, cmpSize);
        card.compareRoot.set<Component::Transform2D>(t);
    }

    inline void promoteCardToLocked(flecs::world w, Component::UITooltipHost& host) {
        auto card = host.floating;
        host.floating = Component::UITooltipHost::CardInstance{};
        host.hasFloating = false;
        card.locked = true;
        card.lockProgress = 1.f;
        card.outsideGrace = 0.f;

        // Enable pointer blocking on the locked card's backdrop so user can move cursor inside to inspect nested tooltips
        if (card.panel.id() != 0 && card.panel.is_alive()) {
            if (auto* p = card.panel.try_get_mut<Component::UIPanel>()) {
                const auto* th = UI::Style::tryGetTheme(w);
                p->blockPointer = true;
                p->surface.border = th ? th->accent : glm::vec4(0.22f, 0.74f, 0.96f, 1.f);
                p->surface.borderWidth = 2.f;
                card.panel.set<Component::UIPanel>(*p);
            }
        }

        // Fill lock bar completely and spawn small lock icon in top-right corner
        if (card.lockBarTransform.id() != 0 && card.lockBarTransform.is_alive()) {
            auto t = card.lockBarTransform.get<Component::Transform2D>();
            t.scale.x = std::max(0.f, card.size.x - 8.f);
            card.lockBarTransform.set<Component::Transform2D>(t);
        }
        const flecs::entity quad = UI::Style::resolveMesh(w, {});
        const flecs::entity iconPipe = UI::Style::resolveSurfacePipeline(w, {}, 0.9f);
        if (quad.id() != 0 && iconPipe.id() != 0 && card.root.is_alive()) {
            const auto* th = UI::Style::tryGetTheme(w);
            card.lockIconTransform = w.entity().set(flecs::Parent{card.root})
                .set<Component::Transform2D>({.position = {card.size.x - 18.f, 6.f}, .positionZ = 8u, .scale = {12.f, 12.f}})
                .add<Component::Transform2DGpu>();
            w.entity().set(flecs::Parent{card.lockIconTransform})
                .set(Component::Mesh2D{
                    .mesh = quad, .pipeline = iconPipe,
                    .color = th ? th->accent : glm::vec4(0.22f, 0.74f, 0.96f, 1.f),
                    .params = glm::vec4(0.f, 1.8f, 0.f, static_cast<float>(UI::ShapeKind::Lock) * 4.f)
                });
        }

        host.lockedStack.push_back(card);
    }

    inline bool isPointInRect(const glm::vec2 pt, const glm::vec2 pos, const glm::vec2 size, const float pad = 10.f) {
        return pt.x >= pos.x - pad && pt.y >= pos.y - pad &&
               pt.x <= pos.x + size.x + pad && pt.y <= pos.y + size.y + pad;
    }
} // namespace UITooltipDetail

struct UITooltip {
    explicit UITooltip(flecs::world& world) {
        world.component<Component::UITooltip>();
        world.component<Component::UITooltipHost>().add(flecs::Singleton);
        world.set<Component::UITooltipHost>({});
        world.import<ClickBox2D>();

        world.system<Component::UITooltipHost, const Component::UIInputContext, const Component::InputState>("UITooltipHost update")
            .each([](flecs::iter& it, size_t, Component::UITooltipHost& host,
                     const Component::UIInputContext& ictx, const Component::InputState& input) {
                flecs::world w = it.world();
                const float dt = std::clamp(it.delta_time(), 0.f, 0.1f);
                const glm::vec2 mouse = input.getCursorPosition();

                // Escape clears all locked tooltips
                if (input.wasKeyPressedThisFrame(KeyCode::keyEsc)) {
                    for (auto& c : host.lockedStack) UITooltipDetail::destroyCard(c);
                    host.lockedStack.clear();
                    if (host.hasFloating) {
                        UITooltipDetail::destroyCard(host.floating);
                        host.hasFloating = false;
                    }
                    return;
                }

                // Prune locked stack from top down when cursor leaves card + target
                while (!host.lockedStack.empty()) {
                    auto& top = host.lockedStack.back();
                    if (!top.root.is_alive() || (top.target.id() != 0 && !top.target.is_alive())) {
                        UITooltipDetail::destroyCard(top);
                        host.lockedStack.pop_back();
                        continue;
                    }
                    const bool insideCard = UITooltipDetail::isPointInRect(mouse, top.pos, top.size, 14.f);
                    const bool hoveringTarget = (ictx.topHoverEntity.id() != 0 &&
                        (UITooltipDetail::isDescendantOrSelf(ictx.topHoverEntity, top.target) ||
                         UITooltipDetail::isDescendantOrSelf(ictx.topHoverEntity, top.root)));
                    const bool hasFloatingChild = host.hasFloating &&
                        UITooltipDetail::isDescendantOrSelf(host.floating.target, top.root);

                    if (insideCard || hoveringTarget || hasFloatingChild) {
                        top.outsideGrace = 0.f;
                        break;
                    }
                    top.outsideGrace += dt;
                    if (top.outsideGrace > 0.25f || input.wasMouseButtonPressedThisFrame(MouseButton::mouseLeft)) {
                        UITooltipDetail::destroyCard(top);
                        host.lockedStack.pop_back();
                    } else {
                        break;
                    }
                }

                // Suppress floating tooltips while dragging
                flecs::entity target = ictx.suppressHover
                    ? flecs::entity{}
                    : UITooltipDetail::findTooltipTargetFromHover(ictx.topHoverEntity);

                // Don't re-spawn a floating tooltip for a target that's already locked in the stack
                if (target.id() != 0) {
                    for (const auto& lc : host.lockedStack) {
                        if (lc.target == target) {
                            target = flecs::entity{};
                            break;
                        }
                    }
                }

                if (target != host.hoveredTarget) {
                    host.hoveredTarget = target;
                    host.hoverElapsed = 0.f;
                    if (host.hasFloating) {
                        UITooltipDetail::destroyCard(host.floating);
                        host.hasFloating = false;
                    }
                }

                if (target.id() == 0 || !target.is_alive()) return;
                const auto* tt = target.try_get<Component::UITooltip>();
                if (!tt || !tt->enabled) {
                    if (host.hasFloating) {
                        UITooltipDetail::destroyCard(host.floating);
                        host.hasFloating = false;
                    }
                    return;
                }

                host.hoverElapsed += dt;
                if (!host.hasFloating && host.hoverElapsed >= tt->delay) {
                    const uint32_t layer = UI::Layer::Tooltip +
                        static_cast<uint32_t>(host.lockedStack.size()) * UI::Layer::TooltipStride;
                    UITooltipDetail::spawnCard(w, target, *tt, mouse, layer, host.floating);
                    host.hasFloating = true;
                }

                if (host.hasFloating && host.floating.root.is_alive()) {
                    // Follow cursor smoothly (stay still if lock progress is advancing so user sees lock bar clearly)
                    if (tt->lockAfterSeconds <= 0.f) {
                        host.floating.pos = UITooltipDetail::placeTooltip(mouse, host.floating.size);
                        auto rt = host.floating.root.get<Component::Transform2D>();
                        rt.position = host.floating.pos;
                        host.floating.root.set<Component::Transform2D>(rt);
                    }

                    // Dynamic size refresh for rich UIStack content that settled after frame 1
                    if (tt->createContent && (tt->customSize.x <= 0.f || tt->customSize.y <= 0.f) &&
                        host.floating.contentSlot.is_alive()) {
                        const glm::vec2 m = UITooltipDetail::measureSlotBounds(host.floating.contentSlot, host.floating.size - glm::vec2(24.f, 27.f));
                        const glm::vec2 want = m + glm::vec2(24.f, 27.f);
                        if (std::fabs(want.x - host.floating.size.x) > 1.f || std::fabs(want.y - host.floating.size.y) > 1.f) {
                            host.floating.size = want;
                            if (auto* p = host.floating.panel.try_get_mut<Component::UIPanel>()) {
                                p->size = want;
                                host.floating.panel.set<Component::UIPanel>(*p);
                            }
                            host.floating.pos = UITooltipDetail::placeTooltip(mouse, host.floating.size);
                            auto rt = host.floating.root.get<Component::Transform2D>();
                            rt.position = host.floating.pos;
                            host.floating.root.set<Component::Transform2D>(rt);
                        }
                    }

                    // Side-by-side comparison card on Shift or Alt
                    const bool wantCompare = input.isShiftDown() || input.isAltDown();
                    UITooltipDetail::syncCompareCard(w, *tt, host.floating, wantCompare);

                    // Timed or Middle-click locking (Civ6 / CK3)
                    bool shouldLock = false;
                    if (tt->allowMiddleClickLock && input.wasMouseButtonPressedThisFrame(MouseButton::mouseMiddle)) {
                        shouldLock = true;
                    }
                    if (tt->lockAfterSeconds > 0.f) {
                        host.floating.lockProgress = std::min(1.f, (host.hoverElapsed - tt->delay) / tt->lockAfterSeconds);
                        if (host.floating.lockBarTransform.id() != 0 && host.floating.lockBarTransform.is_alive()) {
                            auto bt = host.floating.lockBarTransform.get<Component::Transform2D>();
                            bt.scale.x = std::max(0.f, (host.floating.size.x - 8.f) * host.floating.lockProgress);
                            host.floating.lockBarTransform.set<Component::Transform2D>(bt);
                        }
                        if (host.floating.lockProgress >= 1.f) shouldLock = true;
                    }
                    if (shouldLock) {
                        UITooltipDetail::promoteCardToLocked(w, host);
                    }
                }
            });
    }
};

} // namespace Module
} // namespace Lu
