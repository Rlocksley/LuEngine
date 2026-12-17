#pragma once

#include "UIButton.hpp"
#include "UIFocus.hpp"
#include "ClickBox2DModule.hpp"
#include "WorldRenderBridge.hpp"
#include "component/Transform2D.hpp"
#include "component/Transform2DGpu.hpp"
#include "component/Mesh2D.hpp"
#include "component/Text2D.hpp"
#include <algorithm>
#include <cmath>

namespace Lu {
namespace Module {

namespace UIButtonDetail {
    inline void destroyEntity(flecs::entity& e) {
        if (e.id() != 0 && e.is_alive()) e.destruct();
        e = flecs::entity{};
    }

    inline void destroyParts(Component::UIButtonState& s) {
        destroyEntity(s.glowTransform);   s.glowMesh = flecs::entity{};
        destroyEntity(s.bodyTransform);   s.bodyMesh = flecs::entity{};
        destroyEntity(s.iconTransform);   s.iconMesh = flecs::entity{};
        destroyEntity(s.hit);
        destroyEntity(s.textTransform);   s.textLeaf = flecs::entity{};
        destroyEntity(s.hotkeyTransform); s.hotkeyLeaf = flecs::entity{};
        destroyEntity(s.badgeTransform);  s.badgeLeaf = flecs::entity{};
    }

    inline Component::UIStateStyle resolveStateStyle(flecs::world w, const Component::UIButton& btn) {
        if (btn.customStyle) return btn.style;
        if (const auto* th = UI::Style::tryGetTheme(w)) {
            switch (btn.variant) {
                case Component::UIButtonVariant::Primary:   return th->buttonPrimary;
                case Component::UIButtonVariant::Secondary: return th->buttonSecondary;
                case Component::UIButtonVariant::Danger:    return th->buttonDanger;
                case Component::UIButtonVariant::Ghost:     return th->buttonGhost;
            }
        }
        return UI::Themes::ArcaneObsidian().buttonPrimary;
    }

    inline Component::UISurface shapeAdjustedSurface(Component::UISurface s, const Component::UIButton& btn) {
        if (btn.clickShape == Component::ClickShape::Circle) {
            s.shapeKind = UI::ShapeKind::RoundRect;
            s.cornerRadius = std::min(btn.size.x, btn.size.y) * 0.5f;
        } else if (btn.clickShape == Component::ClickShape::Hexagon) {
            s.shapeKind = UI::ShapeKind::Hexagon;
        }
        return s;
    }

    inline Component::UISurface targetSurface(const Component::UIStateStyle& st,
                                              const Component::UIButton& btn,
                                              const bool hovered, const bool focused) {
        Component::UISurface s;
        if (!btn.enabled)      s = st.disabled;
        else if (btn.pressed)  s = st.pressed;
        else if (btn.selected) s = st.selected;
        else if (hovered)      s = st.hover;
        else if (focused)      s = st.focused;
        else                   s = st.idle;
        return shapeAdjustedSurface(s, btn);
    }

    inline void triggerActivate(flecs::entity owner, Component::UIButton& button,
                                const Component::UIMouseModifiers mods) {
        if (!button.enabled) return;
        button.pressed = true;
        switch (button.mode) {
            case Component::UIButtonMode::Momentary: break;
            case Component::UIButtonMode::Toggle: button.selected = !button.selected; break;
            case Component::UIButtonMode::Hold:   button.selected = true; break;
            case Component::UIButtonMode::Radio:
                button.selected = true;
                if (button.radioGroup != 0) {
                    owner.world().each([&](flecs::entity other, Component::UIButton& candidate) {
                        if (other != owner && candidate.mode == Component::UIButtonMode::Radio &&
                            candidate.radioGroup == button.radioGroup) {
                            candidate.selected = false;
                        }
                    });
                }
                break;
        }
        if (button.onClickedWithModifiers) button.onClickedWithModifiers(owner, mods);
        if (button.onClicked) button.onClicked(owner);
    }

