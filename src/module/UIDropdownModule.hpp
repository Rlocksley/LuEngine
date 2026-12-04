#pragma once

#include "flecs.h"
#include "UIDropdown.hpp"
#include "UIPopup.hpp"
#include "UIStack.hpp"
#include "UIButton.hpp"
#include "UITextInput.hpp"
#include "ClickBox2D.hpp"
#include "component/Transform2D.hpp"
#include "component/Transform2DGpu.hpp"
#include "component/Mesh2D.hpp"
#include "component/Text2D.hpp"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <memory>
#include <vector>

namespace Lu {
namespace Module {

namespace UIDropdownDetail {
    inline void destroyEntity(flecs::entity& e) {
        if (e.id() != 0 && e.is_alive()) e.destruct();
        e = flecs::entity{};
    }

    inline void destroyDropdownParts(Component::UIDropdownState& s) {
        destroyEntity(s.popupEntity);
        destroyEntity(s.triggerBtn);
        destroyEntity(s.chevronTransform); s.chevronMesh = flecs::entity{};
        s.open = false;
    }

    inline void destroyStepperParts(Component::UIStepperState& s) {
        destroyEntity(s.bodyTransform); s.bodyMesh = flecs::entity{};
        destroyEntity(s.leftBtn);
        destroyEntity(s.rightBtn);
        destroyEntity(s.valueTransform); s.valueLeaf = flecs::entity{};
    }

    inline void destroySegmentedParts(Component::UISegmentedControlState& s) {
        destroyEntity(s.trackTransform); s.trackMesh = flecs::entity{};
        destroyEntity(s.pillTransform);  s.pillMesh = flecs::entity{};
        for (auto& h : s.segHits) destroyEntity(h);
        s.segHits.clear();
        for (auto& l : s.segLabels) destroyEntity(l);
        s.segLabels.clear();
    }

    inline std::string toLower(std::string s) {
        for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return s;
    }

    inline std::string currentDropdownLabel(const Component::UIDropdown& dd) {
        if (dd.selectedIndex < dd.options.size()) return dd.options[dd.selectedIndex];
        return dd.placeholder;
    }

