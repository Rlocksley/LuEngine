#pragma once

#include "flecs.h"
#include "UILabel.hpp"
#include "WorldRenderBridge.hpp"
#include "component/Transform2D.hpp"
#include "component/Transform2DGpu.hpp"
#include "component/Mesh2D.hpp"
#include "component/Text2D.hpp"
#include <algorithm>
#include <cmath>

namespace Lu {
namespace Module {

namespace UILabelDetail {
    inline void destroyEntity(flecs::entity& e) {
        if (e.id() != 0 && e.is_alive()) e.destruct();
        e = flecs::entity{};
    }

    inline void destroyParts(Component::UILabelState& s) {
        destroyEntity(s.iconTransform);   s.iconMesh = flecs::entity{};
        destroyEntity(s.shadowTransform); s.shadowLeaf = flecs::entity{};
        destroyEntity(s.textTransform);   s.textLeaf = flecs::entity{};
    }

    inline glm::vec4 resolveColor(flecs::world w, const Component::UILabel& lbl) {
        if (lbl.color.a > 0.001f) return lbl.color;
        if (const auto* theme = UI::Style::tryGetTheme(w)) return theme->textPrimary;
        return {0.93f, 0.96f, 0.99f, 1.f};
    }

    inline float resolveEffectiveMaxWidth(flecs::entity e, const Component::UILabel& lbl, const bool hasIcon) {
        float w = lbl.maxWidth;
        if (!lbl.fitParentWidth && w <= 0.f) return 0.f;

        float accumX = 0.f;
        if (const auto* tr = e.try_get<Component::Transform2D>()) accumX += std::max(0.f, tr->position.x);
        if (hasIcon) accumX += lbl.iconSize.x + lbl.iconSpacing;

        for (flecs::entity p = e.parent(); p.is_valid(); p = p.parent()) {
            if (const auto* pr = p.try_get<Component::UIRect>(); pr && pr->size.x > 0.f) {
                const float avail = std::max(24.f, pr->size.x - accumX - lbl.fitRightPadding);
                if (lbl.fitParentWidth) {
                    w = avail;
                } else if (w > 0.f) {
                    w = std::min(w, avail);
                }
                break;
            }
            if (const auto* pt = p.try_get<Component::Transform2D>()) {
                accumX += std::max(0.f, pt->position.x);
            }
        }
        return w;
    }

    inline Core::TextMetrics computeMetrics(const flecs::entity font, const Component::UILabel& lbl,
                                            const float effectiveMaxWidth, const bool hasIcon) {
        auto metrics = font.is_valid()
            ? MeasureText(font.world(), font, lbl.text, lbl.fontSize, lbl.lineSpacing, effectiveMaxWidth)
            : Core::GetCurrentBridge().fontMetrics.measureText(0, lbl.text, lbl.fontSize, lbl.lineSpacing, effectiveMaxWidth);
        if (hasIcon) {
            metrics.size.x += lbl.iconSize.x + (lbl.text.empty() ? 0.f : lbl.iconSpacing);
            metrics.size.y = std::max(metrics.size.y, lbl.iconSize.y);
        }
        return metrics;
    }

