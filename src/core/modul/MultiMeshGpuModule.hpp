#pragma once

#include "Global.hpp"
#include "flecs.h"
#include "WorldRenderBridge.hpp"
#include "component/MultiMesh.hpp"
#include "component/Transform.hpp"
#include "component/TransformGpu.hpp"
#include <cstring>

namespace Lu{
    namespace Module{
        struct MultiMeshGpu{
            explicit MultiMeshGpu(flecs::world& world){
                world.component<Component::MultiMesh>();
                world.component<Component::MultiMeshCpuBuffer>();
                world.component<Component::MultiMeshParams>();
                world.component<Component::MultiMeshGpuDirty>();
                world.component<Component::MultiMeshParamsDirty>();

                world.observer<const Component::MultiMesh>()
                    .with<Component::Transform>().filter()
                    .with<Component::TransformGpu>().filter()
                    .term_at(1).up()
                    .term_at(2).up()
                    .event(flecs::OnAdd)
                    .event(flecs::OnSet)
                    .each([](flecs::entity entity, const Component::MultiMesh&){
                        entity.add<Component::MultiMeshGpuDirty>();
                    });

                world.observer()
                    .with<Component::MultiMesh>().filter()
                    .with<Component::Transform>()
                    .with<Component::TransformGpu>()
                    .term_at(1).up()
                    .term_at(2).up()
                    .event(flecs::OnAdd)
                    .each([](flecs::entity entity){
                        entity.add<Component::MultiMeshGpuDirty>();
                    });

                world.observer<const Component::MultiMeshParams>()
                    .with<Component::MultiMesh>().filter()
                    .event(flecs::OnAdd)
                    .event(flecs::OnSet)
                    .each([](flecs::entity entity, const Component::MultiMeshParams&){
                        entity.add<Component::MultiMeshParamsDirty>();
                    });

                world.system<Component::MultiMesh>("EcsRequest::CreateMultiMesh System")
                    .with<Component::MultiMeshGpuDirty>()
                    .kind(world.lookup("Lu::Module::EcsRequestPhases::EcsRequestObjects3D"))
                    .run([](flecs::iter it){
                        std::vector<EcsRequest::EcsRequest> requests;
                        uint32_t processed = 0;
                        while(processed < Core::MAX_ECS_REQUEST_CREATE_MULTI_MESH_PER_FRAME && it.next()){
                            auto multiMeshes = it.field<Component::MultiMesh>(0);
                            for(int index = 0; index < it.count() &&
                                processed < Core::MAX_ECS_REQUEST_CREATE_MULTI_MESH_PER_FRAME; ++index){
                                auto entity = it.entity(index);
                                auto& multiMesh = multiMeshes[index];

                                // Zero-copy move of initial upload data (frees ECS component payload immediately).
                                Core::MultiMeshRawPayload rawPayload = std::move(multiMesh.rawPayload);
                                std::vector<Component::MultiMeshInstance> movedInstances = std::move(multiMesh.instances);
                                Component::MultiMeshInstanceFormat format = multiMesh.format;

                                // If CpuDynamic entity seeded its instances only in MultiMeshCpuBuffer,
                                // snapshot its raw bytes once for initial GPU buffer creation.
                                if (!rawPayload.valid() && movedInstances.empty()) {
                                    if (auto* cpuBuf = entity.try_get_mut<Component::MultiMeshCpuBuffer>();
                                        cpuBuf && !cpuBuf->empty()) {
                                        auto bytesCopy = std::make_shared<std::vector<std::byte>>(cpuBuf->storage);
                                        rawPayload.data = bytesCopy->data();
                                        rawPayload.count = cpuBuf->count;
                                        rawPayload.stride = cpuBuf->stride;
                                        rawPayload.format = cpuBuf->format;
                                        rawPayload.owner = std::move(bytesCopy);
                                        format = cpuBuf->format;
                                        cpuBuf->clearDirty();
                                    }
                                }

                                requests.push_back(EcsRequest::CreateMultiMesh{
                                    entity.parent().id(),
                                    entity.id(),
                                    multiMesh.meshId.id(),
                                    multiMesh.computePipeId.id(),
                                    multiMesh.pipelineId.id(),
                                    multiMesh.cullSphere,
                                    std::move(movedInstances),
                                    std::move(rawPayload),
                                    multiMesh.mode,
                                    format,
                                    multiMesh.castShadows
                                });
                                entity.remove<Component::MultiMeshGpuDirty>();
                                ++processed;
                            }
                        }
                        if (!requests.empty()) {
                            GetChannel(it.world()).send(std::move(requests));
                        }
                    });

                world.system<const Component::MultiMeshParams>("EcsRequest::UpdateMultiMeshParams System")
                    .with<Component::MultiMeshParamsDirty>()
                    .kind(world.lookup("Lu::Module::EcsRequestPhases::EcsRequestObjects3D"))
                    .run([](flecs::iter it){
                        std::vector<EcsRequest::EcsRequest> requests;
                        while (it.next()) {
                            const auto params = it.field<const Component::MultiMeshParams>(0);
                            for (int i = 0; i < it.count(); ++i) {
                                auto entity = it.entity(i);
                                requests.push_back(EcsRequest::UpdateMultiMeshParams{
                                    entity.id(),
                                    params[i]
                                });
                                entity.remove<Component::MultiMeshParamsDirty>();
                            }
                        }
                        if (!requests.empty()) {
                            GetChannel(it.world()).send(std::move(requests));
                        }
                    });

                // Streams dirty sub-ranges from CpuDynamic MultiMeshCpuBuffer components
                // into the lock-free TripleBuffer once per ECS tick (0 heap allocs once warmed up).
                world.system<Component::MultiMeshCpuBuffer>("MultiMesh::StreamCpuDynamic System")
                    .with<Component::MultiMesh>()
                    .kind(world.lookup("Lu::Module::EcsRequestPhases::EcsRequestObjects3D"))
                    .run([](flecs::iter it){
                        auto& tripleBuffer = Core::GetBridge(it.world()).multiMeshCpuTripleBuffer;
                        auto& snapshot = tripleBuffer.write_slot();
                        snapshot.clear();

                        while (it.next()) {
                            auto cpuBuffers = it.field<Component::MultiMeshCpuBuffer>(0);
                            for (int i = 0; i < it.count(); ++i) {
                                auto& buf = cpuBuffers[i];
                                if (buf.dirtyCount == 0 || buf.empty()) {
                                    continue;
                                }
                                const uint32_t offset = buf.dirtyOffset;
                                const uint32_t count = std::min(buf.dirtyCount, buf.count - offset);
                                if (count == 0) {
                                    buf.clearDirty();
                                    continue;
                                }

                                const uint32_t dstByteOffset = offset * buf.stride;
                                const uint32_t byteSize = count * buf.stride;
                                const uint32_t srcByteOffset = static_cast<uint32_t>(snapshot.bytes.size());
                                snapshot.bytes.resize(srcByteOffset + byteSize);
                                std::memcpy(
                                    snapshot.bytes.data() + srcByteOffset,
                                    buf.storage.data() + dstByteOffset,
                                    byteSize);

                                snapshot.headers.push_back(Core::MultiMeshCpuPatchHeader{
                                    it.entity(i).id(),
                                    dstByteOffset,
                                    srcByteOffset,
                                    byteSize
                                });
                                buf.clearDirty();
                            }
                        }

                        if (!snapshot.headers.empty()) {
                            tripleBuffer.publish();
                        }
                    });

                world.observer<const Component::MultiMesh>()
                    .event(flecs::OnRemove)
                    .each([](flecs::entity entity, const Component::MultiMesh&){
                        GetChannel(entity.world()).send(EcsRequest::DestroyMultiMesh{entity.id()});
                    });
            }
        };
    }
}