    inline void openDropdownPopup(flecs::entity owner, const Component::UIDropdown& dd,
                                  Component::UIDropdownState& state) {
        destroyEntity(state.popupEntity);
        flecs::world w = owner.world();

        const float searchH = dd.searchable ? 42.f : 0.f;
        const float listH = static_cast<float>(dd.options.size()) * (dd.rowHeight + 2.f) + 12.f;
        const float popH = std::min(dd.maxPopupHeight, std::max(44.f, searchH + listH));
        const glm::vec2 popSz{dd.size.x, popH};

        auto filterStr = std::make_shared<std::string>();
        auto listSlotRef = std::make_shared<flecs::entity>();

        auto populateList = [owner, listSlotRef, filterStr]() {
            if (!owner.is_alive() || !listSlotRef->is_alive()) return;
            const auto* curDd = owner.try_get<Component::UIDropdown>();
            if (!curDd) return;

            const std::string needle = toLower(*filterStr);
            Component::UIStack list{};
            list.direction = Component::UIStackDirection::Vertical;
            list.size = {curDd->size.x - 12.f, 0.f};
            list.spacing = {0.f, 2.f};

            for (uint32_t i = 0; i < static_cast<uint32_t>(curDd->options.size()); ++i) {
                if (!needle.empty() && toLower(curDd->options[i]).find(needle) == std::string::npos) {
                    continue;
                }
                const bool isSel = (i == curDd->selectedIndex);
                const float rowW = curDd->size.x - 12.f;
                const float rowH = curDd->rowHeight;
                const float fsize = curDd->fontSize;
                const std::string optText = curDd->options[i];
                auto createOpt = curDd->createOption;

                list.addItem([owner, i, isSel, rowW, rowH, fsize, optText, createOpt](flecs::entity s, uint32_t) {
                    if (createOpt) {
                        createOpt(s, i, {rowW, rowH});
                        return;
                    }
                    s.set(Component::UIButton{
                        .text = optText,
                        .fontSize = fsize,
                        .align = Lu::TextAlign::Left,
                        .variant = isSel ? Component::UIButtonVariant::Primary : Component::UIButtonVariant::Ghost,
                        .selected = isSel,
                        .size = {rowW, rowH},
                        .onClicked = [owner, i](flecs::entity) {
                            if (!owner.is_alive()) return;
                            if (auto* d = owner.try_get_mut<Component::UIDropdown>()) {
                                d->selectedIndex = i;
                                if (d->onSelected) d->onSelected(owner, i);
                            }
                            if (auto* st = owner.try_get_mut<Component::UIDropdownState>()) {
                                destroyEntity(st->popupEntity);
                                st->open = false;
                            }
                        }
                    });
                });
            }
            listSlotRef->set(list);
        };

        state.popupEntity = w.entity()
            .set<Component::Transform2D>({.positionZ = UI::Layer::Popup})
            .add<Component::Transform2DGpu>()
            .set(Component::UIPopup{
                .anchorEntity = owner,
                .size = popSz,
                .autoFlip = dd.autoFlipUp,
                .dismissOnOutsideClick = true,
                .ignoreAnchorOutsideClick = true,
                .dismissOnEscape = true,
                .destroyOnDismiss = true,
                .layerZ = UI::Layer::Popup,
                .createContent = [dd, filterStr, listSlotRef, populateList](flecs::entity contentSlot, glm::vec2 sz) {
                    Component::UIStack outer{};
                    outer.direction = Component::UIStackDirection::Vertical;
                    outer.size = sz;
                    outer.padding = {6.f, 6.f, 6.f, 6.f};
                    outer.spacing = {0.f, 6.f};
                    outer.clipOverflow = true;

                    if (dd.searchable) {
                        outer.addItem([sz, filterStr, populateList](flecs::entity s, uint32_t) {
                            s.set(Component::UITextInput{
                                .placeholder = "Filter...",
                                .showSearchIcon = true,
                                .showClearButton = true,
                                .fontSize = 13.f,
                                .size = {sz.x - 12.f, 32.f},
                                .onChanged = [filterStr, populateList](flecs::entity, const std::string& val) {
                                    *filterStr = val;
                                    populateList();
                                }
                            });
                        });
                    }
                    outer.addItem([listSlotRef, populateList](flecs::entity s, uint32_t) {
                        *listSlotRef = s;
                        populateList();
                    });
                    contentSlot.set(outer);
                },
                .onDismissed = [owner](flecs::entity) {
                    if (owner.is_alive()) {
                        if (auto* st = owner.try_get_mut<Component::UIDropdownState>()) {
                            st->popupEntity = flecs::entity{};
                            st->open = false;
                        }
                    }
                }
            });
        state.open = true;
    }

    inline void buildDropdownParts(flecs::entity e, const Component::UIDropdown& dd, Component::UIDropdownState& state) {
        flecs::world w = e.world();
        const auto* th = UI::Style::tryGetTheme(w);
        state.appliedThemeVersion = th ? th->version : 0u;
        state.appliedIndex = dd.selectedIndex;
        state.open = false;

        state.triggerBtn = w.entity().set(flecs::Parent{e})
            .set<Component::Transform2D>({.position = {0.f, 0.f}, .positionZ = 1u})
            .add<Component::Transform2DGpu>()
            .set(Component::UIButton{
                .text = currentDropdownLabel(dd),
                .fontSize = dd.fontSize,
                .align = Lu::TextAlign::Left,
                .variant = Component::UIButtonVariant::Secondary,
                .enabled = dd.enabled,
                .size = dd.size,
                .onClicked = [owner = e](flecs::entity) {
                    if (!owner.is_alive()) return;
                    const auto* curDd = owner.try_get<Component::UIDropdown>();
                    auto* st = owner.try_get_mut<Component::UIDropdownState>();
                    if (!curDd || !st || !curDd->enabled) return;
                    if (st->open && st->popupEntity.is_alive()) {
                        destroyEntity(st->popupEntity);
                        st->open = false;
                    } else {
                        openDropdownPopup(owner, *curDd, *st);
                    }
                }
            });

        // Right-aligned SDF chevron icon
        const flecs::entity quad = UI::Style::resolveMesh(w, {});
        const flecs::entity iconPipe = UI::Style::resolveSurfacePipeline(w, {}, 0.5f);
        if (quad.id() != 0 && iconPipe.id() != 0) {
            constexpr float cs = 16.f;
            state.chevronTransform = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.position = {dd.size.x - cs - 10.f, (dd.size.y - cs) * 0.5f}, .positionZ = 4u, .scale = {cs, cs}})
                .add<Component::Transform2DGpu>();
            state.chevronMesh = w.entity().set(flecs::Parent{state.chevronTransform})
                .set(Component::Mesh2D{
                    .mesh = quad, .pipeline = iconPipe,
                    .color = th ? th->textMuted : UI::srgb(0.68f, 0.76f, 0.86f, 1.f),
                    .params = {0.f, 2.2f, 0.f, static_cast<float>(UI::IconKind::ChevronDown) * 4.f}
                });
        }

