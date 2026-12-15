#pragma once
#include "Global.hpp"
#include "Constant.hpp"
#include "Buffer.hpp"
#include "Command.hpp"
#include "ComputePipeline.hpp"
#include "DescriptorSet.hpp"
#include "GraphicsPipeline.hpp"
#include "flecs.h"
#include "Vertex.hpp"
#include "instance/MaterialInstance.hpp"
#include "instance/MeshInstance.hpp"
#include "CameraPackage.hpp"
#include "TransformPackage.hpp"
#include "GeometryPackage.hpp"
#include "LightPackage.hpp"
#include "TexturePackage.hpp"
#include "VirtualShadowPackage.hpp"
#include "LodPackage.hpp"
#include "PipelineConfig.hpp"
#include <cstddef>

namespace Lu{
    namespace Core{

    class MeshPackage{
        private:
            
            
            DualBuffer<MeshInstance> instanceBuffer;
            SlotBuffer<Mesh> meshBuffer;
            BufferGpu<VkDrawIndexedIndirectCommand> indirectBufferDepth;
            BufferGpu<uint32_t> depthCountBuffer;
            BufferGpu<VkDrawIndexedIndirectCommand> indirectBufferDepthFade;
            BufferGpu<uint32_t> depthFadeCountBuffer;
            std::array<std::shared_ptr<IBufferResource>, MAX_MESH_PIPELINES> indirectBufferArray;
            BufferGpu<uint32_t> drawCountBuffer;
            BufferGpuIndexed<uint32_t> capacityBuffer;
            BufferGpu<uint32_t> meshLodStateBuffer;

            DescriptorSet transferDescrSet;
            ComputePipeline transferPipe;
            DescriptorSet cullDescrSet;
            ComputePipeline cullPipe;
            DescriptorSet depthDescrSet;
            GraphicsPipeline<Vertex::Mesh> depthPipe;
            GraphicsPipeline<Vertex::Mesh> depthFadePipe;
            DescriptorSet meshDescrSet;
            uint32_t pipeArraySize{0};
            std::vector<uint32_t> freePipeIds;
            std::array<uint32_t, MAX_MESH_PIPELINES> indirectDrawCapacity{};
            std::array<GraphicsPipeline<Vertex::Mesh>, MAX_MESH_PIPELINES> meshPipes{};
            std::array<bool, MAX_MESH_PIPELINES> isTransparentPipe{};
            bool hasTransparentPipes{false};

            using MeshEntity = flecs::entity_t;
            std::unordered_map<MeshEntity, MeshId> entityToMeshId;
            std::unordered_map<MeshId, Mesh> meshIdToMesh;
            std::unordered_map<MeshId, uint32_t> dirtyIds;

            using MeshPipeEntity = flecs::entity_t;
            using MeshPipeId = uint32_t;
            std::unordered_map<MeshPipeEntity, MeshPipeId> entityToPipeId; 
    
            using MeshInfoEntity = flecs::entity_t;
            using TransformEntity = flecs::entity_t;

            Command command;

            uint32_t instanceBufferSize{0};