    // Strictly deferred-safe: computes all child transforms/meshes locally and never reads back newly created components.
    inline void buildParts(flecs::entity e, const Component::UIButton& button, Component::UIButtonState& state) {
        flecs::world w = e.world();
        const auto* theme = UI::Style::tryGetTheme(w);
        const bool styledMode = button.useStyle || (button.mesh.id() == 0 && button.meshPipeline.id() == 0);
        state.styledMode = styledMode;
        state.appliedThemeVersion = theme ? theme->version : 0u;
        state.lastEnabled = button.enabled;

        const Component::UIStateStyle st = resolveStateStyle(w, button);
        const Component::UISurface initSurf = targetSurface(st, button, false, e.has<Component::UIFocused>());
        state.currentSurface = initSurf;

        const flecs::entity mesh = UI::Style::resolveMesh(w, button.mesh);
        const flecs::entity bodyPipe = styledMode
            ? UI::Style::resolveSurfacePipeline(w, button.meshPipeline, initSurf.fill.a)
            : button.meshPipeline;
        const flecs::entity glowMesh = button.mesh2.id() != 0 ? button.mesh2 : (styledMode ? mesh : flecs::entity{});
        const flecs::entity glowPipe = button.meshPipeline2.id() != 0
            ? button.meshPipeline2
            : (styledMode ? UI::Style::resolveSoftPipeline(w, {}) : flecs::entity{});

        // Layer +0: soft back glow / shadow (Pass 2)
        if (glowMesh.id() != 0 && glowPipe.id() != 0) {
            const float margin = styledMode ? initSurf.glowMargin : 12.f;
            state.glowTransform = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({
                    .position = styledMode ? glm::vec2(-margin, -margin + initSurf.offsetY) : glm::vec2(0.f),
                    .positionZ = 0u,
                    .scale = button.size + glm::vec2(2.f * margin)
                })
                .add<Component::Transform2DGpu>();
            state.glowMesh = w.entity().set(flecs::Parent{state.glowTransform})
                .set(Component::Mesh2D{
                    .mesh = glowMesh,
                    .pipeline = glowPipe,
                    .color = styledMode ? initSurf.glow : button.mesh2Color,
                    .params = styledMode ? UI::Style::encodeSoftParams(initSurf) : button.mesh2Param,
                    .extra = styledMode ? UI::Style::encodeSoftExtra(initSurf) : glm::vec4(0.f)
                });
        }

        // Layer +1: body visual
        if (mesh.id() != 0 && bodyPipe.id() != 0) {
            state.bodyTransform = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({
                    .position = {0.f, styledMode ? initSurf.offsetY : 0.f},
                    .positionZ = 1u,
                    .scale = button.size
                })
                .add<Component::Transform2DGpu>();
            state.bodyMesh = w.entity().set(flecs::Parent{state.bodyTransform})
                .set(Component::Mesh2D{
                    .mesh = mesh,
                    .pipeline = bodyPipe,
                    .texture = button.texture,
                    .color = styledMode ? initSurf.fill : button.color,
                    .uvRect = button.uvRect,
                    .params = styledMode ? UI::Style::encodeSurfaceParams(initSurf) : button.meshParams,
                    .extra = (button.borderColor.a > 0.001f) ? button.borderColor
                           : (styledMode ? initSurf.border : glm::vec4(0.f))
                });
        }

        // Layer +2: optional icon (texture or SDF vector icon)
        const bool hasIcon = (button.iconTexture.id() != 0 || button.iconKind != UI::IconKind::None);
        if (hasIcon && mesh.id() != 0) {
            const flecs::entity iconPipe = UI::Style::resolveSurfacePipeline(w, {}, button.iconColor.a);
            if (iconPipe.id() != 0) {
                const glm::vec2 iconPos = button.text.empty()
                    ? (button.size - button.iconSize) * 0.5f
                    : glm::vec2(12.f, (button.size.y - button.iconSize.y) * 0.5f);
                state.iconTransform = w.entity().set(flecs::Parent{e})
                    .set<Component::Transform2D>({.position = iconPos, .positionZ = 2u, .scale = button.iconSize})
                    .add<Component::Transform2DGpu>();
                const glm::vec4 iparams = (button.iconTexture.id() != 0)
                    ? glm::vec4(0.f)
                    : UI::Style::encodeIconParams(button.iconKind);
                state.iconMesh = w.entity().set(flecs::Parent{state.iconTransform})
                    .set(Component::Mesh2D{
                        .mesh = mesh,
                        .pipeline = iconPipe,
                        .texture = button.iconTexture,
                        .color = button.iconColor,
                        .uvRect = button.iconUvRect,
                        .params = iparams
                    });
            }
        }
        state.appliedIconKind = button.iconKind;
        state.appliedIconTexture = button.iconTexture;
        state.appliedIconUvRect = button.iconUvRect;
        state.appliedIconColor = button.iconColor;
        state.appliedIconSize = button.iconSize;

        // Hit region
        state.hit = w.entity().set(flecs::Parent{e})
            .set<Component::ClickBox2D>({
                .size = button.size,
                .enabled = button.enabled,
                .shape = button.clickShape,
                .blockPointer = button.blockPointer,
                .passThroughHover = button.passThroughHover
            });

        const flecs::entity font = UI::Style::resolveFont(w, button.font);
        const flecs::entity fontPipe = UI::Style::resolveFontPipeline(w, button.fontPipeline);

        // Layer +3: main label
        if (!button.text.empty() && font.id() != 0 && fontPipe.id() != 0) {
            const float fsize = (button.fontSize > 0.f) ? button.fontSize : 16.f;
            const float lspace = (button.lineSpacing > 0.f) ? button.lineSpacing : 1.0f;
            Component::Transform2D tt = button.textTransform;
            if (styledMode && tt.position.x == 0.f && tt.position.y == 0.f && tt.positionZ == 0u) {
                const auto metrics = MeasureText(w, font, button.text, fsize, lspace, button.maxWidth);
                const float iconPad = hasIcon ? (button.iconSize.x * 0.5f + 6.f) : 0.f;
                float tx = button.size.x * 0.5f + iconPad;
                if (button.align == Lu::TextAlign::Left) tx = 14.f + (hasIcon ? button.iconSize.x + 8.f : 0.f);
                else if (button.align == Lu::TextAlign::Right) tx = button.size.x - 14.f;
                const float ty = std::max(2.f, (button.size.y - metrics.size.y) * 0.5f);
                tt.position = {tx, ty};
                tt.positionZ = 3u;
            }
            const glm::vec4 tcol = styledMode
                ? (button.enabled ? st.textColor : st.textDisabledColor)
                : button.textColor;

            state.textTransform = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>(tt)
                .add<Component::Transform2DGpu>();
            state.textLeaf = w.entity().set(flecs::Parent{state.textTransform})
                .set(Component::Text2D{
                    .text = button.text,
                    .font = font,
                    .pipeline = fontPipe,
                    .color = tcol,
                    .size = fsize,
                    .lineSpacing = lspace,
                    .align = button.align,
                    .maxWidth = button.maxWidth
                });
        }

        // Layer +3: optional hotkey (top-right)
        if (!button.hotkeyText.empty() && font.id() != 0 && fontPipe.id() != 0) {
            state.hotkeyTransform = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.position = {button.size.x - 6.f, 4.f}, .positionZ = 3u})
                .add<Component::Transform2DGpu>();
            state.hotkeyLeaf = w.entity().set(flecs::Parent{state.hotkeyTransform})
                .set(Component::Text2D{
                    .text = button.hotkeyText,
                    .font = font,
                    .pipeline = fontPipe,
                    .color = button.hotkeyColor,
                    .size = button.hotkeyFontSize,
                    .lineSpacing = 1.0f,
                    .align = Lu::TextAlign::Right
                });
        }

