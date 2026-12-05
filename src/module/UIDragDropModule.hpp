#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

#include "UIDragDrop.hpp"
#include "UIButton.hpp"
#include "UIWindow.hpp"
#include "ClickBox2D.hpp"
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

inline uint32_t computeLocalZForWorldLayer(flecs::entity e, const uint32_t targetWorldZ) {
    const auto* pw = findAncestorWorldTransform2D(e);
    const uint32_t parentZ = pw ? pw->positionZ : 0u;
    return (targetWorldZ > parentZ) ? (targetWorldZ - parentZ) : 0u;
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

// Cooperative hit-box sharing: if the draggable entity already owns a UIButtonState::hit,
// share that ClickBox2D instead of spawning a competing same-Z ClickBox2D.
inline flecs::entity resolveDraggableHit(flecs::world w, flecs::entity e,
                                         const Component::UIDraggable& d,
                                         Component::UIDraggableState& state) {
    if (const auto* bs = e.try_get<Component::UIButtonState>(); bs && bs->hit.id() != 0 && bs->hit.is_alive()) {
        if (state.hit.id() != 0) destroyEntity(state.hit);
        return bs->hit;
    }
    const glm::vec2 targetHitSize = effectiveHitSize(d);
    if (state.hit.id() == 0 || !state.hit.is_alive()) {
        state.hit = w.entity().set(flecs::Parent{e})
            .set<Component::ClickBox2D>({.position = d.hitOffset, .size = targetHitSize, .enabled = d.enabled});
    } else if (const auto* curHit = state.hit.try_get<Component::ClickBox2D>()) {
        if (curHit->position != d.hitOffset || curHit->size != targetHitSize || curHit->enabled != d.enabled) {
            auto updated = *curHit;
            updated.position = d.hitOffset;
            updated.size = targetHitSize;
            updated.enabled = d.enabled;
            state.hit.set<Component::ClickBox2D>(updated);
        }
    }
    return state.hit;
}

inline void applyClipEscape(flecs::entity e, const Component::UIDraggable& d, Component::UIDraggableState& state) {
    if (!d.escapeClipOnDrag || state.escapedClip || !e.is_alive()) return;
    if (const auto* existing = e.try_get<Component::Clip2D>()) {
        state.hadPriorClip = true;
        state.priorClip = *existing;
    } else {
        state.hadPriorClip = false;
    }
    e.set<Component::Clip2D>({.mode = Component::Clip2DMode::Unclipped});
    e.add<Component::Clip2DSubtreeDirty>();
    state.escapedClip = true;
}

inline void restoreClipEscape(flecs::entity e, Component::UIDraggableState& state) {
    if (!state.escapedClip) return;
    if (e.is_alive()) {
        if (state.hadPriorClip) {
            e.set<Component::Clip2D>(state.priorClip);
        } else if (e.has<Component::Clip2D>()) {
            e.remove<Component::Clip2D>();
        }
        e.add<Component::Clip2DSubtreeDirty>();
    }
    state.escapedClip = false;
    state.hadPriorClip = false;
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
            .set<Component::Transform2D>({.position = {-12.f, -12.f}, .positionZ = 0, .scale = d.size + glm::vec2(24.f)})
            .add<Component::Transform2DGpu>();
        state.visualBackMesh = w.entity().set(flecs::Parent{state.visualBack}).set(Component::Mesh2D{
            .mesh = d.mesh2, .pipeline = d.meshPipeline2,
            .color = d.mesh2Color, .params = d.mesh2Param
        });
        state.appliedMesh2Color = d.mesh2Color;
    }

    if (d.mesh.id() != 0 && d.meshPipeline.id() != 0) {
        state.visualBody = w.entity().set(flecs::Parent{e})
            .set<Component::Transform2D>({.positionZ = 1, .scale = d.size})
            .add<Component::Transform2DGpu>();
        state.visualBodyMesh = w.entity().set(flecs::Parent{state.visualBody}).set(Component::Mesh2D{
            .mesh = d.mesh, .pipeline = d.meshPipeline, .texture = d.texture,
            .color = d.color, .uvRect = d.uvRect, .params = d.meshParams
        });
        state.appliedColor = d.color;
    }

    if (!d.text.empty() && d.font.id() != 0 && d.fontPipeline.id() != 0) {
        state.textTransform = w.entity().set(flecs::Parent{e})
            .set(d.textTransform).add<Component::Transform2DGpu>();
        w.entity().set(flecs::Parent{state.textTransform}).set(Component::Text2D{
            .text = d.text, .font = d.font, .pipeline = d.fontPipeline,
            .color = d.textColor, .size = d.fontSize,
            .lineSpacing = d.lineSpacing, .align = d.align, .maxWidth = d.maxWidth
        });
    }

    // Only spawn own ClickBox2D when not composed with UIButton (otherwise share UIButtonState::hit)
    if (!e.has<Component::UIButton>()) {
        state.hit = w.entity().set(flecs::Parent{e})
            .set<Component::ClickBox2D>({.position = d.hitOffset, .size = effectiveHitSize(d), .enabled = d.enabled});
    }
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
            .set<Component::Transform2D>({.position = {-12.f, -12.f}, .positionZ = 0, .scale = z.size + glm::vec2(24.f)})
            .add<Component::Transform2DGpu>();
        state.visualBackMesh = w.entity().set(flecs::Parent{state.visualBack}).set(Component::Mesh2D{
            .mesh = z.mesh2, .pipeline = z.meshPipeline2,
            .color = z.mesh2Color, .params = z.mesh2Param
        });
        state.appliedMesh2Color = z.mesh2Color;
    }

    if (z.mesh.id() != 0 && z.meshPipeline.id() != 0) {
        state.visualBody = w.entity().set(flecs::Parent{e})
            .set<Component::Transform2D>({.positionZ = 1, .scale = z.size})
            .add<Component::Transform2DGpu>();
        state.visualBodyMesh = w.entity().set(flecs::Parent{state.visualBody}).set(Component::Mesh2D{
            .mesh = z.mesh, .pipeline = z.meshPipeline, .texture = z.texture,
            .color = z.color, .uvRect = z.uvRect, .params = z.meshParams
        });
        state.appliedColor = z.color;
        state.appliedParams = z.meshParams;
    }

    if (!z.text.empty() && z.font.id() != 0 && z.fontPipeline.id() != 0) {
        state.textTransform = w.entity().set(flecs::Parent{e})
            .set(z.textTransform).add<Component::Transform2DGpu>();
        w.entity().set(flecs::Parent{state.textTransform}).set(Component::Text2D{
            .text = z.text, .font = z.font, .pipeline = z.fontPipeline,
            .color = z.textColor, .size = z.fontSize,
            .lineSpacing = z.lineSpacing, .align = z.align, .maxWidth = z.maxWidth
        });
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
        .set<Component::Transform2D>({
            .position = initialPos,
            .positionZ = d.dragLayer,
            .rotation = world2D.rotation,
            .scale = world2D.scale * d.ghostScale
        })
        .add<Component::Transform2DGpu>()
        .set<Component::Clip2D>({.mode = Component::Clip2DMode::Unclipped});

    if (d.createGhost) {
        d.createGhost(ghost, source, d.size);
        return ghost;
    }

    const flecs::entity meshPipe = d.ghostMeshPipeline.id() != 0 ? d.ghostMeshPipeline : d.meshPipeline;
    const flecs::entity fontPipe = d.ghostFontPipeline.id() != 0 ? d.ghostFontPipeline : d.fontPipeline;

    if (d.mesh.id() != 0 || !d.text.empty()) {
        if (d.mesh2.id() != 0 && d.meshPipeline2.id() != 0) {
            glm::vec4 c2 = (d.dragMesh2Color.a >= 0.f) ? d.dragMesh2Color : d.mesh2Color;
            c2.a *= d.ghostAlpha;
            auto back = w.entity().set(flecs::Parent{ghost})
                .set<Component::Transform2D>({.position = {-12.f, -12.f}, .positionZ = 0, .scale = d.size + glm::vec2(24.f)})
                .add<Component::Transform2DGpu>();
            w.entity().set(flecs::Parent{back}).set(Component::Mesh2D{
                .mesh = d.mesh2, .pipeline = d.meshPipeline2, .color = c2, .params = d.mesh2Param
            });
        }
        if (d.mesh.id() != 0 && meshPipe.id() != 0) {
            glm::vec4 bodyColor = (d.dragColor.a >= 0.f) ? d.dragColor : d.color;
            bodyColor.a *= d.ghostAlpha;
            auto body = w.entity().set(flecs::Parent{ghost})
                .set<Component::Transform2D>({.positionZ = 1, .scale = d.size})
                .add<Component::Transform2DGpu>();
            w.entity().set(flecs::Parent{body}).set(Component::Mesh2D{
                .mesh = d.mesh, .pipeline = meshPipe, .texture = d.texture,
                .color = bodyColor, .uvRect = d.uvRect, .params = d.meshParams
            });
        }
        if (!d.text.empty() && d.font.id() != 0 && fontPipe.id() != 0) {
            glm::vec4 txtColor = d.textColor;
            txtColor.a *= d.ghostAlpha;
            auto txtT = w.entity().set(flecs::Parent{ghost})
                .set(d.textTransform).add<Component::Transform2DGpu>();
            w.entity().set(flecs::Parent{txtT}).set(Component::Text2D{
                .text = d.text, .font = d.font, .pipeline = fontPipe,
                .color = txtColor, .size = d.fontSize,
                .lineSpacing = d.lineSpacing, .align = d.align, .maxWidth = d.maxWidth
            });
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
            if (const auto* cur = state.visualBodyMesh.try_get<Component::Mesh2D>()) {
                auto mesh = *cur;
                mesh.color = targetColor;
                mesh.params = targetParams;
                state.visualBodyMesh.set<Component::Mesh2D>(mesh);
            }
        }
    }
    if (state.visualBackMesh.id() != 0 && state.visualBackMesh.is_alive()) {
        const glm::vec4 targetBack = (z.hovered && z.accepted) ? z.hoverMesh2Color : z.mesh2Color;
        if (targetBack != state.appliedMesh2Color) {
            state.appliedMesh2Color = targetBack;
            if (const auto* cur = state.visualBackMesh.try_get<Component::Mesh2D>()) {
                auto mesh = *cur;
                mesh.color = targetBack;
                state.visualBackMesh.set<Component::Mesh2D>(mesh);
            }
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
            if (const auto* cur = state.visualBodyMesh.try_get<Component::Mesh2D>()) {
                auto mesh = *cur;
                mesh.color = targetColor;
                state.visualBodyMesh.set<Component::Mesh2D>(mesh);
            }
        }
    }
    if (state.visualBackMesh.id() != 0 && state.visualBackMesh.is_alive()) {
        const glm::vec4 targetBack = (d.dragging && d.dragMesh2Color.a >= 0.f) ? d.dragMesh2Color : d.mesh2Color;
        if (targetBack != state.appliedMesh2Color) {
            state.appliedMesh2Color = targetBack;
            if (const auto* cur = state.visualBackMesh.try_get<Component::Mesh2D>()) {
                auto mesh = *cur;
                mesh.color = targetBack;
                state.visualBackMesh.set<Component::Mesh2D>(mesh);
            }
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
        destroyEntity(ctx->ghost);
        ctx->hoveredZone = flecs::entity{};
        ctx->activeDraggable = flecs::entity{};
        ctx->dragging = false;
        if (auto* cb = tryGetMut<Component::ClickBox2DState>(w)) {
            cb->suppressHover = false;
        }
        if (auto* ui = tryGetMut<Component::UIInputContext>(w)) {
            ui->suppressHover = false;
        }
    }
}

} // namespace Detail

