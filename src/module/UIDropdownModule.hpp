#pragma once

#include "flecs.h"
#include "UIDropdown.hpp"
#include "UIButton.hpp"
#include "UIPopup.hpp"
#include "UIScrollList.hpp"
#include "UITextInput.hpp"
#include "UITheme.hpp"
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
#include <cctype>
#include <cmath>
#include <string>
#include <vector>

namespace Lu {
namespace Module {

namespace UIDropdownDetail {
    inline void destroyEntity(flecs::entity& e) {
        if (e.id() != 0 && e.is_alive()) e.destruct();
        e = flecs::entity{};
    }

    inline std::string toLowerCopy(const std::string& s) {
        std::string r = s;
        for (char& c : r) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return r;
    }

    inline std::string currentLabel(const Component::UIDropdown& dd) {
        if (dd.selectedIndex < dd.options.size()) return dd.options[dd.selectedIndex];
        return dd.placeholder;
    }

    inline void destroyDropdownParts(Component::UIDropdownState& s) {
        destroyEntity(s.popup);
        destroyEntity(s.triggerBtn);
        destroyEntity(s.chevronTransform); s.chevronMesh = flecs::entity{};
        s.listEntity = flecs::entity{};
        s.open = false;
    }

    inline void setChevronKind(Component::UIDropdownState& state, bool open) {
        if (state.chevronMesh.id() != 0 && state.chevronMesh.is_alive()) {
            auto m = state.chevronMesh.get<Component::Mesh2D>();
            const uint8_t kind = open ? UI::ShapeKind::ChevronUp : UI::ShapeKind::ChevronDown;
            m.params = glm::vec4(0.f, 2.2f, 0.f, static_cast<float>(kind) * 4.f);
            state.chevronMesh.set<Component::Mesh2D>(m);
        }
    }

    inline void rebuildFilteredList(flecs::entity ddEntity, Component::UIDropdown& dd, Component::UIDropdownState& state) {
        if (state.listEntity.id() == 0 || !state.listEntity.is_alive()) return;
        flecs::world w = ddEntity.world();
        const auto* th = UI::Style::tryGetTheme(w);
        const std::string needle = toLowerCopy(state.filterText);

        std::vector<uint32_t> filtered;
        filtered.reserve(dd.options.size());
        for (uint32_t i = 0; i < dd.options.size(); ++i) {
            if (needle.empty() || toLowerCopy(dd.options[i]).find(needle) != std::string::npos) {
                filtered.push_back(i);
            }
        }

        const auto* prev = state.listEntity.try_get<Component::UIScrollList>();
        const glm::vec2 listSize = prev ? prev->size : glm::vec2(dd.size.x - 8.f, dd.maxPopupHeight - 8.f);

        Component::UIScrollList list{};
        list.size = listSize;
        list.itemCount = static_cast<uint32_t>(filtered.size());
        list.itemHeight = dd.optionHeight;
        list.spacing = 2.f;
        list.padding = 2.f;
        list.virtualized = filtered.size() > 24;
        list.createItem = [ddEntity, filtered, th](flecs::entity slot, uint32_t visIdx, glm::vec2 itemSize) {
            if (!ddEntity.is_alive() || visIdx >= filtered.size()) return;
            const auto* ddc = ddEntity.try_get<Component::UIDropdown>();
            if (!ddc) return;
            const uint32_t optIdx = filtered[visIdx];

            if (ddc->createOption) {
                ddc->createOption(slot, optIdx, itemSize);
                return;
            }
            Component::UIButton rowBtn{};
            rowBtn.size = itemSize;
            rowBtn.text = optIdx < ddc->options.size() ? ddc->options[optIdx] : "";
            rowBtn.align = Lu::TextAlign::Left;
            rowBtn.fontSize = ddc->fontSize;
            rowBtn.selected = (optIdx == ddc->selectedIndex);
            rowBtn.useStyle = true;
            rowBtn.customStyle = true;
            rowBtn.style = th ? th->buttonGhost : UI::Themes::ArcaneObsidian().buttonGhost;
            rowBtn.onClicked = [ddEntity, optIdx](flecs::entity) {
                if (!ddEntity.is_alive()) return;
                auto* d = ddEntity.try_get_mut<Component::UIDropdown>();
                auto* st = ddEntity.try_get_mut<Component::UIDropdownState>();
                if (!d || !st) return;
                const bool changed = (d->selectedIndex != optIdx);
                d->selectedIndex = optIdx;
                destroyEntity(st->popup);
                st->listEntity = flecs::entity{};
                st->open = false;
                setChevronKind(*st, false);
                if (changed && d->onSelected) d->onSelected(ddEntity, optIdx);
            };
            slot.set<Component::UIButton>(rowBtn);
        };
        state.listEntity.set<Component::UIScrollList>(list);
    }

