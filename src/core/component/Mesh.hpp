#pragma once

#include "WorldRenderBridge.hpp"
#include "flecs.h"
#include "component/Material.hpp"
#include "component/Transform.hpp"
#include "component/TransformGpu.hpp"
#include "component/Static.hpp"

namespace Lu{
    namespace Component{
        struct Mesh{
            flecs::entity mesh;
            flecs::entity pipeline;
            bool castShadows{true};
            bool alphaTested{false};
            bool twoSidedShadow{false};
        };

        struct MeshGpuDirty{};
    }

    namespace Module{
        struct Mesh{
            Mesh(flecs::world& world){
                world.component<Component::Mesh>();


                world.observer<const Component::Mesh, const Component::Material>()
                    .with<Component::Transform>().filter()
                    .with<Component::TransformGpu>().filter()
                    .term_at(2).up()
                    .term_at(3).up()
                    .event(flecs::OnAdd)
                    .event(flecs::OnSet)
                    .each([](flecs::entity e, const Component::Mesh& mesh, const Component::Material& material) {
                        e.add<Component::MeshGpuDirty>();
                    });

                world.observer()
                    .with<Component::Mesh>().filter()
                    .with<Component::Material>().filter()
                    .with<Component::Transform>()
                    .with<Component::TransformGpu>()
                    .term_at(2).up()
                    .term_at(3).up()
                    .event(flecs::OnAdd)
                    .each([](flecs::entity e) {
                        e.add<Component::MeshGpuDirty>();
                    });

                // The GPU Mesh stores the parent's MeshTransform slot (localTransformId). When the parent gets or
                // loses its MeshTransform, re-send all child meshes so they pick up the new slot (or the identity).
                world.observer<const Component::MeshTransform>()
                    .event(flecs::OnAdd)
                    .event(flecs::OnRemove)
                    .each([](flecs::entity parent, const Component::MeshTransform&) {
                        parent.children([](flecs::entity child) {
                            if (child.has<Component::Mesh>()) child.add<Component::MeshGpuDirty>();
                        });
                    });

                // Re-send child meshes if the parent adds or removes Component::Static so VSM static/dynamic routing stays in sync.
                world.observer()
                    .with<Component::Static>()
                    .event(flecs::OnAdd)
                    .event(flecs::OnRemove)
                    .each([](flecs::entity parent) {
                        parent.children([](flecs::entity child) {
                            if (child.has<Component::Mesh>()) child.add<Component::MeshGpuDirty>();
                        });
                    });

                world.system<const Component::Mesh, const Component::Material>()
                .with<Component::MeshGpuDirty>()
                .kind(world.lookup("Lu::Module::EcsRequestPhases::EcsRequestObjects3D"))
                .run([](flecs::iter it){
                    std::vector<EcsRequest::EcsRequest> meshBuffer;
                    
                    while (it.next()) {
                        auto meshes = it.field<const Component::Mesh>(0);
                        auto materials = it.field<const Component::Material>(1);
                        
                        for (int i = 0; i < it.count(); ++i) {
                            auto entity = it.entity(i);
                            auto parent = entity.parent();
                            uint32_t flags = 0u;
                            if (meshes[i].castShadows) flags |= 1u << 0;
                            if (parent.is_valid() && parent.has<Component::Static>()) flags |= 1u << 1;
                            if (meshes[i].alphaTested) flags |= 1u << 2;
                            if (meshes[i].twoSidedShadow) flags |= 1u << 3;
                            
                            meshBuffer.push_back(EcsRequest::CreateMesh{parent, entity , meshes[i].mesh, meshes[i].pipeline, EcsRequest::Material{materials[i]}, flags});
                            entity.remove<Component::MeshGpuDirty>();
                        }
                    }

                    GetChannel(it.world()).send(meshBuffer);
                });


                world.observer<const Component::Mesh, const Component::Material>()
                    .with<Component::Transform>()
                    .with<Component::TransformGpu>()
                    .term_at(2).up()
                    .term_at(3).up()
                    .event(flecs::OnRemove)
                    .each([](flecs::entity e, const Component::Mesh& mesh, const Component::Material& material) {
                        GetChannel(e.world()).send(EcsRequest::DestroyMesh{e.id()});
                    });



            }
        };
    }
}