        e.set<Component::UIRect>({dd.size});
    }

    inline void buildStepperParts(flecs::entity e, const Component::UIStepper& stp, Component::UIStepperState& state) {
        flecs::world w = e.world();
        const auto* th = UI::Style::tryGetTheme(w);
        state.appliedThemeVersion = th ? th->version : 0u;
        state.appliedIndex = stp.selectedIndex;

        const flecs::entity quad = UI::Style::resolveMesh(w, {});
        const flecs::entity crispPipe = UI::Style::resolveSurfacePipeline(w, {}, 1.f);
        const flecs::entity font = UI::Style::resolveFont(w, {});
        const flecs::entity fontPipe = UI::Style::resolveFontPipeline(w, {});

        const Component::UISurface bodySurf = th ? th->slot.idle : Component::UISurface{};
        if (quad.id() != 0 && crispPipe.id() != 0) {
            state.bodyTransform = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.positionZ = 1u, .scale = stp.size})
                .add<Component::Transform2DGpu>();
            state.bodyMesh = w.entity().set(flecs::Parent{state.bodyTransform})
                .set(Component::Mesh2D{
                    .mesh = quad, .pipeline = crispPipe, .color = bodySurf.fill,
                    .params = UI::Style::encodeSurfaceParams(bodySurf), .extra = bodySurf.border
                });
        }

        auto stepBy = [owner = e](int delta) {
            if (!owner.is_alive()) return;
            auto* s = owner.try_get_mut<Component::UIStepper>();
            if (!s || !s->enabled || s->options.empty()) return;
            const int n = static_cast<int>(s->options.size());
            int next = static_cast<int>(s->selectedIndex) + delta;
            if (s->wrapAround) next = (next % n + n) % n;
            else next = std::clamp(next, 0, n - 1);
            if (static_cast<uint32_t>(next) != s->selectedIndex) {
                s->selectedIndex = static_cast<uint32_t>(next);
                if (s->onChanged) s->onChanged(owner, s->selectedIndex);
            }
        };

        state.leftBtn = w.entity().set(flecs::Parent{e})
            .set<Component::Transform2D>({.position = {0.f, 0.f}, .positionZ = 2u})
            .add<Component::Transform2DGpu>()
            .set(Component::UIButton{
                .variant = Component::UIButtonVariant::Secondary,
                .iconKind = UI::IconKind::ChevronLeft,
                .iconSize = {16.f, 16.f},
                .enabled = stp.enabled,
                .size = {stp.buttonWidth, stp.size.y},
                .onClicked = [stepBy](flecs::entity) { stepBy(-1); }
            });

        state.rightBtn = w.entity().set(flecs::Parent{e})
            .set<Component::Transform2D>({.position = {stp.size.x - stp.buttonWidth, 0.f}, .positionZ = 2u})
            .add<Component::Transform2DGpu>()
            .set(Component::UIButton{
                .variant = Component::UIButtonVariant::Secondary,
                .iconKind = UI::IconKind::ChevronRight,
                .iconSize = {16.f, 16.f},
                .enabled = stp.enabled,
                .size = {stp.buttonWidth, stp.size.y},
                .onClicked = [stepBy](flecs::entity) { stepBy(+1); }
            });

        if (font.id() != 0 && fontPipe.id() != 0) {
            const std::string txt = (stp.selectedIndex < stp.options.size()) ? stp.options[stp.selectedIndex] : "-";
            state.valueTransform = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.position = {stp.size.x * 0.5f, (stp.size.y - stp.fontSize) * 0.5f - 1.f}, .positionZ = 3u})
                .add<Component::Transform2DGpu>();
            state.valueLeaf = w.entity().set(flecs::Parent{state.valueTransform})
                .set(Component::Text2D{
                    .text = txt, .font = font, .pipeline = fontPipe,
                    .color = th ? th->textPrimary : UI::srgb(0.93f, 0.96f, 0.99f, 1.f),
                    .size = stp.fontSize, .lineSpacing = 1.0f, .align = Lu::TextAlign::Center
                });
        }

        e.set<Component::UIRect>({stp.size});
    }

    inline void buildSegmentedParts(flecs::entity e, const Component::UISegmentedControl& seg,
                                    Component::UISegmentedControlState& state) {
        flecs::world w = e.world();
        const auto* th = UI::Style::tryGetTheme(w);
        state.appliedThemeVersion = th ? th->version : 0u;
        const uint32_t count = static_cast<uint32_t>(seg.options.size());
        const uint32_t sel = (count > 0u) ? std::min(seg.selectedIndex, count - 1u) : 0u;
        state.appliedIndex = sel;
        state.segWidth = (count > 0u) ? (seg.size.x / static_cast<float>(count)) : seg.size.x;
        state.currentPillX = static_cast<float>(sel) * state.segWidth + 2.f;

        const flecs::entity quad = UI::Style::resolveMesh(w, {});
        const flecs::entity crispPipe = UI::Style::resolveSurfacePipeline(w, {}, 1.f);
        const flecs::entity font = UI::Style::resolveFont(w, {});
        const flecs::entity fontPipe = UI::Style::resolveFontPipeline(w, {});

        const Component::UISurface trackSurf = th ? th->slot.idle : Component::UISurface{};
        const glm::vec4 accent = th ? th->accent : UI::srgb(0.24f, 0.76f, 0.98f, 1.f);

        if (quad.id() != 0 && crispPipe.id() != 0) {
            state.trackTransform = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.positionZ = 1u, .scale = seg.size})
                .add<Component::Transform2DGpu>();
            state.trackMesh = w.entity().set(flecs::Parent{state.trackTransform})
                .set(Component::Mesh2D{
                    .mesh = quad, .pipeline = crispPipe, .color = trackSurf.fill,
                    .params = UI::Style::encodeSurfaceParams(trackSurf), .extra = trackSurf.border
                });

            if (count > 0u) {
                Component::UISurface pillSurf{};
                pillSurf.fill = glm::mix(trackSurf.fill, accent, 0.52f);
                pillSurf.border = accent;
                pillSurf.cornerRadius = std::max(4.f, trackSurf.cornerRadius - 2.f);
                pillSurf.borderWidth = 1.2f;
                pillSurf.gradient = 0.08f;

                state.pillTransform = w.entity().set(flecs::Parent{e})
                    .set<Component::Transform2D>({
                        .position = {state.currentPillX, 2.f}, .positionZ = 2u,
                        .scale = {std::max(4.f, state.segWidth - 4.f), std::max(4.f, seg.size.y - 4.f)}
                    })
                    .add<Component::Transform2DGpu>();
                state.pillMesh = w.entity().set(flecs::Parent{state.pillTransform})
                    .set(Component::Mesh2D{
                        .mesh = quad, .pipeline = crispPipe, .color = pillSurf.fill,
                        .params = UI::Style::encodeSurfaceParams(pillSurf), .extra = pillSurf.border
                    });
            }
        }

        state.segHits.reserve(count);
        state.segLabels.reserve(count);
        for (uint32_t i = 0; i < count; ++i) {
            auto hit = w.entity().set(flecs::Parent{e})
                .set<Component::ClickBox2D>({
                    .position = {static_cast<float>(i) * state.segWidth, 0.f},
                    .size = {state.segWidth, seg.size.y},
                    .enabled = seg.enabled
                });
            state.segHits.push_back(hit);

            if (font.id() != 0 && fontPipe.id() != 0) {
                auto lt = w.entity().set(flecs::Parent{e})
                    .set<Component::Transform2D>({
                        .position = {(static_cast<float>(i) + 0.5f) * state.segWidth, (seg.size.y - seg.fontSize) * 0.5f - 1.f},
                        .positionZ = 3u
                    })
                    .add<Component::Transform2DGpu>();
                auto leaf = w.entity().set(flecs::Parent{lt})
                    .set(Component::Text2D{
                        .text = seg.options[i], .font = font, .pipeline = fontPipe,
                        .color = (i == sel)
                            ? (th ? th->textPrimary : UI::srgb(0.96f, 0.98f, 1.f, 1.f))
                            : (th ? th->textMuted : UI::srgb(0.60f, 0.68f, 0.78f, 1.f)),
                        .size = seg.fontSize, .lineSpacing = 1.0f, .align = Lu::TextAlign::Center
                    });
                state.segLabels.push_back(lt);
                (void)leaf;
            }
        }

        e.set<Component::UIRect>({seg.size});
    }
} // namespace UIDropdownDetail