    inline void openPopup(flecs::entity e, Component::UIDropdown& dd, Component::UIDropdownState& state) {
        destroyEntity(state.popup);
        flecs::world w = e.world();
        state.filterText.clear();

        glm::vec2 anchorPos{0.f, 0.f};
        glm::vec2 anchorScale{1.f, 1.f};
        if (const auto* w2d = e.try_get<Component::WorldTransform2D>()) {
            anchorPos = w2d->position;
            anchorScale = w2d->scale;
        } else if (const auto* t = e.try_get<Component::Transform2D>()) {
            anchorPos = t->position;
            anchorScale = t->scale;
        }

        const float pad = 4.f;
        const float searchH = dd.searchable ? 36.f : 0.f;
        const float rowsH = static_cast<float>(dd.options.size()) * (dd.optionHeight + 2.f) + 6.f;
        const float listH = std::min(std::max(dd.optionHeight + 6.f, rowsH),
                                     std::max(dd.optionHeight + 8.f, dd.maxPopupHeight - searchH - 2.f * pad));
        const glm::vec2 popSize{dd.size.x, listH + searchH + 2.f * pad};

        state.open = true;
        setChevronKind(state, true);

        state.popup = w.entity()
            .set<Component::UIPopup>({
                .anchorPoint = {anchorPos.x, anchorPos.y + dd.size.y * anchorScale.y},
                .anchorRect = {anchorPos.x, anchorPos.y, dd.size.x * anchorScale.x, dd.size.y * anchorScale.y},
                .size = popSize,
                .layer = UI::Layer::Popup,
                .autoFlip = dd.autoFlipUp,
                .dismissOnOutsideClick = true,
                .dismissOnEscape = true,
                .destroyOnDismiss = true,
                .useThemePanel = true,
                .createContent = [e, pad, searchH, listH, popSize](flecs::entity slot, glm::vec2) {
                    if (!e.is_alive()) return;
                    auto* d = e.try_get_mut<Component::UIDropdown>();
                    auto* st = e.try_get_mut<Component::UIDropdownState>();
                    if (!d || !st) return;
                    flecs::world pw = slot.world();

                    if (d->searchable) {
                        Component::UITextInput search{};
                        search.size = {popSize.x - 2.f * pad, 30.f};
                        search.fontSize = 14.f;
                        search.placeholder = "Search...";
                        search.showSearchIcon = true;
                        search.showClearButton = true;
                        search.onChanged = [e](flecs::entity, const std::string& txt) {
                            if (!e.is_alive()) return;
                            auto* ddMut = e.try_get_mut<Component::UIDropdown>();
                            auto* stMut = e.try_get_mut<Component::UIDropdownState>();
                            if (ddMut && stMut) {
                                stMut->filterText = txt;
                                rebuildFilteredList(e, *ddMut, *stMut);
                            }
                        };
                        pw.entity().set(flecs::Parent{slot})
                            .set<Component::Transform2D>({.position = {pad, pad}, .positionZ = 2u})
                            .add<Component::Transform2DGpu>()
                            .set<Component::UITextInput>(search);
                    }

                    st->listEntity = pw.entity().set(flecs::Parent{slot})
                        .set<Component::Transform2D>({.position = {pad, pad + searchH}, .positionZ = 2u})
                        .add<Component::Transform2DGpu>()
                        .set<Component::UIScrollList>({.size = {popSize.x - 2.f * pad, listH}});
                    rebuildFilteredList(e, *d, *st);
                },
                .onDismiss = [e](flecs::entity) {
                    if (!e.is_alive()) return;
                    if (auto* st = e.try_get_mut<Component::UIDropdownState>()) {
                        st->open = false;
                        st->popup = flecs::entity{};
                        st->listEntity = flecs::entity{};
                        setChevronKind(*st, false);
                    }
                }
            });
    }

