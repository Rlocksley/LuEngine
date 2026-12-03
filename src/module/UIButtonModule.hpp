#pragma once

#include "UIButton.hpp"
#include "UIAnchor.hpp"
#include "UIFocus.hpp"
#include "ClickBox2DModule.hpp"
#include "AssetManager.hpp"
#include "component/Transform2D.hpp"
#include "component/Transform2DGpu.hpp"
#include "component/Mesh2D.hpp"
#include "component/Text2D.hpp"
#include "component/InputState.hpp"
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

    inline const Component::UIStateStyle& resolveStateStyle(flecs::world w, const Component::UIButton& btn,
                                                            Component::UIStateStyle& fallbackBuf) {
        if (btn.customStyle) return btn.style;
        if (const auto* theme = UI::Style::tryGetTheme(w)) return theme->buttonPrimary;
        fallbackBuf = UI::Themes::ArcaneObsidian().buttonPrimary;
        return fallbackBuf;
    }

    inline Component::UISurface targetSurface(const Component::UIStateStyle& st,
                                              const Component::UIButton& btn,
                                              const bool hovered, const bool focused) {
        if (!btn.enabled) return st.disabled;
        if (btn.pressed)  return st.pressed;
        if (btn.selected) return st.selected;
        if (hovered)      return st.hover;
        if (focused)      return st.focused;
        return st.idle;
    }

    inline void applySurfaceToLeaves(Component::UIButtonState& state, const Component::UIButton& btn,
                                     const Component::UISurface& s) {
        if (state.bodyTransform.id() != 0 && state.bodyTransform.is_alive()) {
            auto bt = state.bodyTransform.get<Component::Transform2D>();
            if (std::fabs(bt.position.y - s.offsetY) > 0.01f) {
                bt.position.y = s.offsetY;
                state.bodyTransform.set<Component::Transform2D>(bt);
            }
        }
        if (state.bodyMesh.id() != 0 && state.bodyMesh.is_alive()) {
            auto m = state.bodyMesh.get<Component::Mesh2D>();
            m.color = s.fill;
            m.params = UI::Style::encodeSurfaceParams(s);
            m.extra = (btn.borderColor.a > 0.001f) ? btn.borderColor : s.border;
            state.bodyMesh.set<Component::Mesh2D>(m);
        }
        if (state.glowTransform.id() != 0 && state.glowTransform.is_alive()) {
            const float margin = s.glowMargin;
            auto gt = state.glowTransform.get<Component::Transform2D>();
            gt.position = glm::vec2(-margin, -margin + s.offsetY);
            gt.scale = btn.size + glm::vec2(2.f * margin);
            state.glowTransform.set<Component::Transform2D>(gt);
        }
        if (state.glowMesh.id() != 0 && state.glowMesh.is_alive()) {
            auto gm = state.glowMesh.get<Component::Mesh2D>();
            gm.color = s.glow;
            gm.params = UI::Style::encodeSoftParams(s);
            gm.extra = UI::Style::encodeSoftExtra(s);
            state.glowMesh.set<Component::Mesh2D>(gm);
        }
    }

    inline void buildParts(flecs::entity e, const Component::UIButton& button, Component::UIButtonState& state) {
        flecs::world w = e.world();
        const bool styledMode = button.useStyle || (button.mesh.id() == 0 && button.meshPipeline.id() == 0);
        state.styledMode = styledMode;

        Component::UIStateStyle fallbackStyle{};
        const Component::UIStateStyle& st = resolveStateStyle(w, button, fallbackStyle);
        const Component::UISurface initSurf = targetSurface(st, button, false, false);
        state.currentSurface = initSurf;
        state.hasAppliedSurface = true;

        const flecs::entity mesh = UI::Style::resolveMesh(w, button.mesh);
        const flecs::entity bodyPipe = styledMode
            ? UI::Style::resolveSurfacePipeline(w, button.meshPipeline, initSurf.fill.a)
            : button.meshPipeline;
        const flecs::entity glowMesh = button.mesh2.id() != 0 ? button.mesh2 : (styledMode ? mesh : flecs::entity{});
        const flecs::entity glowPipe = button.meshPipeline2.id() != 0
            ? button.meshPipeline2
            : (styledMode ? UI::Style::resolveSoftPipeline(w, {}) : flecs::entity{});

        // Layer +0: soft back glow / shadow
        if (glowMesh.id() != 0 && glowPipe.id() != 0) {
            const float margin = styledMode ? initSurf.glowMargin : 12.f;
            state.glowTransform = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({
                    .position = styledMode ? glm::vec2(-margin) : glm::vec2(0.f),
                    .positionZ = 0u,
                    .scale = button.size + glm::vec2(2.f * margin)})
                .add<Component::Transform2DGpu>();
            state.glowMesh = w.entity().set(flecs::Parent{state.glowTransform})
                .set(Component::Mesh2D{
                    .mesh = glowMesh, .pipeline = glowPipe,
                    .color = styledMode ? initSurf.glow : button.mesh2Color,
                    .params = styledMode ? UI::Style::encodeSoftParams(initSurf) : button.mesh2Param,
                    .extra = styledMode ? UI::Style::encodeSoftExtra(initSurf) : glm::vec4(0.f)
                });
        }

        // Layer +1: body visual
        if (mesh.id() != 0 && bodyPipe.id() != 0) {
            state.bodyTransform = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.position = {0.f, styledMode ? initSurf.offsetY : 0.f},
                                              .positionZ = 1u, .scale = button.size})
                .add<Component::Transform2DGpu>();
            state.bodyMesh = w.entity().set(flecs::Parent{state.bodyTransform})
                .set(Component::Mesh2D{
                    .mesh = mesh, .pipeline = bodyPipe, .texture = button.texture,
                    .color = styledMode ? initSurf.fill : button.color,
                    .uvRect = button.uvRect,
                    .params = styledMode ? UI::Style::encodeSurfaceParams(initSurf) : button.meshParams,
                    .extra = (button.borderColor.a > 0.001f) ? button.borderColor
                           : (styledMode ? initSurf.border : glm::vec4(0.f))
                });
        }

        // Layer +2: optional icon
        const bool hasIcon = (button.iconTexture.id() != 0 || button.iconKind != 0u);
        if (hasIcon && mesh.id() != 0) {
            const flecs::entity iconPipe = UI::Style::resolveSurfacePipeline(w, {}, button.iconColor.a);
            if (iconPipe.id() != 0) {
                const glm::vec2 iconPos = button.text.empty()
                    ? (button.size - button.iconSize) * 0.5f
                    : glm::vec2(12.f, (button.size.y - button.iconSize.y) * 0.5f);
                state.iconTransform = w.entity().set(flecs::Parent{e})
                    .set<Component::Transform2D>({.position = iconPos, .positionZ = 2u, .scale = button.iconSize})
                    .add<Component::Transform2DGpu>();
                const glm::vec4 iparams = button.iconTexture.id() != 0
                    ? glm::vec4(0.f)
                    : glm::vec4(0.f, 2.2f, 0.f, static_cast<float>(button.iconKind) * 4.f);
                state.iconMesh = w.entity().set(flecs::Parent{state.iconTransform})
                    .set(Component::Mesh2D{
                        .mesh = mesh, .pipeline = iconPipe, .texture = button.iconTexture,
                        .color = button.iconColor, .uvRect = button.iconUvRect, .params = iparams
                    });
            }
        }

        // Hit box
        state.hit = w.entity().set(flecs::Parent{e})
            .set<Component::ClickBox2D>({
                .size = button.size, .enabled = button.enabled,
                .blockPointer = true, .shape = button.clickShape
            });

        const flecs::entity font = UI::Style::resolveFont(w, button.font);
        const flecs::entity fontPipe = UI::Style::resolveFontPipeline(w, button.fontPipeline);
        const float fontSize = button.fontSize > 0.f ? button.fontSize : 18.f;
        const float lineSpacing = button.lineSpacing > 0.f ? button.lineSpacing : 1.0f;

        // Layer +2/+3: primary label
        if (!button.text.empty() && font.id() != 0 && fontPipe.id() != 0) {
            Component::Transform2D tt = button.textTransform;
            if (tt.position.x == 0.f && tt.position.y == 0.f && tt.positionZ == 0u) {
                const auto metrics = Core::GetAssetManager().measureText(font, button.text, fontSize, lineSpacing, button.maxWidth);
                const float x = (button.align == Lu::TextAlign::Center) ? (button.size.x * 0.5f)
                              : (button.align == Lu::TextAlign::Right)  ? (button.size.x - 12.f) : 12.f;
                const float y = std::max(0.f, (button.size.y - metrics.size.y) * 0.5f);
                tt.position = {x, y};
                tt.positionZ = 3u;
            }
            const glm::vec4 tc = styledMode
                ? (button.enabled ? st.textColor : st.textDisabledColor)
                : button.textColor;
            state.textTransform = w.entity().set(flecs::Parent{e})
                .set(tt).add<Component::Transform2DGpu>();
            state.textLeaf = w.entity().set(flecs::Parent{state.textTransform})
                .set(Component::Text2D{
                    .text = button.text, .font = font, .pipeline = fontPipe,
                    .color = tc, .size = fontSize,
                    .lineSpacing = lineSpacing, .align = button.align, .maxWidth = button.maxWidth
                });
        }

        // Layer +3: top-right hotkey text (WoW / PoE action bars)
        if (!button.hotkeyText.empty() && font.id() != 0 && fontPipe.id() != 0) {
            state.hotkeyTransform = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.position = {button.size.x - 4.f, 3.f}, .positionZ = 3u})
                .add<Component::Transform2DGpu>();
            state.hotkeyLeaf = w.entity().set(flecs::Parent{state.hotkeyTransform})
                .set(Component::Text2D{
                    .text = button.hotkeyText, .font = font, .pipeline = fontPipe,
                    .color = button.badgeColor, .size = std::max(11.f, fontSize * 0.68f),
                    .lineSpacing = 1.f, .align = Lu::TextAlign::Right
                });
        }

        // Layer +3: bottom-right stack/count badge
        if (!button.badgeText.empty() && font.id() != 0 && fontPipe.id() != 0) {
            const float bSize = std::max(12.f, fontSize * 0.72f);
            state.badgeTransform = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.position = {button.size.x - 4.f, button.size.y - bSize - 2.f}, .positionZ = 3u})
                .add<Component::Transform2DGpu>();
            state.badgeLeaf = w.entity().set(flecs::Parent{state.badgeTransform})
                .set(Component::Text2D{
                    .text = button.badgeText, .font = font, .pipeline = fontPipe,
                    .color = button.badgeColor, .size = bSize,
                    .lineSpacing = 1.f, .align = Lu::TextAlign::Right
                });
        }

        state.appliedText = button.text;
        state.appliedBadge = button.badgeText;
        state.appliedHotkey = button.hotkeyText;
        e.set<Component::UIRect>({button.size});
    }

    inline void triggerActivation(flecs::entity owner, Component::UIButton& button, const Component::UIMouseModifiers mods) {
        if (!button.enabled) return;
        switch (button.mode) {
            case Component::UIButtonMode::Momentary: break;
            case Component::UIButtonMode::Toggle: button.selected = !button.selected; break;
            case Component::UIButtonMode::Hold: button.selected = true; break;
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
        if (button.onClicked) button.onClicked(owner);
        if (button.onClickedEx) button.onClickedEx(owner, mods);
    }
} // namespace UIButtonDetail

