#pragma once

#include "flecs.h"
#include "UITooltip.hpp"
#include "UITheme.hpp"
#include "UIAnchorModule.hpp"
#include "UILabel.hpp"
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

namespace Lu {
namespace Module {

namespace UITooltipDetail {
    inline flecs::entity findTooltipOwner(flecs::entity e) {
        while (e.is_valid()) {
            if (e.has<Component::UITooltip>()) return e;
            e = e.parent();
        }
        return flecs::entity{};
    }

    inline void hideCompare(Component::UITooltipHost& host) {
        if (host.compareRoot.id() != 0 && host.compareRoot.is_alive()) {
            host.compareRoot.destruct();
        }
        host.compareRoot = flecs::entity{};
        host.compareShadowT = flecs::entity{};
        host.compareBodyT = flecs::entity{};
        host.compareAccentBarT = flecs::entity{};
        host.compareContent = flecs::entity{};
        host.compareVisible = false;
    }

    inline void hideTooltip(Component::UITooltipHost& host) {
        hideCompare(host);
        if (host.root.id() != 0 && host.root.is_alive()) {
            host.root.destruct();
        }
        host.root = flecs::entity{};
        host.clip = flecs::entity{};
        host.shadowT = flecs::entity{};
        host.shadowM = flecs::entity{};
        host.bodyT = flecs::entity{};
        host.bodyM = flecs::entity{};
        host.accentBarT = flecs::entity{};
        host.accentBarM = flecs::entity{};
        host.content = flecs::entity{};
        host.activeTarget = flecs::entity{};
        host.isCustomContent = false;
    }

    inline glm::vec2 computeComparePos(const glm::vec2 primaryPos, const glm::vec2 primarySz, const glm::vec2 cmpSz) {
        const glm::vec2 vp = UIAnchorDetail::getViewportSize();
        const float gap = 8.f;
        float x = primaryPos.x - cmpSz.x - gap;
        if (x < 8.f) x = primaryPos.x + primarySz.x + gap;
        x = std::clamp(x, 8.f, std::max(8.f, vp.x - cmpSz.x - 8.f));
        const float y = std::clamp(primaryPos.y, 8.f, std::max(8.f, vp.y - cmpSz.y - 8.f));
        return glm::round(glm::vec2{x, y});
    }

