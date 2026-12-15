#pragma once

#include "Global.hpp"
#include "Buffer.hpp"
#include "CameraPackage.hpp"
#include "Command.hpp"
#include "ComputePipeline.hpp"
#include "DepthMaps.hpp"
#include "DescriptorSet.hpp"
#include "GeometryPackage.hpp"
#include "GraphicsPipeline.hpp"
#include "DeferredDeletionQueue.hpp"
#include "LightPackage.hpp"
#include "Noise3DPackage.hpp"
#include "PipelineConfig.hpp"
#include "TexturePackage.hpp"
#include "Time.hpp"
#include "TransformPackage.hpp"
#include "TripleBuffers.hpp"
#include "VirtualShadowPackage.hpp"
#include "LodPackage.hpp"
#include "instance/MaterialInstance.hpp"
#include "instance/TransformInstance.hpp"
#include "component/MultiMesh.hpp"
#include <cstring>

namespace Lu{
    namespace Core{
            struct IndirectDispatch{
                uint32_t multiMeshId{};
                uint32_t transformBufferLength{};
                float deltaTime{};
                VkDispatchIndirectCommand dispatch{};
            };

        static_assert(sizeof(MultiMeshMeshInstance) == 256);
            static_assert(offsetof(IndirectDispatch, deltaTime) == 8);
            static_assert(offsetof(IndirectDispatch, dispatch) == 12);
            static_assert(sizeof(IndirectDispatch) == 24);
        static_assert(sizeof(MultiMesh) == 64);
        static_assert(sizeof(MultiMeshInstance) == 80);

        class MultiMeshPackage{
        private:
            using MultiMeshId = uint32_t;
            using MultiMeshComputePipeId = uint32_t;
            using MultiMeshPipeId = uint32_t;
            using MeshInfoId = uint32_t;

            struct MultiMeshData{
                MultiMeshId id{};
                MultiMeshComputePipeId computePipeId{INVALID_MULTI_MESH_COMPUTE_PIPE};
                MultiMeshPipeId pipelineId{};
                MeshInfoId meshInfoId{};
                TransformId parentTransformId{};
                Component::MultiMeshMode mode{Component::MultiMeshMode::Static};
                MultiMeshInstanceFormat format{MultiMeshInstanceFormat::Full256};
                uint32_t stride{sizeof(MultiMeshMeshInstance)};
                glm::vec4 cullSphere{};
                uint32_t transformCount{};
                bool castShadows{true};
            };

            struct PendingStagingCopy {
                VkBuffer dstBuffer{VK_NULL_HANDLE};
                uint32_t stagingByteOffset{0};
                uint32_t dstByteOffset{0};
                uint32_t byteSize{0};
            };

            struct MirrorPatch {
                MultiMeshId id{0};
                uint32_t dstByteOffset{0};
                std::vector<std::byte> bytes;
            };

            struct RetiredMeshInstanceBuffer{
                MultiMeshId id{};
                std::shared_ptr<BufferGpu<std::byte>> buffer;
                uint32_t framesRemaining{MAX_FRAMES_IN_FLIGHT};
            };

            DualBuffer<MultiMeshInstance> instanceBuffer;
            std::array<BufferInterface<std::byte>, MAX_FRAMES_IN_FLIGHT> stagingBuffers;
            std::array<uint32_t, MAX_FRAMES_IN_FLIGHT> stagingByteCursors{};
            std::array<std::vector<PendingStagingCopy>, MAX_FRAMES_IN_FLIGHT> pendingCopies;
            std::array<std::vector<MirrorPatch>, MAX_FRAMES_IN_FLIGHT> pendingMirrorPatches;
            SlotBuffer<MultiMesh> multiMeshBuffer;
            SlotBuffer<MultiMeshParams> multiMeshParamsBuffer;
            SlotBuffer<glm::vec4> multiMeshCullStateBuffer;
            BufferGpu<uint32_t> multiMeshLodStateBuffer;
            std::array<std::shared_ptr<BufferGpu<std::byte>>, MAX_MULTI_MESHES> meshInstanceBufferArray{};
            std::array<std::shared_ptr<BufferGpu<IndirectDispatch>>, MAX_MULTI_MESH_COMPUTE_PIPELINES> indirectDispatchBufferArray{};
            std::array<std::shared_ptr<IBufferResource>, MAX_MULTI_MESH_COMPUTE_PIPELINES> indirectDispatchBufferDescriptorArray{};
            std::array<std::shared_ptr<BufferGpu<VkDrawIndexedIndirectCommand>>, MAX_MULTI_MESH_PIPELINES> indirectBufferArray{};
            std::array<std::shared_ptr<IBufferResource>, MAX_MULTI_MESH_PIPELINES> indirectBufferDescriptorArray{};
            std::array<std::unique_ptr<BufferGpu<uint8_t>>, MAX_MULTI_MESH_COMPUTE_PIPELINES> preprocessBufferArray{};
            std::array<VkDeviceSize, MAX_MULTI_MESH_COMPUTE_PIPELINES> preprocessBufferSizes{};

            DescriptorSet transferDescrSet;
            ComputePipeline transferPipe;
            DescriptorSet cullDescrSet;
            ComputePipeline cullPipe;
            DescriptorSet computeDescrSet;
            DescriptorSet depthDescrSet;
            DescriptorSet meshDescrSet;
            VkSampler depthSampler{VK_NULL_HANDLE};
            uint32_t compPipeArraySize{0};
            std::vector<MultiMeshComputePipeId> freeCompPipeIds;
            std::array<ComputePipeline, MAX_MULTI_MESH_COMPUTE_PIPELINES> compPipes{};
            std::array<VkIndirectCommandsLayoutEXT, MAX_MULTI_MESH_COMPUTE_PIPELINES> indirectCommandsLayouts{};
            uint32_t meshPipeArraySize{0};
            std::vector<MultiMeshPipeId> freeMeshPipeIds;
            enum class PipePass : uint8_t { Opaque = 0, Transparent = 1, Volumetric = 2 };
            std::array<GraphicsPipeline<Vertex::Mesh>, MAX_MULTI_MESH_PIPELINES> meshPipes{};
            std::array<GraphicsPipeline<Vertex::Mesh>, MAX_MULTI_MESH_PIPELINES> depthPipes{};
            std::array<PipePass, MAX_MULTI_MESH_PIPELINES> pipePass{};
            bool hasTransparentPipes{false};
            bool hasVolumetricPipes{false};

            using MultiMeshEntity = flecs::entity_t;
            using MultiMeshComputePipeEntity = flecs::entity_t;
            using MultiMeshPipeEntity = flecs::entity_t;
            std::unordered_map<MultiMeshEntity, MultiMeshId> entityToMultiMeshId;
            std::unordered_map<MultiMeshId, MultiMeshData> multiMeshes;
            std::unordered_map<MultiMeshId, MultiMeshParams> multiMeshParams;
            std::unordered_map<MultiMeshEntity, MultiMeshParams> pendingEntityParams;
            std::unordered_map<MultiMeshId, uint32_t> dirtyParamIds;
            std::unordered_map<MultiMeshComputePipeEntity, MultiMeshComputePipeId> entityToComputePipeId;
            std::unordered_map<MultiMeshPipeEntity, MultiMeshPipeId> entityToMeshPipeId;
            std::unordered_map<MultiMeshId, uint32_t> dirtyIds;
            std::vector<RetiredMeshInstanceBuffer> retiredMeshInstanceBuffers;
            std::array<uint32_t, MAX_FRAMES_IN_FLIGHT> uploadInstanceCounts{};

            Command command;

