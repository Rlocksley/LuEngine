#pragma once
#include "Global.hpp"
#include "flecs.h"
#include "WorldRenderBridge.hpp"
#include "component/Mesh2D.hpp"
#include "component/Clip2D.hpp"
#include "component/Transform2D.hpp"
#include "component/Transform2DGpu.hpp"

namespace Lu {
namespace Module {
    // Component::Mesh2D (on a child of an entity with a Component::Transform2D AND a Component::Transform2DGpu)
    // -> EcsRequest::CreateMesh2D / DestroyMesh2D. The parent has to be mirrored by the GPU, because the renderer
    // resolves its Transform2D slot. Same structure as Module::Text and Module::Mesh.
    struct Mesh2D{
        Mesh2D(flecs::world& world){
            world.component<Component::Mesh2D>();
            world.component<Component::AutoClip2D>();
            world.component<Component::ResolvedClip2D>();

            // Inherit the nearest ancestor Clip2D when the Mesh2D has no explicit manual clip, and mark with
            // AutoClip2D + ResolvedClip2D. Never overwrite mesh.clip so subsequent .set<Mesh2D>(copy) color/param
            // mutations keep mesh.clip == 0 and never strip AutoClip2D.
            world.observer<const Component::Mesh2D, const Component::Clip2D*>()
                .term_at(1).up().optional()
                .event(flecs::OnAdd)
                .event(flecs::OnSet)
                .each([](flecs::iter& it, size_t row, const Component::Mesh2D& mesh, const Component::Clip2D* ancestorClip) {
                    auto entity = it.entity(row);
                    if (mesh.clip.id() != 0) {
                        entity.remove<Component::AutoClip2D>();
                        entity.remove<Component::ResolvedClip2D>();
                        return;
                    }
                    entity.add<Component::AutoClip2D>();
                    const flecs::entity resolved =
                        (ancestorClip == nullptr || ancestorClip->mode == Component::Clip2DMode::Unclipped)
                            ? flecs::entity{}
                            : it.src(1);
                    entity.set<Component::ResolvedClip2D>({resolved});
                });

            // Mesh2D added / changed while the parent has a Transform2D and a Transform2DGpu
            world.observer<const Component::Mesh2D>()
                .with<Component::Transform2D>().filter()
                .with<Component::Transform2DGpu>().filter()
                .term_at(1).up()
                .term_at(2).up()
                .event(flecs::OnAdd)
                .event(flecs::OnSet)
                .each([](flecs::entity e, const Component::Mesh2D&) {
                    e.add<Component::Mesh2DGpuDirty>();
                });

            // Transform2D / Transform2DGpu added to the parent after the Mesh2D exists
            world.observer()
                .with<Component::Mesh2D>().filter()
                .with<Component::Transform2D>()
                .with<Component::Transform2DGpu>()
                .term_at(1).up()
                .term_at(2).up()
                .event(flecs::OnAdd)
                .each([](flecs::entity e) {
                    e.add<Component::Mesh2DGpuDirty>();
                });

            world.system<const Component::Mesh2D>("EcsRequest::CreateMesh2D System")
                .with<Component::Mesh2DGpuDirty>()
                .kind(world.lookup("Lu::Module::EcsRequestPhases::EcsRequestVisual2D"))
                .run([](flecs::iter it){
                    std::vector<EcsRequest::EcsRequest> requests;

                    while (it.next()) {
                        auto meshes = it.field<const Component::Mesh2D>(0);
                        for (size_t i = 0; i < it.count(); ++i) {
                            auto entity = it.entity(i);
                            const auto parent = entity.parent();
                            const Component::Mesh2D& mesh = meshes[i];
                         
                            if (parent.is_valid() && parent.has<Component::Transform2D>() && parent.has<Component::Transform2DGpu>() &&
                                mesh.mesh.id() != 0 && mesh.pipeline.id() != 0) {
                                flecs::entity_t clipId = mesh.clip.id();
                                if (clipId == 0) {
                                    if (const auto* rc = entity.try_get<Component::ResolvedClip2D>()) {
                                        clipId = rc->clip.id();
                                    }
                                }
                                requests.push_back(EcsRequest::CreateMesh2D{
                                    parent.id(), entity.id(), mesh.mesh.id(), mesh.pipeline.id(), mesh.texture.id(),
                                    mesh.color, mesh.uvRect, mesh.params, clipId, mesh.extra});
                            }
                            entity.remove<Component::Mesh2DGpuDirty>();
                        }
                    }

                    if (!requests.empty()) GetChannel(it.world()).send(std::move(requests));
                });

            world.observer<const Component::Mesh2D>()
                .with<Component::Transform2D>()
                .with<Component::Transform2DGpu>()
                .term_at(1).up()
                .term_at(2).up()
                .event(flecs::OnRemove)
                .each([](flecs::entity e, const Component::Mesh2D&) {
                    GetChannel(e.world()).send(EcsRequest::DestroyMesh2D{e.id()});
                });
        }
    };
}
}