        public:
        MeshPackage(const CameraPackage& camera, const LightPackage& lights,
            const TransformPackage& transforms, const TexturePackage& textures,
            const GeometryPackage<Vertex::Mesh>& geometry,
            const VirtualShadowPackage& vsm,
            const LodPackage& lod)
            : instanceBuffer(MAX_ECS_REQUESTS_PROCESSED_PER_FRAME*MAX_FRAMES_IN_FLIGHT, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT),
            meshBuffer(MAX_MESHES, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT),
            indirectBufferDepth(MAX_MESHES, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT),
            depthCountBuffer(1, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT),
            indirectBufferDepthFade(MAX_MESHES, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT),
            depthFadeCountBuffer(1, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT),
            indirectBufferArray(initIndirectBufferArray()),
            drawCountBuffer(MAX_MESH_PIPELINES, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT),
            capacityBuffer(MAX_MESH_PIPELINES, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT),
            meshLodStateBuffer(MAX_MESHES, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT, nullptr, 1u),
            command()
        {
            command.begin();
            for (uint32_t frameIndex = 0; frameIndex < MAX_FRAMES_IN_FLIGHT; ++frameIndex) {
                vkCmdFillBuffer(
                    command.vkCommandBuffer,
                    meshBuffer.getVkBuffer(frameIndex),
                    0,
                    VK_WHOLE_SIZE,
                    0
                );
            }
            // Persistent LOD state: fade16 = 0xFFFF (done/not transitioning), curLod = 0, prevLod = 0.
            vkCmdFillBuffer(
                command.vkCommandBuffer,
                meshLodStateBuffer.getVkBuffer(0),
                0,
                VK_WHOLE_SIZE,
                0x00FFFF00u
            );
            recordBarrier(
                command.vkCommandBuffer,
                VK_PIPELINE_STAGE_TRANSFER_BIT,
                VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_VERTEX_SHADER_BIT,
                VK_ACCESS_TRANSFER_WRITE_BIT,
                VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT
            );
            command.end();
            command.submit();
            command.waitForFence();
            command.resetFence();

            createTransferPipe();
            createCullPipe(camera, transforms, geometry, lod);
            createDepthPipe(camera, transforms);
            createMeshDescriptorSet(camera, lights, transforms, textures, vsm, lod);
        }

        const SlotBuffer<Mesh>& getMeshBuffer() const { return meshBuffer; }
        uint32_t getMeshBufferSize() const { return meshBuffer.size(); }

        ~MeshPackage(){}

        MeshPipeId getMeshPipeId(const MeshPipeEntity entity){
            auto it = entityToPipeId.find(entity);
            LU_ASSERT(it != entityToPipeId.end(), "MeshPackage", "getMeshPipeId", "No PipeId for given MeshPipeEntity");
            return it->second;
        }

        uint32_t tryGetMeshPipeId(const MeshPipeEntity entity) const {
            auto it = entityToPipeId.find(entity);
            return (it != entityToPipeId.end()) ? it->second : 0xFFFFFFFFu;
        }


