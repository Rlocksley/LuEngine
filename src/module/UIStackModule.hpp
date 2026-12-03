#pragma once

#include "flecs.h"
#include "UIStack.hpp"
#include "UITheme.hpp"
#include "UIAnchor.hpp"
#include "component/Transform2D.hpp"
#include "component/Transform2DGpu.hpp"
#include "component/Mesh2D.hpp"
#include "component/Clip2D.hpp"
#include <algorithm>
#include <cmath>
#include <vector>

namespace Lu {
namespace Module {

namespace UIStackDetail {
    inline void destroyEntity(flecs::entity& e) {
        if (e.id() != 0 && e.is_alive()) e.destruct();
        e = flecs::entity{};
    }

    inline void destroyParts(Component::UIStackState& s) {
        for (auto& slot : s.slots) destroyEntity(slot);
        s.slots.clear();
        destroyEntity(s.backgroundTransform);
        s.backgroundMesh = flecs::entity{};
        destroyEntity(s.clip);
        destroyEntity(s.content);
    }

    struct MeasuredChild {
        flecs::entity entity;
        glm::vec2 size{0.f, 0.f};
        glm::vec4 margin{0.f}; // {top, right, bottom, left}
        float flexWeight{0.f};
        bool visible{true};
    };

    inline MeasuredChild measureChild(flecs::entity child) {
        MeasuredChild m{};
        m.entity = child;

        glm::vec2 base{0.f, 0.f};
        if (const auto* rect = child.try_get<Component::UIRect>()) {
            base = rect->size;
        }
        if (const auto* li = child.try_get<Component::UILayoutItem>()) {
            m.visible = li->visible;
            m.margin = li->margin;
            m.flexWeight = std::max(0.f, li->flexWeight);
            if (li->size.x > 0.f) base.x = li->size.x;
            if (li->size.y > 0.f) base.y = li->size.y;
            base = glm::max(base, li->minSize);
        }
        m.size = glm::max(base, glm::vec2(0.f));
        return m;
    }

    inline void setEntityPos(flecs::entity e, const glm::vec2 pos) {
        if (!e.is_alive()) return;
        if (const auto* t = e.try_get<Component::Transform2D>()) {
            if (std::fabs(t->position.x - pos.x) > 0.05f || std::fabs(t->position.y - pos.y) > 0.05f) {
                auto nt = *t;
                nt.position = pos;
                e.set<Component::Transform2D>(nt);
            }
        }
    }