    inline void buildDropdownParts(flecs::entity e, const Component::UIDropdown& dd, Component::UIDropdownState& state) {
        flecs::world w = e.world();
        const auto* th = UI::Style::tryGetTheme(w);
        const flecs::entity quad = UI::Style::resolveMesh(w, {});
        const flecs::entity iconPipe = UI::Style::resolveSurfacePipeline(w, {}, 0.85f);

        Component::UIButton btn{};
        btn.size = dd.size;
        btn.text = currentLabel(dd);
        btn.align = Lu::TextAlign::Left;
        btn.fontSize = dd.fontSize;
        btn.enabled = dd.enabled;
        btn.useStyle = true;
        btn.customStyle = true;
        btn.style = th ? th->buttonSecondary : UI::Themes::ArcaneObsidian().buttonSecondary;
        btn.onClicked = [e](flecs::entity) {
            if (!e.is_alive()) return;
            auto* d = e.try_get_mut<Component::UIDropdown>();
            auto* st = e.try_get_mut<Component::UIDropdownState>();
            if (!d || !st || !d->enabled) return;
            if (st->open) {
                destroyEntity(st->popup);
                st->open = false;
                st->listEntity = flecs::entity{};
                setChevronKind(*st, false);
            } else {
                openPopup(e, *d, *st);
            }
        };

        state.triggerBtn = w.entity().set(flecs::Parent{e})
            .set<Component::Transform2D>({.positionZ = 1u})
            .add<Component::Transform2DGpu>()
            .set<Component::UIButton>(btn);

        if (quad.id() != 0 && iconPipe.id() != 0) {
            const float cs = 14.f;
            state.chevronTransform = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.position = {dd.size.x - cs - 10.f, (dd.size.y - cs) * 0.5f},
                                              .positionZ = 6u, .scale = {cs, cs}})
                .add<Component::Transform2DGpu>();
            state.chevronMesh = w.entity().set(flecs::Parent{state.chevronTransform})
                .set(Component::Mesh2D{
                    .mesh = quad, .pipeline = iconPipe,
                    .color = th ? th->accent : glm::vec4(0.22f, 0.74f, 0.96f, 1.f),
                    .params = glm::vec4(0.f, 2.2f, 0.f, static_cast<float>(UI::ShapeKind::ChevronDown) * 4.f)
                });
        }
        state.appliedIndex = dd.selectedIndex;
        e.set<Component::UIRect>({dd.size});
    }

    // ---- UIStepper helpers ----
    inline void destroyStepperParts(Component::UIStepperState& s) {
        destroyEntity(s.prevBtn);
        destroyEntity(s.nextBtn);
        destroyEntity(s.valueBgTransform);   s.valueBgMesh = flecs::entity{};
        destroyEntity(s.valueTextTransform); s.valueTextLeaf = flecs::entity{};
    }