    inline void spawnCompare(flecs::world w, Component::UITooltipHost& host,
                             const Component::UITooltip& tip, const glm::vec2 primaryPos) {
        hideCompare(host);
        if (!tip.createCompareContent) return;

        const auto* th = UI::Style::tryGetTheme(w);
        const flecs::entity quad = UI::Style::resolveMesh(w, {});
        const Component::UISurface surf = th ? th->tooltip : Component::UISurface{};
        const flecs::entity bodyPipe = UI::Style::resolveSurfacePipeline(w, {}, surf.fill.a);
        const flecs::entity softPipe = UI::Style::resolveSoftPipeline(w, {});
        const glm::vec4 accent = (tip.compareAccentColor.a > 0.001f)
            ? tip.compareAccentColor
            : (th ? th->warning : UI::srgb(0.92f, 0.72f, 0.24f, 1.f));

        const glm::vec2 cmpSz = (tip.compareSize.x > 0.f && tip.compareSize.y > 0.f)
            ? tip.compareSize : glm::vec2(240.f, 110.f);
        host.compareCardSize = cmpSz;
        host.compareVisible = true;
        const glm::vec2 pos = computeComparePos(primaryPos, host.cardSize, cmpSz);

        host.compareRoot = w.entity("UITooltipCompareRoot")
            .set<Component::Transform2D>({.position = pos, .positionZ = UI::Layer::Tooltip + 10u})
            .add<Component::Transform2DGpu>();

        auto cmpClip = w.entity().set(flecs::Parent{host.compareRoot})
            .set<Component::Clip2D>({.mode = Component::Clip2DMode::Unclipped});

        if (quad.id() != 0 && softPipe.id() != 0) {
            const float m = std::max(surf.glowMargin, 12.f);
            Component::UISurface sh = surf;
            sh.glowMargin = m;
            sh.glowSoftness = 12.f;
            if (sh.glow.a < 0.25f) sh.glow = UI::srgb(0.01f, 0.02f, 0.05f, 0.65f);
            host.compareShadowT = w.entity().set(flecs::Parent{cmpClip})
                .set<Component::Transform2D>({.position = glm::vec2(-m), .positionZ = 0u, .scale = cmpSz + glm::vec2(2.f * m)})
                .add<Component::Transform2DGpu>();
            w.entity().set(flecs::Parent{host.compareShadowT})
                .set(Component::Mesh2D{
                    .mesh = quad, .pipeline = softPipe, .color = sh.glow,
                    .params = UI::Style::encodeSoftParams(sh), .extra = UI::Style::encodeSoftExtra(sh, 4.f)
                });
        }
        if (quad.id() != 0 && bodyPipe.id() != 0) {
            host.compareBodyT = w.entity().set(flecs::Parent{cmpClip})
                .set<Component::Transform2D>({.positionZ = 1u, .scale = cmpSz})
                .add<Component::Transform2DGpu>();
            w.entity().set(flecs::Parent{host.compareBodyT})
                .set(Component::Mesh2D{
                    .mesh = quad, .pipeline = bodyPipe, .color = surf.fill,
                    .params = UI::Style::encodeSurfaceParams(surf), .extra = accent
                });
            host.compareAccentBarT = w.entity().set(flecs::Parent{cmpClip})
                .set<Component::Transform2D>({.position = {4.f, 1.f}, .positionZ = 2u, .scale = {std::max(0.f, cmpSz.x - 8.f), 2.5f}})
                .add<Component::Transform2DGpu>();
            w.entity().set(flecs::Parent{host.compareAccentBarT})
                .set(Component::Mesh2D{.mesh = quad, .pipeline = bodyPipe, .color = accent});
        }
        host.compareContent = w.entity().set(flecs::Parent{cmpClip})
            .set<Component::Transform2D>({.position = tip.padding, .positionZ = 3u})
            .add<Component::Transform2DGpu>();
        tip.createCompareContent(host.compareContent);
    }

    inline glm::vec2 computeClampedPos(const glm::vec2 cursor, const glm::vec2 cardSize) {
        const glm::vec2 vp = UIAnchorDetail::getViewportSize();
        glm::vec2 pos = cursor + glm::vec2(16.f, 18.f);
        if (pos.x + cardSize.x > vp.x - 10.f) pos.x = cursor.x - cardSize.x - 14.f;
        if (pos.y + cardSize.y > vp.y - 10.f) pos.y = cursor.y - cardSize.y - 14.f;
        pos.x = std::clamp(pos.x, 8.f, std::max(8.f, vp.x - cardSize.x - 8.f));
        pos.y = std::clamp(pos.y, 8.f, std::max(8.f, vp.y - cardSize.y - 8.f));
        return glm::round(pos);
    }