    inline glm::vec2 layoutChildren(flecs::entity stackEntity, const Component::UIStack& stack,
                                    Component::UIStackState& state) {
        // Collect layout items in deterministic order: owned slots first, then any extra children
        // attached directly to state.content or stackEntity with UILayoutItem / UIRect.
        std::vector<flecs::entity> ordered;
        ordered.reserve(state.slots.size() + 8);
        for (flecs::entity s : state.slots) {
            if (s.id() != 0 && s.is_alive()) ordered.push_back(s);
        }

        auto appendUnlisted = [&](flecs::entity parent, bool requireLayoutTag) {
            if (parent.id() == 0 || !parent.is_alive()) return;
            parent.children([&](flecs::entity ch) {
                if (ch == state.backgroundTransform || ch == state.clip || ch == state.content) return;
                if (requireLayoutTag && !ch.has<Component::UILayoutItem>() && !ch.has<Component::UIRect>()) return;
                if (!ch.has<Component::Transform2D>()) return;
                if (std::find(ordered.begin(), ordered.end(), ch) == ordered.end()) {
                    ordered.push_back(ch);
                }
            });
        };
        appendUnlisted(state.content, false);
        appendUnlisted(stackEntity, true);

        std::vector<MeasuredChild> items;
        items.reserve(ordered.size());
        for (flecs::entity ch : ordered) {
            MeasuredChild mc = measureChild(ch);
            if (mc.visible) items.push_back(mc);
        }

        const float padTop    = stack.padding.x;
        const float padRight  = stack.padding.y;
        const float padBottom = stack.padding.z;
        const float padLeft   = stack.padding.w;

        const bool hasFixedW = stack.size.x > 0.f;
        const bool hasFixedH = stack.size.y > 0.f;
        const float innerFixedW = std::max(0.f, stack.size.x - padLeft - padRight);
        const float innerFixedH = std::max(0.f, stack.size.y - padTop - padBottom);

        glm::vec2 contentSpan{0.f, 0.f};

        if (stack.direction == Component::UIStackDirection::Horizontal ||
            stack.direction == Component::UIStackDirection::Vertical) {
            const bool horiz = (stack.direction == Component::UIStackDirection::Horizontal);
            const float mainGap = horiz ? stack.spacing.x : stack.spacing.y;
            const float fixedMain = horiz ? (hasFixedW ? innerFixedW : 0.f) : (hasFixedH ? innerFixedH : 0.f);
            const float fixedCross = horiz ? (hasFixedH ? innerFixedH : 0.f) : (hasFixedW ? innerFixedW : 0.f);

            float sumMain = 0.f;
            float maxCross = 0.f;
            float totalFlex = 0.f;
            for (size_t i = 0; i < items.size(); ++i) {
                const auto& it = items[i];
                const float itemMain = horiz
                    ? (it.size.x + it.margin.w + it.margin.y)
                    : (it.size.y + it.margin.x + it.margin.z);
                const float itemCross = horiz
                    ? (it.size.y + it.margin.x + it.margin.z)
                    : (it.size.x + it.margin.w + it.margin.y);
                sumMain += itemMain;
                if (i + 1 < items.size()) sumMain += mainGap;
                maxCross = std::max(maxCross, itemCross);
                totalFlex += it.flexWeight;
            }

            // Flex distribution along main axis when fixed size is given
            const float extraMain = (fixedMain > 0.f && totalFlex > 0.f)
                ? std::max(0.f, fixedMain - sumMain) : 0.f;
            if (extraMain > 0.f) {
                for (auto& it : items) {
                    if (it.flexWeight > 0.f) {
                        const float add = extraMain * (it.flexWeight / totalFlex);
                        if (horiz) it.size.x += add;
                        else it.size.y += add;
                        if (auto* rect = it.entity.try_get_mut<Component::UIRect>()) {
                            if (horiz) rect->size.x = it.size.x;
                            else rect->size.y = it.size.y;
                        }
                    }
                }
                sumMain += extraMain;
            }

            const float resolvedMain = fixedMain > 0.f ? fixedMain : sumMain;
            const float resolvedCross = fixedCross > 0.f ? fixedCross : maxCross;

            float cursorMain = 0.f;
            float gap = mainGap;
            if (fixedMain > sumMain && !items.empty()) {
                const float rem = fixedMain - sumMain;
                switch (stack.justifyContent) {
                    case Component::UIJustify::Start: break;
                    case Component::UIJustify::Center: cursorMain = rem * 0.5f; break;
                    case Component::UIJustify::End:    cursorMain = rem; break;
                    case Component::UIJustify::SpaceBetween:
                        if (items.size() > 1) gap = mainGap + rem / static_cast<float>(items.size() - 1);
                        break;
                    case Component::UIJustify::SpaceEvenly:
                        gap = mainGap + rem / static_cast<float>(items.size() + 1);
                        cursorMain = rem / static_cast<float>(items.size() + 1);
                        break;
                }
            }

            for (const auto& it : items) {
                const float mTop = it.margin.x, mRight = it.margin.y, mBottom = it.margin.z, mLeft = it.margin.w;
                float crossPos = 0.f;
                const float itemCrossSize = horiz ? it.size.y : it.size.x;
                const float itemCrossMarginStart = horiz ? mTop : mLeft;
                const float itemCrossMarginEnd = horiz ? mBottom : mRight;
                const float availCross = std::max(0.f, resolvedCross - itemCrossMarginStart - itemCrossMarginEnd);

                switch (stack.alignItems) {
                    case Component::UIAlign::Start:
                    case Component::UIAlign::Stretch:
                        crossPos = itemCrossMarginStart;
                        break;
                    case Component::UIAlign::Center:
                        crossPos = itemCrossMarginStart + std::max(0.f, (availCross - itemCrossSize) * 0.5f);
                        break;
                    case Component::UIAlign::End:
                        crossPos = itemCrossMarginStart + std::max(0.f, availCross - itemCrossSize);
                        break;
                }

                // Children attached directly to stackEntity need padding added; children under state.content do not
                const bool underContent = (it.entity.parent() == state.content);
                const glm::vec2 baseOffset = underContent ? glm::vec2(0.f) : glm::vec2(padLeft, padTop);

                if (horiz) {
                    const float x = cursorMain + mLeft;
                    setEntityPos(it.entity, baseOffset + glm::vec2(x, crossPos));
                    cursorMain += it.size.x + mLeft + mRight + gap;
                } else {
                    const float y = cursorMain + mTop;
                    setEntityPos(it.entity, baseOffset + glm::vec2(crossPos, y));
                    cursorMain += it.size.y + mTop + mBottom + gap;
                }
            }

            contentSpan = horiz ? glm::vec2(sumMain, resolvedCross) : glm::vec2(resolvedCross, sumMain);
        } else if (stack.direction == Component::UIStackDirection::WrapHorizontal) {
            const float limitW = hasFixedW ? innerFixedW : 1e9f;
            float x = 0.f, y = 0.f, rowH = 0.f, maxW = 0.f;
            for (const auto& it : items) {
                const float wTotal = it.size.x + it.margin.w + it.margin.y;
                const float hTotal = it.size.y + it.margin.x + it.margin.z;
                if (x > 0.f && x + wTotal > limitW + 0.5f) {
                    x = 0.f;
                    y += rowH + stack.spacing.y;
                    rowH = 0.f;
                }
                const bool underContent = (it.entity.parent() == state.content);
                const glm::vec2 baseOffset = underContent ? glm::vec2(0.f) : glm::vec2(padLeft, padTop);
                setEntityPos(it.entity, baseOffset + glm::vec2(x + it.margin.w, y + it.margin.x));
                x += wTotal;
                maxW = std::max(maxW, x);
                x += stack.spacing.x;
                rowH = std::max(rowH, hTotal);
            }
            contentSpan = {maxW, y + rowH};
        } else {
            // WrapVertical
            const float limitH = hasFixedH ? innerFixedH : 1e9f;
            float x = 0.f, y = 0.f, colW = 0.f, maxH = 0.f;
            for (const auto& it : items) {
                const float wTotal = it.size.x + it.margin.w + it.margin.y;
                const float hTotal = it.size.y + it.margin.x + it.margin.z;
                if (y > 0.f && y + hTotal > limitH + 0.5f) {
                    y = 0.f;
                    x += colW + stack.spacing.x;
                    colW = 0.f;
                }
                const bool underContent = (it.entity.parent() == state.content);
                const glm::vec2 baseOffset = underContent ? glm::vec2(0.f) : glm::vec2(padLeft, padTop);
                setEntityPos(it.entity, baseOffset + glm::vec2(x + it.margin.w, y + it.margin.x));
                y += hTotal;
                maxH = std::max(maxH, y);
                y += stack.spacing.y;
                colW = std::max(colW, wTotal);
            }
            contentSpan = {x + colW, maxH};
        }

        const glm::vec2 totalSize{
            hasFixedW ? stack.size.x : (contentSpan.x + padLeft + padRight),
            hasFixedH ? stack.size.y : (contentSpan.y + padTop + padBottom)
        };
        return totalSize;
    }