    inline void buildStepperParts(flecs::entity e, const Component::UIStepper& st, Component::UIStepperState& state) {
        flecs::world w = e.world();
        const auto* th = UI::Style::tryGetTheme(w);
        const flecs::entity quad = UI::Style::resolveMesh(w, {});
        const flecs::entity crispPipe = UI::Style::resolveSurfacePipeline(w, {}, 1.0f);
        const flecs::entity font = UI::Style::resolveFont(w, {});
        const flecs::entity fontPipe = UI::Style::resolveFontPipeline(w, {});

        const float btnW = std::min(st.size.y, 38.f);
        const float midW = std::max(16.f, st.size.x - 2.f * btnW - 4.f);

        auto makeArrowBtn = [&](uint8_t icon, float x, int dir) {
            Component::UIButton b{};
            b.size = {btnW, st.size.y};
            b.iconKind = icon;
            b.iconSize = {14.f, 14.f};
            b.enabled = st.enabled;
            b.useStyle = true;
            b.customStyle = true;
            b.style = th ? th->buttonSecondary : UI::Themes::ArcaneObsidian().buttonSecondary;
            b.onClicked = [e, dir](flecs::entity) {
                if (!e.is_alive()) return;
                auto* comp = e.try_get_mut<Component::UIStepper>();
                if (!comp || !comp->enabled || comp->options.empty()) return;
                const uint32_t n = static_cast<uint32_t>(comp->options.size());
                uint32_t next = comp->selectedIndex;
                if (dir < 0) {
                    if (next > 0u) --next;
                    else if (comp->wrapAround) next = n - 1u;
                } else {
                    if (next + 1u < n) ++next;
                    else if (comp->wrapAround) next = 0u;
                }
                if (next != comp->selectedIndex) {
                    comp->selectedIndex = next;
                    if (comp->onChanged) comp->onChanged(e, next);
                }
            };
            return w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.position = {x, 0.f}, .positionZ = 2u})
                .add<Component::Transform2DGpu>()
                .set<Component::UIButton>(b);
        };

        state.prevBtn = makeArrowBtn(UI::ShapeKind::ChevronLeft, 0.f, -1);
        state.nextBtn = makeArrowBtn(UI::ShapeKind::ChevronRight, st.size.x - btnW, +1);

        if (quad.id() != 0 && crispPipe.id() != 0) {
            const Component::UISurface slotSurf = th ? th->slot.idle : UI::Themes::ArcaneObsidian().slot.idle;
            state.valueBgTransform = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.position = {btnW + 2.f, 0.f}, .positionZ = 1u, .scale = {midW, st.size.y}})
                .add<Component::Transform2DGpu>();
            state.valueBgMesh = w.entity().set(flecs::Parent{state.valueBgTransform})
                .set(Component::Mesh2D{
                    .mesh = quad, .pipeline = crispPipe, .color = slotSurf.fill,
                    .params = UI::Style::encodeSurfaceParams(slotSurf), .extra = slotSurf.border
                });
        }

        const std::string label = st.selectedIndex < st.options.size() ? st.options[st.selectedIndex] : "";
        if (font.id() != 0 && fontPipe.id() != 0) {
            const auto metrics = Core::GetAssetManager().measureText(font, label, st.fontSize, 1.f, 0.f);
            state.valueTextTransform = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({
                    .position = {btnW + 2.f + midW * 0.5f, std::max(0.f, (st.size.y - metrics.size.y) * 0.5f)},
                    .positionZ = 3u
                })
                .add<Component::Transform2DGpu>();
            state.valueTextLeaf = w.entity().set(flecs::Parent{state.valueTextTransform})
                .set(Component::Text2D{
                    .text = label, .font = font, .pipeline = fontPipe,
                    .color = th ? th->buttonPrimary.textColor : glm::vec4(0.92f, 0.95f, 0.98f, 1.f),
                    .size = st.fontSize, .align = Lu::TextAlign::Center
                });
        }
        state.appliedIndex = st.selectedIndex;
        e.set<Component::UIRect>({st.size});
    }

    // ---- UISegmentedControl helpers ----
    inline void destroySegmentedParts(Component::UISegmentedControlState& s) {
        for (auto& h : s.segmentHits) destroyEntity(h);
        s.segmentHits.clear();
        for (auto& l : s.segmentLabels) destroyEntity(l);
        s.segmentLabels.clear();
        destroyEntity(s.trackTransform); s.trackMesh = flecs::entity{};
        destroyEntity(s.pillTransform);  s.pillMesh = flecs::entity{};
    }

    inline void buildSegmentedParts(flecs::entity e, const Component::UISegmentedControl& sc,
                                    Component::UISegmentedControlState& state) {
        flecs::world w = e.world();
        const auto* th = UI::Style::tryGetTheme(w);
        const flecs::entity quad = UI::Style::resolveMesh(w, {});
        const flecs::entity crispPipe = UI::Style::resolveSurfacePipeline(w, {}, 1.0f);
        const flecs::entity font = UI::Style::resolveFont(w, {});
        const flecs::entity fontPipe = UI::Style::resolveFontPipeline(w, {});

        const uint32_t count = static_cast<uint32_t>(sc.segments.size());
        const uint32_t active = count > 0u ? std::min(sc.selectedIndex, count - 1u) : 0u;
        const float pad = 3.f;
        const float segW = count > 0u ? (sc.size.x - 2.f * pad) / static_cast<float>(count) : sc.size.x;

        if (quad.id() != 0 && crispPipe.id() != 0) {
            const Component::UISurface trackSurf = th ? th->slot.idle : UI::Themes::ArcaneObsidian().slot.idle;
            state.trackTransform = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.positionZ = 0u, .scale = sc.size})
                .add<Component::Transform2DGpu>();
            state.trackMesh = w.entity().set(flecs::Parent{state.trackTransform})
                .set(Component::Mesh2D{
                    .mesh = quad, .pipeline = crispPipe, .color = trackSurf.fill,
                    .params = UI::Style::encodeSurfaceParams(trackSurf), .extra = trackSurf.border
                });

            if (count > 0u) {
                Component::UISurface pillSurf = th ? th->buttonPrimary.selected : UI::Themes::ArcaneObsidian().buttonPrimary.selected;
                pillSurf.cornerRadius = std::max(3.f, trackSurf.cornerRadius - 2.f);
                state.pillX = pad + static_cast<float>(active) * segW;
                state.pillInitialized = true;
                state.pillTransform = w.entity().set(flecs::Parent{e})
                    .set<Component::Transform2D>({
                        .position = {state.pillX, pad}, .positionZ = 2u,
                        .scale = {std::max(4.f, segW), std::max(4.f, sc.size.y - 2.f * pad)}
                    })
                    .add<Component::Transform2DGpu>();
                state.pillMesh = w.entity().set(flecs::Parent{state.pillTransform})
                    .set(Component::Mesh2D{
                        .mesh = quad, .pipeline = crispPipe, .color = pillSurf.fill,
                        .params = UI::Style::encodeSurfaceParams(pillSurf), .extra = pillSurf.border
                    });
            }
        }

        const glm::vec4 textCol = th ? th->buttonPrimary.textColor : glm::vec4(0.95f, 0.97f, 1.f, 1.f);
        for (uint32_t i = 0; i < count; ++i) {
            const float x = pad + static_cast<float>(i) * segW;
            auto hit = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.position = {x, 0.f}, .positionZ = 3u})
                .add<Component::Transform2DGpu>()
                .set<Component::ClickBox2D>({.size = {segW, sc.size.y}, .enabled = sc.enabled, .blockPointer = true});
            state.segmentHits.push_back(hit);

            if (font.id() != 0 && fontPipe.id() != 0) {
                const auto m = Core::GetAssetManager().measureText(font, sc.segments[i], sc.fontSize, 1.f, 0.f);
                auto lT = w.entity().set(flecs::Parent{e})
                    .set<Component::Transform2D>({
                        .position = {x + segW * 0.5f, std::max(0.f, (sc.size.y - m.size.y) * 0.5f)},
                        .positionZ = 4u
                    })
                    .add<Component::Transform2DGpu>();
                w.entity().set(flecs::Parent{lT})
                    .set(Component::Text2D{
                        .text = sc.segments[i], .font = font, .pipeline = fontPipe,
                        .color = textCol, .size = sc.fontSize, .align = Lu::TextAlign::Center
                    });
                state.segmentLabels.push_back(lT);
            }
        }
        state.appliedIndex = active;
        e.set<Component::UIRect>({sc.size});
    }
} // namespace UIDropdownDetail