    inline void spawnTooltip(flecs::world w, Component::UITooltipHost& host,
                             flecs::entity target, const Component::UITooltip& tip,
                             const glm::vec2 cursor) {
        hideTooltip(host);

        const auto* th = UI::Style::tryGetTheme(w);
        const flecs::entity quad = UI::Style::resolveMesh(w, {});
        const flecs::entity font = UI::Style::resolveFont(w, {});
        const flecs::entity fontPipe = UI::Style::resolveFontPipeline(w, {});
        const Component::UISurface surf = th ? th->tooltip : Component::UISurface{};
        const flecs::entity bodyPipe = UI::Style::resolveSurfacePipeline(w, {}, surf.fill.a);
        const flecs::entity softPipe = UI::Style::resolveSoftPipeline(w, {});
        const glm::vec4 accent = (tip.accentColor.a > 0.001f)
            ? tip.accentColor : (th ? th->accent : UI::srgb(0.24f, 0.76f, 0.98f, 1.f));

        // Measure simple content or use customSize
        glm::vec2 cardSz{220.f, 64.f};
        float titleH = 0.f, subH = 0.f, bodyH = 0.f;
        const float maxTextW = std::max(80.f, tip.maxWidth - 2.f * tip.padding.x);

        if (tip.createContent) {
            host.isCustomContent = true;
            cardSz = (tip.customSize.x > 0.f && tip.customSize.y > 0.f)
                ? tip.customSize
                : glm::vec2(tip.maxWidth, 100.f);
        } else {
            host.isCustomContent = false;
            float maxW = 0.f;
            float totalH = tip.padding.y * 2.f;
            auto& am = Core::GetAssetManager();
            if (!tip.title.empty()) {
                const auto m = am.measureText(font, tip.title, 15.f, 1.15f, maxTextW);
                maxW = std::max(maxW, m.size.x);
                titleH = m.size.y;
                totalH += titleH;
            }
            if (!tip.subtitle.empty()) {
                const auto m = am.measureText(font, tip.subtitle, 12.f, 1.15f, maxTextW);
                maxW = std::max(maxW, m.size.x);
                subH = m.size.y;
                totalH += (titleH > 0.f ? 3.f : 0.f) + subH;
            }
            if (!tip.body.empty()) {
                const auto m = am.measureText(font, tip.body, 13.f, 1.25f, maxTextW);
                maxW = std::max(maxW, m.size.x);
                bodyH = m.size.y;
                totalH += ((titleH > 0.f || subH > 0.f) ? 8.f : 0.f) + bodyH;
            }
            cardSz = {std::clamp(maxW + tip.padding.x * 2.f, 120.f, tip.maxWidth), std::max(40.f, totalH)};
        }

        host.cardSize = cardSz;
        host.activeTarget = target;
        const glm::vec2 pos = computeClampedPos(cursor, cardSz);

        host.root = w.entity("UITooltipRoot")
            .set<Component::Transform2D>({.position = pos, .positionZ = UI::Layer::Tooltip})
            .add<Component::Transform2DGpu>();

        host.clip = w.entity().set(flecs::Parent{host.root})
            .set<Component::Clip2D>({.mode = Component::Clip2DMode::Unclipped});

        if (quad.id() != 0 && softPipe.id() != 0) {
            const float m = std::max(surf.glowMargin, 12.f);
            Component::UISurface sh = surf;
            sh.glowMargin = m;
            sh.glowSoftness = 12.f;
            if (sh.glow.a < 0.25f) sh.glow = UI::srgb(0.01f, 0.02f, 0.05f, 0.65f);
            host.shadowT = w.entity().set(flecs::Parent{host.clip})
                .set<Component::Transform2D>({.position = glm::vec2(-m), .positionZ = 0u, .scale = cardSz + glm::vec2(2.f * m)})
                .add<Component::Transform2DGpu>();
            host.shadowM = w.entity().set(flecs::Parent{host.shadowT})
                .set(Component::Mesh2D{
                    .mesh = quad, .pipeline = softPipe, .color = sh.glow,
                    .params = UI::Style::encodeSoftParams(sh), .extra = UI::Style::encodeSoftExtra(sh, 4.f)
                });
        }

        if (quad.id() != 0 && bodyPipe.id() != 0) {
            host.bodyT = w.entity().set(flecs::Parent{host.clip})
                .set<Component::Transform2D>({.positionZ = 1u, .scale = cardSz})
                .add<Component::Transform2DGpu>();
            host.bodyM = w.entity().set(flecs::Parent{host.bodyT})
                .set(Component::Mesh2D{
                    .mesh = quad, .pipeline = bodyPipe, .color = surf.fill,
                    .params = UI::Style::encodeSurfaceParams(surf), .extra = accent
                });

            // Thin top accent bar
            host.accentBarT = w.entity().set(flecs::Parent{host.clip})
                .set<Component::Transform2D>({.position = {4.f, 1.f}, .positionZ = 2u, .scale = {std::max(0.f, cardSz.x - 8.f), 2.5f}})
                .add<Component::Transform2DGpu>();
            host.accentBarM = w.entity().set(flecs::Parent{host.accentBarT})
                .set(Component::Mesh2D{.mesh = quad, .pipeline = bodyPipe, .color = accent});
        }

        host.content = w.entity().set(flecs::Parent{host.clip})
            .set<Component::Transform2D>({.position = tip.padding, .positionZ = 3u})
            .add<Component::Transform2DGpu>();

        if (tip.createContent) {
            tip.createContent(host.content);
        } else if (font.id() != 0 && fontPipe.id() != 0) {
            float y = 0.f;
            if (!tip.title.empty()) {
                auto tT = w.entity().set(flecs::Parent{host.content})
                    .set<Component::Transform2D>({.position = {0.f, y}, .positionZ = 1u})
                    .add<Component::Transform2DGpu>();
                w.entity().set(flecs::Parent{tT}).set(Component::Text2D{
                    .text = tip.title, .font = font, .pipeline = fontPipe,
                    .color = accent, .size = 15.f, .lineSpacing = 1.15f,
                    .align = Lu::TextAlign::Left, .maxWidth = maxTextW
                });
                y += titleH + 3.f;
            }
            if (!tip.subtitle.empty()) {
                auto sT = w.entity().set(flecs::Parent{host.content})
                    .set<Component::Transform2D>({.position = {0.f, y}, .positionZ = 1u})
                    .add<Component::Transform2DGpu>();
                w.entity().set(flecs::Parent{sT}).set(Component::Text2D{
                    .text = tip.subtitle, .font = font, .pipeline = fontPipe,
                    .color = th ? th->textMuted : UI::srgb(0.60f, 0.68f, 0.78f, 1.f),
                    .size = 12.f, .lineSpacing = 1.15f,
                    .align = Lu::TextAlign::Left, .maxWidth = maxTextW
                });
                y += subH + 6.f;
            }
            if (!tip.body.empty()) {
                auto bT = w.entity().set(flecs::Parent{host.content})
                    .set<Component::Transform2D>({.position = {0.f, y}, .positionZ = 1u})
                    .add<Component::Transform2DGpu>();
                w.entity().set(flecs::Parent{bT}).set(Component::Text2D{
                    .text = tip.body, .font = font, .pipeline = fontPipe,
                    .color = th ? th->textPrimary : UI::srgb(0.92f, 0.95f, 0.98f, 1.f),
                    .size = 13.f, .lineSpacing = 1.25f,
                    .align = Lu::TextAlign::Left, .maxWidth = maxTextW
                });
            }
        }
    }
} // namespace UITooltipDetail

struct UITooltip {
    explicit UITooltip(flecs::world& world) {
        world.component<Component::UITooltip>();
        world.component<Component::UITooltipHost>().add(flecs::Singleton);
        world.set<Component::UITooltipHost>({});

        world.system<const Component::InputState, const Component::UIInputContext, Component::UITooltipHost>("UITooltip Host Update")
            .each([](flecs::iter& it, size_t,
                     const Component::InputState& input,
                     const Component::UIInputContext& ctx,
                     Component::UITooltipHost& host) {
                flecs::world w = it.world();

                flecs::entity target;
                if (!ctx.suppressHover && ctx.topHoverEntity.id() != 0 && ctx.topHoverEntity.is_alive()) {
                    target = UITooltipDetail::findTooltipOwner(ctx.topHoverEntity);
                }

                if (target != host.hoveredTarget) {
                    host.hoveredTarget = target;
                    host.hoverTimer = 0.f;
                    if (host.activeTarget.id() != 0 && host.activeTarget != target) {
                        UITooltipDetail::hideTooltip(host);
                    }
                }

                if (target.id() == 0 || !target.is_alive()) {
                    if (host.activeTarget.id() != 0) UITooltipDetail::hideTooltip(host);
                    return;
                }

                const auto* tip = target.try_get<Component::UITooltip>();
                if (!tip) {
                    UITooltipDetail::hideTooltip(host);
                    return;
                }

                const glm::vec2 cursor = input.getCursorPosition();
                if (host.activeTarget != target) {
                    host.hoverTimer += it.delta_time();
                    if (host.hoverTimer >= tip->delay) {
                        UITooltipDetail::spawnTooltip(w, host, target, *tip, cursor);
                    }
                    return;
                }

                // Auto-resize custom content tooltip if content published a UIRect
                if (host.isCustomContent && tip->customSize.x <= 0.f && host.content.is_alive()) {
                    if (const auto* cr = host.content.try_get<Component::UIRect>()) {
                        if (cr->size.x > 0.f && cr->size.y > 0.f) {
                            const glm::vec2 targetSz = cr->size + tip->padding * 2.f;
                            if (std::fabs(targetSz.x - host.cardSize.x) > 1.f ||
                                std::fabs(targetSz.y - host.cardSize.y) > 1.f) {
                                host.cardSize = targetSz;
                                if (host.bodyT.is_alive()) {
                                    if (auto* t = host.bodyT.try_get_mut<Component::Transform2D>()) t->scale = targetSz;
                                }
                                if (host.shadowT.is_alive()) {
                                    if (auto* t = host.shadowT.try_get_mut<Component::Transform2D>()) t->scale = targetSz + glm::vec2(24.f);
                                }
                                if (host.accentBarT.is_alive()) {
                                    if (auto* t = host.accentBarT.try_get_mut<Component::Transform2D>()) t->scale.x = std::max(0.f, targetSz.x - 8.f);
                                }
                            }
                        }
                    }
                }

                // Follow cursor with screen-edge clamping
                glm::vec2 nextPos = UITooltipDetail::computeClampedPos(cursor, host.cardSize);
                if (host.root.is_alive()) {
                    if (auto* t = host.root.try_get_mut<Component::Transform2D>()) {
                        t->position = nextPos;
                    }
                }

                // Side-by-side comparison card when Shift or Alt is held
                const bool wantCompare = static_cast<bool>(tip->createCompareContent) &&
                                         (ctx.modifiers.shift || ctx.modifiers.alt);
                if (wantCompare && !host.compareVisible) {
                    UITooltipDetail::spawnCompare(w, host, *tip, nextPos);
                } else if (!wantCompare && host.compareVisible) {
                    UITooltipDetail::hideCompare(host);
                } else if (host.compareVisible && host.compareRoot.is_alive()) {
                    if (host.compareContent.is_alive()) {
                        if (const auto* cr = host.compareContent.try_get<Component::UIRect>()) {
                            if (cr->size.x > 0.f && cr->size.y > 0.f) {
                                const glm::vec2 targetSz = cr->size + tip->padding * 2.f;
                                if (std::fabs(targetSz.x - host.compareCardSize.x) > 1.f ||
                                    std::fabs(targetSz.y - host.compareCardSize.y) > 1.f) {
                                    host.compareCardSize = targetSz;
                                    if (host.compareBodyT.is_alive()) {
                                        if (auto* t = host.compareBodyT.try_get_mut<Component::Transform2D>()) t->scale = targetSz;
                                    }
                                    if (host.compareShadowT.is_alive()) {
                                        if (auto* t = host.compareShadowT.try_get_mut<Component::Transform2D>()) t->scale = targetSz + glm::vec2(24.f);
                                    }
                                    if (host.compareAccentBarT.is_alive()) {
                                        if (auto* t = host.compareAccentBarT.try_get_mut<Component::Transform2D>()) t->scale.x = std::max(0.f, targetSz.x - 8.f);
                                    }
                                }
                            }
                        }
                    }
                    if (auto* ct = host.compareRoot.try_get_mut<Component::Transform2D>()) {
                        ct->position = UITooltipDetail::computeComparePos(nextPos, host.cardSize, host.compareCardSize);
                    }
                }
            });
    }
};

} // namespace Module
} // namespace Lu