            template<size_t... Frames>
            static std::array<BufferInterface<std::byte>, MAX_FRAMES_IN_FLIGHT> makeStagingBuffers(
                std::index_sequence<Frames...>) {
                return {{(static_cast<void>(Frames),
                    BufferInterface<std::byte>(
                        MAX_MULTI_MESH_STAGING_BYTES,
                        VK_BUFFER_USAGE_TRANSFER_SRC_BIT))...}};
            }

            static uint32_t alignUp16(uint32_t v) {
                return (v + 15u) & ~15u;
            }

            static Material resolveMaterial(const Component::MultiMeshInstance& instance, const TexturePackage& textures) {
                uint32_t textureIds[5]{UINT32_MAX, UINT32_MAX, UINT32_MAX, UINT32_MAX, UINT32_MAX};
                if (instance.useRawTextureIds) {
                    textureIds[0] = static_cast<uint32_t>(instance.rawTextureIds.x);
                    textureIds[1] = static_cast<uint32_t>(instance.rawTextureIds.y);
                    textureIds[2] = static_cast<uint32_t>(instance.rawTextureIds.z);
                    textureIds[3] = static_cast<uint32_t>(instance.rawTextureIds.w);
                } else {
                    for (uint32_t i = 0; i < 5; ++i) {
                        if (instance.material.textures[i] != 0) {
                            textureIds[i] = textures.getTextureId(instance.material.textures[i]);
                        }
                    }
                }
                return Material(
                    textureIds,
                    instance.material.albedo,
                    instance.material.ambient,
                    instance.material.emission,
                    instance.material.roughness,
                    instance.material.metallic
                );
            }
                