struct UIButton {
    explicit UIButton(flecs::world& world) {
        world.component<Component::UIButton>();
        world.component<Component::UIButtonState>();
        world.import<ClickBox2D>();

        // Non-destructive rebuild on OnSet: destroys only UIButtonState's owned children.
        world.observer<const Component::UIButton>()
            .with<Component::Transform2D>().filter()
            .event(flecs::OnSet)
            .each([](flecs::entity e, const Component::UIButton& button) {
                Component::UIButtonState state;
                if (auto* prev = e.try_get_mut<Component::UIButtonState>()) {
                    UIButtonDetail::destroyParts(*prev);
                }
                UIButtonDetail::buildParts(e, button, state);
                e.set<Component::UIButtonState>(state);
            });

        world.observer<const Component::Transform2D>()
            .with<Component::UIButton>().filter()
            .without<Component::UIButtonState>()
            .event(flecs::OnAdd)
            .each([](flecs::entity e, const Component::Transform2D&) {
                if (const auto* button = e.try_get<Component::UIButton>()) {
                    Component::UIButtonState state;
                    UIButtonDetail::buildParts(e, *button, state);
                    e.set<Component::UIButtonState>(state);
                }
            });

        world.observer<const Component::UIButton>()
            .event(flecs::OnRemove)
            .each([](flecs::entity e, const Component::UIButton&) {
                if (auto* state = e.try_get_mut<Component::UIButtonState>()) {
                    UIButtonDetail::destroyParts(*state);
                }
                e.remove<Component::UIButtonState>();
            });

        // Left click
        world.system<const Component::ClickBox2DClicked, Component::UIButton>("UIButton click")
            .term_at(1).up()
            .each([](flecs::entity box, const Component::ClickBox2DClicked&, Component::UIButton& button) {
                flecs::entity owner = box.parent();
                if (!button.enabled) return;
                if (const auto* st = owner.try_get<Component::UIButtonState>(); st && st->hit != box) return;
                button.pressed = true;
                Component::UIMouseModifiers mods{};
                if (const auto* ctx = owner.world().try_get<Component::UIInputContext>()) mods = ctx->modifiers;
                UIButtonDetail::triggerActivation(owner, button, mods);
            });

        // Right click
        world.system<const Component::ClickBox2DRightClicked, Component::UIButton>("UIButton right click")
            .term_at(1).up()
            .each([](flecs::entity box, const Component::ClickBox2DRightClicked&, Component::UIButton& button) {
                flecs::entity owner = box.parent();
                if (!button.enabled || !button.onRightClicked) return;
                if (const auto* st = owner.try_get<Component::UIButtonState>(); st && st->hit != box) return;
                Component::UIMouseModifiers mods{};
                if (const auto* ctx = owner.world().try_get<Component::UIInputContext>()) mods = ctx->modifiers;
                button.onRightClicked(owner, mods);
            });

        // Double click
        world.system<const Component::ClickBox2DDoubleClicked, Component::UIButton>("UIButton double click")
            .term_at(1).up()
            .each([](flecs::entity box, const Component::ClickBox2DDoubleClicked&, Component::UIButton& button) {
                flecs::entity owner = box.parent();
                if (!button.enabled || !button.onDoubleClicked) return;
                if (const auto* st = owner.try_get<Component::UIButtonState>(); st && st->hit != box) return;
                button.onDoubleClicked(owner);
            });

        // Release
        world.system<const Component::ClickBox2DReleased, Component::UIButton>("UIButton release")
            .term_at(1).up()
            .each([](flecs::entity box, const Component::ClickBox2DReleased&, Component::UIButton& button) {
                flecs::entity owner = box.parent();
                if (const auto* st = owner.try_get<Component::UIButtonState>(); st && st->hit != box) return;
                button.pressed = false;
                if (button.mode == Component::UIButtonMode::Hold) button.selected = false;
                if (button.onRelease) button.onRelease(owner);
            });

        // Hover enter / exit / stay
        world.system<const Component::ClickBox2DHoveredEnter, Component::UIButton>("UIButton hover enter")
            .term_at(1).up()
            .each([](flecs::entity box, const Component::ClickBox2DHoveredEnter&, Component::UIButton& button) {
                flecs::entity owner = box.parent();
                if (const auto* st = owner.try_get<Component::UIButtonState>(); st && st->hit != box) return;
                if (button.onHoverEnter) button.onHoverEnter(owner);
            });

        world.system<const Component::ClickBox2DHoveredExit, Component::UIButton>("UIButton hover exit")
            .term_at(1).up()
            .each([](flecs::entity box, const Component::ClickBox2DHoveredExit&, Component::UIButton& button) {
                flecs::entity owner = box.parent();
                if (const auto* st = owner.try_get<Component::UIButtonState>(); st && st->hit != box) return;
                if (button.onHoverExit) button.onHoverExit(owner);
            });

        world.system<const Component::ClickBox2DHovered, Component::UIButton>("UIButton hover")
            .term_at(1).up()
            .each([](flecs::entity box, const Component::ClickBox2DHovered&, Component::UIButton& button) {
                flecs::entity owner = box.parent();
                if (const auto* st = owner.try_get<Component::UIButtonState>(); st && st->hit != box) return;
                if (button.onHover) button.onHover(owner);
            });

        // Smooth state-style interpolation, keyboard activation (Enter/Space on focused button), and live label/badge sync.
        world.system<Component::UIButton, Component::UIButtonState, const Component::InputState>("UIButton style & keyboard")
            .each([](flecs::iter& it, size_t row, Component::UIButton& button,
                     Component::UIButtonState& state, const Component::InputState& input) {
                const flecs::entity e = it.entity(row);
                flecs::world w = e.world();

                // Keyboard activation when focused via UIFocus
                const auto* focusCtx = w.try_get<Component::UIFocusContext>();
                const bool isFocused = focusCtx && focusCtx->focused == e;
                if (isFocused && button.enabled &&
                    (input.wasKeyPressedThisFrame(KeyCode::keyEnter) || input.wasKeyPressedThisFrame(KeyCode::keySpace))) {
                    Component::UIMouseModifiers mods{input.isShiftDown(), input.isCtrlDown(), input.isAltDown()};
                    UIButtonDetail::triggerActivation(e, button, mods);
                }

                // Keep hit enabled state in sync
                if (state.hit.id() != 0 && state.hit.is_alive()) {
                    if (auto* hb = state.hit.try_get_mut<Component::ClickBox2D>()) {
                        hb->enabled = button.enabled;
                    }
                }

                // Live zero-rebuild text / badge / hotkey updates
                if (button.text != state.appliedText && state.textLeaf.id() != 0 && state.textLeaf.is_alive()) {
                    auto tx = state.textLeaf.get<Component::Text2D>();
                    tx.text = button.text.empty() ? std::string(" ") : button.text;
                    state.textLeaf.set<Component::Text2D>(tx);
                    state.appliedText = button.text;
                }
                if (button.badgeText != state.appliedBadge && state.badgeLeaf.id() != 0 && state.badgeLeaf.is_alive()) {
                    auto tx = state.badgeLeaf.get<Component::Text2D>();
                    tx.text = button.badgeText.empty() ? std::string(" ") : button.badgeText;
                    state.badgeLeaf.set<Component::Text2D>(tx);
                    state.appliedBadge = button.badgeText;
                }
                if (button.hotkeyText != state.appliedHotkey && state.hotkeyLeaf.id() != 0 && state.hotkeyLeaf.is_alive()) {
                    auto tx = state.hotkeyLeaf.get<Component::Text2D>();
                    tx.text = button.hotkeyText.empty() ? std::string(" ") : button.hotkeyText;
                    state.hotkeyLeaf.set<Component::Text2D>(tx);
                    state.appliedHotkey = button.hotkeyText;
                }

                if (!state.styledMode) return;

                const auto* hitBox = (state.hit.id() != 0 && state.hit.is_alive())
                    ? state.hit.try_get<Component::ClickBox2D>() : nullptr;
                const bool hovered = hitBox && hitBox->hovered;

                Component::UIStateStyle fallback{};
                const Component::UIStateStyle& st = UIButtonDetail::resolveStateStyle(w, button, fallback);
                const Component::UISurface target = UIButtonDetail::targetSurface(st, button, hovered, isFocused);

                const float dt = std::clamp(it.delta_time(), 0.f, 0.1f);
                const float alpha = st.transitionTime > 0.f ? (1.f - std::exp(-dt / st.transitionTime)) : 1.f;
                const Component::UISurface next = UI::Style::surfaceApproxEqual(state.currentSurface, target)
                    ? target
                    : UI::Style::lerpSurface(state.currentSurface, target, alpha);

                if (!state.hasAppliedSurface || !UI::Style::surfaceApproxEqual(next, state.currentSurface, 5e-4f)) {
                    state.currentSurface = next;
                    state.hasAppliedSurface = true;
                    UIButtonDetail::applySurfaceToLeaves(state, button, next);
                }
            });
    }
};

} // namespace Module
} // namespace Lu