struct UIDropdown {
    explicit UIDropdown(flecs::world& world) {
        world.component<Component::UIDropdown>();
        world.component<Component::UIDropdownState>();
        world.component<Component::UIDropdownDirty>();
        world.component<Component::UIStepper>();
        world.component<Component::UIStepperState>();
        world.component<Component::UIStepperDirty>();
        world.component<Component::UISegmentedControl>();
        world.component<Component::UISegmentedControlState>();
        world.component<Component::UISegmentedControlDirty>();

        // ---- 1. UIDropdown Lifecycle ----
        world.observer<const Component::UIDropdown>().with<Component::Transform2D>().filter().event(flecs::OnSet)
            .each([](flecs::entity e, const Component::UIDropdown&) { e.add<Component::UIDropdownDirty>(); });
        world.observer().with<Component::UIDropdown>().filter().with<Component::Transform2D>().event(flecs::OnAdd)
            .each([](flecs::entity e) { e.add<Component::UIDropdownDirty>(); });

        world.system<const Component::UIDropdown, const Component::Transform2D>("Build UIDropdown")
            .with<Component::UIDropdownDirty>()
            .kind(flecs::PreUpdate)
            .immediate()
            .run([](flecs::iter& it) {
                struct Pending { flecs::entity e; Component::UIDropdown dd; };
                std::vector<Pending> batch;
                while (it.next()) {
                    auto dds = it.field<const Component::UIDropdown>(0);
                    for (size_t i = 0; i < it.count(); ++i) batch.push_back({it.entity(i), dds[i]});
                }
                for (auto& item : batch) {
                    if (!item.e.is_alive()) continue;
                    Component::UIDropdownState state;
                    if (auto* prev = item.e.try_get_mut<Component::UIDropdownState>()) {
                        UIDropdownDetail::destroyDropdownParts(*prev);
                    }
                    UIDropdownDetail::buildDropdownParts(item.e, item.dd, state);
                    item.e.set<Component::UIDropdownState>(state);
                    item.e.remove<Component::UIDropdownDirty>();
                }
            });

        world.observer<const Component::Transform2D, const Component::UIDropdown>().event(flecs::OnRemove)
            .each([](flecs::entity e, const Component::Transform2D&, const Component::UIDropdown&) {
                if (auto* st = e.try_get_mut<Component::UIDropdownState>()) UIDropdownDetail::destroyDropdownParts(*st);
                e.remove<Component::UIDropdownState>();
                e.remove<Component::UIDropdownDirty>();
            });

        // Zero-rebuild sync of selected text & chevron orientation
        world.system<const Component::UIDropdown, Component::UIDropdownState>("UIDropdown Sync")
            .each([](const Component::UIDropdown& dd, Component::UIDropdownState& state) {
                if (dd.selectedIndex != state.appliedIndex && state.triggerBtn.is_alive()) {
                    state.appliedIndex = dd.selectedIndex;
                    if (const auto* bst = state.triggerBtn.try_get<Component::UIButtonState>()) {
                        if (bst->textLeaf.is_alive()) {
                            if (const auto* cur = bst->textLeaf.try_get<Component::Text2D>()) {
                                Component::Text2D nt = *cur;
                                nt.text = UIDropdownDetail::currentDropdownLabel(dd);
                                bst->textLeaf.set<Component::Text2D>(nt);
                            }
                        }
                    }
                }
                if (state.chevronMesh.is_alive()) {
                    const float wantKind = static_cast<float>(state.open ? UI::IconKind::ChevronUp : UI::IconKind::ChevronDown) * 4.f;
                    if (const auto* cur = state.chevronMesh.try_get<Component::Mesh2D>()) {
                        if (std::fabs(cur->params.w - wantKind) > 0.5f) {
                            Component::Mesh2D nm = *cur;
                            nm.params.w = wantKind;
                            state.chevronMesh.set<Component::Mesh2D>(nm);
                        }
                    }
                }
            });

        // ---- 2. UIStepper Lifecycle ----
        world.observer<const Component::UIStepper>().with<Component::Transform2D>().filter().event(flecs::OnSet)
            .each([](flecs::entity e, const Component::UIStepper&) { e.add<Component::UIStepperDirty>(); });
        world.observer().with<Component::UIStepper>().filter().with<Component::Transform2D>().event(flecs::OnAdd)
            .each([](flecs::entity e) { e.add<Component::UIStepperDirty>(); });

        world.system<const Component::UIStepper, const Component::Transform2D>("Build UIStepper")
            .with<Component::UIStepperDirty>()
            .kind(flecs::PreUpdate)
            .immediate()
            .run([](flecs::iter& it) {
                struct Pending { flecs::entity e; Component::UIStepper stp; };
                std::vector<Pending> batch;
                while (it.next()) {
                    auto stps = it.field<const Component::UIStepper>(0);
                    for (size_t i = 0; i < it.count(); ++i) batch.push_back({it.entity(i), stps[i]});
                }
                for (auto& item : batch) {
                    if (!item.e.is_alive()) continue;
                    Component::UIStepperState state;
                    if (auto* prev = item.e.try_get_mut<Component::UIStepperState>()) {
                        UIDropdownDetail::destroyStepperParts(*prev);
                    }
                    UIDropdownDetail::buildStepperParts(item.e, item.stp, state);
                    item.e.set<Component::UIStepperState>(state);
                    item.e.remove<Component::UIStepperDirty>();
                }
            });

        world.observer<const Component::Transform2D, const Component::UIStepper>().event(flecs::OnRemove)
            .each([](flecs::entity e, const Component::Transform2D&, const Component::UIStepper&) {
                if (auto* st = e.try_get_mut<Component::UIStepperState>()) UIDropdownDetail::destroyStepperParts(*st);
                e.remove<Component::UIStepperState>();
                e.remove<Component::UIStepperDirty>();
            });

        world.system<const Component::UIStepper, Component::UIStepperState>("UIStepper Sync")
            .each([](flecs::entity e, const Component::UIStepper& stp, Component::UIStepperState& state) {
                const auto* th = UI::Style::tryGetTheme(e.world());
                const uint32_t themeVer = th ? th->version : 0u;
                if (stp.selectedIndex == state.appliedIndex && themeVer == state.appliedThemeVersion) return;
                state.appliedIndex = stp.selectedIndex;
                state.appliedThemeVersion = themeVer;

                if (state.valueLeaf.is_alive()) {
                    if (const auto* cur = state.valueLeaf.try_get<Component::Text2D>()) {
                        Component::Text2D nt = *cur;
                        nt.text = (stp.selectedIndex < stp.options.size()) ? stp.options[stp.selectedIndex] : "-";
                        if (th) nt.color = th->textPrimary;
                        state.valueLeaf.set<Component::Text2D>(nt);
                    }
                }
            });

        // ---- 3. UISegmentedControl Lifecycle ----
        world.observer<const Component::UISegmentedControl>().with<Component::Transform2D>().filter().event(flecs::OnSet)
            .each([](flecs::entity e, const Component::UISegmentedControl&) { e.add<Component::UISegmentedControlDirty>(); });
        world.observer().with<Component::UISegmentedControl>().filter().with<Component::Transform2D>().event(flecs::OnAdd)
            .each([](flecs::entity e) { e.add<Component::UISegmentedControlDirty>(); });

        world.system<const Component::UISegmentedControl, const Component::Transform2D>("Build UISegmentedControl")
            .with<Component::UISegmentedControlDirty>()
            .kind(flecs::PreUpdate)
            .immediate()
            .run([](flecs::iter& it) {
                struct Pending { flecs::entity e; Component::UISegmentedControl seg; };
                std::vector<Pending> batch;
                while (it.next()) {
                    auto segs = it.field<const Component::UISegmentedControl>(0);
                    for (size_t i = 0; i < it.count(); ++i) batch.push_back({it.entity(i), segs[i]});
                }
                for (auto& item : batch) {
                    if (!item.e.is_alive()) continue;
                    Component::UISegmentedControlState state;
                    if (auto* prev = item.e.try_get_mut<Component::UISegmentedControlState>()) {
                        UIDropdownDetail::destroySegmentedParts(*prev);
                    }
                    UIDropdownDetail::buildSegmentedParts(item.e, item.seg, state);
                    item.e.set<Component::UISegmentedControlState>(state);
                    item.e.remove<Component::UISegmentedControlDirty>();
                }
            });

        world.observer<const Component::Transform2D, const Component::UISegmentedControl>().event(flecs::OnRemove)
            .each([](flecs::entity e, const Component::Transform2D&, const Component::UISegmentedControl&) {
                if (auto* st = e.try_get_mut<Component::UISegmentedControlState>()) UIDropdownDetail::destroySegmentedParts(*st);
                e.remove<Component::UISegmentedControlState>();
                e.remove<Component::UISegmentedControlDirty>();
            });

        world.system<Component::UISegmentedControl, Component::UISegmentedControlState>("UISegmentedControl Update")
            .each([](flecs::iter& it, size_t row, Component::UISegmentedControl& seg,
                     Component::UISegmentedControlState& state) {
                flecs::entity e = it.entity(row);
                flecs::world w = e.world();
                const uint32_t count = static_cast<uint32_t>(state.segHits.size());
                if (count == 0u) return;

                if (seg.enabled) {
                    for (uint32_t i = 0; i < count; ++i) {
                        if (state.segHits[i].is_alive() && state.segHits[i].has<Component::ClickBox2DClicked>()) {
                            if (seg.selectedIndex != i) {
                                seg.selectedIndex = i;
                                if (seg.onChanged) seg.onChanged(e, i);
                            }
                            break;
                        }
                    }
                }

                const uint32_t sel = std::min(seg.selectedIndex, count - 1u);
                const float targetX = static_cast<float>(sel) * state.segWidth + 2.f;
                const float alpha = (seg.smoothTime <= 1e-4f) ? 1.f : (1.f - std::exp(-it.delta_time() / seg.smoothTime));
                const float nextX = state.currentPillX + (targetX - state.currentPillX) * alpha;
                if (std::fabs(nextX - state.currentPillX) > 0.05f) {
                    state.currentPillX = (std::fabs(targetX - nextX) < 0.2f) ? targetX : nextX;
                    if (state.pillTransform.is_alive()) {
                        if (auto* t = state.pillTransform.try_get_mut<Component::Transform2D>()) {
                            t->position.x = state.currentPillX;
                        }
                    }
                }

                const auto* th = UI::Style::tryGetTheme(w);
                const uint32_t themeVer = th ? th->version : 0u;
                if (sel != state.appliedIndex || themeVer != state.appliedThemeVersion) {
                    state.appliedIndex = sel;
                    state.appliedThemeVersion = themeVer;
                    const glm::vec4 activeCol = th ? th->textPrimary : UI::srgb(0.96f, 0.98f, 1.f, 1.f);
                    const glm::vec4 mutedCol  = th ? th->textMuted : UI::srgb(0.60f, 0.68f, 0.78f, 1.f);
                    for (uint32_t i = 0; i < static_cast<uint32_t>(state.segLabels.size()); ++i) {
                        if (!state.segLabels[i].is_alive()) continue;
                        state.segLabels[i].children([&](flecs::entity leaf) {
                            if (const auto* cur = leaf.try_get<Component::Text2D>()) {
                                Component::Text2D nt = *cur;
                                nt.color = (i == sel) ? activeCol : mutedCol;
                                leaf.set<Component::Text2D>(nt);
                            }
                        });
                    }
                    if (th && state.pillMesh.is_alive()) {
                        if (const auto* cur = state.pillMesh.try_get<Component::Mesh2D>()) {
                            Component::Mesh2D nm = *cur;
                            nm.color = glm::mix(th->slot.idle.fill, th->accent, 0.52f);
                            nm.extra = th->accent;
                            state.pillMesh.set<Component::Mesh2D>(nm);
                        }
                    }
                }
            });
    }
};

} // namespace Module
} // namespace Lu
