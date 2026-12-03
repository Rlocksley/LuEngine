#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

#include "UIDragDrop.hpp"
#include "UITheme.hpp"
#include "UIAnchor.hpp"
#include "UIStack.hpp"
#include "UIScrollList.hpp"
#include "UIScrollMatrix.hpp"
#include "ClickBox2DModule.hpp"
#include "component/Clip2D.hpp"
#include "component/Transform2D.hpp"
#include "component/Transform2DGpu.hpp"
#include "component/Mesh2D.hpp"
#include "component/Text2D.hpp"
#include "component/InputState.hpp"

namespace Lu {
namespace Module {

namespace Detail {

inline void destroyEntity(flecs::entity& e) {
    if (e.id() != 0 && e.is_alive()) {
        e.destruct();
    }
    e = flecs::entity{};
}

template <typename T>
inline T* tryGetMut(flecs::entity e) {
    return (e.id() != 0 && e.is_alive() && e.has<T>()) ? &e.get_mut<T>() : nullptr;
}

template <typename T>
inline T* tryGetMut(flecs::world& w) {
    return w.has<T>() ? &w.get_mut<T>() : nullptr;
}

inline const Component::WorldTransform2D* findAncestorWorldTransform2D(flecs::entity e) {
    for (flecs::entity p = e.parent(); p.is_valid(); p = p.parent()) {
        if (const auto* w = p.try_get<Component::WorldTransform2D>()) return w;
    }
    return nullptr;
}

inline bool isDescendantOrSelf(flecs::entity candidate, flecs::entity ancestor) {
    for (flecs::entity cur = candidate; cur.is_valid(); cur = cur.parent()) {
        if (cur == ancestor) return true;
    }
    return false;
}

inline glm::vec2 effectiveHitSize(const Component::UIDraggable& d) {
    return {
        d.hitSize.x > 0.f ? d.hitSize.x : d.size.x,
        d.hitSize.y > 0.f ? d.hitSize.y : d.size.y
    };
}

inline glm::vec2 clampMoveBounds(glm::vec2 pos, const glm::vec4& bounds) {
    if (bounds.z > bounds.x) pos.x = std::clamp(pos.x, bounds.x, bounds.z);
    if (bounds.w > bounds.y) pos.y = std::clamp(pos.y, bounds.y, bounds.w);
    return pos;
}

inline void restoreClipEscape(flecs::entity e, Component::UIDraggableState& state) {
    if (state.attachedUnclippedOnDrag) {
        if (e.is_alive() && e.has<Component::Clip2D>()) {
            e.remove<Component::Clip2D>();
        }
        state.attachedUnclippedOnDrag = false;
    }
}

inline void setHoverSuppressed(flecs::world& w, Component::ClickBox2DState& cbState, const bool suppressed) {
    cbState.suppressHover = suppressed;
    if (auto* ictx = tryGetMut<Component::UIInputContext>(w)) {
        ictx->suppressHover = suppressed;
    }
}

inline void hideReorderBar(Component::UIDragDropContext& ctx) {
    destroyEntity(ctx.reorderBarTransform);
    ctx.reorderBarMesh = flecs::entity{};
    ctx.hoveredReorderZone = flecs::entity{};
}

inline void showReorderBar(flecs::world& w, Component::UIDragDropContext& ctx,
                           const glm::vec2 pos, const glm::vec2 size, const glm::vec4 color) {
    const flecs::entity quad = UI::Style::resolveMesh(w, {});
    const flecs::entity pipe = UI::Style::resolveSurfacePipeline(w, {}, 1.0f);
    if (quad.id() == 0 || pipe.id() == 0) return;

    if (ctx.reorderBarTransform.id() == 0 || !ctx.reorderBarTransform.is_alive()) {
        ctx.reorderBarTransform = w.entity()
            .set<Component::Clip2D>({{0.f, 0.f}, {0.f, 0.f}, Component::Clip2DMode::Unclipped})
            .set<Component::Transform2D>({.position = pos, .positionZ = UI::Layer::DragLayer - 10u, .scale = size})
            .add<Component::Transform2DGpu>();
        ctx.reorderBarMesh = w.entity().set(flecs::Parent{ctx.reorderBarTransform})
            .set(Component::Mesh2D{.mesh = quad, .pipeline = pipe, .color = color,
                                   .params = glm::vec4(2.f, 0.f, 0.f, 0.f)});
    } else {
        auto t = ctx.reorderBarTransform.get<Component::Transform2D>();
        t.position = pos;
        t.scale = size;
        ctx.reorderBarTransform.set<Component::Transform2D>(t);
        if (ctx.reorderBarMesh.id() != 0 && ctx.reorderBarMesh.is_alive()) {
            auto m = ctx.reorderBarMesh.get<Component::Mesh2D>();
            if (m.color != color) {
                m.color = color;
                ctx.reorderBarMesh.set<Component::Mesh2D>(m);
            }
        }
    }
}

inline void destroyDraggableParts(Component::UIDraggableState& state) {
    destroyEntity(state.visualBack);
    state.visualBackMesh = flecs::entity{};
    destroyEntity(state.visualBody);
    state.visualBodyMesh = flecs::entity{};
    destroyEntity(state.textTransform);
    destroyEntity(state.hit);
}

inline void buildDraggableParts(flecs::entity e, const Component::UIDraggable& d, Component::UIDraggableState& state) {
    destroyDraggableParts(state);
    flecs::world w = e.world();

    if (d.mesh2.id() != 0 && d.meshPipeline2.id() != 0) {
        state.visualBack = w.entity().set(flecs::Parent{e})
            .set<Component::Transform2D>({.position={-12.f, -12.f}, .positionZ=0, .scale=d.size + glm::vec2(24.f)})
            .add<Component::Transform2DGpu>();
        state.visualBackMesh = w.entity().set(flecs::Parent{state.visualBack}).set(Component::Mesh2D{
            .mesh=d.mesh2, .pipeline=d.meshPipeline2,
            .color=d.mesh2Color, .params=d.mesh2Param
        });
        state.appliedMesh2Color = d.mesh2Color;
    }

    if (d.mesh.id() != 0 && d.meshPipeline.id() != 0) {
        state.visualBody = w.entity().set(flecs::Parent{e})
            .set<Component::Transform2D>({.positionZ=1, .scale=d.size})
            .add<Component::Transform2DGpu>();
        state.visualBodyMesh = w.entity().set(flecs::Parent{state.visualBody}).set(Component::Mesh2D{
            .mesh=d.mesh, .pipeline=d.meshPipeline, .texture=d.texture,
            .color=d.color, .uvRect=d.uvRect, .params=d.meshParams
        });
        state.appliedColor = d.color;
    }

    if (!d.text.empty()) {
        const flecs::entity font = UI::Style::resolveFont(w, d.font);
        const flecs::entity fontPipe = UI::Style::resolveFontPipeline(w, d.fontPipeline);
        if (font.id() != 0 && fontPipe.id() != 0) {
            state.textTransform = w.entity().set(flecs::Parent{e})
                .set(d.textTransform).add<Component::Transform2DGpu>();
            w.entity().set(flecs::Parent{state.textTransform}).set(Component::Text2D{
                .text=d.text, .font=font, .pipeline=fontPipe,
                .color=d.textColor, .size=d.fontSize,
                .lineSpacing=d.lineSpacing, .align=d.align, .maxWidth=d.maxWidth
            });
        }
    }

    state.hit = w.entity().set(flecs::Parent{e})
        .set<Component::ClickBox2D>({.position=d.hitOffset, .size=effectiveHitSize(d), .enabled=d.enabled});
}

inline void destroyDropZoneParts(Component::UIDropZoneState& state) {
    destroyEntity(state.visualBack);
    state.visualBackMesh = flecs::entity{};
    destroyEntity(state.visualBody);
    state.visualBodyMesh = flecs::entity{};
    destroyEntity(state.textTransform);
}

inline void buildDropZoneParts(flecs::entity e, const Component::UIDropZone& z, Component::UIDropZoneState& state) {
    destroyDropZoneParts(state);
    flecs::world w = e.world();

    if (z.mesh2.id() != 0 && z.meshPipeline2.id() != 0) {
        state.visualBack = w.entity().set(flecs::Parent{e})
            .set<Component::Transform2D>({.position={-12.f, -12.f}, .positionZ=0, .scale=z.size + glm::vec2(24.f)})
            .add<Component::Transform2DGpu>();
        state.visualBackMesh = w.entity().set(flecs::Parent{state.visualBack}).set(Component::Mesh2D{
            .mesh=z.mesh2, .pipeline=z.meshPipeline2,
            .color=z.mesh2Color, .params=z.mesh2Param
        });
        state.appliedMesh2Color = z.mesh2Color;
    }

    if (z.mesh.id() != 0 && z.meshPipeline.id() != 0) {
        state.visualBody = w.entity().set(flecs::Parent{e})
            .set<Component::Transform2D>({.positionZ=1, .scale=z.size})
            .add<Component::Transform2DGpu>();
        state.visualBodyMesh = w.entity().set(flecs::Parent{state.visualBody}).set(Component::Mesh2D{
            .mesh=z.mesh, .pipeline=z.meshPipeline, .texture=z.texture,
            .color=z.color, .uvRect=z.uvRect, .params=z.meshParams
        });
        state.appliedColor = z.color;
        state.appliedParams = z.meshParams;
    }

    if (!z.text.empty()) {
        const flecs::entity font = UI::Style::resolveFont(w, z.font);
        const flecs::entity fontPipe = UI::Style::resolveFontPipeline(w, z.fontPipeline);
        if (font.id() != 0 && fontPipe.id() != 0) {
            state.textTransform = w.entity().set(flecs::Parent{e})
                .set(z.textTransform).add<Component::Transform2DGpu>();
            w.entity().set(flecs::Parent{state.textTransform}).set(Component::Text2D{
                .text=z.text, .font=font, .pipeline=fontPipe,
                .color=z.textColor, .size=z.fontSize,
                .lineSpacing=z.lineSpacing, .align=z.align, .maxWidth=z.maxWidth
            });
        }
    }
}

inline void cloneVisualSubtree(flecs::world& w, flecs::entity src, flecs::entity dstParent,
                               float alphaScale, flecs::entity meshPipeOverride, flecs::entity fontPipeOverride,
                               flecs::entity skipEntity) {
    src.children([&](flecs::entity child) {
        if (child == skipEntity || child.has<Component::ClickBox2D>() || child.has<Component::Clip2D>()) return;

        const auto* t = child.try_get<Component::Transform2D>();
        const auto* m = child.try_get<Component::Mesh2D>();
        const auto* txt = child.try_get<Component::Text2D>();
        if (!t && !m && !txt) return;

        auto clone = w.entity().set(flecs::Parent{dstParent});
        if (t) {
            clone.set<Component::Transform2D>(*t);
            if (child.has<Component::Transform2DGpu>()) clone.add<Component::Transform2DGpu>();
        }
        if (m) {
            auto copy = *m;
            copy.clip = flecs::entity{};
            if (meshPipeOverride.id() != 0) copy.pipeline = meshPipeOverride;
            copy.color.a *= alphaScale;
            clone.set<Component::Mesh2D>(copy);
        }
        if (txt) {
            auto copy = *txt;
            copy.clip = flecs::entity{};
            if (fontPipeOverride.id() != 0) copy.pipeline = fontPipeOverride;
            copy.color.a *= alphaScale;
            clone.set<Component::Text2D>(copy);
        }

        cloneVisualSubtree(w, child, clone, alphaScale, meshPipeOverride, fontPipeOverride, skipEntity);
    });
}

inline flecs::entity spawnGhost(flecs::world& w, flecs::entity source,
                                const Component::UIDraggable& d, const Component::UIDraggableState& state,
                                const Component::WorldTransform2D& world2D, glm::vec2 initialPos) {
    auto ghost = w.entity()
        .set<Component::Clip2D>({{0.f, 0.f}, {0.f, 0.f}, Component::Clip2DMode::Unclipped})
        .set<Component::Transform2D>({
            .position=initialPos,
            .positionZ=d.dragLayer,
            .rotation=world2D.rotation,
            .scale=world2D.scale * d.ghostScale
        })
        .add<Component::Transform2DGpu>();

    if (d.createGhost) {
        d.createGhost(ghost, source, d.size);
        return ghost;
    }

    const flecs::entity meshPipe = d.ghostMeshPipeline.id() != 0 ? d.ghostMeshPipeline : d.meshPipeline;
    const flecs::entity fontPipe = d.ghostFontPipeline.id() != 0 ? d.ghostFontPipeline : UI::Style::resolveFontPipeline(w, d.fontPipeline);

    if (d.mesh.id() != 0 || !d.text.empty()) {
        if (d.mesh2.id() != 0 && d.meshPipeline2.id() != 0) {
            glm::vec4 c2 = (d.dragMesh2Color.a >= 0.f) ? d.dragMesh2Color : d.mesh2Color;
            c2.a *= d.ghostAlpha;
            auto back = w.entity().set(flecs::Parent{ghost})
                .set<Component::Transform2D>({.position={-12.f, -12.f}, .positionZ=0, .scale=d.size + glm::vec2(24.f)})
                .add<Component::Transform2DGpu>();
            w.entity().set(flecs::Parent{back}).set(Component::Mesh2D{
                .mesh=d.mesh2, .pipeline=d.meshPipeline2, .color=c2, .params=d.mesh2Param
            });
        }
        if (d.mesh.id() != 0 && meshPipe.id() != 0) {
            glm::vec4 bodyColor = (d.dragColor.a >= 0.f) ? d.dragColor : d.color;
            bodyColor.a *= d.ghostAlpha;
            auto body = w.entity().set(flecs::Parent{ghost})
                .set<Component::Transform2D>({.positionZ=1, .scale=d.size})
                .add<Component::Transform2DGpu>();
            w.entity().set(flecs::Parent{body}).set(Component::Mesh2D{
                .mesh=d.mesh, .pipeline=meshPipe, .texture=d.texture,
                .color=bodyColor, .uvRect=d.uvRect, .params=d.meshParams
            });
        }
        if (!d.text.empty()) {
            const flecs::entity font = UI::Style::resolveFont(w, d.font);
            if (font.id() != 0 && fontPipe.id() != 0) {
                glm::vec4 txtColor = d.textColor;
                txtColor.a *= d.ghostAlpha;
                auto txtT = w.entity().set(flecs::Parent{ghost})
                    .set(d.textTransform).add<Component::Transform2DGpu>();
                w.entity().set(flecs::Parent{txtT}).set(Component::Text2D{
                    .text=d.text, .font=font, .pipeline=fontPipe,
                    .color=txtColor, .size=d.fontSize,
                    .lineSpacing=d.lineSpacing, .align=d.align, .maxWidth=d.maxWidth
                });
            }
        }
        return ghost;
    }

    cloneVisualSubtree(w, source, ghost, d.ghostAlpha, d.ghostMeshPipeline, d.ghostFontPipeline, state.hit);
    return ghost;
}

inline void syncDropZoneVisual(const Component::UIDropZone& z, Component::UIDropZoneState& state) {
    if (state.visualBodyMesh.id() != 0 && state.visualBodyMesh.is_alive()) {
        glm::vec4 targetColor = z.color;
        glm::vec4 targetParams = z.meshParams;
        if (z.hovered) {
            if (z.accepted) {
                targetColor = z.hoverColor;
                targetParams = z.hoverMeshParams;
            } else if (z.rejectColor.a >= 0.f) {
                targetColor = z.rejectColor;
            }
        }
        if (targetColor != state.appliedColor || targetParams != state.appliedParams) {
            state.appliedColor = targetColor;
            state.appliedParams = targetParams;
            auto mesh = state.visualBodyMesh.get<Component::Mesh2D>();
            mesh.color = targetColor;
            mesh.params = targetParams;
            state.visualBodyMesh.set<Component::Mesh2D>(mesh);
        }
    }
    if (state.visualBackMesh.id() != 0 && state.visualBackMesh.is_alive()) {
        const glm::vec4 targetBack = (z.hovered && z.accepted) ? z.hoverMesh2Color : z.mesh2Color;
        if (targetBack != state.appliedMesh2Color) {
            state.appliedMesh2Color = targetBack;
            auto mesh = state.visualBackMesh.get<Component::Mesh2D>();
            mesh.color = targetBack;
            state.visualBackMesh.set<Component::Mesh2D>(mesh);
        }
    }
}

inline void syncDraggableVisual(const Component::UIDraggable& d, Component::UIDraggableState& state) {
    if (state.visualBodyMesh.id() != 0 && state.visualBodyMesh.is_alive()) {
        glm::vec4 targetColor = d.color;
        if (d.dragging && d.dragColor.a >= 0.f) targetColor = d.dragColor;
        else if ((d.hovered || d.pressed) && d.hoverColor.a >= 0.f) targetColor = d.hoverColor;
        if (targetColor != state.appliedColor) {
            state.appliedColor = targetColor;
            auto mesh = state.visualBodyMesh.get<Component::Mesh2D>();
            mesh.color = targetColor;
            state.visualBodyMesh.set<Component::Mesh2D>(mesh);
        }
    }
    if (state.visualBackMesh.id() != 0 && state.visualBackMesh.is_alive()) {
        const glm::vec4 targetBack = (d.dragging && d.dragMesh2Color.a >= 0.f) ? d.dragMesh2Color : d.mesh2Color;
        if (targetBack != state.appliedMesh2Color) {
            state.appliedMesh2Color = targetBack;
            auto mesh = state.visualBackMesh.get<Component::Mesh2D>();
            mesh.color = targetBack;
            state.visualBackMesh.set<Component::Mesh2D>(mesh);
        }
    }
}

inline void resetContextOnDraggableRemoval(flecs::entity e) {
    flecs::world w = e.world();
    auto* ctx = tryGetMut<Component::UIDragDropContext>(w);
    if (!ctx) return;

    if (ctx->pendingDraggable == e) {
        ctx->pendingDraggable = flecs::entity{};
    }
    if (ctx->activeDraggable == e) {
        if (ctx->hoveredZone.id() != 0 && ctx->hoveredZone.is_alive()) {
            if (auto* z = tryGetMut<Component::UIDropZone>(ctx->hoveredZone)) {
                z->hovered = false;
                z->accepted = false;
                if (auto* zs = tryGetMut<Component::UIDropZoneState>(ctx->hoveredZone)) {
                    syncDropZoneVisual(*z, *zs);
                }
            }
        }
        hideReorderBar(*ctx);
        destroyEntity(ctx->ghost);
        ctx->hoveredZone = flecs::entity{};
        ctx->activeDraggable = flecs::entity{};
        ctx->dragging = false;
        if (auto* cb = tryGetMut<Component::ClickBox2DState>(w)) {
            setHoverSuppressed(w, *cb, false);
        }
    }
}

} // namespace Detail

// Drag and drop module for 2D entities (UIDraggable + UIDropZone + UIDragReorderZone).
// Supports Move (with Clip2DMode::Unclipped escapeClipOnDrag) and Ghost modes, UIMouseModifiers forwarding,
// edge auto-scrolling of UIScrollList & UIScrollMatrix, onDropOutside, and glowing SDF reorder bars.
struct UIDragDrop {
    explicit UIDragDrop(flecs::world& world) {
        world.component<Component::UIDraggable>();
        world.component<Component::UIDraggableState>();
        world.component<Component::UIDropZone>();
        world.component<Component::UIDropZoneState>();
        world.component<Component::UIDragReorderZone>();
        world.component<Component::UIDragDropContext>().add(flecs::Singleton);
        world.set<Component::UIDragDropContext>({});

        world.import<ClickBox2D>();

        // ---- UIDraggable lifecycle ----
        world.observer<const Component::UIDraggable>()
            .with<Component::Transform2D>().filter()
            .event(flecs::OnSet)
            .each([](flecs::entity e, const Component::UIDraggable& d) {
                Component::UIDraggableState state;
                if (auto* prev = Detail::tryGetMut<Component::UIDraggableState>(e)) {
                    state.originPosition = prev->originPosition;
                    state.hasOrigin = prev->hasOrigin;
                    state.startPosition = prev->startPosition;
                    state.startLayer = prev->startLayer;
                    state.attachedUnclippedOnDrag = prev->attachedUnclippedOnDrag;
                    Detail::destroyDraggableParts(*prev);
                }
                if (!state.hasOrigin) {
                    state.originPosition = e.get<Component::Transform2D>().position;
                    state.hasOrigin = true;
                }
                Detail::buildDraggableParts(e, d, state);
                e.set<Component::UIDraggableState>(state);
            });

        world.observer<const Component::Transform2D>()
            .with<Component::UIDraggable>().filter()
            .without<Component::UIDraggableState>()
            .event(flecs::OnAdd)
            .each([](flecs::entity e, const Component::Transform2D& t) {
                if (const auto* d = e.try_get<Component::UIDraggable>()) {
                    Component::UIDraggableState state;
                    state.originPosition = t.position;
                    state.hasOrigin = true;
                    Detail::buildDraggableParts(e, *d, state);
                    e.set<Component::UIDraggableState>(state);
                }
            });

        world.observer<const Component::UIDraggable>()
            .event(flecs::OnRemove)
            .each([](flecs::entity e, const Component::UIDraggable&) {
                if (auto* state = Detail::tryGetMut<Component::UIDraggableState>(e)) {
                    Detail::restoreClipEscape(e, *state);
                    Detail::destroyDraggableParts(*state);
                }
                Detail::resetContextOnDraggableRemoval(e);
                e.remove<Component::UIDraggableState>();
            });

        // ---- UIDropZone lifecycle ----
        world.observer<const Component::UIDropZone>()
            .with<Component::Transform2D>().filter()
            .event(flecs::OnSet)
            .each([](flecs::entity e, const Component::UIDropZone& z) {
                Component::UIDropZoneState state;
                if (auto* prev = Detail::tryGetMut<Component::UIDropZoneState>(e)) {
                    Detail::destroyDropZoneParts(*prev);
                }
                Detail::buildDropZoneParts(e, z, state);
                e.set<Component::UIDropZoneState>(state);
            });

        world.observer<const Component::Transform2D>()
            .with<Component::UIDropZone>().filter()
            .without<Component::UIDropZoneState>()
            .event(flecs::OnAdd)
            .each([](flecs::entity e, const Component::Transform2D&) {
                if (const auto* z = e.try_get<Component::UIDropZone>()) {
                    Component::UIDropZoneState state;
                    Detail::buildDropZoneParts(e, *z, state);
                    e.set<Component::UIDropZoneState>(state);
                }
            });

        world.observer<const Component::UIDropZone>()
            .event(flecs::OnRemove)
            .each([](flecs::entity e, const Component::UIDropZone&) {
                flecs::world ew = e.world();
                if (auto* ctx = Detail::tryGetMut<Component::UIDragDropContext>(ew)) {
                    if (ctx->hoveredZone == e) ctx->hoveredZone = flecs::entity{};
                }
                if (auto* state = Detail::tryGetMut<Component::UIDropZoneState>(e)) {
                    Detail::destroyDropZoneParts(*state);
                }
                e.remove<Component::UIDropZoneState>();
            });

        // ---- Queries ----
        auto dragQuery = world.query_builder<
            const Component::WorldTransform2D,
            Component::UIDraggable,
            Component::UIDraggableState>()
            .build();

        auto zoneQuery = world.query_builder<
            const Component::WorldTransform2D,
            Component::UIDropZone,
            Component::UIDropZoneState,
            const Component::EffectiveClip2D*>()
            .term_at(3).up().optional()
            .build();

        auto reorderQuery = world.query_builder<
            const Component::WorldTransform2D,
            const Component::UIDragReorderZone,
            const Component::EffectiveClip2D*>()
            .term_at(2).up().optional()
            .build();

        auto scrollListQuery = world.query<const Component::WorldTransform2D, Component::UIScrollList>();
        auto scrollMatrixQuery = world.query<const Component::WorldTransform2D, Component::UIScrollMatrix>();

        auto clickBoxQuery = world.query<Component::ClickBox2D>();
        auto blockingBoxQuery = world.query_builder<
            const Component::WorldTransform2D,
            const Component::ClickBox2D,
            const Component::EffectiveClip2D*>()
            .term_at(0).up()
            .term_at(2).up().optional()
            .build();

        // ---- Main update system (runs in PostUpdate right after "Update ClickBox2D") ----
        world.system<const Component::InputState, Component::UIDragDropContext, Component::ClickBox2DState>("UIDragDrop update")
            .kind(flecs::PostUpdate)
            .each([dragQuery, zoneQuery, reorderQuery, scrollListQuery, scrollMatrixQuery,
                   clickBoxQuery, blockingBoxQuery](flecs::iter& it, size_t,
                   const Component::InputState& input,
                   Component::UIDragDropContext& ctx,
                   Component::ClickBox2DState& cbState) {
                flecs::world w = it.world();
                const float dt = std::clamp(it.delta_time(), 0.f, 0.1f);
                const glm::vec2 mouse = input.getCursorPosition();
                const Component::UIMouseModifiers mods{input.isShiftDown(), input.isCtrlDown(), input.isAltDown()};
                const auto* ictx = w.try_get<Component::UIInputContext>();
                const bool modalActive = ictx && ictx->activeModal.id() != 0 && ictx->activeModal.is_alive();
                const uint32_t modalMinZ = modalActive ? ictx->activeModalMinZ : 0u;

                if (!input.isMouseButtonDown(MouseButton::mouseLeft)) {
                    ctx.cancelledUntilRelease = false;
                }

                // 1. Validate active draggable
                if (ctx.activeDraggable.id() != 0) {
                    const auto* d = ctx.activeDraggable.is_alive()
                        ? ctx.activeDraggable.try_get<Component::UIDraggable>() : nullptr;
                    const auto* w2d = ctx.activeDraggable.is_alive()
                        ? ctx.activeDraggable.try_get<Component::WorldTransform2D>() : nullptr;
                    if (!d || !w2d || !d->enabled) {
                        if (ctx.hoveredZone.id() != 0 && ctx.hoveredZone.is_alive()) {
                            if (auto* z = Detail::tryGetMut<Component::UIDropZone>(ctx.hoveredZone)) {
                                z->hovered = false;
                                z->accepted = false;
                            }
                        }
                        Detail::hideReorderBar(ctx);
                        Detail::destroyEntity(ctx.ghost);
                        if (d && ctx.activeDraggable.is_alive()) {
                            auto* dm = Detail::tryGetMut<Component::UIDraggable>(ctx.activeDraggable);
                            auto* sm = Detail::tryGetMut<Component::UIDraggableState>(ctx.activeDraggable);
                            if (dm) dm->dragging = false;
                            if (sm) Detail::restoreClipEscape(ctx.activeDraggable, *sm);
                            if (dm && sm && dm->mode == Component::UIDragMode::Move && dm->raiseOnDrag) {
                                if (auto* t = ctx.activeDraggable.try_get<Component::Transform2D>()) {
                                    auto updated = *t;
                                    updated.positionZ = sm->startLayer;
                                    ctx.activeDraggable.set<Component::Transform2D>(updated);
                                }
                            }
                        }
                        ctx.hoveredZone = flecs::entity{};
                        ctx.activeDraggable = flecs::entity{};
                        ctx.dragging = false;
                        Detail::setHoverSuppressed(w, cbState, false);
                    }
                }

                // 2. Sync hit-boxes, hover states, and top-most press candidate
                std::vector<flecs::entity> hoverEnterCallbacks;
                std::vector<flecs::entity> hoverExitCallbacks;

                flecs::entity bestPressCandidate;
                uint32_t bestPressZ = 0;

                dragQuery.each([&](flecs::entity e, const Component::WorldTransform2D& world2D,
                                   Component::UIDraggable& d, Component::UIDraggableState& state) {
                    const glm::vec2 targetHitSize = Detail::effectiveHitSize(d);
                    if (state.hit.id() == 0 || !state.hit.is_alive()) {
                        state.hit = w.entity().set(flecs::Parent{e})
                            .set<Component::ClickBox2D>({.position=d.hitOffset, .size=targetHitSize, .enabled=d.enabled});
                    } else if (const auto* curHit = state.hit.try_get<Component::ClickBox2D>()) {
                        if (curHit->position != d.hitOffset || curHit->size != targetHitSize || curHit->enabled != d.enabled) {
                            auto updated = *curHit;
                            updated.position = d.hitOffset;
                            updated.size = targetHitSize;
                            updated.enabled = d.enabled;
                            state.hit.set<Component::ClickBox2D>(updated);
                        }
                    }

                    const auto* hit = state.hit.try_get<Component::ClickBox2D>();
                    const bool isHovered = !ctx.dragging && d.enabled && hit && hit->hovered;
                    const bool isPressed = d.enabled && hit && hit->pressed;

                    if (isHovered && !d.hovered) hoverEnterCallbacks.push_back(e);
                    if (!isHovered && d.hovered) hoverExitCallbacks.push_back(e);
                    d.hovered = isHovered;
                    d.pressed = isPressed;

                    if (ctx.activeDraggable.id() == 0 && !ctx.cancelledUntilRelease &&
                        d.enabled && hit && state.hit.has<Component::ClickBox2DClicked>()) {
                        if (bestPressCandidate.id() == 0 || world2D.positionZ > bestPressZ ||
                            (world2D.positionZ == bestPressZ && e.id() > bestPressCandidate.id())) {
                            bestPressCandidate = e;
                            bestPressZ = world2D.positionZ;
                        }
                    }
                });

                // 3. Promote pending press -> active drag
                flecs::entity dragStartedEntity;

                if (ctx.activeDraggable.id() == 0 && !ctx.cancelledUntilRelease) {
                    if (bestPressCandidate.id() != 0) {
                        const auto& d = bestPressCandidate.get<Component::UIDraggable>();
                        const auto& world2D = bestPressCandidate.get<Component::WorldTransform2D>();
                        ctx.pendingDraggable = bestPressCandidate;
                        ctx.pressCursor = mouse;
                        ctx.dragStartModifiers = mods;
                        if (d.mode == Component::UIDragMode::Move) {
                            const auto* parentWorld = Detail::findAncestorWorldTransform2D(bestPressCandidate);
                            const glm::mat4 invParent = parentWorld ? glm::inverse(parentWorld->getMatrix()) : glm::mat4(1.f);
                            const glm::vec2 cursorInParent = glm::vec2(invParent * glm::vec4(mouse, 0.f, 1.f));
                            const auto& t = bestPressCandidate.get<Component::Transform2D>();
                            ctx.grabOffset = cursorInParent - t.position;
                        } else {
                            ctx.grabOffset = mouse - world2D.position;
                        }
                    }

                    if (ctx.pendingDraggable.id() != 0) {
                        flecs::entity pe = ctx.pendingDraggable;
                        if (!pe.is_alive() || !pe.has<Component::UIDraggable>()) {
                            ctx.pendingDraggable = flecs::entity{};
                        } else {
                            auto* d = Detail::tryGetMut<Component::UIDraggable>(pe);
                            auto* state = Detail::tryGetMut<Component::UIDraggableState>(pe);
                            const auto* hit = (state && state->hit.is_alive())
                                ? state->hit.try_get<Component::ClickBox2D>() : nullptr;
                            if (!d || !state || !d->enabled || !hit || !hit->pressed) {
                                ctx.pendingDraggable = flecs::entity{};
                            } else if (glm::distance(mouse, ctx.pressCursor) >= std::max(0.f, d->dragThreshold)) {
                                ctx.activeDraggable = pe;
                                ctx.pendingDraggable = flecs::entity{};
                                ctx.dragging = true;
                                Detail::setHoverSuppressed(w, cbState, true);
                                d->dragging = true;
                                d->hovered = false;

                                clickBoxQuery.each([](flecs::entity ce, Component::ClickBox2D& box) {
                                    ce.remove<Component::ClickBox2DHoveredEnter>();
                                    ce.remove<Component::ClickBox2DHovered>();
                                    if (box.hovered) {
                                        ce.add<Component::ClickBox2DHoveredExit>();
                                        box.hovered = false;
                                    }
                                });

                                const auto& t = pe.get<Component::Transform2D>();
                                const auto& world2D = pe.get<Component::WorldTransform2D>();
                                state->startPosition = t.position;
                                state->startLayer = t.positionZ;

                                if (d->mode == Component::UIDragMode::Move) {
                                    if (d->escapeClipOnDrag && !pe.has<Component::Clip2D>()) {
                                        pe.set<Component::Clip2D>({{0.f, 0.f}, {0.f, 0.f}, Component::Clip2DMode::Unclipped});
                                        state->attachedUnclippedOnDrag = true;
                                    }
                                    if (d->raiseOnDrag && t.positionZ != d->dragLayer) {
                                        auto updated = t;
                                        updated.positionZ = d->dragLayer;
                                        pe.set<Component::Transform2D>(updated);
                                    }
                                } else {
                                    ctx.ghost = Detail::spawnGhost(w, pe, *d, *state, world2D, mouse - ctx.grabOffset);
                                }
                                dragStartedEntity = pe;
                            }
                        }
                    }
                }

                // 4. Process active drag
                struct DropCallbacks {
                    flecs::entity zone;
                    flecs::entity reorderZone;
                    uint32_t reorderIdx{0u};
                    flecs::entity draggable;
                    bool accepted{false};
                    bool reordered{false};
                    bool droppedOutside{false};
                    bool ended{false};
                } dropInfo;

                flecs::entity zoneExitEntity;
                flecs::entity zoneOverEntity;
                flecs::entity zoneEnterEntity;
                bool fireMoveCallback = false;

                if (ctx.activeDraggable.id() != 0 && ctx.activeDraggable.is_alive()) {
                    flecs::entity ae = ctx.activeDraggable;
                    auto* d = Detail::tryGetMut<Component::UIDraggable>(ae);
                    auto* state = Detail::tryGetMut<Component::UIDraggableState>(ae);
                    const auto* hit = (state && state->hit.is_alive())
                        ? state->hit.try_get<Component::ClickBox2D>() : nullptr;

                    const bool escPressed = input.wasKeyPressedThisFrame(KeyCode::keyEsc);
                    const bool mouseReleased = input.wasMouseButtonReleasedThisFrame(MouseButton::mouseLeft) ||
                                               !hit || !hit->pressed;

                    if (d && state && !escPressed && !mouseReleased) {
                        // Move dragged entity or ghost
                        if (d->mode == Component::UIDragMode::Move) {
                            const auto* parentWorld = Detail::findAncestorWorldTransform2D(ae);
                            const glm::mat4 invParent = parentWorld ? glm::inverse(parentWorld->getMatrix()) : glm::mat4(1.f);
                            const glm::vec2 cursorInParent = glm::vec2(invParent * glm::vec4(mouse, 0.f, 1.f));
                            const glm::vec2 targetPos = Detail::clampMoveBounds(cursorInParent - ctx.grabOffset, d->bounds);

                            const auto& t = ae.get<Component::Transform2D>();
                            const uint32_t targetZ = d->raiseOnDrag ? d->dragLayer : t.positionZ;
                            if (t.position != targetPos || t.positionZ != targetZ) {
                                auto updated = t;
                                updated.position = targetPos;
                                updated.positionZ = targetZ;
                                ae.set<Component::Transform2D>(updated);
                            }
                        } else if (ctx.ghost.id() != 0 && ctx.ghost.is_alive()) {
                            const glm::vec2 targetPos = mouse - ctx.grabOffset;
                            if (const auto* gt = ctx.ghost.try_get<Component::Transform2D>()) {
                                if (gt->position != targetPos || gt->positionZ != d->dragLayer) {
                                    auto updated = *gt;
                                    updated.position = targetPos;
                                    updated.positionZ = d->dragLayer;
                                    ctx.ghost.set<Component::Transform2D>(updated);
                                }
                            }
                        }

                        if (input.getCursorDeltaPosition() != glm::vec2(0.f) && d->onDragMove) {
                            fireMoveCallback = true;
                        }

                        // Edge auto-scrolling for UIScrollList & UIScrollMatrix while dragging
                        scrollListQuery.each([&](flecs::entity, const Component::WorldTransform2D& lw, Component::UIScrollList& list) {
                            if (!list.enabled || list.edgeAutoScrollMargin <= 0.f) return;
                            const glm::vec2 loc = glm::vec2(glm::inverse(lw.getMatrix()) * glm::vec4(mouse, 0.f, 1.f));
                            if (loc.x < 0.f || loc.y < 0.f || loc.x > list.size.x || loc.y > list.size.y) return;
                            const bool vert = (list.orientation == Component::UIScrollOrientation::Vertical);
                            const float coord = vert ? loc.y : loc.x;
                            const float ext = vert ? list.size.y : list.size.x;
                            const float m = list.edgeAutoScrollMargin;
                            if (coord < m) {
                                const float k = 1.f - coord / m;
                                list.scroll = std::max(0.f, list.scroll - list.edgeAutoScrollSpeed * k * dt);
                            } else if (coord > ext - m) {
                                const float k = 1.f - (ext - coord) / m;
                                list.scroll = std::min(list.maxScroll(), list.scroll + list.edgeAutoScrollSpeed * k * dt);
                            }
                        });
                        scrollMatrixQuery.each([&](flecs::entity, const Component::WorldTransform2D& mw, Component::UIScrollMatrix& mat) {
                            if (!mat.enabled || mat.edgeAutoScrollMargin <= 0.f) return;
                            const glm::vec2 loc = glm::vec2(glm::inverse(mw.getMatrix()) * glm::vec4(mouse, 0.f, 1.f));
                            if (loc.x < 0.f || loc.y < 0.f || loc.x > mat.size.x || loc.y > mat.size.y) return;
                            const float m = mat.edgeAutoScrollMargin;
                            if (loc.y < m) {
                                const float k = 1.f - loc.y / m;
                                mat.scroll = std::max(0.f, mat.scroll - mat.edgeAutoScrollSpeed * k * dt);
                            } else if (loc.y > mat.size.y - m) {
                                const float k = 1.f - (mat.size.y - loc.y) / m;
                                mat.scroll = std::min(mat.maxScroll(), mat.scroll + mat.edgeAutoScrollSpeed * k * dt);
                            }
                        });

                        // Find top-most hovered UIDropZone (respecting EffectiveClip2D & modal Z)
                        flecs::entity bestZone;
                        uint32_t bestZoneZ = 0;
                        bool bestZoneAccepted = false;

                        zoneQuery.each([&](flecs::entity ze, const Component::WorldTransform2D& zWorld,
                                           Component::UIDropZone& z, Component::UIDropZoneState&,
                                           const Component::EffectiveClip2D* clip) {
                            if (!z.enabled || z.size.x <= 0.f || z.size.y <= 0.f) return;
                            if (modalActive && zWorld.positionZ < modalMinZ) return;
                            if (Detail::isDescendantOrSelf(ze, ae)) return;

                            if (clip != nullptr && !clip->unclipped) {
                                if (mouse.x < clip->position.x || mouse.y < clip->position.y ||
                                    mouse.x > clip->position.x + clip->size.x || mouse.y > clip->position.y + clip->size.y) {
                                    return;
                                }
                            }

                            const glm::vec2 local = glm::vec2(glm::inverse(zWorld.getMatrix()) *
                                glm::vec4(mouse, 0.f, 1.f));
                            if (local.x < 0.f || local.y < 0.f || local.x > z.size.x || local.y > z.size.y) return;

                            if (bestZone.id() == 0 || zWorld.positionZ > bestZoneZ ||
                                (zWorld.positionZ == bestZoneZ && ze.id() > bestZone.id())) {
                                bestZone = ze;
                                bestZoneZ = zWorld.positionZ;
                                bestZoneAccepted = ((z.acceptMask & d->group) != 0u) &&
                                                   (!z.canAccept || z.canAccept(ze, ae));
                            }
                        });

                        if (ctx.hoveredZone != bestZone) {
                            if (ctx.hoveredZone.id() != 0 && ctx.hoveredZone.is_alive()) {
                                if (auto* prevZ = Detail::tryGetMut<Component::UIDropZone>(ctx.hoveredZone)) {
                                    prevZ->hovered = false;
                                    prevZ->accepted = false;
                                    zoneExitEntity = ctx.hoveredZone;
                                }
                            }
                            ctx.hoveredZone = bestZone;
                            if (bestZone.id() != 0 && bestZone.is_alive()) {
                                if (auto* curZ = Detail::tryGetMut<Component::UIDropZone>(bestZone)) {
                                    curZ->hovered = true;
                                    curZ->accepted = bestZoneAccepted;
                                    zoneEnterEntity = bestZone;
                                }
                            }
                        } else if (bestZone.id() != 0 && bestZone.is_alive()) {
                            if (auto* curZ = Detail::tryGetMut<Component::UIDropZone>(bestZone)) {
                                curZ->hovered = true;
                                curZ->accepted = bestZoneAccepted;
                                zoneOverEntity = bestZone;
                            }
                        }

                        // Find hovered UIDragReorderZone (glowing SDF insertion bar for UIStack / UIScrollList)
                        flecs::entity bestReorder;
                        uint32_t bestReorderZ = 0;
                        uint32_t bestInsertIdx = 0;
                        glm::vec2 barPos{0.f}, barSize{0.f};
                        glm::vec4 barColor{0.22f, 0.78f, 0.98f, 1.f};

                        reorderQuery.each([&](flecs::entity re, const Component::WorldTransform2D& rWorld,
                                              const Component::UIDragReorderZone& rz,
                                              const Component::EffectiveClip2D* clip) {
                            if (!rz.enabled || (rz.acceptMask & d->group) == 0u) return;
                            if (modalActive && rWorld.positionZ < modalMinZ) return;
                            if (rz.canAccept && !rz.canAccept(re, ae)) return;
                            if (clip != nullptr && !clip->unclipped) {
                                if (mouse.x < clip->position.x || mouse.y < clip->position.y ||
                                    mouse.x > clip->position.x + clip->size.x || mouse.y > clip->position.y + clip->size.y) {
                                    return;
                                }
                            }
                            const auto* rect = re.try_get<Component::UIRect>();
                            if (!rect || rect->size.x <= 0.f || rect->size.y <= 0.f) return;
                            const glm::vec2 loc = glm::vec2(glm::inverse(rWorld.getMatrix()) * glm::vec4(mouse, 0.f, 1.f));
                            if (loc.x < 0.f || loc.y < 0.f || loc.x > rect->size.x || loc.y > rect->size.y) return;

                            if (bestReorder.id() != 0 && rWorld.positionZ < bestReorderZ) return;

                            // Gather slot midpoints from UIStackState or UIScrollListState
                            bool horiz = false;
                            std::vector<std::pair<float, float>> spans; // {startWorld, endWorld} along primary axis
                            if (const auto* st = re.try_get<Component::UIStack>()) {
                                horiz = (st->direction == Component::UIStackDirection::Horizontal ||
                                         st->direction == Component::UIStackDirection::WrapHorizontal);
                                if (const auto* sts = re.try_get<Component::UIStackState>()) {
                                    for (flecs::entity sl : sts->slots) {
                                        if (!sl.is_alive()) continue;
                                        const auto* sw = sl.try_get<Component::WorldTransform2D>();
                                        const auto* sr = sl.try_get<Component::UIRect>();
                                        if (!sw) continue;
                                        const glm::vec2 ssz = sr ? sr->size * sw->scale : glm::vec2(32.f);
                                        spans.push_back(horiz ? std::pair{sw->position.x, sw->position.x + ssz.x}
                                                              : std::pair{sw->position.y, sw->position.y + ssz.y});
                                    }
                                }
                            } else if (const auto* sl = re.try_get<Component::UIScrollList>()) {
                                horiz = (sl->orientation == Component::UIScrollOrientation::Horizontal);
                                if (const auto* sls = re.try_get<Component::UIScrollListState>()) {
                                    const uint32_t cnt = sl->elementCount();
                                    for (uint32_t i = 0; i < cnt; ++i) {
                                        auto itS = sls->activeSlots.find(i);
                                        if (itS == sls->activeSlots.end() || !itS->second.is_alive()) continue;
                                        const auto* sw = itS->second.try_get<Component::WorldTransform2D>();
                                        if (!sw) continue;
                                        const float ext = sl->itemExtentAt(i) * (horiz ? sw->scale.x : sw->scale.y);
                                        spans.push_back(horiz ? std::pair{sw->position.x, sw->position.x + ext}
                                                              : std::pair{sw->position.y, sw->position.y + ext});
                                    }
                                }
                            }

                            const float mCoord = horiz ? mouse.x : mouse.y;
                            uint32_t insIdx = static_cast<uint32_t>(spans.size());
                            float lineCoord = spans.empty()
                                ? (horiz ? rWorld.position.x + 4.f : rWorld.position.y + 4.f)
                                : spans.back().second + 2.f;

                            for (uint32_t i = 0; i < spans.size(); ++i) {
                                const float mid = 0.5f * (spans[i].first + spans[i].second);
                                if (mCoord < mid) {
                                    insIdx = i;
                                    lineCoord = (i == 0u) ? (spans[0].first - 2.f) : (0.5f * (spans[i - 1].second + spans[i].first));
                                    break;
                                }
                            }

                            bestReorder = re;
                            bestReorderZ = rWorld.positionZ;
                            bestInsertIdx = insIdx;
                            barColor = rz.barColor;
                            if (horiz) {
                                barPos = {lineCoord - rz.barThickness * 0.5f, rWorld.position.y + 4.f};
                                barSize = {rz.barThickness, std::max(8.f, rect->size.y * rWorld.scale.y - 8.f)};
                            } else {
                                barPos = {rWorld.position.x + 4.f, lineCoord - rz.barThickness * 0.5f};
                                barSize = {std::max(8.f, rect->size.x * rWorld.scale.x - 8.f), rz.barThickness};
                            }
                        });

                        if (bestReorder.id() != 0) {
                            ctx.hoveredReorderZone = bestReorder;
                            ctx.reorderInsertIndex = bestInsertIdx;
                            Detail::showReorderBar(w, ctx, barPos, barSize, barColor);
                        } else {
                            Detail::hideReorderBar(ctx);
                        }
                    } else if (d && state) {
                        // Drop or Cancel
                        if (escPressed && input.isMouseButtonDown(MouseButton::mouseLeft)) {
                            ctx.cancelledUntilRelease = true;
                        }

                        flecs::entity hz = ctx.hoveredZone;
                        flecs::entity rz = ctx.hoveredReorderZone;
                        const uint32_t rIdx = ctx.reorderInsertIndex;
                        bool canDrop = false;
                        if (hz.id() != 0 && hz.is_alive()) {
                            if (auto* z = Detail::tryGetMut<Component::UIDropZone>(hz)) {
                                canDrop = !escPressed && z->enabled && z->accepted;
                                z->hovered = false;
                                z->accepted = false;
                                if (auto* zs = Detail::tryGetMut<Component::UIDropZoneState>(hz)) {
                                    Detail::syncDropZoneVisual(*z, *zs);
                                }
                            }
                        }
                        const bool canReorder = !escPressed && !canDrop && rz.id() != 0 && rz.is_alive();
                        ctx.hoveredZone = flecs::entity{};
                        Detail::hideReorderBar(ctx);

                        // Restore temporary Move-mode Unclipped Clip2D before callbacks run
                        Detail::restoreClipEscape(ae, *state);

                        if (d->mode == Component::UIDragMode::Move) {
                            const auto& t = ae.get<Component::Transform2D>();
                            auto updated = t;
                            bool transformDirty = false;
                            if (!canDrop && !canReorder && (escPressed || d->revertOnMiss)) {
                                const glm::vec2 revertTarget =
                                    (!escPressed && d->revertMode == Component::UIRevertMode::Origin)
                                        ? state->originPosition
                                        : state->startPosition;
                                if (updated.position != revertTarget) {
                                    updated.position = revertTarget;
                                    transformDirty = true;
                                }
                            }
                            if (d->raiseOnDrag && updated.positionZ != state->startLayer) {
                                updated.positionZ = state->startLayer;
                                transformDirty = true;
                            }
                            if (transformDirty) ae.set<Component::Transform2D>(updated);
                        }

                        // Detect drop outside all blocking UI (over empty 3D world)
                        bool droppedOutside = false;
                        if (!escPressed && !canDrop && !canReorder) {
                            bool overOtherUI = false;
                            blockingBoxQuery.each([&](flecs::entity be, const Component::WorldTransform2D& bw,
                                                      const Component::ClickBox2D& box, const Component::EffectiveClip2D* bclip) {
                                if (overOtherUI || !box.enabled || !box.blockPointer) return;
                                if (Detail::isDescendantOrSelf(be, ae)) return;
                                if (bclip != nullptr && !bclip->unclipped) {
                                    if (mouse.x < bclip->position.x || mouse.y < bclip->position.y ||
                                        mouse.x > bclip->position.x + bclip->size.x || mouse.y > bclip->position.y + bclip->size.y) {
                                        return;
                                    }
                                }
                                const glm::vec2 loc = glm::vec2(glm::inverse(bw.getMatrix()) * glm::vec4(mouse, 0.f, 1.f));
                                if (ClickBoxDetail::hitTestLocal(loc, box)) overOtherUI = true;
                            });
                            droppedOutside = !overOtherUI;
                        }

                        Detail::destroyEntity(ctx.ghost);
                        d->dragging = false;
                        ctx.activeDraggable = flecs::entity{};
                        ctx.dragging = false;
                        Detail::setHoverSuppressed(w, cbState, false);

                        dropInfo.draggable = ae;
                        dropInfo.zone = hz;
                        dropInfo.reorderZone = rz;
                        dropInfo.reorderIdx = rIdx;
                        dropInfo.accepted = canDrop;
                        dropInfo.reordered = canReorder;
                        dropInfo.droppedOutside = droppedOutside;
                        dropInfo.ended = true;
                    }
                }

                // 5. Sync visual feedback before callbacks
                dragQuery.each([](flecs::entity, const Component::WorldTransform2D&,
                                  Component::UIDraggable& d, Component::UIDraggableState& state) {
                    Detail::syncDraggableVisual(d, state);
                });
                zoneQuery.each([](flecs::entity, const Component::WorldTransform2D&,
                                  Component::UIDropZone& z, Component::UIDropZoneState& state,
                                  const Component::EffectiveClip2D*) {
                    Detail::syncDropZoneVisual(z, state);
                });

                // 6. Dispatch user callbacks safely outside query locks
                for (flecs::entity e : hoverEnterCallbacks) {
                    if (e.is_alive()) {
                        if (const auto* d = e.try_get<Component::UIDraggable>(); d && d->onHoverEnter) {
                            d->onHoverEnter(e);
                        }
                    }
                }
                for (flecs::entity e : hoverExitCallbacks) {
                    if (e.is_alive()) {
                        if (const auto* d = e.try_get<Component::UIDraggable>(); d && d->onHoverExit) {
                            d->onHoverExit(e);
                        }
                    }
                }
                if (dragStartedEntity.id() != 0 && dragStartedEntity.is_alive()) {
                    if (const auto* d = dragStartedEntity.try_get<Component::UIDraggable>()) {
                        if (d->onDragStart) d->onDragStart(dragStartedEntity);
                        if (d->onDragStartEx) d->onDragStartEx(dragStartedEntity, ctx.dragStartModifiers);
                    }
                }
                if (fireMoveCallback && ctx.activeDraggable.id() != 0 && ctx.activeDraggable.is_alive()) {
                    if (const auto* d = ctx.activeDraggable.try_get<Component::UIDraggable>(); d && d->onDragMove) {
                        d->onDragMove(ctx.activeDraggable, mouse);
                    }
                }
                if (zoneExitEntity.id() != 0 && zoneExitEntity.is_alive() && ctx.activeDraggable.is_alive()) {
                    if (const auto* z = zoneExitEntity.try_get<Component::UIDropZone>(); z && z->onDragExit) {
                        z->onDragExit(zoneExitEntity, ctx.activeDraggable);
                    }
                }
                if (zoneEnterEntity.id() != 0 && zoneEnterEntity.is_alive() && ctx.activeDraggable.is_alive()) {
                    if (const auto* z = zoneEnterEntity.try_get<Component::UIDropZone>(); z && z->onDragEnter) {
                        z->onDragEnter(zoneEnterEntity, ctx.activeDraggable);
                    }
                }
                if (zoneOverEntity.id() != 0 && zoneOverEntity.is_alive() && ctx.activeDraggable.is_alive()) {
                    if (const auto* z = zoneOverEntity.try_get<Component::UIDropZone>(); z && z->onDragOver) {
                        z->onDragOver(zoneOverEntity, ctx.activeDraggable);
                    }
                }
                if (dropInfo.ended) {
                    if (dropInfo.accepted && dropInfo.zone.id() != 0 && dropInfo.zone.is_alive()) {
                        if (const auto* z = dropInfo.zone.try_get<Component::UIDropZone>()) {
                            if (z->onDrop) z->onDrop(dropInfo.zone, dropInfo.draggable);
                            if (z->onDropEx) z->onDropEx(dropInfo.zone, dropInfo.draggable, mods);
                        }
                    } else if (dropInfo.reordered && dropInfo.reorderZone.id() != 0 && dropInfo.reorderZone.is_alive()) {
                        if (const auto* rz = dropInfo.reorderZone.try_get<Component::UIDragReorderZone>(); rz && rz->onReorder) {
                            rz->onReorder(dropInfo.reorderZone, dropInfo.draggable, dropInfo.reorderIdx);
                        }
                    }
                    if (dropInfo.draggable.id() != 0 && dropInfo.draggable.is_alive()) {
                        if (const auto* d = dropInfo.draggable.try_get<Component::UIDraggable>()) {
                            if (dropInfo.accepted) {
                                if (d->onDropped) d->onDropped(dropInfo.draggable, dropInfo.zone);
                                if (d->onDroppedEx) d->onDroppedEx(dropInfo.draggable, dropInfo.zone, mods);
                            } else if (!dropInfo.reordered) {
                                if (dropInfo.droppedOutside && d->onDropOutside) {
                                    d->onDropOutside(dropInfo.draggable, mouse);
                                }
                                if (d->onDragCancel) d->onDragCancel(dropInfo.draggable);
                            }
                            if (d->onDragEnd) d->onDragEnd(dropInfo.draggable);
                        }
                    }
                }
            });
    }
};

} // namespace Module
} // namespace Lu