    // Strictly deferred-safe: computes all transforms and metrics locally before issuing .set(...) once.
    inline void buildParts(flecs::entity e, const Component::UILabel& lbl, Component::UILabelState& state) {
        flecs::world w = e.world();
        const auto* theme = UI::Style::tryGetTheme(w);
        const flecs::entity font = UI::Style::resolveFont(w, lbl.font);
        const flecs::entity fontPipe = UI::Style::resolveFontPipeline(w, lbl.fontPipeline);
        const glm::vec4 resolvedCol = resolveColor(w, lbl);
        const bool hasIcon = (lbl.iconTexture.id() != 0 || lbl.iconKind != UI::IconKind::None);
        const float effMaxWidth = resolveEffectiveMaxWidth(e, lbl, hasIcon);

        const auto metrics = MeasureText(w, font, lbl.text, lbl.fontSize, lbl.lineSpacing, effMaxWidth);

        float textOffsetX = 0.f;
        if (hasIcon) {
            const flecs::entity mesh = UI::Style::resolveMesh(w, lbl.mesh);
            const glm::vec4 iconCol = (lbl.iconColor.a > 0.001f) ? lbl.iconColor : resolvedCol;
            const flecs::entity iconPipe = UI::Style::resolveSurfacePipeline(w, lbl.meshPipeline, iconCol.a);
            if (mesh.id() != 0 && iconPipe.id() != 0) {
                const float iconY = std::max(0.f, (metrics.lineHeight - lbl.iconSize.y) * 0.5f);
                state.iconTransform = w.entity().set(flecs::Parent{e})
                    .set<Component::Transform2D>({.position = {0.f, iconY}, .positionZ = 2u, .scale = lbl.iconSize})
                    .add<Component::Transform2DGpu>();
                const glm::vec4 iparams = (lbl.iconTexture.id() != 0)
                    ? glm::vec4(0.f)
                    : glm::vec4(0.f, 2.2f, 0.f, static_cast<float>(lbl.iconKind) * 4.f);
                state.iconMesh = w.entity().set(flecs::Parent{state.iconTransform})
                    .set(Component::Mesh2D{
                        .mesh = mesh,
                        .pipeline = iconPipe,
                        .texture = lbl.iconTexture,
                        .color = iconCol,
                        .uvRect = lbl.iconUvRect,
                        .params = iparams
                    });
                textOffsetX = lbl.iconSize.x + lbl.iconSpacing;
            }
        }

        if (font.id() != 0 && fontPipe.id() != 0) {
            if (lbl.dropShadow) {
                const float shadowScale = std::clamp(lbl.fontSize / 16.f, 0.5f, 1.f);
                const glm::vec2 scaledOffset = lbl.shadowOffset * shadowScale;
                glm::vec4 scaledShadowCol = lbl.shadowColor;
                scaledShadowCol.a *= shadowScale;
                state.shadowTransform = w.entity().set(flecs::Parent{e})
                    .set<Component::Transform2D>({
                        .position = {textOffsetX + scaledOffset.x, scaledOffset.y},
                        .positionZ = 2u
                    })
                    .add<Component::Transform2DGpu>();
                state.shadowLeaf = w.entity().set(flecs::Parent{state.shadowTransform})
                    .set(Component::Text2D{
                        .text = lbl.text,
                        .font = font,
                        .pipeline = fontPipe,
                        .color = scaledShadowCol,
                        .size = lbl.fontSize,
                        .lineSpacing = lbl.lineSpacing,
                        .align = lbl.align,
                        .maxWidth = effMaxWidth
                    });
            }

            state.textTransform = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.position = {textOffsetX, 0.f}, .positionZ = 3u})
                .add<Component::Transform2DGpu>();
            state.textLeaf = w.entity().set(flecs::Parent{state.textTransform})
                .set(Component::Text2D{
                    .text = lbl.text,
                    .font = font,
                    .pipeline = fontPipe,
                    .color = resolvedCol,
                    .size = lbl.fontSize,
                    .lineSpacing = lbl.lineSpacing,
                    .align = lbl.align,
                    .maxWidth = effMaxWidth
                });
        }

        state.appliedText = lbl.text;
        state.appliedColor = resolvedCol;
        state.appliedFontSize = lbl.fontSize;
        state.appliedMaxWidth = effMaxWidth;
        state.appliedThemeVersion = theme ? theme->version : 0u;

        const auto measured = computeMetrics(font, lbl, effMaxWidth, hasIcon);
        state.measuredWithFont = measured.fontLoaded;
        e.set<Component::UIRect>({measured.size});
    }
} // namespace UILabelDetail