        // Layer +3: optional stack/count badge (bottom-right)
        if (!button.badgeText.empty() && font.id() != 0 && fontPipe.id() != 0) {
            state.badgeTransform = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({
                    .position = {button.size.x - 6.f, std::max(4.f, button.size.y - button.badgeFontSize - 5.f)},
                    .positionZ = 3u
                })
                .add<Component::Transform2DGpu>();
            state.badgeLeaf = w.entity().set(flecs::Parent{state.badgeTransform})
                .set(Component::Text2D{
                    .text = button.badgeText,
                    .font = font,
                    .pipeline = fontPipe,
                    .color = button.badgeColor,
                    .size = button.badgeFontSize,
                    .lineSpacing = 1.0f,
                    .align = Lu::TextAlign::Right
                });
        }

        e.set<Component::UIRect>({button.size});
    }

    // General zero-rebuild live icon synchronization (handles SDF iconKind, iconTexture, uvRect, color, size,
    // and dynamic None <-> icon transitions regardless of whether the button is mid-hover-transition).
    inline void syncIcon(flecs::world w, flecs::entity owner,
                         const Component::UIButton& btn, Component::UIButtonState& state) {
        const bool iconChanged =
            btn.iconKind != state.appliedIconKind ||
            btn.iconTexture != state.appliedIconTexture ||
            btn.iconUvRect != state.appliedIconUvRect ||
            btn.iconColor != state.appliedIconColor ||
            btn.iconSize != state.appliedIconSize;
        if (!iconChanged) return;

        state.appliedIconKind = btn.iconKind;
        state.appliedIconTexture = btn.iconTexture;
        state.appliedIconUvRect = btn.iconUvRect;
        state.appliedIconColor = btn.iconColor;
        state.appliedIconSize = btn.iconSize;

        const bool hasIcon = (btn.iconTexture.id() != 0 || btn.iconKind != UI::IconKind::None);
        if (!hasIcon) {
            destroyEntity(state.iconTransform);
            state.iconMesh = flecs::entity{};
            return;
        }

        const flecs::entity mesh = UI::Style::resolveMesh(w, btn.mesh);
        const flecs::entity iconPipe = UI::Style::resolveSurfacePipeline(w, {}, btn.iconColor.a);
        if (mesh.id() == 0 || iconPipe.id() == 0) return;

        const glm::vec2 iconPos = btn.text.empty()
            ? (btn.size - btn.iconSize) * 0.5f
            : glm::vec2(12.f, (btn.size.y - btn.iconSize.y) * 0.5f);
        const glm::vec4 iconParams = (btn.iconTexture.id() != 0)
            ? glm::vec4(0.f)
            : UI::Style::encodeIconParams(btn.iconKind);

        if (state.iconTransform.id() == 0 || !state.iconTransform.is_alive()) {
            state.iconTransform = w.entity().set(flecs::Parent{owner})
                .set<Component::Transform2D>({.position = iconPos, .positionZ = 2u, .scale = btn.iconSize})
                .add<Component::Transform2DGpu>();
            state.iconMesh = w.entity().set(flecs::Parent{state.iconTransform})
                .set(Component::Mesh2D{
                    .mesh = mesh,
                    .pipeline = iconPipe,
                    .texture = btn.iconTexture,
                    .color = btn.iconColor,
                    .uvRect = btn.iconUvRect,
                    .params = iconParams
                });
            return;
        }

        if (const auto* curT = state.iconTransform.try_get<Component::Transform2D>()) {
            if (curT->position != iconPos || curT->scale != btn.iconSize) {
                auto nextT = *curT;
                nextT.position = iconPos;
                nextT.scale = btn.iconSize;
                state.iconTransform.set<Component::Transform2D>(nextT);
            }
        }
        if (state.iconMesh.id() != 0 && state.iconMesh.is_alive()) {
            if (const auto* curM = state.iconMesh.try_get<Component::Mesh2D>()) {
                auto nextM = *curM;
                nextM.pipeline = iconPipe;
                nextM.texture = btn.iconTexture;
                nextM.color = btn.iconColor;
                nextM.uvRect = btn.iconUvRect;
                nextM.params = iconParams;
                state.iconMesh.set<Component::Mesh2D>(nextM);
            }
        }
    }
} // namespace UIButtonDetail