        void createTransferPipe() {
            transferDescrSet
            .addStorageBuffer(0, instanceBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
            .addStorageBuffer(1, meshBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
            .addPushConstantRange(VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(uint32_t))
            .build();


            transferPipe.create(
                transferDescrSet.getVkPipelineLayout(), 
                ComputePipelineConfig{
                    .name = "mesh_transfer",
                    .computeShader = "shader/mesh_transfer.comp.spv"
                }
            );
        }

        void createCullPipe(const CameraPackage& camera, const TransformPackage& transforms, const GeometryPackage<Vertex::Mesh>& geometry, const LodPackage& lod) {
            cullDescrSet
            .addUniformBuffer(0, camera.getCameraBuffer(), VK_SHADER_STAGE_COMPUTE_BIT)
            .addStorageBuffer(1, transforms.getTransformBuffer(), VK_SHADER_STAGE_COMPUTE_BIT)
            .addStorageBuffer(2, geometry.getGeometryInfoBuffer(), VK_SHADER_STAGE_COMPUTE_BIT)
            .addStorageBuffer(3, meshBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
            .addStorageBuffer(4, drawCountBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
            .addStorageBuffer(5, capacityBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
            .addStorageBufferArray(6, indirectBufferArray, VK_SHADER_STAGE_COMPUTE_BIT)
            .addStorageBuffer(7, indirectBufferDepth, VK_SHADER_STAGE_COMPUTE_BIT)
            .addStorageBuffer(8, depthCountBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
            .addUniformBuffer(9, lod.getConfigBuffer(), VK_SHADER_STAGE_COMPUTE_BIT)
            .addStorageBuffer(10, meshLodStateBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
            .addStorageBuffer(11, indirectBufferDepthFade, VK_SHADER_STAGE_COMPUTE_BIT)
            .addStorageBuffer(12, depthFadeCountBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
            .build();

            cullPipe.create(
                cullDescrSet.getVkPipelineLayout(),
                ComputePipelineConfig{
                    .name = "mesh_cull",
                    .computeShader = "shader/mesh_cull.comp.spv"
                }
            );
        }

        void createDepthPipe(const CameraPackage& camera, const TransformPackage& transforms) {
            depthDescrSet
            .addUniformBuffer(0, camera.getCameraBuffer(), VK_SHADER_STAGE_VERTEX_BIT)
            .addStorageBuffer(1, transforms.getTransformBuffer(), VK_SHADER_STAGE_VERTEX_BIT)
            .addStorageBuffer(2, meshBuffer, VK_SHADER_STAGE_VERTEX_BIT)
            .build();

            depthPipe.create(
                depthDescrSet.getVkPipelineLayout(),
                true/*depthVertexMode*/,
                InternalGraphicsPipelineConfig{
                    .vertexShader = "shader/mesh_depth.vert.spv",
                    .sampleCount = VK_SAMPLE_COUNT_1_BIT,
                    .depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL,
                    .hasColorAttachments = false,
                    .depthAttachmentFormat = depthVkFormat
                }
            );

            depthFadePipe.create(
                depthDescrSet.getVkPipelineLayout(),
                true/*depthVertexMode*/,
                InternalGraphicsPipelineConfig{
                    .vertexShader = "shader/mesh_depth_fade.vert.spv",
                    .fragmentShader = "shader/mesh_depth_fade.frag.spv",
                    .sampleCount = VK_SAMPLE_COUNT_1_BIT,
                    .depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL,
                    .hasColorAttachments = false,
                    .depthAttachmentFormat = depthVkFormat
                }
            );
        }

        void createMeshDescriptorSet(const CameraPackage& camera, const LightPackage& lights,
                                    const TransformPackage& transforms, const TexturePackage& textures,
                                    const VirtualShadowPackage& vsm, const LodPackage& lod){
            meshDescrSet
            .addUniformBuffer(0, camera.getCameraBuffer(), VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT)
            .addUniformBuffer(1, lights.getLightCountBuffer(), VK_SHADER_STAGE_FRAGMENT_BIT)
            .addStorageBuffer(2, lights.getLightBuffer(), VK_SHADER_STAGE_FRAGMENT_BIT)
            .addStorageBuffer(3, lights.getLightIndicesBuffer(), VK_SHADER_STAGE_FRAGMENT_BIT)
            .addStorageBuffer(4, transforms.getTransformBuffer(), VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT)
            .addStorageBuffer(5, meshBuffer, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT)
            .addTextureArray(6, textures.getTextureArray(), VK_SHADER_STAGE_FRAGMENT_BIT)
            .addUniformBuffer(7, vsm.getConfigBuffer(), VK_SHADER_STAGE_FRAGMENT_BIT)
            .addStorageBuffer(8, vsm.getProjectionBuffer(), VK_SHADER_STAGE_FRAGMENT_BIT)
            .addStorageBuffer(9, vsm.getPageTableBuffer(), VK_SHADER_STAGE_FRAGMENT_BIT)
            .addSampledImage(10, vsm.getNearestSampler(), vsm.getStaticAtlasView(), VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL, VK_SHADER_STAGE_FRAGMENT_BIT)
            .addSampledImage(11, vsm.getNearestSampler(), vsm.getDynamicAtlasView(), VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL, VK_SHADER_STAGE_FRAGMENT_BIT)
            .addUniformBuffer(12, lod.getConfigBuffer(), VK_SHADER_STAGE_FRAGMENT_BIT)
            .addStorageBuffer(13, meshLodStateBuffer, VK_SHADER_STAGE_FRAGMENT_BIT)
            .build();
        }

        void createMeshPipeline(const MeshPipeEntity entity, const GraphicsPipelineConfig& config) {
            const MeshPipeId pipeId = allocateMeshPipelineSlot(
                entity, config.capacity, config.topology != VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, false);
            meshPipes[pipeId].createOpaque(meshDescrSet.getVkPipelineLayout(), config);
        }

        void createTransparentMeshPipeline(const MeshPipeEntity entity, const TransparentGraphicsPipelineConfig& config) {
            const MeshPipeId pipeId = allocateMeshPipelineSlot(entity, config.capacity, true, true);
            hasTransparentPipes = true;
            meshPipes[pipeId].createTransparentWboit(meshDescrSet.getVkPipelineLayout(), config);
        }

    
        void createMesh(const MeshEntity meshEntity, const MeshPipeEntity meshPipeEntity, 
                        const TransformId transformId, const TransformId localTransformId,
                        const GeometryInfoId meshInfoId, const Material& material,
                        const uint32_t flags = MESH_FLAG_CAST_SHADOW) {
            
            auto pipeIt = entityToPipeId.find(meshPipeEntity);
            LU_ASSERT(pipeIt != entityToPipeId.end(), "MeshPackage", "createMesh", "No PipelineId for given MeshPipeline-Entity");

            Mesh mesh(material, transformId, localTransformId, pipeIt->second, meshInfoId, flags);

            const auto it = entityToMeshId.find(meshEntity);
            if (it == entityToMeshId.end()) {
                //create
                const MeshId id = meshBuffer.allocate();
                entityToMeshId[meshEntity] = id;
                meshIdToMesh[id] = mesh;
                dirtyIds[id] = MAX_FRAMES_IN_FLIGHT;
            }else{
                //update
                meshIdToMesh[it->second] = mesh;
                dirtyIds[it->second] = MAX_FRAMES_IN_FLIGHT;
            }
        }

        void destroyMesh(const MeshEntity entity) {
            const auto it = entityToMeshId.find(entity);
            if (it == entityToMeshId.end()) return;

            const MeshId id = it->second;
            meshBuffer.free(id);
            entityToMeshId.erase(entity);
            meshIdToMesh.erase(id);
            dirtyIds[id] = MAX_FRAMES_IN_FLIGHT;
        }

        // Computes the world-space bounding sphere for a static shadow-casting mesh (for localized VSM invalidation).
        bool tryGetStaticWorldBounds(
            const MeshEntity entity,
            const TransformPackage& transforms,
            const GeometryPackage<Vertex::Mesh>& geometry,
            glm::vec3& outCenter,
            float& outRadius) const
        {
            const auto idIt = entityToMeshId.find(entity);
            if (idIt == entityToMeshId.end()) return false;
            const auto meshIt = meshIdToMesh.find(idIt->second);
            if (meshIt == meshIdToMesh.end()) return false;

            const Mesh& m = meshIt->second;
            if ((m.flags & MESH_FLAG_IS_STATIC) == 0u || (m.flags & MESH_FLAG_CAST_SHADOW) == 0u) {
                return false;
            }
            const Transform& worldT = transforms.getTransformById(m.transformId);
            const Transform& localT = transforms.getTransformById(m.localTransformId);
            const GeometryInfo& info = geometry.getGeometryInfo(m.meshInfoId);
            const glm::mat4 fullModel = worldT.model * localT.model;
            outCenter = glm::vec3(fullModel * glm::vec4(glm::vec3(info.boundingSphere), 1.0f));
            const float sx = glm::length(glm::vec3(fullModel[0]));
            const float sy = glm::length(glm::vec3(fullModel[1]));
            const float sz = glm::length(glm::vec3(fullModel[2]));
            outRadius = std::max(0.25f, info.boundingSphere.w * std::max({sx, sy, sz}));
            return true;
        }

        void collectDirty(uint32_t frameIndex) {
            std::erase_if(dirtyIds, [&](auto& pair) {
                auto& [id, framesRemaining] = pair;

                const auto it = meshIdToMesh.find(id);
                if (it != meshIdToMesh.end()) {
                    instanceBuffer.push_back(
                        frameIndex,
                        MeshInstance{it->second, id}
                    );
                } else {
                    instanceBuffer.push_back(
                        frameIndex,
                        MeshInstance{Mesh{}, id}
                    );
                }

                --framesRemaining;
                return framesRemaining <= 0;
            });
        }

        void copy(uint32_t frameIndex, const Command& cmd) {
            zeroOut(frameIndex, cmd);
        
            if ((instanceBufferSize = instanceBuffer.sizeCpu(frameIndex)) == 0) {
                return;
            }
            
            instanceBuffer.copyToGpu(frameIndex, cmd);
        }

        void transfer(const uint32_t frameIndex, const Command& cmd) const {
            if (instanceBufferSize == 0) {
                return;
            }

            vkCmdBindPipeline(
                cmd.vkCommandBuffer,
                VK_PIPELINE_BIND_POINT_COMPUTE,
                transferPipe.getVkPipeline()
            );

            vkCmdPushConstants(
                cmd.vkCommandBuffer,
                transferDescrSet.getVkPipelineLayout(),
                VK_SHADER_STAGE_COMPUTE_BIT,
                0,
                sizeof(uint32_t),
                &instanceBufferSize
            );

            vkCmdBindDescriptorSets(
                cmd.vkCommandBuffer,
                VK_PIPELINE_BIND_POINT_COMPUTE,
                transferDescrSet.getVkPipelineLayout(),
                0,
                1,
                &transferDescrSet.getVkDescriptorSet(frameIndex),
                0,
                nullptr
            );

            vkCmdDispatch(
                cmd.vkCommandBuffer,
                (instanceBufferSize + 256-1)/256,
                1,
                1
            );
        }

        void cull(const uint32_t frameIndex, const Command& cmd) const {
            vkCmdBindPipeline(
                cmd.vkCommandBuffer,
                VK_PIPELINE_BIND_POINT_COMPUTE,
                cullPipe.getVkPipeline()
            );
            vkCmdBindDescriptorSets(
                cmd.vkCommandBuffer,
                VK_PIPELINE_BIND_POINT_COMPUTE,
                cullDescrSet.getVkPipelineLayout(),
                0,
                1,
                &cullDescrSet.getVkDescriptorSet(frameIndex),
                0,
                nullptr
            );

            vkCmdDispatch(
                cmd.vkCommandBuffer,
                (meshBuffer.size() + 256-1)/256,
                1,
                1
            );
        }

        void depth(const uint32_t frameIndex, const GeometryPackage<Vertex::Mesh>& geometry, const Command& command) const {
            
            vkCmdBindPipeline(
                command.vkCommandBuffer,
                VK_PIPELINE_BIND_POINT_GRAPHICS,
                depthPipe.getVkPipeline()
            );

            vkCmdBindDescriptorSets(
                command.vkCommandBuffer,
                VK_PIPELINE_BIND_POINT_GRAPHICS,
                depthDescrSet.getVkPipelineLayout(),
                0,
                1,
                &depthDescrSet.getVkDescriptorSet(frameIndex),
                0,
                nullptr
            );

            const VkBuffer vertexBuffer = geometry.getVertexBuffer();
            const VkBuffer indexBuffer = geometry.getIndexBuffer();
            VkDeviceSize offsets[] = {0};

            vkCmdBindVertexBuffers(command.vkCommandBuffer, 0, 1, &vertexBuffer, offsets);
            vkCmdBindIndexBuffer(command.vkCommandBuffer, indexBuffer, 0, VK_INDEX_TYPE_UINT32);

            vkCmdDrawIndexedIndirectCount(
                command.vkCommandBuffer,
                indirectBufferDepth.getVkBuffer(frameIndex),
                0,
                depthCountBuffer.getVkBuffer(frameIndex),
                0,
                meshBuffer.size(),
                sizeof(VkDrawIndexedIndirectCommand)
            );

            // Phase 7: Dithered depth prepass for the small subset of meshes actively cross-fading.
            vkCmdBindPipeline(
                command.vkCommandBuffer,
                VK_PIPELINE_BIND_POINT_GRAPHICS,
                depthFadePipe.getVkPipeline()
            );
            vkCmdDrawIndexedIndirectCount(
                command.vkCommandBuffer,
                indirectBufferDepthFade.getVkBuffer(frameIndex),
                0,
                depthFadeCountBuffer.getVkBuffer(frameIndex),
                0,
                meshBuffer.size(),
                sizeof(VkDrawIndexedIndirectCommand)
            );
        }

        bool hasTransparentPipelines() const { return hasTransparentPipes; }

        void drawOpaque(const uint32_t frameIndex, const GeometryPackage<Vertex::Mesh>& geometry, const Command& command) const {
            drawPipelines(frameIndex, geometry, command, false);
        }

        void drawTransparent(const uint32_t frameIndex, const GeometryPackage<Vertex::Mesh>& geometry, const Command& command) const {
            drawPipelines(frameIndex, geometry, command, true);
        }


        void updateDescriptorSetWrites(){
            meshDescrSet.updateDescriptorSetWrites();
        }
        void updateDescriptorSetWrites(uint32_t frameIndex){
            meshDescrSet.updateDescriptorSetWrites(frameIndex);
        }

        bool destroyMeshPipeline(const MeshPipeEntity entity, uint32_t frameIndex, DeferredDeletionQueue& deletionQueue) {
            const auto it = entityToPipeId.find(entity);
            if (it == entityToPipeId.end()) return false;

            const MeshPipeId pipeId = it->second;
            entityToPipeId.erase(it);

            if (VkPipeline old = meshPipes[pipeId].detach(); old != VK_NULL_HANDLE) {
                deletionQueue.enqueue(frameIndex, [old]() { vkDestroyPipeline(vkDevice, old, nullptr); });
            }
            auto oldIndirect = std::move(indirectBufferArray[pipeId]);
            indirectBufferArray[pipeId] = initDummyIndirectBuffer();
            if (oldIndirect) {
                deletionQueue.enqueue(frameIndex, [buf = std::move(oldIndirect)]() mutable { buf.reset(); });
            }
            indirectDrawCapacity[pipeId] = 0;
            isTransparentPipe[pipeId] = false;
            cullDescrSet.updateDescriptorSetWrites();

            command.begin();
            capacityBuffer.upload(pipeId, 0u, command);
            command.end();
            command.submit();
            command.waitForFence();
            command.resetFence();

            freePipeIds.push_back(pipeId);
            hasTransparentPipes = false;
            for (uint32_t i = 0; i < pipeArraySize; ++i) {
                if (meshPipes[i].getVkPipeline() != VK_NULL_HANDLE && isTransparentPipe[i]) {
                    hasTransparentPipes = true;
                    break;
                }
            }
            return true;
        }

        private:
        MeshPipeId allocateMeshPipelineSlot(const MeshPipeEntity entity, uint32_t capacity, bool skipDepthPrepass, bool transparent) {
            MeshPipeId pipeId;
            if (!freePipeIds.empty()) {
                pipeId = freePipeIds.back();
                freePipeIds.pop_back();
            } else {
                LU_ASSERT(
                    pipeArraySize < MAX_MESH_PIPELINES,
                    "MeshPackage",
                    "allocateMeshPipelineSlot",
                    "MeshPipelineArray size overflow"
                );
                pipeId = pipeArraySize++;
            }
            indirectBufferArray[pipeId] = std::make_shared<BufferGpu<VkDrawIndexedIndirectCommand>>(
                capacity,
                VK_BUFFER_USAGE_STORAGE_BUFFER_BIT |
                VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT |
                VK_BUFFER_USAGE_TRANSFER_DST_BIT
            );
            indirectDrawCapacity[pipeId] = capacity;
            isTransparentPipe[pipeId] = transparent;

            cullDescrSet.updateDescriptorSetWrites();

            command.begin();
            // Bit 31 tells mesh_cull.comp to skip the depth prepass (non-triangle topologies or transparent WBOIT).
            constexpr uint32_t kNoDepthPrepassBit = 0x80000000u;
            const uint32_t capacityEntry = capacity | (skipDepthPrepass ? kNoDepthPrepassBit : 0u);
            capacityBuffer.upload(pipeId, capacityEntry, command);
            command.end();
            command.submit();
            command.waitForFence();
            command.resetFence();

            entityToPipeId[entity] = pipeId;
            return pipeId;
        }

        void drawPipelines(const uint32_t frameIndex, const GeometryPackage<Vertex::Mesh>& geometry, const Command& command, bool transparentPass) const {
            bool boundState = false;
            for (uint32_t pipeId = 0; pipeId < pipeArraySize; ++pipeId) {
                if (meshPipes[pipeId].getVkPipeline() == VK_NULL_HANDLE || isTransparentPipe[pipeId] != transparentPass) {
                    continue;
                }
                if (!boundState) {
                    const VkBuffer vertexBuffer = geometry.getVertexBuffer();
                    const VkBuffer indexBuffer = geometry.getIndexBuffer();
                    VkDeviceSize offsets[] = {0};

                    vkCmdBindVertexBuffers(command.vkCommandBuffer, 0, 1, &vertexBuffer, offsets);
                    vkCmdBindIndexBuffer(command.vkCommandBuffer, indexBuffer, 0, VK_INDEX_TYPE_UINT32);

                    vkCmdBindDescriptorSets(
                        command.vkCommandBuffer,
                        VK_PIPELINE_BIND_POINT_GRAPHICS,
                        meshDescrSet.getVkPipelineLayout(),
                        0,
                        1,
                        &meshDescrSet.getVkDescriptorSet(frameIndex),
                        0,
                        nullptr
                    );
                    boundState = true;
                }

                const auto& indirectBuffer = indirectBufferArray[pipeId];
                vkCmdBindPipeline(
                    command.vkCommandBuffer,
                    VK_PIPELINE_BIND_POINT_GRAPHICS,
                    meshPipes[pipeId].getVkPipeline()
                );

                vkCmdDrawIndexedIndirectCount(
                    command.vkCommandBuffer,
                    indirectBuffer->getVkBuffer(frameIndex),
                    0,
                    drawCountBuffer.getVkBuffer(frameIndex),
                    static_cast<VkDeviceSize>(pipeId) * sizeof(uint32_t),
                    indirectDrawCapacity[pipeId],
                    sizeof(VkDrawIndexedIndirectCommand)
                );
            }
        }

        static std::shared_ptr<IBufferResource> initDummyIndirectBuffer() {
            return std::make_shared<BufferGpu<VkDrawIndexedIndirectCommand>>(
                1,
                VK_BUFFER_USAGE_STORAGE_BUFFER_BIT |
                VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT |
                VK_BUFFER_USAGE_TRANSFER_DST_BIT
            );
        }

        static std::array<std::shared_ptr<IBufferResource>, MAX_MESH_PIPELINES> initIndirectBufferArray() {
            std::array<std::shared_ptr<IBufferResource>, MAX_MESH_PIPELINES> buffers;
            buffers.fill(initDummyIndirectBuffer());
            return buffers;
        }

        void zeroOut(uint32_t frameIndex, const Command& cmd){
            vkCmdFillBuffer(
                cmd.vkCommandBuffer,
                drawCountBuffer.getVkBuffer(frameIndex),
                0,
                VK_WHOLE_SIZE,
                0
            );
            vkCmdFillBuffer(
                cmd.vkCommandBuffer,
                depthCountBuffer.getVkBuffer(frameIndex),
                0,
                VK_WHOLE_SIZE,
                0
            );
            vkCmdFillBuffer(
                cmd.vkCommandBuffer,
                depthFadeCountBuffer.getVkBuffer(frameIndex),
                0,
                VK_WHOLE_SIZE,
                0
            );
        }

        void recordBarrier(
            VkCommandBuffer commandBuffer,
            VkPipelineStageFlags srcStage,
            VkPipelineStageFlags dstStage,
            VkAccessFlags srcAccess,
            VkAccessFlags dstAccess
        ) {
            VkMemoryBarrier barrier{};
            barrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
            barrier.srcAccessMask = srcAccess;
            barrier.dstAccessMask = dstAccess;
            vkCmdPipelineBarrier(
                commandBuffer,
                srcStage,
                dstStage,
                0,
                1,
                &barrier,
                0,
                nullptr,
                0,
                nullptr
            );
        }
   };
}
}