struct UILabel {
    explicit UILabel(flecs::world& world) {
        world.component<Component::UILabel>();
        world.component<Component::UILabelState>();
        world.component<Component::UILabelDirty>();

        world.observer<const Component::UILabel>()
            .with<Component::Transform2D>().filter()
            .event(flecs::OnSet)
            .each([](flecs::entity e, const Component::UILabel&) {
                e.add<Component::UILabelDirty>();
            });

        world.observer()
            .with<Component::UILabel>().filter()
            .with<Component::Transform2D>()
            .event(flecs::OnAdd)
            .each([](flecs::entity e) {
                e.add<Component::UILabelDirty>();
            });

        world.system<const Component::UILabel, const Component::Transform2D>("Build UILabel")
            .with<Component::UILabelDirty>()
            .kind(flecs::PreUpdate)
            .immediate()
            .run([](flecs::iter& it) {
                struct Pending { flecs::entity e; Component::UILabel lbl; };
                std::vector<Pending> batch;
                while (it.next()) {
                    auto labels = it.field<const Component::UILabel>(0);
                    for (size_t i = 0; i < it.count(); ++i) {
                        batch.push_back({it.entity(i), labels[i]});
                    }
                }
                for (auto& item : batch) {
                    if (!item.e.is_alive()) continue;
                    Component::UILabelState state;
                    if (auto* prev = item.e.try_get_mut<Component::UILabelState>()) {
                        UILabelDetail::destroyParts(*prev);
                    }
                    UILabelDetail::buildParts(item.e, item.lbl, state);
                    item.e.set<Component::UILabelState>(state);
                    item.e.remove<Component::UILabelDirty>();
                }
            });

        world.observer<const Component::Transform2D, const Component::UILabel>()
            .event(flecs::OnRemove)
            .each([](flecs::entity e, const Component::Transform2D&, const Component::UILabel&) {
                if (auto* state = e.try_get_mut<Component::UILabelState>()) {
                    UILabelDetail::destroyParts(*state);
                }
                e.remove<Component::UILabelState>();
                e.remove<Component::UILabelDirty>();
            });

        // Zero-rebuild live mutation & theme-refresh system: mutating UILabel::text/color/fontSize/maxWidth
        // directly updates only the cached Text2D/Mesh2D leaves and UIRect without tearing down child entities.
        world.system<const Component::UILabel, Component::UILabelState>("UILabel Live Sync")
            .each([](flecs::entity e, const Component::UILabel& lbl, Component::UILabelState& state) {
                flecs::world w = e.world();
                const auto* theme = UI::Style::tryGetTheme(w);
                const uint32_t themeVer = theme ? theme->version : 0u;
                const glm::vec4 resolvedCol = UILabelDetail::resolveColor(w, lbl);
                const bool hasIcon = (lbl.iconTexture.id() != 0 || lbl.iconKind != UI::IconKind::None);
                const float effMaxWidth = UILabelDetail::resolveEffectiveMaxWidth(e, lbl, hasIcon);

                const bool textChanged = (lbl.text != state.appliedText) ||
                                         (std::fabs(lbl.fontSize - state.appliedFontSize) > 0.01f) ||
                                         (std::fabs(effMaxWidth - state.appliedMaxWidth) > 0.5f);
                const bool colorChanged = (resolvedCol != state.appliedColor) ||
                                          (themeVer != state.appliedThemeVersion);
                const bool needsFontRemeasure = !state.measuredWithFont;
                if (!textChanged && !colorChanged && !needsFontRemeasure) return;

                if (textChanged || colorChanged) {
                    if (state.textLeaf.id() != 0 && state.textLeaf.is_alive()) {
                        if (const auto* cur = state.textLeaf.try_get<Component::Text2D>()) {
                            Component::Text2D next = *cur;
                            next.text = lbl.text;
                            next.color = resolvedCol;
                            next.size = lbl.fontSize;
                            next.maxWidth = effMaxWidth;
                            state.textLeaf.set<Component::Text2D>(next);
                        }
                    }
                    if (textChanged && state.shadowLeaf.id() != 0 && state.shadowLeaf.is_alive()) {
                        if (const auto* cur = state.shadowLeaf.try_get<Component::Text2D>()) {
                            Component::Text2D next = *cur;
                            next.text = lbl.text;
                            next.size = lbl.fontSize;
                            next.maxWidth = effMaxWidth;
                            state.shadowLeaf.set<Component::Text2D>(next);
                        }
                    }
                    if (colorChanged && lbl.iconColor.a <= 0.001f && state.iconMesh.id() != 0 && state.iconMesh.is_alive()) {
                        if (const auto* cur = state.iconMesh.try_get<Component::Mesh2D>()) {
                            Component::Mesh2D next = *cur;
                            next.color = resolvedCol;
                            state.iconMesh.set<Component::Mesh2D>(next);
                        }
                    }
                }

                if (textChanged || needsFontRemeasure) {
                    const flecs::entity font = UI::Style::resolveFont(w, lbl.font);
                    const auto measured = UILabelDetail::computeMetrics(font, lbl, effMaxWidth, hasIcon);
                    if (textChanged || measured.fontLoaded) {
                        state.measuredWithFont = measured.fontLoaded;
                        e.set<Component::UIRect>({measured.size});
                    }
                }

                state.appliedText = lbl.text;
                state.appliedColor = resolvedCol;
                state.appliedFontSize = lbl.fontSize;
                state.appliedMaxWidth = effMaxWidth;
                state.appliedThemeVersion = themeVer;
            });
    }
};

} // namespace Module
} // namespace Lu