struct UIButton {
    explicit UIButton(flecs::world& world) {
        world.component<Component::UIButton>();
        world.component<Component::UIButtonState>();
        world.component<Component::UIButtonDirty>();

        world.observer<const Component::UIButton>()
            .with<Component::Transform2D>().filter()
            .event(flecs::OnSet)
            .each([](flecs::entity e, const Component::UIButton&) {
                e.add<Component::UIButtonDirty>();
            });

        world.observer()
            .with<Component::UIButton>().filter()
            .with<Component::Transform2D>()
            .event(flecs::OnAdd)
            .each([](flecs::entity e) {
                e.add<Component::UIButtonDirty>();
            });

        world.system<const Component::UIButton, const Component::Transform2D>("Build UIButton")
            .with<Component::UIButtonDirty>()
            .kind(flecs::PreUpdate)
            .immediate()
            .run([](flecs::iter& it) {
                struct Pending { flecs::entity e; Component::UIButton button; };
                std::vector<Pending> batch;
                while (it.next()) {
                    auto buttons = it.field<const Component::UIButton>(0);
                    for (size_t i = 0; i < it.count(); ++i) {
                        batch.push_back({it.entity(i), buttons[i]});
                    }
                }
                for (auto& item : batch) {
                    if (!item.e.is_alive()) continue;
                    // Rebuilding parts replaces state.hit (ClickBox2D), so any in-flight press
                    // would never receive ClickBox2DReleased; clear pressed before building visuals.
                    if (item.button.pressed) {
                        item.button.pressed = false;
                        if (auto* liveBtn = item.e.try_get_mut<Component::UIButton>()) {
                            liveBtn->pressed = false;
                        }
                    }
                    Component::UIButtonState state;
                    if (auto* prev = item.e.try_get_mut<Component::UIButtonState>()) {
                        UIButtonDetail::destroyParts(*prev);
                    }
                    UIButtonDetail::buildParts(item.e, item.button, state);
                    item.e.set<Component::UIButtonState>(state);
                    item.e.remove<Component::UIButtonDirty>();
                }
            });

        world.observer<const Component::Transform2D, const Component::UIButton>()
            .event(flecs::OnRemove)
            .each([](flecs::entity e, const Component::Transform2D&, const Component::UIButton&) {
                if (auto* state = e.try_get_mut<Component::UIButtonState>()) {
                    UIButtonDetail::destroyParts(*state);
                }
                e.remove<Component::UIButtonState>();
                e.remove<Component::UIButtonDirty>();
            });

        // Left click
        world.system<const Component::ClickBox2DClicked, Component::UIButton>("UIButton click")
            .term_at(1).up()
            .each([](flecs::entity box, const Component::ClickBox2DClicked&, Component::UIButton& button) {
                flecs::entity owner = box.parent();
                const auto* ctx = owner.world().try_get<Component::UIInputContext>();
                UIButtonDetail::triggerActivate(owner, button, ctx ? ctx->modifiers : Component::UIMouseModifiers{});
            });

        // Keyboard focus activation (Enter / Space)
        world.system<const Component::UIFocusActivated, Component::UIButton>("UIButton focus activate")
            .each([](flecs::entity owner, const Component::UIFocusActivated&, Component::UIButton& button) {
                const auto* ctx = owner.world().try_get<Component::UIInputContext>();
                UIButtonDetail::triggerActivate(owner, button, ctx ? ctx->modifiers : Component::UIMouseModifiers{});
                button.pressed = false;
            });

        // Right click
        world.system<const Component::ClickBox2DRightClicked, Component::UIButton>("UIButton right click")
            .term_at(1).up()
            .each([](flecs::entity box, const Component::ClickBox2DRightClicked&, Component::UIButton& button) {
                if (!button.enabled) return;
                flecs::entity owner = box.parent();
                const auto* ctx = owner.world().try_get<Component::UIInputContext>();
                if (button.onRightClicked) {
                    button.onRightClicked(owner, ctx ? ctx->modifiers : Component::UIMouseModifiers{});
                }
            });

        // Double click
        world.system<const Component::ClickBox2DDoubleClicked, Component::UIButton>("UIButton double click")
            .term_at(1).up()
            .each([](flecs::entity box, const Component::ClickBox2DDoubleClicked&, Component::UIButton& button) {
                if (!button.enabled) return;
                if (button.onDoubleClicked) button.onDoubleClicked(box.parent());
            });

        // Left release
        world.system<const Component::ClickBox2DReleased, Component::UIButton>("UIButton release")
            .term_at(1).up()
            .each([](flecs::entity box, const Component::ClickBox2DReleased&, Component::UIButton& button) {
                button.pressed = false;
                if (button.mode == Component::UIButtonMode::Hold) button.selected = false;
                if (button.onRelease) button.onRelease(box.parent());
            });

        // Hover events
        world.system<const Component::ClickBox2DHoveredEnter, Component::UIButton>("UIButton hover enter")
            .term_at(1).up()
            .each([](flecs::entity box, const Component::ClickBox2DHoveredEnter&, Component::UIButton& button) {
                if (auto* st = box.parent().try_get_mut<Component::UIButtonState>()) st->hovered = true;
                if (button.onHoverEnter) button.onHoverEnter(box.parent());
            });
        world.system<const Component::ClickBox2DHoveredExit, Component::UIButton>("UIButton hover exit")
            .term_at(1).up()
            .each([](flecs::entity box, const Component::ClickBox2DHoveredExit&, Component::UIButton& button) {
                if (auto* st = box.parent().try_get_mut<Component::UIButtonState>()) st->hovered = false;
                if (button.onHoverExit) button.onHoverExit(box.parent());
            });
        world.system<const Component::ClickBox2DHovered, Component::UIButton>("UIButton hover")
            .term_at(1).up()
            .each([](flecs::entity box, const Component::ClickBox2DHovered&, Component::UIButton& button) {
                if (button.onHover) button.onHover(box.parent());
            });

        // Zero-rebuild smooth UIStateStyle transitions + live theme & enabled sync
        world.system<const Component::UIButton, Component::UIButtonState>("UIButton Style Transition")
            .each([](flecs::iter& it, size_t row, const Component::UIButton& btn, Component::UIButtonState& state) {
                flecs::entity e = it.entity(row);
                flecs::world w = e.world();

                // Sync enabled flag to hit box without rebuilding
                if (btn.enabled != state.lastEnabled) {
                    state.lastEnabled = btn.enabled;
                    if (state.hit.id() != 0 && state.hit.is_alive()) {
                        if (auto* cb = state.hit.try_get_mut<Component::ClickBox2D>()) {
                            cb->enabled = btn.enabled;
                        }
                    }
                }

                // Always sync dynamic icon changes (SDF iconKind, texture, uvRect, color, size, None <-> icon)
                // BEFORE styledMode / surface-change early returns!
                UIButtonDetail::syncIcon(w, e, btn, state);

                if (!state.styledMode) return;

                const auto* theme = UI::Style::tryGetTheme(w);
                const uint32_t themeVer = theme ? theme->version : 0u;
                const Component::UIStateStyle st = UIButtonDetail::resolveStateStyle(w, btn);
                const Component::UISurface target = UIButtonDetail::targetSurface(
                    st, btn, state.hovered, e.has<Component::UIFocused>());

                const float dt = it.delta_time();
                const float alpha = (st.transitionTime <= 1e-4f || themeVer != state.appliedThemeVersion)
                    ? 1.f
                    : (1.f - std::exp(-dt / st.transitionTime));
                state.appliedThemeVersion = themeVer;

                const Component::UISurface next = UI::Style::lerpSurface(state.currentSurface, target, alpha);
                const bool changed =
                    glm::length(next.fill - state.currentSurface.fill) > 1e-4f ||
                    glm::length(next.border - state.currentSurface.border) > 1e-4f ||
                    glm::length(next.glow - state.currentSurface.glow) > 1e-4f ||
                    std::fabs(next.offsetY - state.currentSurface.offsetY) > 1e-3f ||
                    std::fabs(next.gradient - state.currentSurface.gradient) > 1e-4f ||
                    next.shapeKind != state.currentSurface.shapeKind;

                if (!changed) return;
                state.currentSurface = next;

                if (state.bodyTransform.id() != 0 && state.bodyTransform.is_alive()) {
                    if (auto* bt = state.bodyTransform.try_get_mut<Component::Transform2D>()) {
                        if (std::fabs(bt->position.y - next.offsetY) > 0.01f) {
                            bt->position.y = next.offsetY;
                        }
                    }
                }
                if (state.bodyMesh.id() != 0 && state.bodyMesh.is_alive()) {
                    if (auto* cur = state.bodyMesh.try_get_mut<Component::Mesh2D>()) {
                        cur->pipeline = UI::Style::resolveSurfacePipeline(w, btn.meshPipeline, next.fill.a);
                        cur->color = next.fill;
                        cur->params = UI::Style::encodeSurfaceParams(next);
                        cur->extra = (btn.borderColor.a > 0.001f) ? btn.borderColor : next.border;
                        state.bodyMesh.add<Component::Mesh2DGpuDirty>();
                    }
                }
                if (state.glowTransform.id() != 0 && state.glowTransform.is_alive()) {
                    const float m = next.glowMargin;
                    if (auto* gt = state.glowTransform.try_get_mut<Component::Transform2D>()) {
                        gt->position = glm::vec2(-m, -m + next.offsetY);
                        gt->positionZ = 0u;
                        gt->scale = btn.size + glm::vec2(2.f * m);
                    }
                }
                if (state.glowMesh.id() != 0 && state.glowMesh.is_alive()) {
                    if (auto* cur = state.glowMesh.try_get_mut<Component::Mesh2D>()) {
                        cur->color = next.glow;
                        cur->params = UI::Style::encodeSoftParams(next);
                        cur->extra = UI::Style::encodeSoftExtra(next);
                        state.glowMesh.add<Component::Mesh2DGpuDirty>();
                    }
                }
                if (state.textLeaf.id() != 0 && state.textLeaf.is_alive()) {
                    const glm::vec4 tc = btn.enabled ? st.textColor : st.textDisabledColor;
                    if (auto* cur = state.textLeaf.try_get_mut<Component::Text2D>()) {
                        if (cur->color != tc) {
                            cur->color = tc;
                            state.textLeaf.add<Component::Text2DGpuDirty>();
                        }
                    }
                }
            });
    }
};

} // namespace Module
} // namespace Lu
