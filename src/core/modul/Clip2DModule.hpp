#pragma once
#include "Global.hpp"
#include "flecs.h"
#include "WorldRenderBridge.hpp"
#include "component/Clip2D.hpp"
#include "component/Mesh2D.hpp"
#include "component/Text2D.hpp"

namespace Lu::Module {

    namespace Clip2DDetail {
        inline flecs::entity findNearestClipAncestor(flecs::entity e) {
            flecs::entity p = e.parent();
            while (p.is_valid()) {
                if (p.has<Component::Clip2D>()) return p;
                p = p.parent();
            }
            return flecs::entity{};
        }

        inline const Component::EffectiveClip2D* findNearestEffectiveClipAncestor(flecs::entity e) {
            flecs::entity p = e.parent();
            while (p.is_valid()) {
                if (const auto* eff = p.try_get<Component::EffectiveClip2D>()) return eff;
                p = p.parent();
            }
            return nullptr;
        }

        inline flecs::entity resolveGpuClipEntity(flecs::entity clipEntity) {
            if (!clipEntity.is_valid()) return flecs::entity{};
            if (const auto* c = clipEntity.try_get<Component::Clip2D>()) {
                if (c->mode == Component::Clip2DMode::Unclipped) return flecs::entity{};
            }
            return clipEntity;
        }

        inline Component::Clip2D toGpuClip(const Component::EffectiveClip2D& eff, const Component::Clip2DMode mode) {
            if (eff.unclipped) {
                return Component::Clip2D{{-1e6f, -1e6f}, {2e6f, 2e6f}, mode};
            }
            return Component::Clip2D{eff.position, eff.size, mode};
        }

        // Rebinds descendant AutoClip2D Mesh2D/Text2D leaves without rebuilding widgets,
        // stopping at any deeper Clip2D boundary that owns its own subtree.
        // Writes strictly to ResolvedClip2D so user-side Mesh2D::clip / Text2D::clip stays 0
        // and AutoClip2D is never stripped by subsequent .set<Mesh2D>() / .set<Text2D>() updates.
        // Only called from systems (after deferred observer commands have flushed).
        inline void rebindSubtreeAutoClips(flecs::entity node, flecs::entity resolvedClip, const bool checkSelf = true) {
            if (checkSelf && node.has<Component::AutoClip2D>()) {
                const auto* cur = node.try_get<Component::ResolvedClip2D>();
                const flecs::entity prevClip = cur ? cur->clip : flecs::entity{};
                if (!cur || prevClip != resolvedClip) {
                    node.set<Component::ResolvedClip2D>({resolvedClip});
                    if (node.has<Component::Mesh2D>()) node.add<Component::Mesh2DGpuDirty>();
                    if (node.has<Component::Text2D>()) node.add<Component::Text2DGpuDirty>();
                }
            }
            node.children([&](flecs::entity child) {
                if (child.has<Component::Clip2D>()) return;
                rebindSubtreeAutoClips(child, resolvedClip, true);
            });
        }
    }

    struct Clip2D {
        explicit Clip2D(flecs::world& world) {
            world.component<Component::Clip2D>();
            world.component<Component::EffectiveClip2D>();
            world.component<Component::AutoClip2D>();
            world.component<Component::ResolvedClip2D>();
            world.component<Component::Clip2DSubtreeDirty>();

            // Deferred-safe observer: never walks children or reads newly added components here.
            // Initializes EffectiveClip2D with local bounds (or unclipped) and schedules subtree rebinding
            // for the EcsEffectiveClip2D system pass.
            world.observer<const Component::Clip2D>()
                .event(flecs::OnAdd).event(flecs::OnSet)
                .each([](flecs::entity e, const Component::Clip2D& clip) {
                    const Component::EffectiveClip2D initialEff =
                        (clip.mode == Component::Clip2DMode::Unclipped)
                            ? Component::EffectiveClip2D{{0.f, 0.f}, {0.f, 0.f}, true}
                            : Component::EffectiveClip2D{clip.position, clip.size, false};
                    e.set<Component::EffectiveClip2D>(initialEff);
                    GetChannel(e.world()).send(EcsRequest::CreateClip2D{e.id(), Clip2DDetail::toGpuClip(initialEff, clip.mode)});
                    e.add<Component::Clip2DSubtreeDirty>();
                });

            world.observer<const Component::Clip2D>()
                .event(flecs::OnRemove)
                .each([](flecs::entity e, const Component::Clip2D&) {
                    e.remove<Component::EffectiveClip2D>();
                    GetChannel(e.world()).send(EcsRequest::DestroyClip2D{e.id()});
                    e.add<Component::Clip2DSubtreeDirty>();
                });

            // Reparenting a 2D subtree into a different clipped container rebinds its AutoClip2D leaves cleanly.
            world.observer<const flecs::Parent>()
                .with<Component::Transform2D>().filter()
                .event(flecs::OnSet)
                .each([](flecs::entity e, const flecs::Parent&) {
                    e.add<Component::Clip2DSubtreeDirty>();
                });

            const flecs::entity phase = world.lookup("Lu::Module::EcsRequestPhases::EcsEffectiveClip2D");
            const flecs::entity_t phaseId = phase.is_valid() ? phase.id() : flecs::PostFrame;

            // 1. Top-down hierarchical EffectiveClip2D propagation (parents before children via cascade).
            world.system<const Component::Clip2D, Component::EffectiveClip2D, const Component::EffectiveClip2D*>("EffectiveClip2D Propagation")
                .term_at(2).cascade()
                .kind(phaseId)
                .each([](flecs::entity e, const Component::Clip2D& local,
                         Component::EffectiveClip2D& eff, const Component::EffectiveClip2D* parentEff) {
                    Component::EffectiveClip2D next{};
                    if (local.mode == Component::Clip2DMode::Unclipped) {
                        next = Component::EffectiveClip2D{{0.f, 0.f}, {0.f, 0.f}, true};
                    } else if (local.mode == Component::Clip2DMode::Override || parentEff == nullptr || parentEff->unclipped) {
                        next = Component::EffectiveClip2D{local.position, local.size, false};
                    } else {
                        next = Component::intersectEffectiveClip2D(*parentEff, Component::EffectiveClip2D{local.position, local.size, false});
                    }

                    if (next != eff) {
                        eff = next;
                        GetChannel(e.world()).send(EcsRequest::CreateClip2D{e.id(), Clip2DDetail::toGpuClip(next, local.mode)});
                    }
                });

            // 2. Deferred-safe AutoClip2D subtree rebinding (runs after deferred observer queues flush
            //    and before EcsRequestVisual2D sends CreateMesh2D / CreateText requests).
            world.system("Clip2D Subtree AutoClip Rebind")
                .with<Component::Clip2DSubtreeDirty>()
                .kind(phaseId)
                .each([](flecs::entity e) {
                    const flecs::entity targetClip = e.has<Component::Clip2D>()
                        ? Clip2DDetail::resolveGpuClipEntity(e)
                        : Clip2DDetail::resolveGpuClipEntity(Clip2DDetail::findNearestClipAncestor(e));
                    Clip2DDetail::rebindSubtreeAutoClips(e, targetClip, true);
                    e.remove<Component::Clip2DSubtreeDirty>();
                });
        }
    };
}
