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
#include <GLFW/glfw3.h>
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

    inline bool isDescendantOf(flecs::entity e, flecs::entity ancestor) {
        if (ancestor.id() == 0) return false;
        while (e.is_valid()) {
            if (e == ancestor) return true;
            e = e.parent();
        }
        return false;
    }

    inline int findOwningLockedLayerIndex(const Component::UITooltipHost& host, flecs::entity e) {
        for (int i = static_cast<int>(host.lockedStack.size()) - 1; i >= 0; --i) {
            if (isDescendantOf(e, host.lockedStack[static_cast<size_t>(i)].root)) {
                return i;
            }
        }
        return -1;
    }

    inline void destroyLayer(Component::UITooltipLayer& layer) {
        if (layer.root.id() != 0 && layer.root.is_alive()) {
            layer.root.destruct();
        }
        layer = Component::UITooltipLayer{};
    }

    inline void syncLegacyMirrors(Component::UITooltipHost& host) {
        host.root            = host.activeLayer.root;
        host.clip            = host.activeLayer.clip;
        host.shadowT         = host.activeLayer.shadowT;
        host.shadowM         = host.activeLayer.shadowM;
        host.bodyT           = host.activeLayer.bodyT;
        host.bodyM           = host.activeLayer.bodyM;
        host.accentBarT      = host.activeLayer.accentBarT;
        host.accentBarM      = host.activeLayer.accentBarM;
        host.content         = host.activeLayer.content;
        host.cardSize        = host.activeLayer.cardSize;
        host.isCustomContent = host.activeLayer.isCustomContent;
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

    inline void hideActiveTooltip(Component::UITooltipHost& host) {
        hideCompare(host);
        destroyLayer(host.activeLayer);
        host.activeTarget = flecs::entity{};
        syncLegacyMirrors(host);
    }

    inline void unwindLockedStackTo(Component::UITooltipHost& host, const size_t keepCount) {
        while (host.lockedStack.size() > keepCount) {
            destroyLayer(host.lockedStack.back());
            host.lockedStack.pop_back();
        }
    }

    inline void clearAllTooltips(Component::UITooltipHost& host) {
        hideActiveTooltip(host);
        unwindLockedStackTo(host, 0u);
        host.hoveredTarget = flecs::entity{};
        host.hoverTimer = 0.f;
        host.outsideLockedTimer = 0.f;
    }

    inline void hideTooltip(Component::UITooltipHost& host) {
        hideActiveTooltip(host);
    }

    inline bool pointInRect(const glm::vec2 p, const glm::vec2 pos, const glm::vec2 sz, const float pad = 0.f) {
        return p.x >= pos.x - pad && p.y >= pos.y - pad &&
               p.x <= pos.x + sz.x + pad && p.y <= pos.y + sz.y + pad;
    }

    inline bool isPointOverEntity(flecs::entity e, const glm::vec2 cursor, const float pad = 6.f) {
        if (e.id() == 0 || !e.is_alive()) return false;
        const auto* wt = e.try_get<Component::WorldTransform2D>();
        if (!wt) return false;
        glm::vec2 sz{0.f, 0.f};
        if (const auto* r = e.try_get<Component::UIRect>()) sz = r->size;
        else if (const auto* cb = e.try_get<Component::ClickBox2D>()) sz = cb->size;
        if (sz.x <= 0.f || sz.y <= 0.f) return false;
        return pointInRect(cursor, wt->position, sz * wt->scale, pad);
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

    inline glm::vec2 computeClampedPos(const glm::vec2 cursor, const glm::vec2 cardSize) {
        const glm::vec2 vp = UIAnchorDetail::getViewportSize();
        glm::vec2 pos = cursor + glm::vec2(16.f, 18.f);
        if (pos.x + cardSize.x > vp.x - 10.f) pos.x = cursor.x - cardSize.x - 14.f;
        if (pos.y + cardSize.y > vp.y - 10.f) pos.y = cursor.y - cardSize.y - 14.f;
        pos.x = std::clamp(pos.x, 8.f, std::max(8.f, vp.x - cardSize.x - 8.f));
        pos.y = std::clamp(pos.y, 8.f, std::max(8.f, vp.y - cardSize.y - 8.f));
        return glm::round(pos);
    }

    inline glm::vec2 computeNestedPos(const Component::UITooltipLayer& parentLayer,
                                      const glm::vec2 cursor,
                                      const glm::vec2 cardSize) {
        const glm::vec2 vp = UIAnchorDetail::getViewportSize();
        const float gap = 10.f;
        float x = parentLayer.cardPos.x + parentLayer.cardSize.x + gap;
        if (x + cardSize.x > vp.x - 10.f) {
            x = parentLayer.cardPos.x - cardSize.x - gap;
        }
        x = std::clamp(x, 8.f, std::max(8.f, vp.x - cardSize.x - 8.f));
        float y = std::clamp(cursor.y - 16.f, 8.f, std::max(8.f, vp.y - cardSize.y - 8.f));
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
        const glm::vec2 pos = computeComparePos(primaryPos, host.activeLayer.cardSize, cmpSz);
        const uint32_t baseZ = UI::Layer::Tooltip + host.activeLayer.depth * UI::Layer::TooltipStride + 10u;

        host.compareRoot = w.entity("UITooltipCompareRoot")
            .set<Component::Transform2D>({.position = pos, .positionZ = baseZ})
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

    inline void resizeLayerCard(Component::UITooltipLayer& layer, const glm::vec2 targetSz) {
        layer.cardSize = targetSz;
        if (layer.bodyT.is_alive()) {
            if (auto* t = layer.bodyT.try_get_mut<Component::Transform2D>()) t->scale = targetSz;
        }
        if (layer.shadowT.is_alive()) {
            if (auto* t = layer.shadowT.try_get_mut<Component::Transform2D>()) t->scale = targetSz + glm::vec2(24.f);
        }
        if (layer.accentBarT.is_alive()) {
            if (auto* t = layer.accentBarT.try_get_mut<Component::Transform2D>()) {
                t->scale.x = std::max(0.f, targetSz.x - 8.f);
            }
        }
        if (layer.lockIconT.is_alive()) {
            if (auto* t = layer.lockIconT.try_get_mut<Component::Transform2D>()) {
                t->position = {std::max(4.f, targetSz.x - 20.f), 7.f};
            }
        }
    }

    inline void spawnTooltip(flecs::world w, Component::UITooltipHost& host,
                             flecs::entity target, const Component::UITooltip& tip,
                             const glm::vec2 cursor,
                             const uint32_t depth = 0u,
                             const Component::UITooltipLayer* parentLayer = nullptr) {
        hideActiveTooltip(host);

        const auto* th = UI::Style::tryGetTheme(w);
        const flecs::entity quad = UI::Style::resolveMesh(w, {});
        const flecs::entity font = UI::Style::resolveFont(w, {});
        const flecs::entity fontPipe = UI::Style::resolveFontPipeline(w, {});
        const Component::UISurface surf = th ? th->tooltip : Component::UISurface{};
        const flecs::entity bodyPipe = UI::Style::resolveSurfacePipeline(w, {}, surf.fill.a);
        const flecs::entity softPipe = UI::Style::resolveSoftPipeline(w, {});
        const glm::vec4 accent = (tip.accentColor.a > 0.001f)
            ? tip.accentColor : (th ? th->accent : UI::srgb(0.24f, 0.76f, 0.98f, 1.f));

        glm::vec2 cardSz{220.f, 64.f};
        float titleH = 0.f, subH = 0.f, bodyH = 0.f;
        const float maxTextW = std::max(80.f, tip.maxWidth - 2.f * tip.padding.x);

        Component::UITooltipLayer layer{};
        layer.target = target;
        layer.depth = depth;
        layer.accentColor = accent;
        layer.lockDuration = tip.lockAfterSeconds;

        if (tip.createContent) {
            layer.isCustomContent = true;
            cardSz = (tip.customSize.x > 0.f && tip.customSize.y > 0.f)
                ? tip.customSize
                : glm::vec2(tip.maxWidth, 100.f);
        } else {
            layer.isCustomContent = false;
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
            cardSz = {std::clamp(maxW + tip.padding.x * 2.f + (tip.lockAfterSeconds > 0.f ? 14.f : 0.f), 120.f, tip.maxWidth),
                      std::max(40.f, totalH)};
        }

        layer.cardSize = cardSz;
        const glm::vec2 pos = parentLayer
            ? computeNestedPos(*parentLayer, cursor, cardSz)
            : computeClampedPos(cursor, cardSz);
        layer.cardPos = pos;

        const uint32_t layerZ = UI::Layer::Tooltip + depth * UI::Layer::TooltipStride;

        layer.root = w.entity()
            .set<Component::Transform2D>({.position = pos, .positionZ = layerZ})
            .add<Component::Transform2DGpu>();

        layer.clip = w.entity().set(flecs::Parent{layer.root})
            .set<Component::Clip2D>({.mode = Component::Clip2DMode::Unclipped});

        if (quad.id() != 0 && softPipe.id() != 0) {
            const float m = std::max(surf.glowMargin, 12.f);
            Component::UISurface sh = surf;
            sh.glowMargin = m;
            sh.glowSoftness = 12.f;
            if (sh.glow.a < 0.25f) sh.glow = UI::srgb(0.01f, 0.02f, 0.05f, 0.65f);
            layer.shadowT = w.entity().set(flecs::Parent{layer.clip})
                .set<Component::Transform2D>({.position = glm::vec2(-m), .positionZ = 0u, .scale = cardSz + glm::vec2(2.f * m)})
                .add<Component::Transform2DGpu>();
            layer.shadowM = w.entity().set(flecs::Parent{layer.shadowT})
                .set(Component::Mesh2D{
                    .mesh = quad, .pipeline = softPipe, .color = sh.glow,
                    .params = UI::Style::encodeSoftParams(sh), .extra = UI::Style::encodeSoftExtra(sh, 4.f)
                });
        }

        if (quad.id() != 0 && bodyPipe.id() != 0) {
            layer.bodyT = w.entity().set(flecs::Parent{layer.clip})
                .set<Component::Transform2D>({.positionZ = 1u, .scale = cardSz})
                .add<Component::Transform2DGpu>();
            layer.bodyM = w.entity().set(flecs::Parent{layer.bodyT})
                .set(Component::Mesh2D{
                    .mesh = quad, .pipeline = bodyPipe, .color = surf.fill,
                    .params = UI::Style::encodeSurfaceParams(surf), .extra = accent
                });

            // Thin top accent bar (dimmed slightly while unlocking if lockAfterSeconds > 0)
            const glm::vec4 baseBarColor = (tip.lockAfterSeconds > 0.f)
                ? glm::vec4(glm::vec3(accent) * 0.45f, 0.65f)
                : accent;
            layer.accentBarT = w.entity().set(flecs::Parent{layer.clip})
                .set<Component::Transform2D>({.position = {4.f, 1.f}, .positionZ = 2u, .scale = {std::max(0.f, cardSz.x - 8.f), 2.5f}})
                .add<Component::Transform2DGpu>();
            layer.accentBarM = w.entity().set(flecs::Parent{layer.accentBarT})
                .set(Component::Mesh2D{.mesh = quad, .pipeline = bodyPipe, .color = baseBarColor});

            // Animated lock-progress fill bar + lock icon (hidden until locking/locked)
            if (tip.lockAfterSeconds > 0.f || tip.allowMiddleClickLock) {
                layer.lockBarT = w.entity().set(flecs::Parent{layer.clip})
                    .set<Component::Transform2D>({.position = {4.f, 1.f}, .positionZ = 3u, .scale = {0.f, 2.5f}})
                    .add<Component::Transform2DGpu>();
                layer.lockBarM = w.entity().set(flecs::Parent{layer.lockBarT})
                    .set(Component::Mesh2D{.mesh = quad, .pipeline = bodyPipe, .color = accent});

                const flecs::entity iconPipe = UI::Style::resolveSurfacePipeline(w, {}, 0.5f);
                layer.lockIconT = w.entity().set(flecs::Parent{layer.clip})
                    .set<Component::Transform2D>({.position = {std::max(4.f, cardSz.x - 20.f), 7.f}, .positionZ = 4u, .scale = {0.f, 0.f}})
                    .add<Component::Transform2DGpu>();
                layer.lockIconM = w.entity().set(flecs::Parent{layer.lockIconT})
                    .set(Component::Mesh2D{
                        .mesh = quad, .pipeline = iconPipe, .color = accent,
                        .params = UI::Style::encodeIconParams(UI::IconKind::Lock, 2.0f)
                    });
            }
        }

        layer.content = w.entity().set(flecs::Parent{layer.clip})
            .set<Component::Transform2D>({.position = tip.padding, .positionZ = 5u})
            .add<Component::Transform2DGpu>();

        if (tip.createContent) {
            tip.createContent(layer.content);
        } else if (font.id() != 0 && fontPipe.id() != 0) {
            float y = 0.f;
            if (!tip.title.empty()) {
                auto tT = w.entity().set(flecs::Parent{layer.content})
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
                auto sT = w.entity().set(flecs::Parent{layer.content})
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
                auto bT = w.entity().set(flecs::Parent{layer.content})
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

        host.activeLayer = layer;
        host.activeTarget = target;
        syncLegacyMirrors(host);
    }

    inline void promoteActiveToLocked(Component::UITooltipHost& host) {
        if (host.activeLayer.root.id() == 0 || !host.activeLayer.root.is_alive()) return;
        host.activeLayer.locked = true;
        if (host.activeLayer.lockBarT.is_alive()) {
            if (auto* t = host.activeLayer.lockBarT.try_get_mut<Component::Transform2D>()) {
                t->scale = {std::max(0.f, host.activeLayer.cardSize.x - 8.f), 2.5f};
            }
        }
        if (host.activeLayer.lockIconT.is_alive()) {
            if (auto* t = host.activeLayer.lockIconT.try_get_mut<Component::Transform2D>()) {
                t->position = {std::max(4.f, host.activeLayer.cardSize.x - 20.f), 7.f};
                t->scale = {13.f, 13.f};
            }
        }
        hideCompare(host);
        host.lockedStack.push_back(host.activeLayer);
        host.activeLayer = Component::UITooltipLayer{};
        host.activeTarget = flecs::entity{};
        host.outsideLockedTimer = 0.f;
        syncLegacyMirrors(host);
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
                const float dt = std::clamp(it.delta_time(), 0.f, 0.1f);
                const glm::vec2 cursor = input.getCursorPosition();

                // Clean Escape dismissal of entire tooltip stack
                if (input.wasKeyPressedThisFrame(Lu::KeyCode::keyEsc)) {
                    if (!host.lockedStack.empty() || host.activeTarget.id() != 0) {
                        UITooltipDetail::clearAllTooltips(host);
                        return;
                    }
                }

                // Prune any locked layer whose root died
                for (size_t i = 0; i < host.lockedStack.size(); ++i) {
                    if (!host.lockedStack[i].root.is_alive()) {
                        UITooltipDetail::unwindLockedStackTo(host, i);
                        break;
                    }
                }

                // Auto-resize locked custom content layers if their content published a UIRect
                for (auto& layer : host.lockedStack) {
                    if (layer.isCustomContent && layer.content.is_alive()) {
                        if (const auto* cr = layer.content.try_get<Component::UIRect>()) {
                            if (cr->size.x > 0.f && cr->size.y > 0.f) {
                                glm::vec2 pad{14.f, 12.f};
                                if (layer.target.is_alive()) {
                                    if (const auto* tip = layer.target.try_get<Component::UITooltip>()) pad = tip->padding;
                                }
                                const glm::vec2 targetSz = cr->size + pad * 2.f;
                                if (std::fabs(targetSz.x - layer.cardSize.x) > 1.f ||
                                    std::fabs(targetSz.y - layer.cardSize.y) > 1.f) {
                                    UITooltipDetail::resizeLayerCard(layer, targetSz);
                                }
                            }
                        }
                    }
                }

                // Determine hovered tooltip target (never blocks or latches suppressHover)
                flecs::entity target{};
                if (!ctx.suppressHover && ctx.topHoverEntity.id() != 0 && ctx.topHoverEntity.is_alive()) {
                    target = UITooltipDetail::findTooltipOwner(ctx.topHoverEntity);
                }

                // Check if cursor is inside any locked tooltip card or the root locked trigger
                bool insideAnyLockedCard = false;
                for (const auto& layer : host.lockedStack) {
                    if (UITooltipDetail::pointInRect(cursor, layer.cardPos, layer.cardSize, 18.f)) {
                        insideAnyLockedCard = true;
                        break;
                    }
                }
                const bool insideRootTrigger = !host.lockedStack.empty() &&
                    UITooltipDetail::isPointOverEntity(host.lockedStack.front().target, cursor, 10.f);

                // Left click outside all locked cards unwinds the locked stack
                if (!host.lockedStack.empty() && input.wasMouseButtonPressedThisFrame(Lu::MouseButton::mouseLeft) && !insideAnyLockedCard) {
                    UITooltipDetail::unwindLockedStackTo(host, 0u);
                }

                // Check whether target belongs inside one of the locked layers
                int owningLockedIdx = -1;
                if (target.id() != 0) {
                    owningLockedIdx = UITooltipDetail::findOwningLockedLayerIndex(host, target);
                }

                // If hovering a locked layer's own trigger, keep stack intact and don't respawn duplicate
                bool isAlreadyLockedTarget = false;
                if (target.id() != 0) {
                    for (const auto& layer : host.lockedStack) {
                        if (layer.target == target) {
                            isAlreadyLockedTarget = true;
                            break;
                        }
                    }
                }

                if (!host.lockedStack.empty()) {
                    if (owningLockedIdx >= 0) {
                        // Hovering a keyword inside lockedStack[owningLockedIdx]: keep layers 0..owningLockedIdx
                        UITooltipDetail::unwindLockedStackTo(host, static_cast<size_t>(owningLockedIdx) + 1u);
                        host.outsideLockedTimer = 0.f;
                    } else if (insideAnyLockedCard || insideRootTrigger || isAlreadyLockedTarget) {
                        host.outsideLockedTimer = 0.f;
                        if (target.id() == 0 || isAlreadyLockedTarget) {
                            if (host.activeTarget.id() != 0) UITooltipDetail::hideActiveTooltip(host);
                            host.hoveredTarget = flecs::entity{};
                            host.hoverTimer = 0.f;
                            return;
                        }
                    } else if (target.id() != 0 && target != host.lockedStack.front().target) {
                        // Moved to a completely unrelated top-level tooltip trigger -> unwind locked stack immediately
                        UITooltipDetail::unwindLockedStackTo(host, 0u);
                    } else {
                        // Outside all locked cards and triggers -> short grace timer before unwinding
                        host.outsideLockedTimer += dt;
                        if (host.outsideLockedTimer >= host.outsideGraceSeconds) {
                            UITooltipDetail::unwindLockedStackTo(host, 0u);
                            host.outsideLockedTimer = 0.f;
                        } else {
                            if (host.activeTarget.id() != 0) UITooltipDetail::hideActiveTooltip(host);
                            return;
                        }
                    }
                }

                if (target != host.hoveredTarget) {
                    host.hoveredTarget = target;
                    host.hoverTimer = 0.f;
                    if (host.activeTarget.id() != 0 && host.activeTarget != target) {
                        UITooltipDetail::hideActiveTooltip(host);
                    }
                }

                if (target.id() == 0 || !target.is_alive()) {
                    if (host.activeTarget.id() != 0) UITooltipDetail::hideActiveTooltip(host);
                    return;
                }

                const auto* tip = target.try_get<Component::UITooltip>();
                if (!tip) {
                    UITooltipDetail::hideActiveTooltip(host);
                    return;
                }

                if (host.activeTarget != target) {
                    host.hoverTimer += dt;
                    const float effDelay = host.lockedStack.empty() ? tip->delay : std::min(tip->delay, 0.12f);
                    if (host.hoverTimer >= effDelay) {
                        const uint32_t depth = static_cast<uint32_t>(host.lockedStack.size());
                        const Component::UITooltipLayer* parentLayer = host.lockedStack.empty() ? nullptr : &host.lockedStack.back();
                        UITooltipDetail::spawnTooltip(w, host, target, *tip, cursor, depth, parentLayer);
                    }
                    return;
                }

                // Auto-resize active custom content tooltip if content published a UIRect
                if (host.activeLayer.isCustomContent && tip->customSize.x <= 0.f && host.activeLayer.content.is_alive()) {
                    if (const auto* cr = host.activeLayer.content.try_get<Component::UIRect>()) {
                        if (cr->size.x > 0.f && cr->size.y > 0.f) {
                            const glm::vec2 targetSz = cr->size + tip->padding * 2.f;
                            if (std::fabs(targetSz.x - host.activeLayer.cardSize.x) > 1.f ||
                                std::fabs(targetSz.y - host.activeLayer.cardSize.y) > 1.f) {
                                UITooltipDetail::resizeLayerCard(host.activeLayer, targetSz);
                                host.cardSize = targetSz;
                            }
                        }
                    }
                }

                // Lock progression (timer or middle-click)
                const bool midClickLock = tip->allowMiddleClickLock &&
                                          input.wasMouseButtonPressedThisFrame(Lu::MouseButton::mouseMiddle);
                if (tip->lockAfterSeconds > 0.f) {
                    host.activeLayer.lockTimer += dt;
                    const float frac = std::clamp(host.activeLayer.lockTimer / tip->lockAfterSeconds, 0.f, 1.f);
                    if (host.activeLayer.lockBarT.is_alive()) {
                        if (auto* t = host.activeLayer.lockBarT.try_get_mut<Component::Transform2D>()) {
                            t->scale = {std::max(0.f, host.activeLayer.cardSize.x - 8.f) * frac, 2.5f};
                        }
                    }
                }

                if (midClickLock || (tip->lockAfterSeconds > 0.f && host.activeLayer.lockTimer >= tip->lockAfterSeconds)) {
                    UITooltipDetail::promoteActiveToLocked(host);
                    return;
                }

                // Follow cursor (or stay anchored to parent locked card)
                glm::vec2 nextPos = host.lockedStack.empty()
                    ? UITooltipDetail::computeClampedPos(cursor, host.activeLayer.cardSize)
                    : UITooltipDetail::computeNestedPos(host.lockedStack.back(), cursor, host.activeLayer.cardSize);
                host.activeLayer.cardPos = nextPos;
                if (host.activeLayer.root.is_alive()) {
                    if (auto* t = host.activeLayer.root.try_get_mut<Component::Transform2D>()) {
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
                        ct->position = UITooltipDetail::computeComparePos(nextPos, host.activeLayer.cardSize, host.compareCardSize);
                    }
                }
            });
    }
};

} // namespace Module
} // namespace Lu