// Drag and drop module for 2D entities (UIDraggable + UIDropZone).
// Imports ClickBox2D and runs in flecs::PostUpdate after "Update ClickBox2D".
struct UIDragDrop {
    explicit UIDragDrop(flecs::world& world) {
        world.component<Component::UIDraggable>();
        world.component<Component::UIDraggableState>();
        world.component<Component::UIDraggableDirty>();
        world.component<Component::UIDropZone>();
        world.component<Component::UIDropZoneState>();
        world.component<Component::UIDropZoneDirty>();
        world.component<Component::UIDragDropContext>().add(flecs::Singleton);
        world.set<Component::UIDragDropContext>({});

        world.import<ClickBox2D>();

        // ---- UIDraggable lifecycle (Dirty-Tag + immediate PreUpdate build) -------------------------
        world.observer<const Component::UIDraggable>().with<Component::Transform2D>().filter().event(flecs::OnSet)
            .each([](flecs::entity e, const Component::UIDraggable&) { e.add<Component::UIDraggableDirty>(); });
        world.observer().with<Component::UIDraggable>().filter().with<Component::Transform2D>().event(flecs::OnAdd)
            .each([](flecs::entity e) { e.add<Component::UIDraggableDirty>(); });

        world.system<const Component::UIDraggable, const Component::Transform2D>("Build UIDraggable")
            .with<Component::UIDraggableDirty>()
            .kind(flecs::PreUpdate)
            .immediate()
            .run([](flecs::iter& it) {
                struct Pending { flecs::entity e; Component::UIDraggable d; Component::Transform2D tr; };
                std::vector<Pending> batch;
                while (it.next()) {
                    auto ds  = it.field<const Component::UIDraggable>(0);
                    auto trs = it.field<const Component::Transform2D>(1);
                    for (size_t i = 0; i < it.count(); ++i) batch.push_back({it.entity(i), ds[i], trs[i]});
                }
                for (auto& item : batch) {
                    if (!item.e.is_alive()) continue;
                    Component::UIDraggableState state;
                    if (auto* prev = item.e.try_get_mut<Component::UIDraggableState>()) {
                        state.originPosition = prev->originPosition;
                        state.hasOrigin      = prev->hasOrigin;
                        state.startPosition  = prev->startPosition;
                        state.startLayer     = prev->startLayer;
                        state.escapedClip    = prev->escapedClip;
                        state.hadPriorClip   = prev->hadPriorClip;
                        state.priorClip      = prev->priorClip;
                        Detail::destroyDraggableParts(*prev);
                    }
                    if (!state.hasOrigin) {
                        state.originPosition = item.tr.position;
                        state.hasOrigin = true;
                    }
                    Detail::buildDraggableParts(item.e, item.d, state);
                    item.e.set<Component::UIDraggableState>(state);
                    item.e.remove<Component::UIDraggableDirty>();
                }
            });

        world.observer<const Component::Transform2D, const Component::UIDraggable>().event(flecs::OnRemove)
            .each([](flecs::entity e, const Component::Transform2D&, const Component::UIDraggable&) {
                Detail::resetContextOnDraggableRemoval(e);
                if (auto* state = Detail::tryGetMut<Component::UIDraggableState>(e)) {
                    Detail::restoreClipEscape(e, *state);
                    Detail::destroyDraggableParts(*state);
                }
                e.remove<Component::UIDraggableState>();
                e.remove<Component::UIDraggableDirty>();
            });

        // ---- UIDropZone lifecycle (Dirty-Tag + immediate PreUpdate build) --------------------------
        world.observer<const Component::UIDropZone>().with<Component::Transform2D>().filter().event(flecs::OnSet)
            .each([](flecs::entity e, const Component::UIDropZone&) { e.add<Component::UIDropZoneDirty>(); });
        world.observer().with<Component::UIDropZone>().filter().with<Component::Transform2D>().event(flecs::OnAdd)
            .each([](flecs::entity e) { e.add<Component::UIDropZoneDirty>(); });

        world.system<const Component::UIDropZone, const Component::Transform2D>("Build UIDropZone")
            .with<Component::UIDropZoneDirty>()
            .kind(flecs::PreUpdate)
            .immediate()
            .run([](flecs::iter& it) {
                struct Pending { flecs::entity e; Component::UIDropZone z; };
                std::vector<Pending> batch;
                while (it.next()) {
                    auto zs = it.field<const Component::UIDropZone>(0);
                    for (size_t i = 0; i < it.count(); ++i) batch.push_back({it.entity(i), zs[i]});
                }
                for (auto& item : batch) {
                    if (!item.e.is_alive()) continue;
                    Component::UIDropZoneState state;
                    if (auto* prev = item.e.try_get_mut<Component::UIDropZoneState>()) {
                        Detail::destroyDropZoneParts(*prev);
                    }
                    Detail::buildDropZoneParts(item.e, item.z, state);
                    item.e.set<Component::UIDropZoneState>(state);
                    item.e.remove<Component::UIDropZoneDirty>();
                }
            });

        world.observer<const Component::Transform2D, const Component::UIDropZone>().event(flecs::OnRemove)
            .each([](flecs::entity e, const Component::Transform2D&, const Component::UIDropZone&) {
                flecs::world ew = e.world();
                if (auto* ctx = Detail::tryGetMut<Component::UIDragDropContext>(ew)) {
                    if (ctx->hoveredZone == e) ctx->hoveredZone = flecs::entity{};
                }
                if (auto* state = Detail::tryGetMut<Component::UIDropZoneState>(e)) {
                    Detail::destroyDropZoneParts(*state);
                }
                e.remove<Component::UIDropZoneState>();
                e.remove<Component::UIDropZoneDirty>();
            });

        // ---- Queries -------------------------------------------------------------------------------
        auto dragQuery = world.query_builder<
            const Component::WorldTransform2D,
            Component::UIDraggable,
            Component::UIDraggableState>()
            .build();

        // Uses EffectiveClip2D* (not raw Clip2D*) so nested Intersect / Override / Unclipped work accurately.
        auto zoneQuery = world.query_builder<
            const Component::WorldTransform2D,
            Component::UIDropZone,
            Component::UIDropZoneState,
            const Component::EffectiveClip2D*>()
            .term_at(3).up().optional()
            .build();

        auto windowQuery = world.query_builder<
            const Component::WorldTransform2D,
            const Component::UIWindow>()
            .build();

        auto clickBoxQuery = world.query<Component::ClickBox2D>();

        // ---- Main update system (runs in PostUpdate right after "Update ClickBox2D") ---------------
        world.system<const Component::InputState, Component::UIDragDropContext, Component::ClickBox2DState>("UIDragDrop update")
            .kind(flecs::PostUpdate)
            .each([dragQuery, zoneQuery, windowQuery, clickBoxQuery](flecs::iter& it, size_t,
                   const Component::InputState& input,
                   Component::UIDragDropContext& ctx,
                   Component::ClickBox2DState& cbState) {
                flecs::world w = it.world();
                const glm::vec2 mouse = input.getCursorPosition();
                const auto* uiCtx = w.try_get<Component::UIInputContext>();

                uint32_t modalMinZ = 0u;
                if (uiCtx && uiCtx->activeModal.id() != 0 && uiCtx->activeModal.is_alive()) {
                    if (const auto* mt = uiCtx->activeModal.try_get<Component::WorldTransform2D>()) {
                        modalMinZ = mt->positionZ;
                    }
                }

                if (!input.isMouseButtonDown(MouseButton::mouseLeft)) {
                    ctx.cancelledUntilRelease = false;
                }

                // 1. Validate any currently active draggable (alive + enabled).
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
                        cbState.suppressHover = false;
                        if (auto* ui = Detail::tryGetMut<Component::UIInputContext>(w)) ui->suppressHover = false;
                    }
                }

                // 2. Sync hit-boxes (cooperatively sharing UIButtonState::hit when composed), hover states, and press candidate.
                std::vector<flecs::entity> hoverEnterCallbacks;
                std::vector<flecs::entity> hoverExitCallbacks;

                flecs::entity bestPressCandidate;
                uint32_t bestPressZ = 0;

                dragQuery.each([&](flecs::entity e, const Component::WorldTransform2D& world2D,
                                   Component::UIDraggable& d, Component::UIDraggableState& state) {
                    const flecs::entity hitEnt = Detail::resolveDraggableHit(w, e, d, state);
                    const auto* hit = hitEnt.is_alive() ? hitEnt.try_get<Component::ClickBox2D>() : nullptr;
                    const bool isHovered = !ctx.dragging && d.enabled && hit && hit->hovered;
                    const bool isPressed = d.enabled && hit && hit->pressed;

                    if (isHovered && !d.hovered) hoverEnterCallbacks.push_back(e);
                    if (!isHovered && d.hovered) hoverExitCallbacks.push_back(e);
                    d.hovered = isHovered;
                    d.pressed = isPressed;

                    if (ctx.activeDraggable.id() == 0 && !ctx.cancelledUntilRelease &&
                        d.enabled && hit && hitEnt.has<Component::ClickBox2DClicked>()) {
                        if (bestPressCandidate.id() == 0 || world2D.positionZ > bestPressZ ||
                            (world2D.positionZ == bestPressZ && e.id() > bestPressCandidate.id())) {
                            bestPressCandidate = e;
                            bestPressZ = world2D.positionZ;
                        }
                    }
                });

                // 3. Initiate pending press or promote pending -> active drag once dragThreshold is exceeded.
                flecs::entity dragStartedEntity;

                if (ctx.activeDraggable.id() == 0 && !ctx.cancelledUntilRelease) {
                    if (bestPressCandidate.id() != 0) {
                        const auto& d = bestPressCandidate.get<Component::UIDraggable>();
                        const auto& world2D = bestPressCandidate.get<Component::WorldTransform2D>();
                        ctx.pendingDraggable = bestPressCandidate;
                        ctx.pressCursor = mouse;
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
                            const flecs::entity hitEnt = (d && state) ? Detail::resolveDraggableHit(w, pe, *d, *state) : flecs::entity{};
                            const auto* hit = hitEnt.is_alive() ? hitEnt.try_get<Component::ClickBox2D>() : nullptr;
                            if (!d || !state || !d->enabled || !hit || !hit->pressed) {
                                ctx.pendingDraggable = flecs::entity{};
                            } else if (glm::distance(mouse, ctx.pressCursor) >= std::max(0.f, d->dragThreshold)) {
                                ctx.activeDraggable = pe;
                                ctx.pendingDraggable = flecs::entity{};
                                ctx.dragging = true;
                                cbState.suppressHover = true;
                                if (auto* ui = Detail::tryGetMut<Component::UIInputContext>(w)) ui->suppressHover = true;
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
                                    Detail::applyClipEscape(pe, *d, *state);
                                    if (d->raiseOnDrag) {
                                        const uint32_t localZ = Detail::computeLocalZForWorldLayer(pe, d->dragLayer);
                                        if (t.positionZ != localZ) {
                                            auto updated = t;
                                            updated.positionZ = localZ;
                                            pe.set<Component::Transform2D>(updated);
                                        }
                                    }
                                } else {
                                    ctx.ghost = Detail::spawnGhost(w, pe, *d, *state, world2D, mouse - ctx.grabOffset);
                                }
                                dragStartedEntity = pe;
                            }
                        }
                    }
                }

                // 4. Process active drag: move, drop-zone hit testing, or drop / cancel.
                struct DropCallbacks {
                    flecs::entity zone;
                    flecs::entity draggable;
                    glm::vec2 cursorPos{0.f, 0.f};
                    bool accepted{false};
                    bool cancelled{false};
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
                    const flecs::entity hitEnt = (d && state) ? Detail::resolveDraggableHit(w, ae, *d, *state) : flecs::entity{};
                    const auto* hit = hitEnt.is_alive() ? hitEnt.try_get<Component::ClickBox2D>() : nullptr;

                    const bool escPressed = input.wasKeyPressedThisFrame(KeyCode::keyEsc);
                    const bool mouseReleased = input.wasMouseButtonReleasedThisFrame(MouseButton::mouseLeft) ||
                                               !hit || !hit->pressed;

                    if (d && state && !escPressed && !mouseReleased) {
                        if (d->mode == Component::UIDragMode::Move) {
                            const auto* parentWorld = Detail::findAncestorWorldTransform2D(ae);
                            const glm::mat4 invParent = parentWorld ? glm::inverse(parentWorld->getMatrix()) : glm::mat4(1.f);
                            const glm::vec2 cursorInParent = glm::vec2(invParent * glm::vec4(mouse, 0.f, 1.f));
                            const glm::vec2 targetPos = Detail::clampMoveBounds(cursorInParent - ctx.grabOffset, d->bounds);

                            const auto& t = ae.get<Component::Transform2D>();
                            const uint32_t targetZ = d->raiseOnDrag
                                ? Detail::computeLocalZForWorldLayer(ae, d->dragLayer)
                                : t.positionZ;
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

                        // Find top-most blocking UIWindow under cursor to prevent dropping through overlapping windows.
                        flecs::entity topWinUnderCursor;
                        uint32_t topWinZ = 0u;
                        windowQuery.each([&](flecs::entity we, const Component::WorldTransform2D& ww, const Component::UIWindow& win) {
                            if (!win.visible) return;
                            const float wh = win.collapsed ? win.titleBarHeight : win.size.y;
                            const glm::vec2 local = glm::vec2(glm::inverse(ww.getMatrix()) * glm::vec4(mouse, 0.f, 1.f));
                            if (local.x >= 0.f && local.y >= 0.f && local.x <= win.size.x && local.y <= wh) {
                                if (topWinUnderCursor.id() == 0 || ww.positionZ > topWinZ) {
                                    topWinUnderCursor = we;
                                    topWinZ = ww.positionZ;
                                }
                            }
                        });

                        // Find top-most hovered UIDropZone (EffectiveClip2D + modal + window occlusion aware).
                        flecs::entity bestZone;
                        uint32_t bestZoneZ = 0;
                        bool bestZoneAccepted = false;

                        zoneQuery.each([&](flecs::entity ze, const Component::WorldTransform2D& zWorld,
                                           Component::UIDropZone& z, Component::UIDropZoneState&,
                                           const Component::EffectiveClip2D* eff) {
                            if (!z.enabled || z.size.x <= 0.f || z.size.y <= 0.f) return;
                            if (modalMinZ > 0u && zWorld.positionZ < modalMinZ) return;
                            if (Detail::isDescendantOrSelf(ze, ae)) return;

                            // Occluded by a higher-Z UIWindow that does not own this drop zone
                            if (topWinUnderCursor.id() != 0 && topWinZ > zWorld.positionZ &&
                                !Detail::isDescendantOrSelf(ze, topWinUnderCursor)) {
                                return;
                            }

                            const bool insideClip = (eff == nullptr || eff->unclipped) ||
                                (mouse.x >= eff->position.x && mouse.y >= eff->position.y &&
                                 mouse.x <= eff->position.x + eff->size.x && mouse.y <= eff->position.y + eff->size.y);
                            if (!insideClip) return;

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
                    } else if (d && state) {
                        // Drop or Cancel.
                        if (escPressed && input.isMouseButtonDown(MouseButton::mouseLeft)) {
                            ctx.cancelledUntilRelease = true;
                        }

                        flecs::entity hz = ctx.hoveredZone;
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
                        ctx.hoveredZone = flecs::entity{};

                        if (d->mode == Component::UIDragMode::Move) {
                            Detail::restoreClipEscape(ae, *state);
                            const auto& t = ae.get<Component::Transform2D>();
                            auto updated = t;
                            bool transformDirty = false;
                            if (!canDrop && (escPressed || d->revertOnMiss)) {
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

                        Detail::destroyEntity(ctx.ghost);
                        d->dragging = false;
                        ctx.activeDraggable = flecs::entity{};
                        ctx.dragging = false;
                        cbState.suppressHover = false;
                        if (auto* ui = Detail::tryGetMut<Component::UIInputContext>(w)) ui->suppressHover = false;

                        dropInfo.draggable = ae;
                        dropInfo.zone = hz;
                        dropInfo.cursorPos = mouse;
                        dropInfo.accepted = canDrop;
                        dropInfo.cancelled = escPressed;
                        dropInfo.ended = true;
                    }
                }

                // 5. Sync visual feedback for all UIDraggables and UIDropZones before callbacks
                dragQuery.each([](flecs::entity, const Component::WorldTransform2D&,
                                  Component::UIDraggable& d, Component::UIDraggableState& state) {
                    Detail::syncDraggableVisual(d, state);
                });
                zoneQuery.each([](flecs::entity, const Component::WorldTransform2D&,
                                  Component::UIDropZone& z, Component::UIDropZoneState& state,
                                  const Component::EffectiveClip2D*) {
                    Detail::syncDropZoneVisual(z, state);
                });

                // 6. Dispatch user callbacks safely outside query locks.
                for (flecs::entity e : hoverEnterCallbacks) {
                    if (e.is_alive()) {
                        if (const auto* d = e.try_get<Component::UIDraggable>(); d && d->onHoverEnter) d->onHoverEnter(e);
                    }
                }
                for (flecs::entity e : hoverExitCallbacks) {
                    if (e.is_alive()) {
                        if (const auto* d = e.try_get<Component::UIDraggable>(); d && d->onHoverExit) d->onHoverExit(e);
                    }
                }
                if (dragStartedEntity.id() != 0 && dragStartedEntity.is_alive()) {
                    if (const auto* d = dragStartedEntity.try_get<Component::UIDraggable>(); d && d->onDragStart) {
                        d->onDragStart(dragStartedEntity);
                    }
                }
                if (fireMoveCallback && ctx.activeDraggable.id() != 0 && ctx.activeDraggable.is_alive()) {
                    if (const auto* d = ctx.activeDraggable.try_get<Component::UIDraggable>(); d && d->onDragMove) {
                        d->onDragMove(ctx.activeDraggable, mouse);
                    }
                }
                if (zoneExitEntity.id() != 0 && zoneExitEntity.is_alive()) {
                    if (const auto* z = zoneExitEntity.try_get<Component::UIDropZone>(); z && z->onDragExit) {
                        z->onDragExit(zoneExitEntity, ctx.activeDraggable);
                    }
                }
                if (zoneEnterEntity.id() != 0 && zoneEnterEntity.is_alive()) {
                    if (const auto* z = zoneEnterEntity.try_get<Component::UIDropZone>(); z && z->onDragEnter) {
                        z->onDragEnter(zoneEnterEntity, ctx.activeDraggable);
                    }
                }
                if (zoneOverEntity.id() != 0 && zoneOverEntity.is_alive()) {
                    if (const auto* z = zoneOverEntity.try_get<Component::UIDropZone>(); z && z->onDragOver) {
                        z->onDragOver(zoneOverEntity, ctx.activeDraggable);
                    }
                }
                if (dropInfo.ended) {
                    if (dropInfo.accepted) {
                        if (dropInfo.zone.is_alive()) {
                            if (const auto* z = dropInfo.zone.try_get<Component::UIDropZone>(); z && z->onDrop) {
                                z->onDrop(dropInfo.zone, dropInfo.draggable);
                            }
                        }
                        if (dropInfo.draggable.is_alive()) {
                            if (const auto* d = dropInfo.draggable.try_get<Component::UIDraggable>(); d && d->onDropped) {
                                d->onDropped(dropInfo.draggable, dropInfo.zone);
                            }
                        }
                    } else {
                        if (!dropInfo.cancelled && dropInfo.zone.id() == 0 && dropInfo.draggable.is_alive()) {
                            if (const auto* d = dropInfo.draggable.try_get<Component::UIDraggable>(); d && d->onDropOutside) {
                                d->onDropOutside(dropInfo.draggable, dropInfo.cursorPos);
                            }
                        }
                        if (dropInfo.draggable.is_alive()) {
                            if (const auto* d = dropInfo.draggable.try_get<Component::UIDraggable>(); d && d->onDragCancel) {
                                d->onDragCancel(dropInfo.draggable);
                            }
                        }
                    }
                    if (dropInfo.draggable.is_alive()) {
                        if (const auto* d = dropInfo.draggable.try_get<Component::UIDraggable>(); d && d->onDragEnd) {
                            d->onDragEnd(dropInfo.draggable);
                        }
                    }
                }
            });
    }
};

} // namespace Module
} // namespace Lu