struct UIDropdown {
    explicit UIDropdown(flecs::world& world) {
        world.component<Component::UIDropdown>();
        world.component<Component::UIDropdownState>();
        world.component<Component::UIStepper>();
        world.component<Component::UIStepperState>();
        world.component<Component::UISegmentedControl>();
        world.component<Component::UISegmentedControlState>();
        world.import<ClickBox2D>();

        // ---- UIDropdown ----
        world.observer<const Component::UIDropdown>()
            .with<Component::Transform2D>().filter()
            .event(flecs::OnSet)
            .each([](flecs::entity e, const Component::UIDropdown& dd) {
                Component::UIDropdownState state;
                if (auto* prev = e.try_get_mut<Component::UIDropdownState>()) {
                    UIDropdownDetail::destroyDropdownParts(*prev);
                }
                UIDropdownDetail::buildDropdownParts(e, dd, state);
                e.set<Component::UIDropdownState>(state);
            });

        world.observer<const Component::Transform2D>()
            .with<Component::UIDropdown>().filter()
            .without<Component::UIDropdownState>()
            .event(flecs::OnAdd)
            .each([](flecs::entity e, const Component::Transform2D&) {
                if (const auto* dd = e.try_get<Component::UIDropdown>()) {
                    Component::UIDropdownState state;
                    UIDropdownDetail::buildDropdownParts(e, *dd, state);
                    e.set<Component::UIDropdownState>(state);
                }
            });

        world.observer<const Component::UIDropdown>()
            .event(flecs::OnRemove)
            .each([](flecs::entity e, const Component::UIDropdown&) {
                if (auto* st = e.try_get_mut<Component::UIDropdownState>()) {
                    UIDropdownDetail::destroyDropdownParts(*st);
                }
                e.remove<Component::UIDropdownState>();
            });

        world.system<Component::UIDropdown, Component::UIDropdownState, const Component::InputState>("UIDropdown sync")
            .each([](flecs::entity e, Component::UIDropdown& dd, Component::UIDropdownState& state,
                     const Component::InputState& input) {
                flecs::world w = e.world();
                if (dd.enabled) {
                    const auto* fctx = w.try_get<Component::UIFocusContext>();
                    if (fctx && fctx->focused == e) {
                        if (input.wasKeyPressedThisFrame(KeyCode::keyEnter) || input.wasKeyPressedThisFrame(KeyCode::keySpace)) {
                            if (state.open) {
                                UIDropdownDetail::destroyEntity(state.popup);
                                state.open = false;
                                state.listEntity = flecs::entity{};
                                UIDropdownDetail::setChevronKind(state, false);
                            } else {
                                UIDropdownDetail::openPopup(e, dd, state);
                            }
                        } else if (!dd.options.empty()) {
                            const uint32_t n = static_cast<uint32_t>(dd.options.size());
                            if (input.wasKeyPressedThisFrame(KeyCode::keyDown) && dd.selectedIndex + 1u < n) {
                                ++dd.selectedIndex;
                                if (dd.onSelected) dd.onSelected(e, dd.selectedIndex);
                            } else if (input.wasKeyPressedThisFrame(KeyCode::keyUp) && dd.selectedIndex > 0u) {
                                --dd.selectedIndex;
                                if (dd.onSelected) dd.onSelected(e, dd.selectedIndex);
                            }
                        }
                    }
                }
                if (dd.selectedIndex != state.appliedIndex && state.triggerBtn.id() != 0 && state.triggerBtn.is_alive()) {
                    state.appliedIndex = dd.selectedIndex;
                    if (auto* btn = state.triggerBtn.try_get_mut<Component::UIButton>()) {
                        btn->text = UIDropdownDetail::currentLabel(dd);
                    }
                }
            });

        // ---- UIStepper ----
        world.observer<const Component::UIStepper>()
            .with<Component::Transform2D>().filter()
            .event(flecs::OnSet)
            .each([](flecs::entity e, const Component::UIStepper& st) {
                Component::UIStepperState state;
                if (auto* prev = e.try_get_mut<Component::UIStepperState>()) {
                    UIDropdownDetail::destroyStepperParts(*prev);
                }
                UIDropdownDetail::buildStepperParts(e, st, state);
                e.set<Component::UIStepperState>(state);
            });

        world.observer<const Component::Transform2D>()
            .with<Component::UIStepper>().filter()
            .without<Component::UIStepperState>()
            .event(flecs::OnAdd)
            .each([](flecs::entity e, const Component::Transform2D&) {
                if (const auto* st = e.try_get<Component::UIStepper>()) {
                    Component::UIStepperState state;
                    UIDropdownDetail::buildStepperParts(e, *st, state);
                    e.set<Component::UIStepperState>(state);
                }
            });

        world.observer<const Component::UIStepper>()
            .event(flecs::OnRemove)
            .each([](flecs::entity e, const Component::UIStepper&) {
                if (auto* st = e.try_get_mut<Component::UIStepperState>()) {
                    UIDropdownDetail::destroyStepperParts(*st);
                }
                e.remove<Component::UIStepperState>();
            });

        world.system<Component::UIStepper, Component::UIStepperState, const Component::InputState>("UIStepper sync")
            .each([](flecs::entity e, Component::UIStepper& st, Component::UIStepperState& state,
                     const Component::InputState& input) {
                if (st.enabled && !st.options.empty()) {
                    const auto* fctx = e.world().try_get<Component::UIFocusContext>();
                    if (fctx && fctx->focused == e) {
                        const uint32_t n = static_cast<uint32_t>(st.options.size());
                        uint32_t next = st.selectedIndex;
                        if (input.wasKeyPressedThisFrame(KeyCode::keyLeft)) {
                            if (next > 0u) --next;
                            else if (st.wrapAround) next = n - 1u;
                        } else if (input.wasKeyPressedThisFrame(KeyCode::keyRight)) {
                            if (next + 1u < n) ++next;
                            else if (st.wrapAround) next = 0u;
                        }
                        if (next != st.selectedIndex) {
                            st.selectedIndex = next;
                            if (st.onChanged) st.onChanged(e, next);
                        }
                    }
                }
                if (st.selectedIndex != state.appliedIndex && state.valueTextLeaf.id() != 0 && state.valueTextLeaf.is_alive()) {
                    state.appliedIndex = st.selectedIndex;
                    auto tx = state.valueTextLeaf.get<Component::Text2D>();
                    tx.text = st.selectedIndex < st.options.size() ? st.options[st.selectedIndex] : "";
                    state.valueTextLeaf.set<Component::Text2D>(tx);
                }
            });

        // ---- UISegmentedControl ----
        world.observer<const Component::UISegmentedControl>()
            .with<Component::Transform2D>().filter()
            .event(flecs::OnSet)
            .each([](flecs::entity e, const Component::UISegmentedControl& sc) {
                Component::UISegmentedControlState state;
                if (auto* prev = e.try_get_mut<Component::UISegmentedControlState>()) {
                    UIDropdownDetail::destroySegmentedParts(*prev);
                }
                UIDropdownDetail::buildSegmentedParts(e, sc, state);
                e.set<Component::UISegmentedControlState>(state);
            });

        world.observer<const Component::Transform2D>()
            .with<Component::UISegmentedControl>().filter()
            .without<Component::UISegmentedControlState>()
            .event(flecs::OnAdd)
            .each([](flecs::entity e, const Component::Transform2D&) {
                if (const auto* sc = e.try_get<Component::UISegmentedControl>()) {
                    Component::UISegmentedControlState state;
                    UIDropdownDetail::buildSegmentedParts(e, *sc, state);
                    e.set<Component::UISegmentedControlState>(state);
                }
            });

        world.observer<const Component::UISegmentedControl>()
            .event(flecs::OnRemove)
            .each([](flecs::entity e, const Component::UISegmentedControl&) {
                if (auto* st = e.try_get_mut<Component::UISegmentedControlState>()) {
                    UIDropdownDetail::destroySegmentedParts(*st);
                }
                e.remove<Component::UISegmentedControlState>();
            });

        world.system<Component::UISegmentedControl, Component::UISegmentedControlState, const Component::InputState>("UISegmentedControl update")
            .each([](flecs::iter& it, size_t row, Component::UISegmentedControl& sc,
                     Component::UISegmentedControlState& state, const Component::InputState& input) {
                const flecs::entity e = it.entity(row);
                const uint32_t count = static_cast<uint32_t>(sc.segments.size());
                if (count == 0u) return;

                if (sc.enabled) {
                    for (uint32_t i = 0; i < state.segmentHits.size() && i < count; ++i) {
                        if (state.segmentHits[i].id() != 0 && state.segmentHits[i].is_alive() &&
                            state.segmentHits[i].has<Component::ClickBox2DClicked>()) {
                            if (sc.selectedIndex != i) {
                                sc.selectedIndex = i;
                                if (sc.onChanged) sc.onChanged(e, i);
                            }
                        }
                    }
                    const auto* fctx = e.world().try_get<Component::UIFocusContext>();
                    if (fctx && fctx->focused == e) {
                        if (input.wasKeyPressedThisFrame(KeyCode::keyLeft) && sc.selectedIndex > 0u) {
                            --sc.selectedIndex;
                            if (sc.onChanged) sc.onChanged(e, sc.selectedIndex);
                        } else if (input.wasKeyPressedThisFrame(KeyCode::keyRight) && sc.selectedIndex + 1u < count) {
                            ++sc.selectedIndex;
                            if (sc.onChanged) sc.onChanged(e, sc.selectedIndex);
                        }
                    }
                }
                sc.selectedIndex = std::min(sc.selectedIndex, count - 1u);

                if (state.pillTransform.id() != 0 && state.pillTransform.is_alive()) {
                    const float pad = 3.f;
                    const float segW = (sc.size.x - 2.f * pad) / static_cast<float>(count);
                    const float targetX = pad + static_cast<float>(sc.selectedIndex) * segW;
                    if (!state.pillInitialized || sc.smoothTime <= 0.f) {
                        state.pillX = targetX;
                        state.pillInitialized = true;
                    } else {
                        const float dt = std::clamp(it.delta_time(), 0.f, 0.1f);
                        const float a = 1.f - std::exp(-dt / sc.smoothTime);
                        state.pillX += (targetX - state.pillX) * a;
                        if (std::fabs(state.pillX - targetX) < 0.1f) state.pillX = targetX;
                    }
                    auto t = state.pillTransform.get<Component::Transform2D>();
                    if (std::fabs(t.position.x - state.pillX) > 0.05f) {
                        t.position.x = state.pillX;
                        state.pillTransform.set<Component::Transform2D>(t);
                    }
                }
            });
    }
};

} // namespace Module
} // namespace Lu