    inline void buildParts(flecs::entity e, const Component::UIStack& stack,
                           const Component::Transform2D& transform, Component::UIStackState& state) {
        flecs::world w = e.world();

        const bool wantBg = stack.useSurface || stack.backgroundColor.a > 0.001f;
        if (wantBg) {
            const flecs::entity mesh = UI::Style::resolveMesh(w, stack.mesh);
            const glm::vec4 fill = stack.useSurface ? stack.surface.fill : stack.backgroundColor;
            const flecs::entity pipe = UI::Style::resolveSurfacePipeline(w, stack.meshPipeline, fill.a);
            if (mesh.id() != 0 && pipe.id() != 0) {
                state.backgroundTransform = w.entity().set(flecs::Parent{e})
                    .set<Component::Transform2D>({.positionZ = 0u, .scale = glm::max(stack.size, glm::vec2(1.f))})
                    .add<Component::Transform2DGpu>();
                state.backgroundMesh = w.entity().set(flecs::Parent{state.backgroundTransform})
                    .set(Component::Mesh2D{
                        .mesh = mesh,
                        .pipeline = pipe,
                        .color = fill,
                        .params = stack.useSurface ? UI::Style::encodeSurfaceParams(stack.surface) : stack.backgroundParams,
                        .extra = stack.useSurface ? stack.surface.border : stack.backgroundBorder
                    });
            }
        }

        flecs::entity contentParent = e;
        if (stack.clipOverflow) {
            glm::vec2 clipPos = transform.position;
            glm::vec2 clipScale = transform.scale;
            if (const auto* w2d = e.try_get<Component::WorldTransform2D>()) {
                clipPos = w2d->position;
                clipScale = w2d->scale;
            }
            state.appliedClip = Component::Clip2D{clipPos, glm::max(stack.size, glm::vec2(1.f)) * clipScale,
                                                  Component::Clip2DMode::Intersect};
            state.clip = w.entity().set(flecs::Parent{e}).set<Component::Clip2D>(state.appliedClip);
            contentParent = state.clip;
        }

        state.content = w.entity().set(flecs::Parent{contentParent})
            .set<Component::Transform2D>({.position = {stack.padding.w, stack.padding.x}, .positionZ = 1u})
            .add<Component::Transform2DGpu>();

        const uint32_t count = stack.elementCount();
        state.slots.reserve(count);
        for (uint32_t i = 0; i < count; ++i) {
            auto slot = w.entity().set(flecs::Parent{state.content})
                .set<Component::Transform2D>({.positionZ = 1u})
                .add<Component::Transform2DGpu>();
            state.slots.push_back(slot);
            if (i < stack.items.size() && stack.items[i]) stack.items[i](slot, i);
            else if (stack.createItem) stack.createItem(slot, i);
        }

        state.computedSize = layoutChildren(e, stack, state);
        if (state.backgroundTransform.id() != 0 && state.backgroundTransform.is_alive()) {
            auto bt = state.backgroundTransform.get<Component::Transform2D>();
            bt.scale = state.computedSize;
            state.backgroundTransform.set<Component::Transform2D>(bt);
        }
        e.set<Component::UIRect>({state.computedSize});
    }
} // namespace UIStackDetail

struct UIStack {
    explicit UIStack(flecs::world& world) {
        world.component<Component::UIStack>();
        world.component<Component::UIStackState>();

        world.observer<const Component::UIStack>()
            .with<Component::Transform2D>().filter()
            .event(flecs::OnSet)
            .each([](flecs::entity e, const Component::UIStack& stack) {
                Component::UIStackState state;
                if (auto* prev = e.try_get_mut<Component::UIStackState>()) {
                    UIStackDetail::destroyParts(*prev);
                }
                UIStackDetail::buildParts(e, stack, e.get<Component::Transform2D>(), state);
                e.set<Component::UIStackState>(state);
            });

        world.observer<const Component::Transform2D>()
            .with<Component::UIStack>().filter()
            .without<Component::UIStackState>()
            .event(flecs::OnAdd)
            .each([](flecs::entity e, const Component::Transform2D& t) {
                if (const auto* stack = e.try_get<Component::UIStack>()) {
                    Component::UIStackState state;
                    UIStackDetail::buildParts(e, *stack, t, state);
                    e.set<Component::UIStackState>(state);
                }
            });

        world.observer<const Component::UIStack>()
            .event(flecs::OnRemove)
            .each([](flecs::entity e, const Component::UIStack&) {
                if (auto* state = e.try_get_mut<Component::UIStackState>()) {
                    UIStackDetail::destroyParts(*state);
                }
                e.remove<Component::UIStackState>();
            });

        // Zero-rebuild auto-reflow every frame (handles animated UICollapsible / dynamic UILabel / UIRect changes).
        world.system<const Component::WorldTransform2D, const Component::UIStack, Component::UIStackState>("UIStack layout")
            .each([](flecs::iter& it, size_t row, const Component::WorldTransform2D& world2D,
                     const Component::UIStack& stack, Component::UIStackState& state) {
                const flecs::entity e = it.entity(row);
                const glm::vec2 computed = UIStackDetail::layoutChildren(e, stack, state);

                if (std::fabs(computed.x - state.computedSize.x) > 0.05f ||
                    std::fabs(computed.y - state.computedSize.y) > 0.05f) {
                    state.computedSize = computed;
                    if (state.backgroundTransform.id() != 0 && state.backgroundTransform.is_alive()) {
                        auto bt = state.backgroundTransform.get<Component::Transform2D>();
                        bt.scale = computed;
                        state.backgroundTransform.set<Component::Transform2D>(bt);
                    }
                    if (auto* rect = e.try_get_mut<Component::UIRect>()) {
                        rect->size = computed;
                    } else {
                        e.set<Component::UIRect>({computed});
                    }
                    if (auto* li = e.try_get_mut<Component::UILayoutItem>()) {
                        if (stack.size.x <= 0.f) li->size.x = computed.x;
                        if (stack.size.y <= 0.f) li->size.y = computed.y;
                    }
                }

                if (stack.clipOverflow && state.clip.id() != 0 && state.clip.is_alive()) {
                    const Component::Clip2D clip{world2D.position, state.computedSize * world2D.scale,
                                                 Component::Clip2DMode::Intersect};
                    if (clip.position != state.appliedClip.position || clip.size != state.appliedClip.size) {
                        state.appliedClip = clip;
                        state.clip.set<Component::Clip2D>(clip);
                    }
                }
            });
    }
};

} // namespace Module
} // namespace Lu