        public:
            MultiMeshPackage(const CameraPackage& camera, const LightPackage& lights,
                             const TransformPackage& transforms, const TexturePackage& textures,
                             const GeometryPackage<Vertex::Mesh>& geometry,
                             const Noise3DPackage& noise3D,
                             const VirtualShadowPackage& vsm,
                             const LodPackage& lod) :
                            instanceBuffer(MAX_ECS_REQUESTS_PROCESSED_PER_FRAME*MAX_FRAMES_IN_FLIGHT,
                                VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT),
                            stagingBuffers(makeStagingBuffers(std::make_index_sequence<MAX_FRAMES_IN_FLIGHT>{})),
                            multiMeshBuffer(MAX_MULTI_MESHES,
                                VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT),
                            multiMeshParamsBuffer(MAX_MULTI_MESHES,
                                VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT),
                            multiMeshCullStateBuffer(MAX_MULTI_MESHES,
                                VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT),
                            multiMeshLodStateBuffer(MAX_MULTI_MESHES,
                                VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT),
                            indirectDispatchBufferDescriptorArray(initIndirectDispatchBufferDescriptorArray()),
                            indirectBufferDescriptorArray(initIndirectBufferDescriptorArray()),
                            command()
            {
                initializeBuffer(multiMeshBuffer);
                initializeBuffer(multiMeshParamsBuffer);
                initializeBuffer(multiMeshCullStateBuffer);
                initializeBuffer(multiMeshLodStateBuffer);
                createDepthSampler();

                computeDescrSet
                    .addStorageBuffer(0, multiMeshBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                    .addStorageBuffer(1, multiMeshParamsBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                    .addSampledImagePerFrame(
                        2, noise3D.getSampler(), noise3D.getViews(),
                        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                        VK_SHADER_STAGE_COMPUTE_BIT)
                    .addPushConstantRange(VK_SHADER_STAGE_COMPUTE_BIT, 0, 2 * sizeof(uint32_t) + sizeof(float))
                    .build();

                transferDescrSet
                    .addStorageBuffer(0, instanceBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                    .addStorageBuffer(1, multiMeshBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                    .addStorageBufferArray(2, indirectDispatchBufferDescriptorArray, VK_SHADER_STAGE_COMPUTE_BIT)
                    .addStorageBufferArray(3, indirectBufferDescriptorArray, VK_SHADER_STAGE_COMPUTE_BIT)
                    .addStorageBuffer(4, geometry.getGeometryInfoBuffer(), VK_SHADER_STAGE_COMPUTE_BIT)
                    .addPushConstantRange(VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(uint32_t) + sizeof(float))
                    .build();

                transferPipe.create(transferDescrSet.getVkPipelineLayout(), ComputePipelineConfig{
                    .name = "multimesh_transfer",
                    .computeShader = "shader/multi_mesh_transfer.comp.spv"
                });

                cullDescrSet
                    .addUniformBuffer(0, camera.getCameraBuffer(), VK_SHADER_STAGE_COMPUTE_BIT)
                    .addStorageBuffer(1, transforms.getTransformBuffer(), VK_SHADER_STAGE_COMPUTE_BIT)
                    .addStorageBuffer(2, multiMeshBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                    .addStorageBufferArray(3, indirectDispatchBufferDescriptorArray, VK_SHADER_STAGE_COMPUTE_BIT)
                    .addStorageBufferArray(4, indirectBufferDescriptorArray, VK_SHADER_STAGE_COMPUTE_BIT)
                    .addStorageBuffer(5, multiMeshParamsBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                    .addStorageBuffer(6, multiMeshCullStateBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                    .addStorageBuffer(7, geometry.getGeometryInfoBuffer(), VK_SHADER_STAGE_COMPUTE_BIT)
                    .addUniformBuffer(8, lod.getConfigBuffer(), VK_SHADER_STAGE_COMPUTE_BIT)
                    .addStorageBuffer(9, multiMeshLodStateBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                    .addPushConstantRange(VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(uint32_t) + sizeof(float))
                    .build();

                cullPipe.create(cullDescrSet.getVkPipelineLayout(), ComputePipelineConfig{
                    .name = "multimesh_cull",
                    .computeShader = "shader/multi_mesh_cull.comp.spv"
                });

                // Depth prepass descriptor set (bindings 0..3 + 9 cull state; never binds SceneDepthMap).
                depthDescrSet
                    .addUniformBuffer(0, camera.getCameraBuffer(), VK_SHADER_STAGE_VERTEX_BIT)
                    .addStorageBuffer(1, transforms.getTransformBuffer(), VK_SHADER_STAGE_VERTEX_BIT)
                    .addStorageBuffer(2, multiMeshBuffer, VK_SHADER_STAGE_VERTEX_BIT)
                    .addStorageBuffer(3, multiMeshParamsBuffer, VK_SHADER_STAGE_VERTEX_BIT)
                    .addStorageBuffer(9, multiMeshCullStateBuffer, VK_SHADER_STAGE_VERTEX_BIT)
                    .build();

                // Full graphics descriptor set (bindings 0..3 backward-compatible; 4..9 add lights, textures, depth, cullState).
                meshDescrSet
                    .addUniformBuffer(0, camera.getCameraBuffer(), VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT)
                    .addStorageBuffer(1, transforms.getTransformBuffer(), VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT)
                    .addStorageBuffer(2, multiMeshBuffer, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT)
                    .addStorageBuffer(3, multiMeshParamsBuffer, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT)
                    .addUniformBuffer(4, lights.getLightCountBuffer(), VK_SHADER_STAGE_FRAGMENT_BIT)
                    .addStorageBuffer(5, lights.getLightBuffer(), VK_SHADER_STAGE_FRAGMENT_BIT)
                    .addStorageBuffer(6, lights.getLightIndicesBuffer(), VK_SHADER_STAGE_FRAGMENT_BIT)
                    .addTextureArray(7, textures.getTextureArray(), VK_SHADER_STAGE_FRAGMENT_BIT)
                    .addSampledImagePerFrame(
                        8, depthSampler, depthMaps.views,
                        VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL,
                        VK_SHADER_STAGE_FRAGMENT_BIT)
                    .addStorageBuffer(9, multiMeshCullStateBuffer, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT)
                    .addSampledImagePerFrame(
                        10, noise3D.getSampler(), noise3D.getViews(),
                        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                        VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT)
                    .addUniformBuffer(11, vsm.getConfigBuffer(), VK_SHADER_STAGE_FRAGMENT_BIT)
                    .addStorageBuffer(12, vsm.getProjectionBuffer(), VK_SHADER_STAGE_FRAGMENT_BIT)
                    .addStorageBuffer(13, vsm.getPageTableBuffer(), VK_SHADER_STAGE_FRAGMENT_BIT)
                    .addSampledImage(14, vsm.getNearestSampler(), vsm.getStaticAtlasView(), VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL, VK_SHADER_STAGE_FRAGMENT_BIT)
                    .addSampledImage(15, vsm.getNearestSampler(), vsm.getDynamicAtlasView(), VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL, VK_SHADER_STAGE_FRAGMENT_BIT)
                    .addUniformBuffer(16, lod.getConfigBuffer(), VK_SHADER_STAGE_FRAGMENT_BIT)
                    .addStorageBuffer(17, multiMeshLodStateBuffer, VK_SHADER_STAGE_FRAGMENT_BIT)
                    .build();
            }

            const SlotBuffer<MultiMesh>& getMultiMeshBuffer() const { return multiMeshBuffer; }
            const SlotBuffer<MultiMeshParams>& getMultiMeshParamsBuffer() const { return multiMeshParamsBuffer; }
            uint32_t getMultiMeshBufferSize() const { return multiMeshBuffer.size(); }

            ~MultiMeshPackage(){
                for(VkIndirectCommandsLayoutEXT layout : indirectCommandsLayouts){
                    if(layout != VK_NULL_HANDLE){
                        vkDestroyIndirectCommandsLayoutEXT(vkDevice, layout, nullptr);
                    }
                }
                if (depthSampler != VK_NULL_HANDLE) {
                    vkDestroySampler(vkDevice, depthSampler, nullptr);
                    depthSampler = VK_NULL_HANDLE;
                }
            }

            void updateDescriptorSetWrites(uint32_t frameIndex) {
                meshDescrSet.updateDescriptorSetWrites(frameIndex);
            }

            void onSwapchainRecreated() {
                meshDescrSet.updateDescriptorSetWrites();
            }

            void createComputePipeline(MultiMeshComputePipeEntity entity, const ComputePipelineConfig& config){
                LU_ASSERT(entityToComputePipeId.find(entity) == entityToComputePipeId.end(),
                    "MultiMeshPackage", "createComputePipeline", "Compute pipeline entity is already registered.")

                MultiMeshComputePipeId pipeId;
                if (!freeCompPipeIds.empty()) {
                    pipeId = freeCompPipeIds.back();
                    freeCompPipeIds.pop_back();
                } else {
                    LU_ASSERT(compPipeArraySize < MAX_MULTI_MESH_COMPUTE_PIPELINES,
                        "MultiMeshPackage", "createComputePipeline", "Compute pipeline array capacity exceeded.")
                    pipeId = compPipeArraySize++;
                }
                createIndirectCommandsLayout(pipeId);
                compPipes[pipeId].create(computeDescrSet.getVkPipelineLayout(), config, true);
                entityToComputePipeId.emplace(entity, pipeId);
                indirectDispatchBufferArray[pipeId] = std::make_shared<BufferGpu<IndirectDispatch>>(
                    MAX_MULTI_MESHES,
                    VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT |
                    VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT
                );
                initializeBuffer(*indirectDispatchBufferArray[pipeId]);
                indirectDispatchBufferDescriptorArray[pipeId] = indirectDispatchBufferArray[pipeId];
                transferDescrSet.updateDescriptorSetWrites();
                cullDescrSet.updateDescriptorSetWrites();
                createPreprocessBuffer(pipeId);
            }

            bool destroyComputePipeline(MultiMeshComputePipeEntity entity, uint32_t frameIndex, DeferredDeletionQueue& deletionQueue) {
                const auto it = entityToComputePipeId.find(entity);
                if (it == entityToComputePipeId.end()) return false;

                const MultiMeshComputePipeId pipeId = it->second;
                entityToComputePipeId.erase(it);

                if (VkPipeline oldPipe = compPipes[pipeId].detach(); oldPipe != VK_NULL_HANDLE) {
                    deletionQueue.enqueue(frameIndex, [oldPipe]() { vkDestroyPipeline(vkDevice, oldPipe, nullptr); });
                }
                if (VkIndirectCommandsLayoutEXT oldLayout = indirectCommandsLayouts[pipeId]; oldLayout != VK_NULL_HANDLE) {
                    indirectCommandsLayouts[pipeId] = VK_NULL_HANDLE;
                    deletionQueue.enqueue(frameIndex, [oldLayout]() {
                        vkDestroyIndirectCommandsLayoutEXT(vkDevice, oldLayout, nullptr);
                    });
                }
                auto oldDispatch = std::move(indirectDispatchBufferArray[pipeId]);
                indirectDispatchBufferDescriptorArray[pipeId] = initDummyIndirectDispatchBuffer();
                if (oldDispatch) {
                    deletionQueue.enqueue(frameIndex, [buf = std::move(oldDispatch)]() mutable { buf.reset(); });
                }
                auto oldPreprocess = std::move(preprocessBufferArray[pipeId]);
                preprocessBufferSizes[pipeId] = 0;
                if (oldPreprocess) {
                    auto sharedPreprocess = std::shared_ptr<BufferGpu<uint8_t>>(std::move(oldPreprocess));
                    deletionQueue.enqueue(frameIndex, [buf = std::move(sharedPreprocess)]() mutable { buf.reset(); });
                }
                transferDescrSet.updateDescriptorSetWrites();
                cullDescrSet.updateDescriptorSetWrites();
                freeCompPipeIds.push_back(pipeId);
                return true;
            }

            void createGraphicsPipeline(MultiMeshPipeEntity entity, const GraphicsPipelineConfig& config){
                const MultiMeshPipeId pipeId = allocateMultiMeshPipelineSlot(entity, PipePass::Opaque);
                meshPipes[pipeId].createOpaque(meshDescrSet.getVkPipelineLayout(), config);
                if (config.depthTestEnable) {
                    InternalGraphicsPipelineConfig depthCfg{};
                    depthCfg.vertexShader = config.vertexShader;
                    depthCfg.fragmentShader = "";
                    depthCfg.topology = config.topology;
                    depthCfg.polygonMode = config.polygonMode;
                    depthCfg.cullMode = config.cullMode;
                    depthCfg.frontFace = config.frontFace;
                    depthCfg.sampleCount = VK_SAMPLE_COUNT_1_BIT;
                    depthCfg.depthTestEnable = true;
                    depthCfg.depthWriteEnable = true;
                    depthCfg.depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL;
                    depthCfg.hasColorAttachments = false;
                    depthCfg.depthAttachmentFormat = depthVkFormat;
                    depthPipes[pipeId].create(depthDescrSet.getVkPipelineLayout(), false, depthCfg);
                }
            }

            void createTransparentGraphicsPipeline(MultiMeshPipeEntity entity, const TransparentGraphicsPipelineConfig& config){
                const MultiMeshPipeId pipeId = allocateMultiMeshPipelineSlot(entity, PipePass::Transparent);
                hasTransparentPipes = true;
                meshPipes[pipeId].createTransparentWboit(meshDescrSet.getVkPipelineLayout(), config);
            }

            void createVolumetricGraphicsPipeline(MultiMeshPipeEntity entity, const VolumetricGraphicsPipelineConfig& config){
                const MultiMeshPipeId pipeId = allocateMultiMeshPipelineSlot(entity, PipePass::Volumetric);
                hasVolumetricPipes = true;
                meshPipes[pipeId].createVolumetric(meshDescrSet.getVkPipelineLayout(), config);
            }

            uint32_t tryGetGraphicsPipeId(const MultiMeshPipeEntity entity) const {
                const auto it = entityToMeshPipeId.find(entity);
                return (it != entityToMeshPipeId.end()) ? it->second : 0xFFFFFFFFu;
            }

            bool destroyGraphicsPipeline(MultiMeshPipeEntity entity, uint32_t frameIndex, DeferredDeletionQueue& deletionQueue) {
                const auto it = entityToMeshPipeId.find(entity);
                if (it == entityToMeshPipeId.end()) return false;

                const MultiMeshPipeId pipeId = it->second;
                entityToMeshPipeId.erase(it);

                if (VkPipeline oldPipe = meshPipes[pipeId].detach(); oldPipe != VK_NULL_HANDLE) {
                    deletionQueue.enqueue(frameIndex, [oldPipe]() { vkDestroyPipeline(vkDevice, oldPipe, nullptr); });
                }
                if (VkPipeline oldDepthPipe = depthPipes[pipeId].detach(); oldDepthPipe != VK_NULL_HANDLE) {
                    deletionQueue.enqueue(frameIndex, [oldDepthPipe]() { vkDestroyPipeline(vkDevice, oldDepthPipe, nullptr); });
                }
                auto oldIndirect = std::move(indirectBufferArray[pipeId]);
                indirectBufferDescriptorArray[pipeId] = initDummyIndirectBuffer();
                if (oldIndirect) {
                    deletionQueue.enqueue(frameIndex, [buf = std::move(oldIndirect)]() mutable { buf.reset(); });
                }
                pipePass[pipeId] = PipePass::Opaque;
                transferDescrSet.updateDescriptorSetWrites();
                cullDescrSet.updateDescriptorSetWrites();
                freeMeshPipeIds.push_back(pipeId);

                hasTransparentPipes = false;
                hasVolumetricPipes = false;
                for (MultiMeshPipeId i = 0; i < meshPipeArraySize; ++i) {
                    if (meshPipes[i].getVkPipeline() == VK_NULL_HANDLE) continue;
                    if (pipePass[i] == PipePass::Transparent) hasTransparentPipes = true;
                    if (pipePass[i] == PipePass::Volumetric) hasVolumetricPipes = true;
                }
                return true;
            }

            void beginFrameUploads(uint32_t frameIndex) {
                stagingByteCursors[frameIndex] = 0;
                pendingCopies[frameIndex].clear();
            }

            uint32_t remainingStagingBytes(uint32_t frameIndex) const {
                const uint32_t aligned = alignUp16(stagingByteCursors[frameIndex]);
                return (aligned <= MAX_MULTI_MESH_STAGING_BYTES)
                    ? (MAX_MULTI_MESH_STAGING_BYTES - aligned)
                    : 0u;
            }

            void updateMultiMeshParams(const MultiMeshEntity entity, const MultiMeshParams& params) {
                const auto entIt = entityToMultiMeshId.find(entity);
                if (entIt == entityToMultiMeshId.end()) {
                    pendingEntityParams[entity] = params;
                    return;
                }
                const MultiMeshId id = entIt->second;
                multiMeshParams[id] = params;
                dirtyParamIds[id] = MAX_FRAMES_IN_FLIGHT;
            }

            void createMultiMesh(const uint32_t frameIndex,
                                 const MultiMeshEntity entity, const MultiMeshComputePipeEntity computePipeEntity,
                                 const MultiMeshPipeEntity graphicsPipeEntity, const TransformId parentTransformId,
                                 const GeometryInfoId meshInfoId,
                                 const std::vector<Component::MultiMeshInstance>& instances,
                                 const MultiMeshRawPayload& rawPayload,
                                 const glm::vec4& cullSphere,
                                 const Component::MultiMeshMode mode,
                                 const MultiMeshInstanceFormat requestedFormat,
                                 const TexturePackage& textures,
                                 const bool castShadows = true){
                MultiMeshComputePipeId computePipeId = INVALID_MULTI_MESH_COMPUTE_PIPE;
                if (mode == Component::MultiMeshMode::GpuCompute) {
                    const auto computeIt = entityToComputePipeId.find(computePipeEntity);
                    LU_ASSERT(computeIt != entityToComputePipeId.end(),
                        "MultiMeshPackage", "createMultiMesh",
                        "No compute pipeline registered for entity in GpuCompute mode.")
                    computePipeId = computeIt->second;
                }
                const auto graphicsIt = entityToMeshPipeId.find(graphicsPipeEntity);
                LU_ASSERT(graphicsIt != entityToMeshPipeId.end(), "MultiMeshPackage", "createMultiMesh", "No graphics pipeline registered for entity.")

                const bool hasRaw = rawPayload.valid();
                const MultiMeshInstanceFormat format = hasRaw ? rawPayload.format : requestedFormat;
                const uint32_t stride = hasRaw ? rawPayload.stride : multiMeshInstanceStride(format);
                const uint32_t instanceCount = hasRaw
                    ? rawPayload.count
                    : static_cast<uint32_t>(instances.size());
                const uint32_t byteSize = instanceCount * stride;

                LU_ASSERT(instanceCount > 0,
                    "MultiMeshPackage", "createMultiMesh", "A multi mesh has no instances.")
                LU_ASSERT(instanceCount <= MAX_MULTI_MESH_INSTANCES,
                    "MultiMeshPackage", "createMultiMesh", "A multi mesh exceeds the multi mesh mesh instance limit.")
                LU_ASSERT(byteSize <= remainingStagingBytes(frameIndex),
                    "MultiMeshPackage", "createMultiMesh", "MultiMesh per-frame staging buffer byte capacity exceeded.")

                const uint32_t requiredBufferCount = (mode == Component::MultiMeshMode::Static)
                    ? 1u
                    : MAX_FRAMES_IN_FLIGHT;

                MultiMeshId id;
                const auto entityIt = entityToMultiMeshId.find(entity);
                if(entityIt == entityToMultiMeshId.end()){
                    id = multiMeshBuffer.allocate();
                    entityToMultiMeshId.emplace(entity, id);
                }else{
                    id = entityIt->second;
                    auto oldIt = multiMeshes.find(id);
                    if((oldIt != multiMeshes.end()) &&
                       (!meshInstanceBufferArray[id] ||
                        byteSize != meshInstanceBufferArray[id]->getSize() ||
                        requiredBufferCount != meshInstanceBufferArray[id]->getBufferCount())){
                        retiredMeshInstanceBuffers.push_back({id, std::move(meshInstanceBufferArray[id])});
                    }
                }

                MultiMeshData data{};
                data.id = id;
                data.computePipeId = computePipeId;
                data.pipelineId = graphicsIt->second;
                data.meshInfoId = meshInfoId;
                data.parentTransformId = parentTransformId;
                data.mode = mode;
                data.format = format;
                data.stride = stride;
                data.cullSphere = cullSphere;
                data.transformCount = instanceCount;
                data.castShadows = castShadows;

                if(!meshInstanceBufferArray[id] ||
                   byteSize != meshInstanceBufferArray[id]->getSize() ||
                   requiredBufferCount != meshInstanceBufferArray[id]->getBufferCount()){
                    meshInstanceBufferArray[id] = std::make_shared<BufferGpu<std::byte>>(
                        byteSize,
                        VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT | 
                        VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
                        nullptr,
                        requiredBufferCount);
                }

                // Write directly into persistently-mapped staging memory (0 intermediate vectors, 0 retained RAM).
                const uint32_t stagingByteOffset = alignUp16(stagingByteCursors[frameIndex]);
                stagingByteCursors[frameIndex] = stagingByteOffset + byteSize;
                std::byte* dstBytes = stagingBuffers[frameIndex].pMemory + stagingByteOffset;
                if (hasRaw) {
                    std::memcpy(dstBytes, rawPayload.data, byteSize);
                } else {
                    auto* dstPtr = reinterpret_cast<MultiMeshMeshInstance*>(dstBytes);
                    for (uint32_t i = 0; i < instanceCount; ++i) {
                        dstPtr[i] = MultiMeshMeshInstance{
                            resolveMaterial(instances[i], textures),
                            Transform(instances[i].transform)
                        };
                    }
                }

                // Record direct DMA copy(s) from staging -> DEVICE_LOCAL buffer(s) in a single frame.
                for (uint32_t b = 0; b < requiredBufferCount; ++b) {
                    pendingCopies[frameIndex].push_back(PendingStagingCopy{
                        meshInstanceBufferArray[id]->getVkBuffer(b),
                        stagingByteOffset,
                        0u,
                        byteSize
                    });
                }

                multiMeshes[id] = std::move(data);
                dirtyIds[id] = MAX_FRAMES_IN_FLIGHT;

                // Apply any MultiMeshParams that arrived before creation completed.
                if (auto pendingIt = pendingEntityParams.find(entity); pendingIt != pendingEntityParams.end()) {
                    multiMeshParams[id] = pendingIt->second;
                    dirtyParamIds[id] = MAX_FRAMES_IN_FLIGHT;
                    pendingEntityParams.erase(pendingIt);
                }
            }

            void updateCpuInstances(uint32_t frameIndex, TripleBuffer<MultiMeshCpuUpdateSnapshot>& cpuTripleBuffer) {
                // 1. Apply any 1-frame mirror patches from previous frame's partial updates
                //    so both per-frame GPU buffers remain coherent.
                auto& mirrors = pendingMirrorPatches[frameIndex];
                for (const auto& mirror : mirrors) {
                    auto dataIt = multiMeshes.find(mirror.id);
                    if (dataIt == multiMeshes.end() || !meshInstanceBufferArray[mirror.id]) continue;
                    const uint32_t byteSize = static_cast<uint32_t>(mirror.bytes.size());
                    if (byteSize == 0 || byteSize > remainingStagingBytes(frameIndex)) continue;

                    const uint32_t stagingByteOffset = alignUp16(stagingByteCursors[frameIndex]);
                    stagingByteCursors[frameIndex] = stagingByteOffset + byteSize;
                    std::memcpy(
                        stagingBuffers[frameIndex].pMemory + stagingByteOffset,
                        mirror.bytes.data(),
                        byteSize);

                    pendingCopies[frameIndex].push_back(PendingStagingCopy{
                        meshInstanceBufferArray[mirror.id]->getVkBuffer(frameIndex),
                        stagingByteOffset,
                        mirror.dstByteOffset,
                        byteSize
                    });
                }
                mirrors.clear();

                // 2. Acquire latest dirty-range snapshot from ECS thread.
                if (!cpuTripleBuffer.update()) {
                    return;
                }
                const auto& snapshot = cpuTripleBuffer.read_slot();
                const uint32_t nextFrame = (frameIndex + 1u) % MAX_FRAMES_IN_FLIGHT;

                for (const auto& hdr : snapshot.headers) {
                    const auto entIt = entityToMultiMeshId.find(hdr.entity);
                    if (entIt == entityToMultiMeshId.end()) continue;
                    const MultiMeshId id = entIt->second;
                    auto dataIt = multiMeshes.find(id);
                    if (dataIt == multiMeshes.end() || !meshInstanceBufferArray[id]) continue;
                    const MultiMeshData& data = dataIt->second;
                    const uint32_t maxBytes = data.transformCount * data.stride;
                    if (hdr.dstByteOffset >= maxBytes || hdr.byteSize == 0) continue;

                    const uint32_t byteSize = std::min(hdr.byteSize, maxBytes - hdr.dstByteOffset);
                    if (byteSize > remainingStagingBytes(frameIndex)) {
                        LU_LOGE("MultiMeshPackage", "updateCpuInstances", "Staging byte capacity exceeded during CpuDynamic patch; skipping remainder.")
                        break;
                    }

                    const uint32_t stagingByteOffset = alignUp16(stagingByteCursors[frameIndex]);
                    stagingByteCursors[frameIndex] = stagingByteOffset + byteSize;
                    const std::byte* srcPtr = snapshot.bytes.data() + hdr.srcByteOffset;
                    std::memcpy(
                        stagingBuffers[frameIndex].pMemory + stagingByteOffset,
                        srcPtr,
                        byteSize);

                    pendingCopies[frameIndex].push_back(PendingStagingCopy{
                        meshInstanceBufferArray[id]->getVkBuffer(frameIndex),
                        stagingByteOffset,
                        hdr.dstByteOffset,
                        byteSize
                    });

                    // If multi-buffered, mirror to next frame-in-flight so no slot goes stale.
                    if (meshInstanceBufferArray[id]->getBufferCount() > 1u) {
                        MirrorPatch mirror{};
                        mirror.id = id;
                        mirror.dstByteOffset = hdr.dstByteOffset;
                        mirror.bytes.assign(srcPtr, srcPtr + byteSize);
                        pendingMirrorPatches[nextFrame].push_back(std::move(mirror));
                    }
                }
            }

            // Computes the world-space bounding sphere for a static Full256 MultiMesh chunk (for localized VSM invalidation).
            bool tryGetStaticWorldBounds(
                const MultiMeshEntity entity,
                const TransformPackage& transforms,
                const GeometryPackage<Vertex::Mesh>& geometry,
                glm::vec3& outCenter,
                float& outRadius) const
            {
                const auto entityIt = entityToMultiMeshId.find(entity);
                if (entityIt == entityToMultiMeshId.end()) return false;
                const auto dataIt = multiMeshes.find(entityIt->second);
                if (dataIt == multiMeshes.end()) return false;

                const MultiMeshData& d = dataIt->second;
                if (!d.castShadows || d.mode != Component::MultiMeshMode::Static || d.format != MultiMeshInstanceFormat::Full256) {
                    return false;
                }
                const Transform& parentT = transforms.getTransformById(d.parentTransformId);
                const GeometryInfo& info = geometry.getGeometryInfo(d.meshInfoId);
                const glm::vec3 localCenter = (d.cullSphere.w > 0.0f) ? glm::vec3(d.cullSphere) : glm::vec3(info.boundingSphere);
                const float localRadius = (d.cullSphere.w > 0.0f) ? d.cullSphere.w : info.boundingSphere.w;
                outCenter = glm::vec3(parentT.model * glm::vec4(localCenter, 1.0f));
                const float sx = glm::length(glm::vec3(parentT.model[0]));
                const float sy = glm::length(glm::vec3(parentT.model[1]));
                const float sz = glm::length(glm::vec3(parentT.model[2]));
                outRadius = std::max(0.25f, localRadius * std::max({sx, sy, sz}));
                return true;
            }

            void destroyMultiMesh(MultiMeshEntity entity){
                pendingEntityParams.erase(entity);
                const auto entityIt = entityToMultiMeshId.find(entity);
                if (entityIt == entityToMultiMeshId.end()) return;

                const MultiMeshId id = entityIt->second;
                auto dataIt = multiMeshes.find(id);
                if(dataIt != multiMeshes.end()){
                    retiredMeshInstanceBuffers.push_back({id, std::move(meshInstanceBufferArray[id]), MAX_FRAMES_IN_FLIGHT});
                }else{
                    LU_LOGE("MultiMeshPackage", "destroyMultiMesh", "multi mesh mesh instance data for entity does not exist.")
                }
                multiMeshBuffer.free(id);
                multiMeshes.erase(dataIt);
                multiMeshParams.erase(id);
                dirtyParamIds.erase(id);
                entityToMultiMeshId.erase(entityIt);
                dirtyIds[id] = MAX_FRAMES_IN_FLIGHT;
            }

            void collectDirty(uint32_t frameIndex){
                uploadInstanceCounts[frameIndex] = 0;

                std::erase_if(dirtyIds, [&](auto& pair){
                    auto& [id, framesRemaining] = pair;

                    auto dataIt = multiMeshes.find(id);
                    if(dataIt != multiMeshes.end()){
                        const MultiMeshData& data = dataIt->second;

                        MultiMesh multiMesh{};
                        multiMesh.computePipeId = data.computePipeId;
                        multiMesh.pipelineId = data.pipelineId;
                        multiMesh.meshInfoId = data.meshInfoId;
                        multiMesh.transformId = data.parentTransformId;
                        multiMesh.cullSphere = data.cullSphere;
                        multiMesh.size = data.transformCount;
                        multiMesh.meshInstanceBufferAddress[0] = meshInstanceBufferArray[id]->getVkDeviceAddress(frameIndex % MAX_FRAMES_IN_FLIGHT);
                        multiMesh.meshInstanceBufferAddress[1] = meshInstanceBufferArray[id]->getVkDeviceAddress((frameIndex + 1) % MAX_FRAMES_IN_FLIGHT);
                        multiMesh.valid = data.castShadows ? 1u : (1u | 2u);
                        multiMesh.mode = static_cast<uint32_t>(data.mode);
                        multiMesh.format = static_cast<uint32_t>(data.format);

                        uploadInstanceCounts[frameIndex] += 1;

                        instanceBuffer.push_back(
                            frameIndex,
                            MultiMeshInstance{
                                multiMesh,
                                id,
                                0u
                            });
                    }else{
                        uploadInstanceCounts[frameIndex] += 1;
                        instanceBuffer.push_back(
                            frameIndex, 
                            MultiMeshInstance{
                                MultiMesh{}, 
                                id
                            });
                    }

                    --framesRemaining;
                    return framesRemaining <= 0;
                });

                // Stage dirty 128-byte MultiMeshParams slots for direct vkCmdCopyBuffer.
                std::erase_if(dirtyParamIds, [&](auto& pair){
                    auto& [id, framesRemaining] = pair;
                    auto paramIt = multiMeshParams.find(id);
                    if (paramIt != multiMeshParams.end() &&
                        sizeof(MultiMeshParams) <= remainingStagingBytes(frameIndex)) {
                        const uint32_t stagingByteOffset = alignUp16(stagingByteCursors[frameIndex]);
                        stagingByteCursors[frameIndex] = stagingByteOffset + sizeof(MultiMeshParams);
                        std::memcpy(
                            stagingBuffers[frameIndex].pMemory + stagingByteOffset,
                            &paramIt->second,
                            sizeof(MultiMeshParams));
                        pendingCopies[frameIndex].push_back(PendingStagingCopy{
                            multiMeshParamsBuffer.getVkBuffer(frameIndex),
                            stagingByteOffset,
                            id * static_cast<uint32_t>(sizeof(MultiMeshParams)),
                            static_cast<uint32_t>(sizeof(MultiMeshParams))
                        });
                    }
                    --framesRemaining;
                    return framesRemaining <= 0;
                });


                std::erase_if(retiredMeshInstanceBuffers, [&](RetiredMeshInstanceBuffer& retired){
                    retired.framesRemaining--;
                    return retired.framesRemaining <= 0;
                });
            }

            void copy(uint32_t frameIndex, const Command& command){
                if(uploadInstanceCounts[frameIndex] > 0){
                    instanceBuffer.copyToGpu(frameIndex, command);
                }

                const auto& copies = pendingCopies[frameIndex];
                for (const auto& c : copies) {
                    VkBufferCopy region{};
                    region.srcOffset = static_cast<VkDeviceSize>(c.stagingByteOffset);
                    region.dstOffset = static_cast<VkDeviceSize>(c.dstByteOffset);
                    region.size = static_cast<VkDeviceSize>(c.byteSize);
                    vkCmdCopyBuffer(
                        command.vkCommandBuffer,
                        stagingBuffers[frameIndex].vkBuffer,
                        c.dstBuffer,
                        1,
                        &region
                    );
                }
            }

            void transfer(uint32_t frameIndex, const Command& command){
                const uint32_t uploadInstanceCount = uploadInstanceCounts[frameIndex];
                if(uploadInstanceCount == 0){
                    return;
                }
                vkCmdBindPipeline
                (command.vkCommandBuffer, 
                VK_PIPELINE_BIND_POINT_COMPUTE,
                transferPipe.getVkPipeline());

                vkCmdBindDescriptorSets
                (command.vkCommandBuffer, 
                VK_PIPELINE_BIND_POINT_COMPUTE,
                transferDescrSet.getVkPipelineLayout(), 
                0, 1,
                &transferDescrSet.getVkDescriptorSet(frameIndex), 
                0, nullptr);

                struct TransferPushConstants{
                    uint32_t instanceCount;
                    float deltaTime;
                } transferConstants {                    
                    uploadInstanceCount,
                    Time::deltaTime
                };
                
                vkCmdPushConstants
                (command.vkCommandBuffer, 
                transferDescrSet.getVkPipelineLayout(),
                VK_SHADER_STAGE_COMPUTE_BIT, 
                0, sizeof(transferConstants), 
                &transferConstants);

                vkCmdDispatch
                (command.vkCommandBuffer,
                (uploadInstanceCount + 63u) / 64u,
                1,
                1);
            }

            void cull(uint32_t frameIndex, const Command& command) const{
                vkCmdBindPipeline
                (command.vkCommandBuffer, 
                VK_PIPELINE_BIND_POINT_COMPUTE,
                cullPipe.getVkPipeline());

                vkCmdBindDescriptorSets
                (command.vkCommandBuffer, 
                VK_PIPELINE_BIND_POINT_COMPUTE,
                cullDescrSet.getVkPipelineLayout(), 
                0, 1,
                &cullDescrSet.getVkDescriptorSet(frameIndex), 
                0, nullptr);
                
                struct CullPushConstants{
                    uint32_t multiMeshCount;
                    float deltaTime;
                } cullConstants{
                    multiMeshBuffer.size(), 
                    Time::deltaTime
                };

                vkCmdPushConstants
                (command.vkCommandBuffer, 
                cullDescrSet.getVkPipelineLayout(),
                VK_SHADER_STAGE_COMPUTE_BIT, 
                0, sizeof(cullConstants), 
                &cullConstants);

                vkCmdDispatch
                (command.vkCommandBuffer, 
                (multiMeshBuffer.size() + 255) / 256, 
                1, 
                1);
            }

            void move(uint32_t frameIndex, const Command& command) const{
                for(MultiMeshComputePipeId pipeId = 0; pipeId < compPipeArraySize; ++pipeId){
                    if (compPipes[pipeId].getVkPipeline() == VK_NULL_HANDLE) continue;
                    vkCmdBindPipeline
                    (command.vkCommandBuffer, 
                    VK_PIPELINE_BIND_POINT_COMPUTE,
                    compPipes[pipeId].getVkPipeline());

                    vkCmdBindDescriptorSets
                    (command.vkCommandBuffer, 
                    VK_PIPELINE_BIND_POINT_COMPUTE,
                    computeDescrSet.getVkPipelineLayout(), 
                    0, 1,
                    &computeDescrSet.getVkDescriptorSet(frameIndex), 
                    0, nullptr);

                    VkGeneratedCommandsPipelineInfoEXT pipelineInfo{};
                    pipelineInfo.sType = VK_STRUCTURE_TYPE_GENERATED_COMMANDS_PIPELINE_INFO_EXT;
                    pipelineInfo.pipeline = compPipes[pipeId].getVkPipeline();

                    VkGeneratedCommandsInfoEXT generatedInfo{};
                    generatedInfo.sType = VK_STRUCTURE_TYPE_GENERATED_COMMANDS_INFO_EXT;
                    generatedInfo.pNext = &pipelineInfo;
                    generatedInfo.shaderStages = VK_SHADER_STAGE_COMPUTE_BIT;
                    generatedInfo.indirectCommandsLayout = indirectCommandsLayouts[pipeId];
                    generatedInfo.indirectAddress = indirectDispatchBufferArray[pipeId]->getVkDeviceAddress(frameIndex);
                    generatedInfo.indirectAddressSize = sizeof(IndirectDispatch) * multiMeshBuffer.size();
                    generatedInfo.preprocessAddress = preprocessBufferArray[pipeId]->getVkDeviceAddress(frameIndex);
                    generatedInfo.preprocessSize = preprocessBufferSizes[pipeId];
                    generatedInfo.maxSequenceCount = multiMeshBuffer.size();
                    if(generatedInfo.maxSequenceCount > 0){
                        vkCmdExecuteGeneratedCommandsEXT(command.vkCommandBuffer, VK_FALSE, &generatedInfo);
                    }
                }
            }

            bool hasTransparentPipelines() const { return hasTransparentPipes; }
            bool hasVolumetricPipelines() const { return hasVolumetricPipes; }

            void depth(uint32_t frameIndex, const GeometryPackage<Vertex::Mesh>& geometry,
                       const Command& command) const {
                if (multiMeshBuffer.size() == 0) return;
                bool boundState = false;
                for (MultiMeshPipeId pipeId = 0; pipeId < meshPipeArraySize; ++pipeId) {
                    if (depthPipes[pipeId].getVkPipeline() == VK_NULL_HANDLE || pipePass[pipeId] != PipePass::Opaque) {
                        continue;
                    }
                    if (!boundState) {
                        const VkBuffer vertexBuffer = geometry.getVertexBuffer();
                        const VkBuffer indexBuffer = geometry.getIndexBuffer();
                        const VkDeviceSize offset = 0;

                        vkCmdBindVertexBuffers(command.vkCommandBuffer, 0, 1, &vertexBuffer, &offset);
                        vkCmdBindIndexBuffer(command.vkCommandBuffer, indexBuffer, 0, VK_INDEX_TYPE_UINT32);
                        vkCmdBindDescriptorSets(
                            command.vkCommandBuffer,
                            VK_PIPELINE_BIND_POINT_GRAPHICS,
                            depthDescrSet.getVkPipelineLayout(),
                            0, 1,
                            &depthDescrSet.getVkDescriptorSet(frameIndex),
                            0, nullptr
                        );
                        boundState = true;
                    }

                    vkCmdBindPipeline(
                        command.vkCommandBuffer,
                        VK_PIPELINE_BIND_POINT_GRAPHICS,
                        depthPipes[pipeId].getVkPipeline()
                    );

                    vkCmdDrawIndexedIndirect(
                        command.vkCommandBuffer,
                        indirectBufferArray[pipeId]->getVkBuffer(frameIndex),
                        0,
                        multiMeshBuffer.size(),
                        sizeof(VkDrawIndexedIndirectCommand)
                    );
                }
            }

            void drawOpaque(uint32_t frameIndex, const GeometryPackage<Vertex::Mesh>& geometry,
                            const Command& command) const{
                drawPipelines(frameIndex, geometry, command, PipePass::Opaque);
            }

            void drawTransparent(uint32_t frameIndex, const GeometryPackage<Vertex::Mesh>& geometry,
                                 const Command& command) const{
                drawPipelines(frameIndex, geometry, command, PipePass::Transparent);
            }

            void drawVolumetric(uint32_t frameIndex, const GeometryPackage<Vertex::Mesh>& geometry,
                                const Command& command) const{
                drawPipelines(frameIndex, geometry, command, PipePass::Volumetric);
            }

        private:
            MultiMeshPipeId allocateMultiMeshPipelineSlot(MultiMeshPipeEntity entity, PipePass pass){
                LU_ASSERT(entityToMeshPipeId.find(entity) == entityToMeshPipeId.end(),
                    "MultiMeshPackage", "allocateMultiMeshPipelineSlot", "Graphics pipeline entity is already registered.")

                MultiMeshPipeId pipeId;
                if (!freeMeshPipeIds.empty()) {
                    pipeId = freeMeshPipeIds.back();
                    freeMeshPipeIds.pop_back();
                } else {
                    LU_ASSERT(meshPipeArraySize < MAX_MULTI_MESH_PIPELINES,
                        "MultiMeshPackage", "allocateMultiMeshPipelineSlot", "Graphics pipeline array capacity exceeded.")
                    pipeId = meshPipeArraySize++;
                }
                indirectBufferArray[pipeId] = std::make_shared<BufferGpu<VkDrawIndexedIndirectCommand>>(
                    MAX_MULTI_MESHES,
                    VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT |
                    VK_BUFFER_USAGE_TRANSFER_DST_BIT
                );
                initializeBuffer(*indirectBufferArray[pipeId]);
                indirectBufferDescriptorArray[pipeId] = indirectBufferArray[pipeId];
                pipePass[pipeId] = pass;
                transferDescrSet.updateDescriptorSetWrites();
                cullDescrSet.updateDescriptorSetWrites();

                entityToMeshPipeId.emplace(entity, pipeId);
                return pipeId;
            }

            void drawPipelines(uint32_t frameIndex, const GeometryPackage<Vertex::Mesh>& geometry,
                               const Command& command, PipePass targetPass) const{
                if(multiMeshBuffer.size() == 0) return;
                bool boundState = false;
                for(MultiMeshPipeId pipeId = 0; pipeId < meshPipeArraySize; ++pipeId){
                    if(meshPipes[pipeId].getVkPipeline() == VK_NULL_HANDLE || pipePass[pipeId] != targetPass){
                        continue;
                    }
                    if(!boundState){
                        const VkBuffer vertexBuffer = geometry.getVertexBuffer();
                        const VkBuffer indexBuffer = geometry.getIndexBuffer();
                        const VkDeviceSize offset = 0;

                        vkCmdBindVertexBuffers(command.vkCommandBuffer, 0, 1, &vertexBuffer, &offset);
                        vkCmdBindIndexBuffer(command.vkCommandBuffer, indexBuffer, 0, VK_INDEX_TYPE_UINT32);
                        vkCmdBindDescriptorSets(
                            command.vkCommandBuffer,
                            VK_PIPELINE_BIND_POINT_GRAPHICS,
                            meshDescrSet.getVkPipelineLayout(),
                            0, 1,
                            &meshDescrSet.getVkDescriptorSet(frameIndex),
                            0, nullptr
                        );
                        boundState = true;
                    }

                    vkCmdBindPipeline(
                        command.vkCommandBuffer,
                        VK_PIPELINE_BIND_POINT_GRAPHICS,
                        meshPipes[pipeId].getVkPipeline()
                    );

                    vkCmdDrawIndexedIndirect(
                        command.vkCommandBuffer,
                        indirectBufferArray[pipeId]->getVkBuffer(frameIndex),
                        0,
                        multiMeshBuffer.size(),
                        sizeof(VkDrawIndexedIndirectCommand)
                    );
                }
            }
            void createDepthSampler() {
                VkSamplerCreateInfo samplerInfo{};
                samplerInfo.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
                samplerInfo.magFilter = VK_FILTER_NEAREST;
                samplerInfo.minFilter = VK_FILTER_NEAREST;
                samplerInfo.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
                samplerInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
                samplerInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
                samplerInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
                samplerInfo.minLod = 0.0f;
                samplerInfo.maxLod = 0.0f;
                LU_CHECK_VULKAN(
                    vkCreateSampler(vkDevice, &samplerInfo, nullptr, &depthSampler),
                    "MultiMeshPackage",
                    "vkCreateSampler"
                );
            }

            void initializeBuffer(const IBufferResource& buffer){
                command.begin();
                for(uint32_t frameIndex = 0; frameIndex < MAX_FRAMES_IN_FLIGHT; ++frameIndex){
                    vkCmdFillBuffer(command.vkCommandBuffer, buffer.getVkBuffer(frameIndex), 0,
                        VK_WHOLE_SIZE, 0);
                }
                command.end();
                command.submit();
                command.waitForFence();
                command.resetFence();
            }

            void createIndirectCommandsLayout(MultiMeshComputePipeId pipeId){
                VkIndirectCommandsPushConstantTokenEXT pushConstantToken{};
                pushConstantToken.updateRange.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
                pushConstantToken.updateRange.offset = 0;
                pushConstantToken.updateRange.size = 2 * sizeof(uint32_t) + sizeof(float);

                std::array<VkIndirectCommandsLayoutTokenEXT, 2> tokens{};
                tokens[0].sType = VK_STRUCTURE_TYPE_INDIRECT_COMMANDS_LAYOUT_TOKEN_EXT;
                tokens[0].type = VK_INDIRECT_COMMANDS_TOKEN_TYPE_PUSH_CONSTANT_EXT;
                tokens[0].data.pPushConstant = &pushConstantToken;
                tokens[0].offset = offsetof(IndirectDispatch, multiMeshId);
                tokens[1].sType = VK_STRUCTURE_TYPE_INDIRECT_COMMANDS_LAYOUT_TOKEN_EXT;
                tokens[1].type = VK_INDIRECT_COMMANDS_TOKEN_TYPE_DISPATCH_EXT;
                tokens[1].offset = offsetof(IndirectDispatch, dispatch);

                VkIndirectCommandsLayoutCreateInfoEXT layoutInfo{};
                layoutInfo.sType = VK_STRUCTURE_TYPE_INDIRECT_COMMANDS_LAYOUT_CREATE_INFO_EXT;
                layoutInfo.shaderStages = VK_SHADER_STAGE_COMPUTE_BIT;
                layoutInfo.indirectStride = sizeof(IndirectDispatch);
                layoutInfo.pipelineLayout = computeDescrSet.getVkPipelineLayout();
                layoutInfo.tokenCount = static_cast<uint32_t>(tokens.size());
                layoutInfo.pTokens = tokens.data();
                
                LU_CHECK_VULKAN
                (vkCreateIndirectCommandsLayoutEXT
                (vkDevice, &layoutInfo, nullptr,
                &indirectCommandsLayouts[pipeId]),
                "MultiMeshPackage", 
                "vkCreateIndirectCommandsLayoutEXT")
            }

            void createPreprocessBuffer(MultiMeshComputePipeId pipeId){
                VkPhysicalDeviceDeviceGeneratedCommandsPropertiesEXT generatedProperties{};
                generatedProperties.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DEVICE_GENERATED_COMMANDS_PROPERTIES_EXT;
                VkPhysicalDeviceProperties2 properties{};
                properties.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
                properties.pNext = &generatedProperties;
                vkGetPhysicalDeviceProperties2(vkPhysicalDevice, &properties);
                LU_ASSERT(generatedProperties.maxIndirectSequenceCount >= MAX_MULTI_MESHES,
                    "MultiMeshPackage", "createPreprocessBuffer", "Device DGC sequence limit is too small.")
                LU_ASSERT((generatedProperties.supportedIndirectCommandsShaderStagesPipelineBinding & VK_SHADER_STAGE_COMPUTE_BIT) != 0,
                    "MultiMeshPackage", "createPreprocessBuffer", "DGC compute pipeline binding is not supported.")
                LU_ASSERT(generatedProperties.maxIndirectCommandsIndirectStride >= sizeof(IndirectDispatch),
                    "MultiMeshPackage", "createPreprocessBuffer", "DGC indirect stride limit is too small.")
                LU_ASSERT(vkPhysicalDeviceProperties.limits.maxDrawIndirectCount >= MAX_MULTI_MESHES,
                    "MultiMeshPackage", "createPreprocessBuffer", "Device multi-draw count limit is too small.")

                VkGeneratedCommandsPipelineInfoEXT pipelineInfo{};
                pipelineInfo.sType = VK_STRUCTURE_TYPE_GENERATED_COMMANDS_PIPELINE_INFO_EXT;
                pipelineInfo.pipeline = compPipes[pipeId].getVkPipeline();
                VkGeneratedCommandsMemoryRequirementsInfoEXT memoryInfo{};
                memoryInfo.sType = VK_STRUCTURE_TYPE_GENERATED_COMMANDS_MEMORY_REQUIREMENTS_INFO_EXT;
                memoryInfo.pNext = &pipelineInfo;
                memoryInfo.indirectCommandsLayout = indirectCommandsLayouts[pipeId];
                memoryInfo.maxSequenceCount = MAX_MULTI_MESHES;
                VkMemoryRequirements2 requirements{};
                requirements.sType = VK_STRUCTURE_TYPE_MEMORY_REQUIREMENTS_2;
                vkGetGeneratedCommandsMemoryRequirementsEXT(vkDevice, &memoryInfo, &requirements);

                preprocessBufferSizes[pipeId] = requirements.memoryRequirements.size;
                LU_ASSERT(preprocessBufferSizes[pipeId] > 0 && preprocessBufferSizes[pipeId] <= UINT32_MAX,
                    "MultiMeshPackage", "createPreprocessBuffer", "Invalid DGC preprocess buffer size.")

                VkBufferUsageFlags2CreateInfo usageInfo{};
                usageInfo.sType = VK_STRUCTURE_TYPE_BUFFER_USAGE_FLAGS_2_CREATE_INFO;
                usageInfo.usage = VK_BUFFER_USAGE_2_PREPROCESS_BUFFER_BIT_EXT |
                                  VK_BUFFER_USAGE_2_SHADER_DEVICE_ADDRESS_BIT;
                preprocessBufferArray[pipeId] = std::make_unique<BufferGpu<uint8_t>>(
                    static_cast<uint32_t>(preprocessBufferSizes[pipeId]),
                    VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
                    &usageInfo
                );
            }

            static std::shared_ptr<IBufferResource> initDummyIndirectDispatchBuffer() {
                return std::make_shared<BufferGpu<IndirectDispatch>>(
                    1,
                    VK_BUFFER_USAGE_STORAGE_BUFFER_BIT |
                    VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT |
                    VK_BUFFER_USAGE_TRANSFER_DST_BIT
                );
            }

            static std::array<std::shared_ptr<IBufferResource>, MAX_MULTI_MESH_PIPELINES> initIndirectDispatchBufferDescriptorArray() {
                std::array<std::shared_ptr<IBufferResource>, MAX_MULTI_MESH_PIPELINES> buffers;
                buffers.fill(initDummyIndirectDispatchBuffer());
                return buffers;
            }

            static std::shared_ptr<IBufferResource> initDummyIndirectBuffer() {
                return std::make_shared<BufferGpu<VkDrawIndexedIndirectCommand>>(
                    1,
                    VK_BUFFER_USAGE_STORAGE_BUFFER_BIT |
                    VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT |
                    VK_BUFFER_USAGE_TRANSFER_DST_BIT
                );
            }

            static std::array<std::shared_ptr<IBufferResource>, MAX_MULTI_MESH_PIPELINES> initIndirectBufferDescriptorArray() {
                std::array<std::shared_ptr<IBufferResource>, MAX_MULTI_MESH_PIPELINES> buffers;
                buffers.fill(initDummyIndirectBuffer());
                return buffers;
            }
        };
    }
}