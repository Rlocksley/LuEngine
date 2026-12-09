#pragma once
#include "Global.hpp"
#include "flecs.h"
#include "WorldRenderBridge.hpp"
#include "component/Text2D.hpp"
#include "component/Clip2D.hpp"
#include "component/Transform2D.hpp"
#include "component/Transform2DGpu.hpp"

namespace Lu {
namespace Module {
    // Component::Text (on a child of an entity with a Component::Transform2D AND a Component::Transform2DGpu)
    // -> EcsRequest::CreateText / DestroyText. The parent has to be mirrored by the GPU, because the renderer
    // resolves its Transform2D slot. Same structure as the Mesh module.
    struct Text2D{
        Text2D(flecs::world& world){
            world.component<Component::Text2D>();
            world.component<Component::AutoClip2D>();
            world.component<Component::ResolvedClip2D>();

            // Inherit the nearest ancestor Clip2D when the Text2D has no explicit manual clip, and mark with
            // AutoClip2D + ResolvedClip2D. Never overwrite text.clip so subsequent .set<Text2D>(copy) text/color
            // mutations keep text.clip == 0 and never strip AutoClip2D.
            world.observer<const Component::Text2D, const Component::Clip2D*>()
                .term_at(1).up().optional()
                .event(flecs::OnAdd)
                .event(flecs::OnSet)
                .each([](flecs::iter& it, size_t row, const Component::Text2D& text, const Component::Clip2D* ancestorClip) {
                    auto entity = it.entity(row);
                    if (text.clip.id() != 0) {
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

            // Text added / changed while the parent has a Transform2D and a Transform2DGpu
            world.observer<const Component::Text2D>()
                .with<Component::Transform2D>().filter()
                .with<Component::Transform2DGpu>().filter()
                .term_at(1).up()
                .term_at(2).up()
                .event(flecs::OnAdd)
                .event(flecs::OnSet)
                .each([](flecs::entity e, const Component::Text2D&) {
                    e.add<Component::Text2DGpuDirty>();
                });

            // Transform2D / Transform2DGpu added to the parent after the Text exists
            world.observer()
                .with<Component::Text2D>().filter()
                .with<Component::Transform2D>()
                .with<Component::Transform2DGpu>()
                .term_at(1).up()
                .term_at(2).up()
                .event(flecs::OnAdd)
                .each([](flecs::entity e) {
                    e.add<Component::Text2DGpuDirty>();
                });

            world.system<const Component::Text2D>("EcsRequest::CreateText System")
                .with<Component::Text2DGpuDirty>()
                .kind(world.lookup("Lu::Module::EcsRequestPhases::EcsRequestVisual2D"))
                .run([](flecs::iter it){
                    std::vector<EcsRequest::EcsRequest> requests;

                    while (it.next()) {
                        auto texts = it.field<const Component::Text2D>(0);
                        for (size_t i = 0; i < it.count(); ++i) {
                            auto entity = it.entity(i);
                            const auto parent = entity.parent();
                            const Component::Text2D& text = texts[i];
                            
                            if (parent.is_valid() && parent.has<Component::Transform2D>() && parent.has<Component::Transform2DGpu>() &&
                                text.font && text.pipeline) {
                                flecs::entity_t clipId = text.clip.id();
                                if (clipId == 0) {
                                    if (const auto* rc = entity.try_get<Component::ResolvedClip2D>()) {
                                        clipId = rc->clip.id();
                                    }
                                }
                                requests.push_back(EcsRequest::CreateText{
                                    parent.id(), entity.id(), text.font.id(), text.pipeline.id(),
                                    text.text, text.color, text.size, text.lineSpacing, text.align, text.maxWidth, clipId});
                            }
                            entity.remove<Component::Text2DGpuDirty>();
                        }
                    }

                    if (!requests.empty()) GetChannel(it.world()).send(std::move(requests));
                });

            world.observer<const Component::Text2D>()
                .with<Component::Transform2D>()
                .with<Component::Transform2DGpu>()
                .term_at(1).up()
                .term_at(2).up()
                .event(flecs::OnRemove)
                .each([](flecs::entity e, const Component::Text2D&) {
                    GetChannel(e.world()).send(EcsRequest::DestroyText{e.id()});
                });
        }
    };
}
}
