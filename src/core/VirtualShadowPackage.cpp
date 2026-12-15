#include "VirtualShadowPackage.hpp"
#include "Device.hpp"
#include "PhysicalDevice.hpp"
#include "Time.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <mutex>

namespace Lu {
    namespace Core {

        namespace {
            std::mutex gVsmStatsMutex;
            VsmStats gLatestVsmStats{};

            uint32_t safeMeshDrawCount(const VsmConfig& cfg) {
                return cfg.enabled() ? (VSM_MAX_PIPE_SLOTS * VSM_MAX_MESH_DRAWS_PER_SLOT) : 1u;
            }

            uint32_t safeSkeletonDrawCount(const VsmConfig& cfg) {
                return cfg.enabled() ? (VSM_MAX_PIPE_SLOTS * VSM_MAX_SKELETON_DRAWS_PER_SLOT) : 1u;
            }

            uint32_t safeMultiMeshDrawCount(const VsmConfig& cfg) {
                return cfg.enabled() ? (VSM_MAX_PIPE_SLOTS * VSM_MAX_MULTIMESH_DRAWS_PER_SLOT) : 1u;
            }

            uint32_t safeMultiMeshVisibleInstances(const VsmConfig& cfg) {
                return cfg.enabled() ? VSM_MAX_MULTIMESH_VISIBLE_INSTANCES : 1u;
            }

            InternalGraphicsPipelineConfig makeBaseVsmRasterConfig(const std::string& vertexShader, VkCullModeFlags cullMode) {
                InternalGraphicsPipelineConfig cfg{};
                cfg.vertexShader = vertexShader;
                cfg.cullMode = cullMode;
                cfg.frontFace = VK_FRONT_FACE_CLOCKWISE;
                cfg.sampleCount = VK_SAMPLE_COUNT_1_BIT;
                cfg.depthTestEnable = true;
                cfg.depthWriteEnable = true;
                cfg.depthCompareOp = VK_COMPARE_OP_GREATER_OR_EQUAL; // Reverse-Z
                cfg.hasColorAttachments = false;
                cfg.depthAttachmentFormat = VK_FORMAT_D32_SFLOAT;
                cfg.dynamicViewportScissor = true;
                cfg.depthClampEnable = true;
                cfg.depthBiasEnable = true;
                cfg.depthBiasConstantFactor = -1.5f;
                cfg.depthBiasSlopeFactor = -1.75f;
                return cfg;
            }

            template<size_t... Frames>
            std::array<BufferInterface<VsmCountersGpu>, MAX_FRAMES_IN_FLIGHT> makeTelemetryReadbacks(std::index_sequence<Frames...>) {
                return {{(static_cast<void>(Frames), BufferInterface<VsmCountersGpu>(1u, VK_BUFFER_USAGE_TRANSFER_DST_BIT))...}};
            }
            constexpr uint32_t kMinBufElems = 1u;

            uint32_t safePageTableCount(const VsmConfig& cfg) {
                if (!cfg.enabled()) return kMinBufElems;
                return std::max(1u, cfg.maxVirtualMaps * cfg.virtualPagesDim * cfg.virtualPagesDim);
            }

            uint32_t safeStaticPoolCount(const VsmConfig& cfg) {
                if (!cfg.enabled()) return kMinBufElems;
                return std::max(1u, cfg.totalStaticPages());
            }

            uint32_t safeDynamicPoolCount(const VsmConfig& cfg) {
                if (!cfg.enabled()) return kMinBufElems;
                return std::max(1u, cfg.totalDynamicPages());
            }

            uint32_t safeHzbCount(const VsmConfig& cfg) {
                if (!cfg.enabled()) return kMinBufElems;
                return std::max(1u, cfg.maxVirtualMaps * VSM_HZB_STRIDE);
            }

            // 6 cubemap face directions and non-collinear up vectors (matches selectPointCubemapFace in GLSL)
            constexpr glm::vec3 kCubeFaceDirs[6] = {
                glm::vec3( 1.0f,  0.0f,  0.0f), // 0: +X
                glm::vec3(-1.0f,  0.0f,  0.0f), // 1: -X
                glm::vec3( 0.0f,  1.0f,  0.0f), // 2: +Y
                glm::vec3( 0.0f, -1.0f,  0.0f), // 3: -Y
                glm::vec3( 0.0f,  0.0f,  1.0f), // 4: +Z
                glm::vec3( 0.0f,  0.0f, -1.0f)  // 5: -Z
            };
            constexpr glm::vec3 kCubeFaceUps[6] = {
                glm::vec3(0.0f, 1.0f,  0.0f),
                glm::vec3(0.0f, 1.0f,  0.0f),
                glm::vec3(0.0f, 0.0f, -1.0f),
                glm::vec3(0.0f, 0.0f,  1.0f),
                glm::vec3(0.0f, 1.0f,  0.0f),
                glm::vec3(0.0f, 1.0f,  0.0f)
            };
        } // namespace

        VsmStats GetLatestVsmStats() {
            std::lock_guard<std::mutex> lock(gVsmStatsMutex);
            return gLatestVsmStats;
        }

        VirtualShadowPackage::VirtualShadowPackage(
            const VsmConfig& vsmConfig,
            const CameraPackage& camera,
            const LightPackage& lights,
            const TransformPackage& transforms,
            const GeometryPackage<Vertex::Mesh>& meshGeometry,
            const LodPackage& lod)
            : config(vsmConfig),
              slotOccupied(vsmConfig.enabled() ? vsmConfig.maxVirtualMaps : 0u, false),
              configBuffer(1, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT),
              projectionBuffer(
                  vsmConfig.enabled() ? std::max(1u, vsmConfig.maxVirtualMaps) : 1u,
                  VK_BUFFER_USAGE_STORAGE_BUFFER_BIT),
              invalidationBuffer(
                  vsmConfig.enabled() ? VSM_MAX_INVALIDATION_BOUNDS : 1u,
                  VK_BUFFER_USAGE_STORAGE_BUFFER_BIT),
              pageTableBuffer(
                  safePageTableCount(vsmConfig),
                  VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                  nullptr, 1u),
              physicalMetaBuffer(
                  safeStaticPoolCount(vsmConfig),
                  VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                  nullptr, 1u),
              freeStaticPageList(
                  safeStaticPoolCount(vsmConfig),
                  VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                  nullptr, 1u),
              dirtyStaticPageList(
                  safeStaticPoolCount(vsmConfig),
                  VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                  nullptr, 1u),
              dynamicCopyList(
                  safeDynamicPoolCount(vsmConfig),
                  VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                  nullptr, 1u),
              pageHzbBuffer(
                  safeHzbCount(vsmConfig),
                  VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                  nullptr, 1u),
              countersBuffer(
                  1u,
                  VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT |
                  VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                  nullptr, 1u),
              meshPipeToVsmSlot(MAX_MESH_PIPELINES, 0u),
              skeletonPipeToVsmSlot(MAX_SKELETON_MESH_PIPELINES, 0u),
              multiMeshPipeToVsmSlot(MAX_MULTI_MESH_PIPELINES, 0u),
              meshPipeMapBuffer(MAX_MESH_PIPELINES, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT),
              skeletonPipeMapBuffer(MAX_SKELETON_MESH_PIPELINES, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT),
              multiMeshPipeMapBuffer(MAX_MULTI_MESH_PIPELINES, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT),
              staticIndirectBuffer(
                  safeMeshDrawCount(vsmConfig),
                  VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT,
                  nullptr, 1u),
              staticDrawDataBuffer(
                  safeMeshDrawCount(vsmConfig),
                  VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                  nullptr, 1u),
              dynamicIndirectBuffer(
                  safeMeshDrawCount(vsmConfig),
                  VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT,
                  nullptr, 1u),
              dynamicDrawDataBuffer(
                  safeMeshDrawCount(vsmConfig),
                  VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                  nullptr, 1u),
              skeletonIndirectBuffer(
                  safeSkeletonDrawCount(vsmConfig),
                  VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT,
                  nullptr, 1u),
              skeletonDrawDataBuffer(
                  safeSkeletonDrawCount(vsmConfig),
                  VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                  nullptr, 1u),
              mmStaticIndirectBuffer(
                  safeMultiMeshDrawCount(vsmConfig),
                  VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT,
                  nullptr, 1u),
              mmStaticDrawDataBuffer(
                  safeMultiMeshDrawCount(vsmConfig),
                  VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                  nullptr, 1u),
              mmDynamicIndirectBuffer(
                  safeMultiMeshDrawCount(vsmConfig),
                  VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT,
                  nullptr, 1u),
              mmDynamicDrawDataBuffer(
                  safeMultiMeshDrawCount(vsmConfig),
                  VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                  nullptr, 1u),
              mmVisibleInstancesBuffer(
                  safeMultiMeshVisibleInstances(vsmConfig),
                  VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                  nullptr, 1u),
              telemetryReadback(makeTelemetryReadbacks(std::make_index_sequence<MAX_FRAMES_IN_FLIGHT>{})),
              transformRef(&transforms),
              meshGeometryRef(&meshGeometry),
              lodRef(&lod)
        {
            createSamplers();
            createAtlases();
            initializeGpuState();

            if (config.enabled()) {
                createComputePipelines(camera, lights, transforms, meshGeometry);
                createRasterPipelines(transforms);
            }
        }

        VirtualShadowPackage::~VirtualShadowPackage() {
            if (nearestSampler != VK_NULL_HANDLE) {
                vkDestroySampler(vkDevice, nearestSampler, nullptr);
                nearestSampler = VK_NULL_HANDLE;
            }
        }

        uint32_t VirtualShadowPackage::allocateVsmRange(uint32_t count) {
            if (count == 0u || count > slotOccupied.size()) return 0xFFFFFFFFu;
            uint32_t run = 0u;
            for (uint32_t i = 0u; i < static_cast<uint32_t>(slotOccupied.size()); ++i) {
                if (!slotOccupied[i]) {
                    ++run;
                    if (run == count) {
                        const uint32_t base = i + 1u - count;
                        for (uint32_t j = 0u; j < count; ++j) slotOccupied[base + j] = true;
                        recomputeActiveVsmUpperBound();
                        return base;
                    }
                } else {
                    run = 0u;
                }
            }
            return 0xFFFFFFFFu;
        }

        void VirtualShadowPackage::freeVsmRange(uint32_t base, uint32_t count) {
            if (count > 0u && base < slotOccupied.size()) {
                const uint32_t clampedCount = std::min(count, static_cast<uint32_t>(slotOccupied.size()) - base);
                pendingFreedVsmRanges.emplace_back(base, clampedCount);
            }
            for (uint32_t j = 0u; j < count; ++j) {
                if (base + j < slotOccupied.size()) {
                    slotOccupied[base + j] = false;
                }
            }
            recomputeActiveVsmUpperBound();
        }

        void VirtualShadowPackage::recomputeActiveVsmUpperBound() {
            uint32_t top = 0u;
            for (uint32_t i = 0u; i < static_cast<uint32_t>(slotOccupied.size()); ++i) {
                if (slotOccupied[i]) top = i + 1u;
            }
            activeVsmUpperBound = top;
        }

        void VirtualShadowPackage::createSamplers() {
            VkSamplerCreateInfo samplerInfo{};
            samplerInfo.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
            samplerInfo.magFilter = VK_FILTER_NEAREST;
            samplerInfo.minFilter = VK_FILTER_NEAREST;
            samplerInfo.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
            samplerInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
            samplerInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
            samplerInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
            samplerInfo.maxAnisotropy = 1.0f;
            samplerInfo.borderColor = VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK;

            LU_CHECK_VULKAN(
                vkCreateSampler(vkDevice, &samplerInfo, nullptr, &nearestSampler),
                "VirtualShadowPackage",
                "vkCreateSampler"
            )
        }

        void VirtualShadowPackage::createAtlases() {
            const uint32_t staticW = config.enabled() ? (config.staticPoolPagesX * VSM_PAGE_SIZE) : 1u;
            const uint32_t staticH = config.enabled() ? (config.staticPoolPagesY * VSM_PAGE_SIZE) : 1u;
            const uint32_t dynW    = config.enabled() ? (config.dynamicPoolPagesX * VSM_PAGE_SIZE) : 1u;
            const uint32_t dynH    = config.enabled() ? (config.dynamicPoolPagesY * VSM_PAGE_SIZE) : 1u;

            const VkImageUsageFlags usage =
                VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT |
                VK_IMAGE_USAGE_SAMPLED_BIT;

            staticAtlas = Image(staticW, staticH, VK_FORMAT_D32_SFLOAT, usage, VK_SAMPLE_COUNT_1_BIT, VK_IMAGE_ASPECT_DEPTH_BIT);
            dynamicAtlas = Image(dynW, dynH, VK_FORMAT_D32_SFLOAT, usage, VK_SAMPLE_COUNT_1_BIT, VK_IMAGE_ASPECT_DEPTH_BIT);
        }

        void VirtualShadowPackage::initializeGpuState() {
            Command cmd{};
            cmd.begin();

            vkCmdFillBuffer(cmd.vkCommandBuffer, pageTableBuffer.getVkBuffer(0), 0, VK_WHOLE_SIZE, VSM_INVALID_PHYS_PAGE);
            vkCmdFillBuffer(cmd.vkCommandBuffer, physicalMetaBuffer.getVkBuffer(0), 0, VK_WHOLE_SIZE, 0u);
            vkCmdFillBuffer(cmd.vkCommandBuffer, pageHzbBuffer.getVkBuffer(0), 0, VK_WHOLE_SIZE, 0u);

            VsmCountersGpu initCounters{};
            vkCmdUpdateBuffer(cmd.vkCommandBuffer, countersBuffer.getVkBuffer(0), 0, sizeof(VsmCountersGpu), &initCounters);

            recordImageBarrier(
                cmd.vkCommandBuffer, staticAtlas.vkImage,
                VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
                VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
                0, VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT);
            recordImageBarrier(
                cmd.vkCommandBuffer, dynamicAtlas.vkImage,
                VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
                VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
                0, VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT);

            auto clearAtlasToZero = [&](const Image& atlas) {
                VkRenderingAttachmentInfo depthAtt{};
                depthAtt.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
                depthAtt.imageView = atlas.vkImageView;
                depthAtt.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
                depthAtt.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
                depthAtt.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
                depthAtt.clearValue.depthStencil = {0.0f, 0};

                VkRenderingInfo ri{};
                ri.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
                ri.renderArea.offset = {0, 0};
                ri.renderArea.extent = {atlas.width, atlas.height};
                ri.layerCount = 1;
                ri.pDepthAttachment = &depthAtt;
                vkCmdBeginRendering(cmd.vkCommandBuffer, &ri);
                vkCmdEndRendering(cmd.vkCommandBuffer);
            };

            clearAtlasToZero(staticAtlas);
            clearAtlasToZero(dynamicAtlas);

            recordImageBarrier(
                cmd.vkCommandBuffer, staticAtlas.vkImage,
                VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL,
                VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
                VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT);
            recordImageBarrier(
                cmd.vkCommandBuffer, dynamicAtlas.vkImage,
                VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL,
                VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
                VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT);

            VsmConfigGpu initCfg{};
            initCfg.enabled = config.enabled() ? 1u : 0u;
            initCfg.virtualPagesDim = std::max(1u, config.virtualPagesDim);
            initCfg.pageSize = VSM_PAGE_SIZE;
            initCfg.staticPoolPagesX = std::max(1u, config.staticPoolPagesX);
            initCfg.staticPoolPagesY = std::max(1u, config.staticPoolPagesY);
            initCfg.dynamicPoolPagesX = std::max(1u, config.dynamicPoolPagesX);
            initCfg.dynamicPoolPagesY = std::max(1u, config.dynamicPoolPagesY);

            for (uint32_t f = 0; f < MAX_FRAMES_IN_FLIGHT; ++f) {
                configBuffer.clearCpu(f);
                configBuffer.push_back(f, initCfg);
                configBuffer.copyToGpu(f, cmd);
            }

            recordMemoryBarrier(
                cmd.vkCommandBuffer,
                VK_PIPELINE_STAGE_TRANSFER_BIT,
                VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                VK_ACCESS_TRANSFER_WRITE_BIT,
                VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_UNIFORM_READ_BIT);

            cmd.end();
            cmd.submit();
            cmd.waitForFence();
            cmd.resetFence();
            atlasesInitialized = true;
        }

        void VirtualShadowPackage::createComputePipelines(
            const CameraPackage& camera,
            const LightPackage& lights,
            const TransformPackage& /*transforms*/,
            const GeometryPackage<Vertex::Mesh>& /*meshGeometry*/)
        {
            // 1. Invalidate & per-frame flag reset (with toroidal edge-strip invalidation)
            invalidateDescrSet
                .addUniformBuffer(0, configBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(1, projectionBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(2, pageTableBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(3, invalidationBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                .build();
            invalidatePipe.create(
                invalidateDescrSet.getVkPipelineLayout(),
                ComputePipelineConfig{
                    .name = "vsm_invalidate_pages",
                    .computeShader = "shader/vsm_invalidate_pages.comp.spv"
                });

            // 2. Tile-aware screen-space page marking (Clipmaps + Spot + 6-face Point Cubemap)
            markPagesDescrSet
                .addUniformBuffer(0, camera.getCameraBuffer(), VK_SHADER_STAGE_COMPUTE_BIT)
                .addUniformBuffer(1, configBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(2, lights.getLightBuffer(), VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(3, lights.getLightIndicesBuffer(), VK_SHADER_STAGE_COMPUTE_BIT)
                .addSampledImagePerFrame(
                    4, nearestSampler, depthMaps.views,
                    VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL,
                    VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(5, projectionBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(6, pageTableBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                .addUniformBuffer(7, lights.getLightCountBuffer(), VK_SHADER_STAGE_COMPUTE_BIT)
                .build();
            markPagesPipe.create(
                markPagesDescrSet.getVkPipelineLayout(),
                ComputePipelineConfig{
                    .name = "vsm_mark_pages",
                    .computeShader = "shader/vsm_mark_pages.comp.spv"
                });

            // 3. Physical page pool LRU management
            pageManageDescrSet
                .addUniformBuffer(0, configBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(1, pageTableBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(2, physicalMetaBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(3, freeStaticPageList, VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(4, countersBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                .build();
            pageManagePipe.create(
                pageManageDescrSet.getVkPipelineLayout(),
                ComputePipelineConfig{
                    .name = "vsm_page_manage",
                    .computeShader = "shader/vsm_page_manage.comp.spv"
                });

            // 4. Physical page allocator
            allocPagesDescrSet
                .addUniformBuffer(0, configBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(1, pageTableBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(2, physicalMetaBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(3, freeStaticPageList, VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(4, dirtyStaticPageList, VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(5, countersBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                .build();
            allocPagesPipe.create(
                allocPagesDescrSet.getVkPipelineLayout(),
                ComputePipelineConfig{
                    .name = "vsm_alloc_pages",
                    .computeShader = "shader/vsm_alloc_pages.comp.spv"
                });

            // 5. Page-Table HZB builder (reads toroidally -> outputs contiguous virtual HZB)
            buildHzbDescrSet
                .addUniformBuffer(0, configBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(1, projectionBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(2, pageTableBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(3, pageHzbBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                .build();
            buildHzbPipe.create(
                buildHzbDescrSet.getVkPipelineLayout(),
                ComputePipelineConfig{
                    .name = "vsm_build_page_hzb",
                    .computeShader = "shader/vsm_build_page_hzb.comp.spv"
                });
        }

        void VirtualShadowPackage::createRasterPipelines(const TransformPackage& /*transforms*/) {
            clearTileDescrSet
                .addUniformBuffer(0, configBuffer, VK_SHADER_STAGE_VERTEX_BIT)
                .addStorageBuffer(1, dirtyStaticPageList, VK_SHADER_STAGE_VERTEX_BIT)
                .build();

            {
                InternalGraphicsPipelineConfig cfg{};
                cfg.vertexShader = "shader/vsm_clear_tile.vert.spv";
                cfg.cullMode = VK_CULL_MODE_NONE;
                cfg.sampleCount = VK_SAMPLE_COUNT_1_BIT;
                cfg.depthTestEnable = true;
                cfg.depthWriteEnable = true;
                cfg.depthCompareOp = VK_COMPARE_OP_ALWAYS;
                cfg.hasColorAttachments = false;
                cfg.depthAttachmentFormat = VK_FORMAT_D32_SFLOAT;
                cfg.dynamicViewportScissor = true;
                clearTilePipe.create(clearTileDescrSet.getVkPipelineLayout(), false, cfg);
            }

            copyTileDescrSet
                .addUniformBuffer(0, configBuffer, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT)
                .addStorageBuffer(1, dynamicCopyList, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT)
                .addSampledImage(
                    2, nearestSampler, staticAtlas.vkImageView,
                    VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL,
                    VK_SHADER_STAGE_FRAGMENT_BIT)
                .build();

            {
                InternalGraphicsPipelineConfig cfg{};
                cfg.vertexShader = "shader/vsm_copy_tile.vert.spv";
                cfg.fragmentShader = "shader/vsm_copy_tile.frag.spv";
                cfg.cullMode = VK_CULL_MODE_NONE;
                cfg.sampleCount = VK_SAMPLE_COUNT_1_BIT;
                cfg.depthTestEnable = true;
                cfg.depthWriteEnable = true;
                cfg.depthCompareOp = VK_COMPARE_OP_ALWAYS;
                cfg.hasColorAttachments = false;
                cfg.depthAttachmentFormat = VK_FORMAT_D32_SFLOAT;
                cfg.dynamicViewportScissor = true;
                copyTilePipe.create(copyTileDescrSet.getVkPipelineLayout(), false, cfg);
            }

            // Phase 12: Full-screen VSM debug visualization overlay (Clipmap Heatmap / Cache Status / Page Grid / Atlas Inspector)
            debugOverlayDescrSet
                .addUniformBuffer(0, configBuffer, VK_SHADER_STAGE_FRAGMENT_BIT)
                .addStorageBuffer(1, projectionBuffer, VK_SHADER_STAGE_FRAGMENT_BIT)
                .addStorageBuffer(2, pageTableBuffer, VK_SHADER_STAGE_FRAGMENT_BIT)
                .addSampledImagePerFrame(
                    3, nearestSampler, depthMaps.views,
                    VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL,
                    VK_SHADER_STAGE_FRAGMENT_BIT)
                .addSampledImage(
                    4, nearestSampler, staticAtlas.vkImageView,
                    VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL,
                    VK_SHADER_STAGE_FRAGMENT_BIT)
                .addSampledImage(
                    5, nearestSampler, dynamicAtlas.vkImageView,
                    VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL,
                    VK_SHADER_STAGE_FRAGMENT_BIT)
                .addPushConstantRange(VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(uint32_t))
                .build();

            {
                InternalGraphicsPipelineConfig cfg{};
                cfg.vertexShader = "shader/vsm_debug_overlay.vert.spv";
                cfg.fragmentShader = "shader/vsm_debug_overlay.frag.spv";
                cfg.cullMode = VK_CULL_MODE_NONE;
                cfg.depthTestEnable = false;
                cfg.depthWriteEnable = false;
                cfg.depthAttachmentFormat = depthVkFormat;
                cfg.colorAttachments = {vkSurfaceFormatKHR.format};
                cfg.blendEnable = true;
                cfg.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
                cfg.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
                cfg.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
                cfg.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
                debugOverlayPipe.create(debugOverlayDescrSet.getVkPipelineLayout(), false, cfg);
            }
        }

        void VirtualShadowPackage::bindMeshBuffer(const IBufferResource& meshBuffer) {
            if (!config.enabled() || meshBufferBound) return;
            LU_ASSERT(transformRef != nullptr && meshGeometryRef != nullptr,
                "VirtualShadowPackage", "bindMeshBuffer", "Package references are null.")

            cullMeshDescrSet
                .addUniformBuffer(0, configBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(1, projectionBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(2, pageTableBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(3, pageHzbBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(4, transformRef->getTransformBuffer(), VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(5, meshGeometryRef->getGeometryInfoBuffer(), VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(6, meshBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(7, staticIndirectBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(8, staticDrawDataBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(9, dynamicIndirectBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(10, dynamicDrawDataBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(11, dynamicCopyList, VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(12, countersBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(13, meshPipeMapBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                .addUniformBuffer(14, lodRef->getConfigBuffer(), VK_SHADER_STAGE_COMPUTE_BIT)
                .addPushConstantRange(VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(uint32_t))
                .build();

            cullMeshPipe.create(
                cullMeshDescrSet.getVkPipelineLayout(),
                ComputePipelineConfig{
                    .name = "vsm_cull_mesh",
                    .computeShader = "shader/vsm_cull_mesh.comp.spv"
                });

            staticMeshRasterDescrSet
                .addUniformBuffer(0, configBuffer, VK_SHADER_STAGE_VERTEX_BIT)
                .addStorageBuffer(1, projectionBuffer, VK_SHADER_STAGE_VERTEX_BIT)
                .addStorageBuffer(2, transformRef->getTransformBuffer(), VK_SHADER_STAGE_VERTEX_BIT)
                .addStorageBuffer(3, meshBuffer, VK_SHADER_STAGE_VERTEX_BIT)
                .addStorageBuffer(4, staticDrawDataBuffer, VK_SHADER_STAGE_VERTEX_BIT)
                .addStorageBuffer(5, pageTableBuffer, VK_SHADER_STAGE_VERTEX_BIT)
                .addPushConstantRange(VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(glm::uvec4))
                .build();

            dynamicMeshRasterDescrSet
                .addUniformBuffer(0, configBuffer, VK_SHADER_STAGE_VERTEX_BIT)
                .addStorageBuffer(1, projectionBuffer, VK_SHADER_STAGE_VERTEX_BIT)
                .addStorageBuffer(2, transformRef->getTransformBuffer(), VK_SHADER_STAGE_VERTEX_BIT)
                .addStorageBuffer(3, meshBuffer, VK_SHADER_STAGE_VERTEX_BIT)
                .addStorageBuffer(4, dynamicDrawDataBuffer, VK_SHADER_STAGE_VERTEX_BIT)
                .addStorageBuffer(5, pageTableBuffer, VK_SHADER_STAGE_VERTEX_BIT)
                .addPushConstantRange(VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(glm::uvec4))
                .build();

            // Slot 0 = standard rigid Mesh VSM pipeline
            meshVsmPipeKeys.clear();
            meshVsmPipeKeys.push_back({"shader/vsm_mesh_standard.vert.spv", VK_CULL_MODE_BACK_BIT});
            meshRasterPipes[0].create(
                staticMeshRasterDescrSet.getVkPipelineLayout(),
                true/*depthVertexMode*/,
                makeBaseVsmRasterConfig("shader/vsm_mesh_standard.vert.spv", VK_CULL_MODE_BACK_BIT));
            meshRasterPipeCount = 1u;

            meshBufferBound = true;
        }

        void VirtualShadowPackage::bindSkeletonBuffers(
            const IBufferResource& skeletonMeshBuffer,
            const IBufferResource& skeletonMatrixBuffer,
            const GeometryPackage<Vertex::Skeleton>& skeletonGeometry)
        {
            if (!config.enabled() || skeletonBuffersBound) return;
            LU_ASSERT(transformRef != nullptr,
                "VirtualShadowPackage", "bindSkeletonBuffers", "TransformPackage reference is null.")

            // Phase 9.1: Skeleton shadow culling compute pipeline
            cullSkeletonDescrSet
                .addUniformBuffer(0, configBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(1, projectionBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(2, pageTableBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(3, pageHzbBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(4, transformRef->getTransformBuffer(), VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(5, skeletonGeometry.getGeometryInfoBuffer(), VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(6, skeletonMeshBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(7, skeletonMatrixBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(8, skeletonIndirectBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(9, skeletonDrawDataBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(10, dynamicCopyList, VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(11, countersBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(12, skeletonPipeMapBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                .addUniformBuffer(13, lodRef->getConfigBuffer(), VK_SHADER_STAGE_COMPUTE_BIT)
                .addPushConstantRange(VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(uint32_t))
                .build();

            cullSkeletonPipe.create(
                cullSkeletonDescrSet.getVkPipelineLayout(),
                ComputePipelineConfig{
                    .name = "vsm_cull_skeleton",
                    .computeShader = "shader/vsm_cull_skeleton.comp.spv"
                });

            // Phase 9.2: Skinned hardware shadow rasterization pipeline
            skeletonRasterDescrSet
                .addUniformBuffer(0, configBuffer, VK_SHADER_STAGE_VERTEX_BIT)
                .addStorageBuffer(1, projectionBuffer, VK_SHADER_STAGE_VERTEX_BIT)
                .addStorageBuffer(2, transformRef->getTransformBuffer(), VK_SHADER_STAGE_VERTEX_BIT)
                .addStorageBuffer(3, skeletonMeshBuffer, VK_SHADER_STAGE_VERTEX_BIT)
                .addStorageBuffer(4, skeletonMatrixBuffer, VK_SHADER_STAGE_VERTEX_BIT)
                .addStorageBuffer(5, skeletonDrawDataBuffer, VK_SHADER_STAGE_VERTEX_BIT)
                .addStorageBuffer(6, pageTableBuffer, VK_SHADER_STAGE_VERTEX_BIT)
                .addPushConstantRange(VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(glm::uvec4))
                .build();

            // Slot 0 = standard GPU-skinned Skeleton VSM pipeline
            skeletonVsmPipeKeys.clear();
            skeletonVsmPipeKeys.push_back({"shader/vsm_skeleton_standard.vert.spv", VK_CULL_MODE_BACK_BIT});
            skeletonRasterPipes[0].create(
                skeletonRasterDescrSet.getVkPipelineLayout(),
                true/*depthVertexMode*/,
                makeBaseVsmRasterConfig("shader/vsm_skeleton_standard.vert.spv", VK_CULL_MODE_BACK_BIT));
            skeletonRasterPipeCount = 1u;

            skeletonBuffersBound = true;
        }

        void VirtualShadowPackage::bindMultiMeshBuffers(
            const IBufferResource& multiMeshBuffer,
            const IBufferResource& multiMeshParamsBuffer)
        {
            if (!config.enabled() || multiMeshBuffersBound) return;
            LU_ASSERT(transformRef != nullptr && meshGeometryRef != nullptr,
                "VirtualShadowPackage", "bindMultiMeshBuffers", "Package references are null.")

            // Phase 10.1: MultiMesh shadow culling compute pipeline
            cullMultiMeshDescrSet
                .addUniformBuffer(0, configBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(1, projectionBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(2, pageTableBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(3, pageHzbBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(4, transformRef->getTransformBuffer(), VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(5, meshGeometryRef->getGeometryInfoBuffer(), VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(6, multiMeshBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(7, mmStaticIndirectBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(8, mmStaticDrawDataBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(9, mmDynamicIndirectBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(10, mmDynamicDrawDataBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(11, dynamicCopyList, VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(12, countersBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(13, multiMeshPipeMapBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                .addUniformBuffer(14, lodRef->getConfigBuffer(), VK_SHADER_STAGE_COMPUTE_BIT)
                .addPushConstantRange(VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(uint32_t))
                .build();

            cullMultiMeshPipe.create(
                cullMultiMeshDescrSet.getVkPipelineLayout(),
                ComputePipelineConfig{
                    .name = "vsm_cull_multimesh",
                    .computeShader = "shader/vsm_cull_multimesh.comp.spv"
                });

            // Phase 10.1B: Per-instance VSM page compaction for MultiMeshPackage (Static & Dynamic)
            compactMultiMeshStaticDescrSet
                .addUniformBuffer(0, configBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(1, projectionBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(2, transformRef->getTransformBuffer(), VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(3, meshGeometryRef->getGeometryInfoBuffer(), VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(4, multiMeshBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(5, mmStaticIndirectBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(6, mmStaticDrawDataBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(7, mmVisibleInstancesBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(8, countersBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                .addPushConstantRange(VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(glm::uvec4))
                .build();

            compactMultiMeshDynamicDescrSet
                .addUniformBuffer(0, configBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(1, projectionBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(2, transformRef->getTransformBuffer(), VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(3, meshGeometryRef->getGeometryInfoBuffer(), VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(4, multiMeshBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(5, mmDynamicIndirectBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(6, mmDynamicDrawDataBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(7, mmVisibleInstancesBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(8, countersBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                .addPushConstantRange(VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(glm::uvec4))
                .build();

            compactMultiMeshPipe.create(
                compactMultiMeshStaticDescrSet.getVkPipelineLayout(),
                ComputePipelineConfig{
                    .name = "vsm_compact_multimesh",
                    .computeShader = "shader/vsm_compact_multimesh.comp.spv"
                });

            // Phase 10.2: MultiMesh shadow rasterization (Slot 0 = standard rigid Full256; slots 1..7 = custom)
            mmStaticRasterDescrSet
                .addUniformBuffer(0, configBuffer, VK_SHADER_STAGE_VERTEX_BIT)
                .addStorageBuffer(1, projectionBuffer, VK_SHADER_STAGE_VERTEX_BIT)
                .addStorageBuffer(2, transformRef->getTransformBuffer(), VK_SHADER_STAGE_VERTEX_BIT)
                .addStorageBuffer(3, multiMeshBuffer, VK_SHADER_STAGE_VERTEX_BIT)
                .addStorageBuffer(4, multiMeshParamsBuffer, VK_SHADER_STAGE_VERTEX_BIT)
                .addStorageBuffer(5, mmStaticDrawDataBuffer, VK_SHADER_STAGE_VERTEX_BIT)
                .addStorageBuffer(6, pageTableBuffer, VK_SHADER_STAGE_VERTEX_BIT)
                .addStorageBuffer(7, mmVisibleInstancesBuffer, VK_SHADER_STAGE_VERTEX_BIT)
                .addPushConstantRange(VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(glm::uvec4))
                .build();

            mmDynamicRasterDescrSet
                .addUniformBuffer(0, configBuffer, VK_SHADER_STAGE_VERTEX_BIT)
                .addStorageBuffer(1, projectionBuffer, VK_SHADER_STAGE_VERTEX_BIT)
                .addStorageBuffer(2, transformRef->getTransformBuffer(), VK_SHADER_STAGE_VERTEX_BIT)
                .addStorageBuffer(3, multiMeshBuffer, VK_SHADER_STAGE_VERTEX_BIT)
                .addStorageBuffer(4, multiMeshParamsBuffer, VK_SHADER_STAGE_VERTEX_BIT)
                .addStorageBuffer(5, mmDynamicDrawDataBuffer, VK_SHADER_STAGE_VERTEX_BIT)
                .addStorageBuffer(6, pageTableBuffer, VK_SHADER_STAGE_VERTEX_BIT)
                .addStorageBuffer(7, mmVisibleInstancesBuffer, VK_SHADER_STAGE_VERTEX_BIT)
                .addPushConstantRange(VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(glm::uvec4))
                .build();

            // Slot 0 = standard rigid Full256 MultiMesh VSM pipeline (backface culled)
            multiMeshVsmPipeKeys.clear();
            multiMeshVsmPipeKeys.push_back({"shader/vsm_multimesh_standard.vert.spv", VK_CULL_MODE_BACK_BIT});
            multiMeshRasterPipes[0].create(
                mmStaticRasterDescrSet.getVkPipelineLayout(),
                true/*depthVertexMode*/,
                makeBaseVsmRasterConfig("shader/vsm_multimesh_standard.vert.spv", VK_CULL_MODE_BACK_BIT));
            multiMeshRasterPipeCount = 1u;

            multiMeshBuffersBound = true;
        }

        void VirtualShadowPackage::registerMeshVsmPipeline(
            uint32_t meshPipeId,
            const std::string& vsmVertexShader,
            VkCullModeFlags cullMode)
        {
            if (!config.enabled() || !meshBufferBound || meshPipeId >= meshPipeToVsmSlot.size()) return;
            const std::string shader = vsmVertexShader.empty() ? "shader/vsm_mesh_standard.vert.spv" : vsmVertexShader;
            const VkCullModeFlags resolvedCull = (cullMode == VK_CULL_MODE_FLAG_BITS_MAX_ENUM) ? VK_CULL_MODE_BACK_BIT : cullMode;

            for (uint32_t slot = 0u; slot < meshRasterPipeCount; ++slot) {
                if (meshVsmPipeKeys[slot].vertexShader == shader && meshVsmPipeKeys[slot].cullMode == resolvedCull) {
                    meshPipeToVsmSlot[meshPipeId] = slot;
                    return;
                }
            }
            LU_ASSERT(meshRasterPipeCount < VSM_MAX_PIPE_SLOTS,
                "VirtualShadowPackage", "registerMeshVsmPipeline", "Exceeded VSM_MAX_PIPE_SLOTS custom Mesh VSM pipelines.");
            const uint32_t newSlot = meshRasterPipeCount++;
            meshVsmPipeKeys.push_back({shader, resolvedCull});
            meshRasterPipes[newSlot].create(
                staticMeshRasterDescrSet.getVkPipelineLayout(),
                true/*depthVertexMode*/,
                makeBaseVsmRasterConfig(shader, resolvedCull));
            meshPipeToVsmSlot[meshPipeId] = newSlot;
        }

        void VirtualShadowPackage::unregisterMeshVsmPipeline(uint32_t meshPipeId) {
            if (meshPipeId < meshPipeToVsmSlot.size()) {
                meshPipeToVsmSlot[meshPipeId] = 0u;
            }
        }

        void VirtualShadowPackage::registerSkeletonVsmPipeline(
            uint32_t skeletonPipeId,
            const std::string& vsmVertexShader,
            VkCullModeFlags cullMode)
        {
            if (!config.enabled() || !skeletonBuffersBound || skeletonPipeId >= skeletonPipeToVsmSlot.size()) return;
            const std::string shader = vsmVertexShader.empty() ? "shader/vsm_skeleton_standard.vert.spv" : vsmVertexShader;
            const VkCullModeFlags resolvedCull = (cullMode == VK_CULL_MODE_FLAG_BITS_MAX_ENUM) ? VK_CULL_MODE_BACK_BIT : cullMode;

            for (uint32_t slot = 0u; slot < skeletonRasterPipeCount; ++slot) {
                if (skeletonVsmPipeKeys[slot].vertexShader == shader && skeletonVsmPipeKeys[slot].cullMode == resolvedCull) {
                    skeletonPipeToVsmSlot[skeletonPipeId] = slot;
                    return;
                }
            }
            LU_ASSERT(skeletonRasterPipeCount < VSM_MAX_PIPE_SLOTS,
                "VirtualShadowPackage", "registerSkeletonVsmPipeline", "Exceeded VSM_MAX_PIPE_SLOTS custom Skeleton VSM pipelines.");
            const uint32_t newSlot = skeletonRasterPipeCount++;
            skeletonVsmPipeKeys.push_back({shader, resolvedCull});
            skeletonRasterPipes[newSlot].create(
                skeletonRasterDescrSet.getVkPipelineLayout(),
                true/*depthVertexMode*/,
                makeBaseVsmRasterConfig(shader, resolvedCull));
            skeletonPipeToVsmSlot[skeletonPipeId] = newSlot;
        }

        void VirtualShadowPackage::unregisterSkeletonVsmPipeline(uint32_t skeletonPipeId) {
            if (skeletonPipeId < skeletonPipeToVsmSlot.size()) {
                skeletonPipeToVsmSlot[skeletonPipeId] = 0u;
            }
        }

        void VirtualShadowPackage::registerMultiMeshVsmPipeline(
            uint32_t multiMeshPipeId,
            const std::string& vsmVertexShader,
            VkCullModeFlags cullMode)
        {
            if (!config.enabled() || !multiMeshBuffersBound || multiMeshPipeId >= multiMeshPipeToVsmSlot.size()) return;
            const std::string shader = vsmVertexShader.empty() ? "shader/vsm_multimesh_standard.vert.spv" : vsmVertexShader;
            const VkCullModeFlags resolvedCull = (cullMode == VK_CULL_MODE_FLAG_BITS_MAX_ENUM) ? VK_CULL_MODE_BACK_BIT : cullMode;

            for (uint32_t slot = 0u; slot < multiMeshRasterPipeCount; ++slot) {
                if (multiMeshVsmPipeKeys[slot].vertexShader == shader && multiMeshVsmPipeKeys[slot].cullMode == resolvedCull) {
                    multiMeshPipeToVsmSlot[multiMeshPipeId] = slot;
                    return;
                }
            }
            LU_ASSERT(multiMeshRasterPipeCount < VSM_MAX_PIPE_SLOTS,
                "VirtualShadowPackage", "registerMultiMeshVsmPipeline", "Exceeded VSM_MAX_PIPE_SLOTS custom MultiMesh VSM pipelines.");
            const uint32_t newSlot = multiMeshRasterPipeCount++;
            multiMeshVsmPipeKeys.push_back({shader, resolvedCull});
            multiMeshRasterPipes[newSlot].create(
                mmStaticRasterDescrSet.getVkPipelineLayout(),
                true/*depthVertexMode*/,
                makeBaseVsmRasterConfig(shader, resolvedCull));
            multiMeshPipeToVsmSlot[multiMeshPipeId] = newSlot;
        }

        void VirtualShadowPackage::unregisterMultiMeshVsmPipeline(uint32_t multiMeshPipeId) {
            if (multiMeshPipeId < multiMeshPipeToVsmSlot.size()) {
                multiMeshPipeToVsmSlot[multiMeshPipeId] = 0u;
            }
        }

        std::pair<uint32_t, uint32_t> VirtualShadowPackage::registerOrUpdateLight(
            flecs::entity_t entity,
            const Component::Light& light,
            const Component::ShadowSettings& settings)
        {
            if (!config.enabled() || !light.castShadows) {
                unregisterLight(entity);
                return {0xFFFFFFFFu, 0u};
            }

            uint32_t neededMaps = 1u;
            if (light.type == LightType::Directional) {
                neededMaps = VSM_DIR_CLIPMAP_LEVELS; // 6 toroidal clipmap levels
            } else if (light.type == LightType::Point) {
                neededMaps = 6u; // 6 virtual cubemap faces
            }

            auto it = shadowLights.find(entity);
            if (it != shadowLights.end()) {
                if (it->second.mapCount == neededMaps) {
                    it->second.light = light;
                    it->second.settings = settings;
                    return {it->second.baseVsmId, it->second.mapCount};
                }
                // Light type changed -> reallocate contiguous range
                freeVsmRange(it->second.baseVsmId, it->second.mapCount);
                shadowLights.erase(it);
            }

            const uint32_t baseVsmId = allocateVsmRange(neededMaps);
            if (baseVsmId == 0xFFFFFFFFu) {
                return {0xFFFFFFFFu, 0u};
            }

            ShadowLightRecord rec{};
            rec.entity = entity;
            rec.baseVsmId = baseVsmId;
            rec.mapCount = neededMaps;
            rec.light = light;
            rec.settings = settings;
            shadowLights[entity] = rec;
            return {baseVsmId, neededMaps};
        }

        void VirtualShadowPackage::unregisterLight(flecs::entity_t entity) {
            auto it = shadowLights.find(entity);
            if (it == shadowLights.end()) return;
            freeVsmRange(it->second.baseVsmId, it->second.mapCount);
            shadowLights.erase(it);
        }

        void VirtualShadowPackage::pushStaticInvalidation(const glm::vec3& center, float radius) {
            if (!config.enabled()) return;
            if (pendingInvalidations.size() < VSM_MAX_INVALIDATION_BOUNDS) {
                pendingInvalidations.push_back(VsmInvalidationSphere{glm::vec4(center, std::max(0.1f, radius))});
            } else {
                pendingInvalidateAll = true;
            }
        }

        void VirtualShadowPackage::invalidateAllStaticPages() {
            if (!config.enabled()) return;
            pendingInvalidateAll = true;
        }

        glm::mat4 VirtualShadowPackage::makeReverseZOrtho(float halfExtent, float nearPlane, float farPlane) {
            glm::mat4 m(0.0f);
            m[0][0] = 1.0f / halfExtent;
            m[1][1] = -1.0f / halfExtent; // Vulkan Y-down
            const float invRange = 1.0f / (farPlane - nearPlane);
            m[2][2] = invRange;
            m[3][2] = farPlane * invRange;
            m[3][3] = 1.0f;
            return m;
        }

        glm::mat4 VirtualShadowPackage::makeReverseZPerspective(float fovY, float aspect, float nearPlane, float farPlane) {
            const float f = 1.0f / std::tan(fovY * 0.5f);
            const float invRange = 1.0f / (farPlane - nearPlane);
            glm::mat4 m(0.0f);
            m[0][0] = f / aspect;
            m[1][1] = -f; // Vulkan Y-down
            m[2][2] = nearPlane * invRange;
            m[2][3] = -1.0f;
            m[3][2] = (farPlane * nearPlane) * invRange;
            return m;
        }

        void VirtualShadowPackage::extractFrustumPlanes(const glm::mat4& vp, glm::vec4 outPlanes[6]) {
            const glm::vec4 r0(vp[0][0], vp[1][0], vp[2][0], vp[3][0]);
            const glm::vec4 r1(vp[0][1], vp[1][1], vp[2][1], vp[3][1]);
            const glm::vec4 r2(vp[0][2], vp[1][2], vp[2][2], vp[3][2]);
            const glm::vec4 r3(vp[0][3], vp[1][3], vp[2][3], vp[3][3]);

            outPlanes[0] = r3 + r0; // Left:   x >= -w
            outPlanes[1] = r3 - r0; // Right:  x <=  w
            outPlanes[2] = r3 + r1; // Bottom: y >= -w
            outPlanes[3] = r3 - r1; // Top:    y <=  w
            outPlanes[4] = r2;      // Far (reverse-Z):  z >= 0
            outPlanes[5] = r3 - r2; // Near (reverse-Z): z <= w

            for (int i = 0; i < 6; ++i) {
                const float len = glm::length(glm::vec3(outPlanes[i]));
                if (len > 1e-6f) outPlanes[i] /= len;
            }
        }

        void VirtualShadowPackage::prepareFrame(
            uint32_t frameIndex,
            const CameraPackage& camera,
            const LightPackage& lights,
            const TransformPackage& transforms)
        {
            if (!config.enabled()) return;

            ++frameCounter;

            // Phase 12: Zero-stall telemetry readback from the previous use of this frameIndex slot
            if (telemetrySubmitted[frameIndex]) {
                const VsmCountersGpu* c = reinterpret_cast<const VsmCountersGpu*>(telemetryReadback[frameIndex].pMemory);
                VsmStats s{};
                s.activeVsmCount = activeVsmUpperBound;
                s.staticPagesCapacity = config.totalStaticPages();
                s.staticPagesFree = c->freeStaticCount;
                s.staticPagesCleared = c->clearTileCmd.instanceCount;
                s.dynamicPagesCapacity = config.totalDynamicPages();
                s.dynamicPagesUsed = std::min(c->dynamicAllocCount, s.dynamicPagesCapacity);
                for (uint32_t slot = 0u; slot < VSM_MAX_PIPE_SLOTS; ++slot) {
                    s.staticDraws += c->staticDrawCount[slot];
                    s.dynamicDraws += c->dynamicDrawCount[slot];
                    s.skeletonDraws += c->skeletonDrawCount[slot];
                    s.multiMeshStaticDraws += c->mmStaticDrawCount[slot];
                    s.multiMeshDynamicDraws += c->mmDynamicDrawCount[slot];
                }
                std::lock_guard<std::mutex> lock(gVsmStatsMutex);
                gLatestVsmStats = s;
            }

            const Camera& cam = camera.getLatestCamera();
            const glm::mat4 invCamVP = (std::abs(glm::determinant(cam.viewProjection)) > 1e-12f)
                ? glm::inverse(cam.viewProjection)
                : glm::mat4(1.0f);

            const uint32_t dim = config.virtualPagesDim;
            const uint32_t pagesPerMap = dim * dim;

            std::vector<VsmProjectionData> projections(config.maxVirtualMaps);
            uint32_t maxActiveVsm = 0u;

            const auto& cpuLights = lights.getLights();
            const auto& cpuEntities = lights.getLightEntities();

            for (size_t lightIdx = 0; lightIdx < cpuLights.size(); ++lightIdx) {
                const Light& gpuLight = cpuLights[lightIdx];
                if (gpuLight.vsmId == 0xFFFFFFFFu || gpuLight.vsmId >= config.maxVirtualMaps) {
                    continue;
                }

                auto recIt = shadowLights.find(cpuEntities[lightIdx]);
                if (recIt == shadowLights.end()) continue;
                ShadowLightRecord& rec = recIt->second;

                const Transform& lt = transforms.getTransformById(gpuLight.transformId);
                const glm::vec3 lightPos = glm::vec3(lt.position);
                glm::vec3 lightDir = glm::vec3(lt.model * glm::vec4(0.0f, 0.0f, -1.0f, 0.0f));
                const float dirLen = glm::length(lightDir);
                lightDir = (dirLen > 1e-5f) ? (lightDir / dirLen) : glm::vec3(0.0f, -1.0f, 0.0f);

                const glm::vec3 up = (std::abs(lightDir.y) > 0.99f)
                    ? glm::vec3(0.0f, 0.0f, 1.0f)
                    : glm::vec3(0.0f, 1.0f, 0.0f);

                if (gpuLight.type == static_cast<uint32_t>(LightType::Directional)) {
                    // Phase 7: 6-level toroidal Directional Clipmaps (12m, 24m, 48m, 96m, 192m, 384m)
                    const glm::mat4 baseView = glm::lookAtRH(glm::vec3(0.0f), lightDir, up);
                    const glm::mat4 invBaseView = glm::inverse(baseView);
                    const glm::vec3 camLS = glm::vec3(baseView * glm::vec4(glm::vec3(cam.camPos), 1.0f));

                    constexpr float zSnapStep = 128.0f;
                    const float snappedZ = std::floor(camLS.z / zSnapStep) * zSnapStep;

                    const bool dirOrZChanged = !rec.hasPrevDirState ||
                        glm::length(lightDir - rec.prevLightDir) > 1e-5f ||
                        std::abs(snappedZ - rec.prevZSnap) > 1e-3f;
                    if (dirOrZChanged || !rec.settings.staticCacheEnabled || pendingInvalidateAll) {
                        rec.prevLightDir = lightDir;
                        rec.prevZSnap = snappedZ;
                        rec.hasPrevDirState = true;
                    }

                    for (uint32_t level = 0u; level < rec.mapCount; ++level) {
                        const uint32_t vsmId = rec.baseVsmId + level;
                        if (vsmId >= config.maxVirtualMaps) break;

                        const float worldSpan = 12.0f * static_cast<float>(1u << level); // 12m .. 384m
                        const float halfExtent = worldSpan * 0.5f;
                        const float halfDepth = std::max(256.0f, worldSpan * 0.75f);
                        const float pageWorldSize = worldSpan / static_cast<float>(dim);
                        const float texelWorldSize = worldSpan / static_cast<float>(dim * VSM_PAGE_SIZE);

                        const glm::ivec2 currOrigin(
                            static_cast<int32_t>(std::floor(camLS.x / pageWorldSize)),
                            static_cast<int32_t>(std::floor(camLS.y / pageWorldSize)));

                        const glm::vec3 snappedLS(
                            static_cast<float>(currOrigin.x) * pageWorldSize,
                            static_cast<float>(currOrigin.y) * pageWorldSize,
                            snappedZ);
                        const glm::vec3 snappedWorldCenter = glm::vec3(invBaseView * glm::vec4(snappedLS, 1.0f));

                        VsmProjectionData p{};
                        p.view = glm::lookAtRH(snappedWorldCenter - lightDir * halfDepth, snappedWorldCenter, up);
                        p.proj = makeReverseZOrtho(halfExtent, 0.0f, halfDepth * 2.0f);
                        p.viewProj = p.proj * p.view;
                        extractFrustumPlanes(p.viewProj, p.frustumPlanes);

                        glm::ivec2 delta(0, 0);
                        bool fullInvalidate = dirOrZChanged || !rec.hasPrevState[level] ||
                            !rec.settings.staticCacheEnabled || pendingInvalidateAll;
                        if (!fullInvalidate) {
                            delta = currOrigin - rec.prevPageOrigin[level];
                            if (std::abs(delta.x) >= static_cast<int32_t>(dim) ||
                                std::abs(delta.y) >= static_cast<int32_t>(dim)) {
                                fullInvalidate = true;
                            }
                        }
                        rec.prevPageOrigin[level] = currOrigin;
                        rec.prevViewProj[level] = p.viewProj;
                        rec.hasPrevState[level] = true;

                        uint32_t mapFlags = 4u; // BIT2 = toroidal scroll enabled
                        if (fullInvalidate) mapFlags |= 1u;
                        if (!rec.settings.staticCacheEnabled) mapFlags |= 2u;

                        p.meta = glm::uvec4(
                            static_cast<uint32_t>(lightIdx),
                            gpuLight.type,
                            vsmId * pagesPerMap,
                            vsmId * VSM_HZB_STRIDE);
                        // Note: makeReverseZOrtho flips Y (m[1][1] < 0), so +currOrigin.y shifts vPage.y by +1.
                        // Negating Y in scrollOffset/scrollDelta makes (vPage + scrollOffset) world-invariant in both X and Y!
                        p.pageOffsetFlags = glm::ivec4(currOrigin.x, -currOrigin.y, static_cast<int32_t>(dim), static_cast<int32_t>(mapFlags));
                        p.scrollDelta = glm::ivec4(delta.x, -delta.y, static_cast<int32_t>(level), 0);
                        p.shadowParams = glm::vec4(
                            rec.settings.sourceRadius,
                            rec.settings.normalBias,
                            rec.settings.depthBias,
                            texelWorldSize);
                        // For directional clipmaps, lightPosAndMaxDist.xyz stores camPos (used for circular foliage shadow fade)
                        p.lightPosAndMaxDist = glm::vec4(glm::vec3(cam.camPos), rec.settings.maxShadowDistance);

                        projections[vsmId] = p;
                        maxActiveVsm = std::max(maxActiveVsm, vsmId + 1u);
                    }
                } else if (gpuLight.type == static_cast<uint32_t>(LightType::Spot)) {
                    // Phase 8.1: Perspective SpotLight VSM
                    const uint32_t vsmId = rec.baseVsmId;
                    const float radius = std::max(0.5f, rec.light.radius);
                    const float outerCone = std::clamp(rec.light.outerCutoff, 0.05f, 1.45f);
                    const float nearPlane = std::max(0.05f, radius * 0.005f);
                    const float texelWorldSize = (2.0f * radius * std::tan(outerCone)) / static_cast<float>(dim * VSM_PAGE_SIZE);

                    VsmProjectionData p{};
                    p.view = glm::lookAtRH(lightPos, lightPos + lightDir, up);
                    p.proj = makeReverseZPerspective(outerCone * 2.0f, 1.0f, nearPlane, radius);
                    p.viewProj = p.proj * p.view;
                    extractFrustumPlanes(p.viewProj, p.frustumPlanes);

                    bool projChanged = !rec.hasPrevState[0];
                    if (!projChanged) {
                        float maxDiff = 0.0f;
                        for (int c = 0; c < 4; ++c)
                            for (int r = 0; r < 4; ++r)
                                maxDiff = std::max(maxDiff, std::abs(p.viewProj[c][r] - rec.prevViewProj[0][c][r]));
                        projChanged = (maxDiff > 1e-7f);
                    }
                    if (projChanged || !rec.settings.staticCacheEnabled || pendingInvalidateAll) {
                        rec.prevViewProj[0] = p.viewProj;
                        rec.hasPrevState[0] = true;
                    }

                    uint32_t mapFlags = 0u;
                    if (projChanged || !rec.settings.staticCacheEnabled || pendingInvalidateAll) mapFlags |= 1u;
                    if (!rec.settings.staticCacheEnabled) mapFlags |= 2u;

                    p.meta = glm::uvec4(
                        static_cast<uint32_t>(lightIdx),
                        gpuLight.type,
                        vsmId * pagesPerMap,
                        vsmId * VSM_HZB_STRIDE);
                    p.pageOffsetFlags = glm::ivec4(0, 0, static_cast<int32_t>(dim), static_cast<int32_t>(mapFlags));
                    p.scrollDelta = glm::ivec4(0, 0, 0, 0);
                    p.shadowParams = glm::vec4(
                        rec.settings.sourceRadius,
                        rec.settings.normalBias,
                        rec.settings.depthBias,
                        texelWorldSize);
                    p.lightPosAndMaxDist = glm::vec4(lightPos, rec.settings.maxShadowDistance);

                    projections[vsmId] = p;
                    maxActiveVsm = std::max(maxActiveVsm, vsmId + 1u);
                } else if (gpuLight.type == static_cast<uint32_t>(LightType::Point)) {
                    // Phase 8.2: 6-Face Virtual Cubemap PointLight VSM
                    const float radius = std::max(0.5f, rec.light.radius);
                    const float nearPlane = std::max(0.05f, radius * 0.005f);
                    // 92 deg FOV gives a 1 deg guard band across cubemap seams for clean PCF filtering
                    const float faceFov = glm::radians(92.0f);
                    const float texelWorldSize = (2.0f * radius) / static_cast<float>(dim * VSM_PAGE_SIZE);
                    const glm::mat4 faceProj = makeReverseZPerspective(faceFov, 1.0f, nearPlane, radius);

                    for (uint32_t face = 0u; face < 6u; ++face) {
                        const uint32_t vsmId = rec.baseVsmId + face;
                        if (vsmId >= config.maxVirtualMaps) break;

                        VsmProjectionData p{};
                        p.view = glm::lookAtRH(lightPos, lightPos + kCubeFaceDirs[face], kCubeFaceUps[face]);
                        p.proj = faceProj;
                        p.viewProj = p.proj * p.view;
                        extractFrustumPlanes(p.viewProj, p.frustumPlanes);

                        bool projChanged = !rec.hasPrevState[face];
                        if (!projChanged) {
                            float maxDiff = 0.0f;
                            for (int c = 0; c < 4; ++c)
                                for (int r = 0; r < 4; ++r)
                                    maxDiff = std::max(maxDiff, std::abs(p.viewProj[c][r] - rec.prevViewProj[face][c][r]));
                            projChanged = (maxDiff > 1e-7f);
                        }
                        if (projChanged || !rec.settings.staticCacheEnabled || pendingInvalidateAll) {
                            rec.prevViewProj[face] = p.viewProj;
                            rec.hasPrevState[face] = true;
                        }

                        uint32_t mapFlags = 0u;
                        if (projChanged || !rec.settings.staticCacheEnabled || pendingInvalidateAll) mapFlags |= 1u;
                        if (!rec.settings.staticCacheEnabled) mapFlags |= 2u;

                        p.meta = glm::uvec4(
                            static_cast<uint32_t>(lightIdx),
                            gpuLight.type,
                            vsmId * pagesPerMap,
                            vsmId * VSM_HZB_STRIDE);
                        p.pageOffsetFlags = glm::ivec4(0, 0, static_cast<int32_t>(dim), static_cast<int32_t>(mapFlags));
                        p.scrollDelta = glm::ivec4(0, 0, static_cast<int32_t>(face), 0);
                        p.shadowParams = glm::vec4(
                            rec.settings.sourceRadius,
                            rec.settings.normalBias,
                            rec.settings.depthBias,
                            texelWorldSize);
                        p.lightPosAndMaxDist = glm::vec4(lightPos, rec.settings.maxShadowDistance);

                        projections[vsmId] = p;
                        maxActiveVsm = std::max(maxActiveVsm, vsmId + 1u);
                    }
                }
            }

            VsmConfigGpu cfgGpu{};
            cfgGpu.invCameraViewProj = invCamVP;
            cfgGpu.enabled = (maxActiveVsm > 0u) ? 1u : 0u;
            cfgGpu.activeVsmCount = maxActiveVsm;
            cfgGpu.virtualPagesDim = dim;
            cfgGpu.pageSize = VSM_PAGE_SIZE;
            cfgGpu.staticPoolPagesX = config.staticPoolPagesX;
            cfgGpu.staticPoolPagesY = config.staticPoolPagesY;
            cfgGpu.dynamicPoolPagesX = config.dynamicPoolPagesX;
            cfgGpu.dynamicPoolPagesY = config.dynamicPoolPagesY;
            cfgGpu.frameNumber = frameCounter;
            cfgGpu.invalidationCount = static_cast<uint32_t>(pendingInvalidations.size());
            const int32_t filterOverride = GetVsmFilterModeOverride();
            if (filterOverride >= 0 && filterOverride <= 2) {
                cfgGpu.filterMode = static_cast<uint32_t>(filterOverride);
            } else {
                cfgGpu.filterMode = (config.preset == VsmQualityPreset::High || config.preset == VsmQualityPreset::Ultra) ? 2u : 1u;
            }
            cfgGpu.time = Time::time;

            configBuffer.clearCpu(frameIndex);
            configBuffer.push_back(frameIndex, cfgGpu);

            projectionBuffer.clearCpu(frameIndex);
            if (maxActiveVsm > 0u) {
                for (uint32_t i = 0; i < maxActiveVsm; ++i) {
                    projectionBuffer.push_back(frameIndex, projections[i]);
                }
            } else {
                projectionBuffer.push_back(frameIndex, VsmProjectionData{});
            }

            invalidationBuffer.clearCpu(frameIndex);
            if (!pendingInvalidations.empty()) {
                invalidationBuffer.push_range_back(frameIndex, pendingInvalidations);
            } else {
                invalidationBuffer.push_back(frameIndex, VsmInvalidationSphere{});
            }

            meshPipeMapBuffer.clearCpu(frameIndex);
            meshPipeMapBuffer.push_range_back(frameIndex, meshPipeToVsmSlot);
            skeletonPipeMapBuffer.clearCpu(frameIndex);
            skeletonPipeMapBuffer.push_range_back(frameIndex, skeletonPipeToVsmSlot);
            multiMeshPipeMapBuffer.clearCpu(frameIndex);
            multiMeshPipeMapBuffer.push_range_back(frameIndex, multiMeshPipeToVsmSlot);

            pendingInvalidations.clear();
            pendingInvalidateAll = false;
        }

        void VirtualShadowPackage::copy(uint32_t frameIndex, const Command& cmd) {
            if (!config.enabled()) return;
            configBuffer.copyToGpu(frameIndex, cmd);
            projectionBuffer.copyToGpu(frameIndex, cmd);
            invalidationBuffer.copyToGpu(frameIndex, cmd);
            meshPipeMapBuffer.copyToGpu(frameIndex, cmd);
            skeletonPipeMapBuffer.copyToGpu(frameIndex, cmd);
            multiMeshPipeMapBuffer.copyToGpu(frameIndex, cmd);
        }

        void VirtualShadowPackage::execute(
            uint32_t frameIndex,
            const GeometryPackage<Vertex::Mesh>& meshGeometry,
            uint32_t meshBufferSize,
            const GeometryPackage<Vertex::Skeleton>& skeletonGeometry,
            uint32_t skeletonMeshBufferSize,
            uint32_t multiMeshBufferSize,
            const Command& cmd)
        {
            if (!config.enabled() || !meshBufferBound || shadowLights.empty()) {
                return;
            }

            const uint32_t activeVsmCount = std::min(activeVsmUpperBound, config.maxVirtualMaps);
            if (activeVsmCount == 0u) return;

            const uint32_t dim = config.virtualPagesDim;
            const uint32_t totalVirtualPages = activeVsmCount * dim * dim;
            const uint32_t totalStaticPages = config.totalStaticPages();
            VkCommandBuffer cb = cmd.vkCommandBuffer;

            // 0. Explicitly detach page-table entries for any freed/evicted VSM ranges (prevents physical page aliasing)
            if (!pendingFreedVsmRanges.empty()) {
                const VkDeviceSize pagesPerMapBytes = static_cast<VkDeviceSize>(dim) * dim * sizeof(glm::uvec2);
                for (const auto& [base, count] : pendingFreedVsmRanges) {
                    const VkDeviceSize offset = static_cast<VkDeviceSize>(base) * pagesPerMapBytes;
                    const VkDeviceSize size   = static_cast<VkDeviceSize>(count) * pagesPerMapBytes;
                    vkCmdFillBuffer(cb, pageTableBuffer.getVkBuffer(0), offset, size, VSM_INVALID_PHYS_PAGE);
                }
                pendingFreedVsmRanges.clear();
                recordMemoryBarrier(cb,
                    VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                    VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
            }

            // 1. Invalidate dirty static pages (incl. toroidal clipmap edge strips) & clear per-frame flags
            vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, invalidatePipe.getVkPipeline());
            vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE,
                invalidateDescrSet.getVkPipelineLayout(), 0, 1,
                &invalidateDescrSet.getVkDescriptorSet(frameIndex), 0, nullptr);
            vkCmdDispatch(cb, (totalVirtualPages + 63u) / 64u, 1u, 1u);

            recordMemoryBarrier(cb,
                VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);

            // 2. Tile-aware screen-space page marking (Clipmaps, Spot, 6-Face Point Cubemaps)
            vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, markPagesPipe.getVkPipeline());
            vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE,
                markPagesDescrSet.getVkPipelineLayout(), 0, 1,
                &markPagesDescrSet.getVkDescriptorSet(frameIndex), 0, nullptr);
            vkCmdDispatch(cb,
                (vkExtent2D.width + TILE_WIDTH - 1u) / TILE_WIDTH,
                (vkExtent2D.height + TILE_HEIGHT - 1u) / TILE_HEIGHT,
                1u);

            VsmCountersGpu zeroCounters{};
            vkCmdUpdateBuffer(cb, countersBuffer.getVkBuffer(0), 0, sizeof(VsmCountersGpu), &zeroCounters);

            recordMemoryBarrier(cb,
                VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT,
                VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT,
                VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);

            // 3. Physical page pool LRU management
            vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, pageManagePipe.getVkPipeline());
            vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE,
                pageManageDescrSet.getVkPipelineLayout(), 0, 1,
                &pageManageDescrSet.getVkDescriptorSet(frameIndex), 0, nullptr);
            vkCmdDispatch(cb, (totalStaticPages + 63u) / 64u, 1u, 1u);

            recordMemoryBarrier(cb,
                VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);

            // 4. Allocate static physical pages for misses
            vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, allocPagesPipe.getVkPipeline());
            vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE,
                allocPagesDescrSet.getVkPipelineLayout(), 0, 1,
                &allocPagesDescrSet.getVkDescriptorSet(frameIndex), 0, nullptr);
            vkCmdDispatch(cb, (totalVirtualPages + 63u) / 64u, 1u, 1u);

            recordMemoryBarrier(cb,
                VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);

            // 5. Build Page-Table HZB (reads toroidally -> contiguous virtual HZB)
            vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, buildHzbPipe.getVkPipeline());
            vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE,
                buildHzbDescrSet.getVkPipelineLayout(), 0, 1,
                &buildHzbDescrSet.getVkDescriptorSet(frameIndex), 0, nullptr);
            vkCmdDispatch(cb, activeVsmCount, 1u, 1u);

            recordMemoryBarrier(cb,
                VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);

            // 6A. GPU-driven shadow culling for MeshPackage (Static & Dynamic)
            if (meshBufferSize > 0u) {
                vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, cullMeshPipe.getVkPipeline());
                vkCmdPushConstants(cb, cullMeshDescrSet.getVkPipelineLayout(),
                    VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(uint32_t), &meshBufferSize);
                vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE,
                    cullMeshDescrSet.getVkPipelineLayout(), 0, 1,
                    &cullMeshDescrSet.getVkDescriptorSet(frameIndex), 0, nullptr);
                vkCmdDispatch(cb, (meshBufferSize + 63u) / 64u, 1u, 1u);
            }

            // 6B. Phase 9.1: GPU-driven shadow culling for SkeletonPackage (always Dynamic overlay)
            if (skeletonBuffersBound && skeletonMeshBufferSize > 0u) {
                vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, cullSkeletonPipe.getVkPipeline());
                vkCmdPushConstants(cb, cullSkeletonDescrSet.getVkPipelineLayout(),
                    VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(uint32_t), &skeletonMeshBufferSize);
                vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE,
                    cullSkeletonDescrSet.getVkPipelineLayout(), 0, 1,
                    &cullSkeletonDescrSet.getVkDescriptorSet(frameIndex), 0, nullptr);
                vkCmdDispatch(cb, (skeletonMeshBufferSize + 63u) / 64u, 1u, 1u);
            }

            // 6C. Phase 10.1: GPU-driven shadow culling for MultiMeshPackage (Static props + Dynamic/Foliage)
            if (multiMeshBuffersBound && multiMeshBufferSize > 0u) {
                vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, cullMultiMeshPipe.getVkPipeline());
                vkCmdPushConstants(cb, cullMultiMeshDescrSet.getVkPipelineLayout(),
                    VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(uint32_t), &multiMeshBufferSize);
                vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE,
                    cullMultiMeshDescrSet.getVkPipelineLayout(), 0, 1,
                    &cullMultiMeshDescrSet.getVkDescriptorSet(frameIndex), 0, nullptr);
                vkCmdDispatch(cb, (multiMeshBufferSize + 63u) / 64u, 1u, 1u);

                // Barrier before per-instance MultiMesh page compaction
                recordMemoryBarrier(cb,
                    VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                    VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT,
                    VK_ACCESS_SHADER_WRITE_BIT,
                    VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_INDIRECT_COMMAND_READ_BIT);

                // 6D. Per-instance VSM page compaction (1 workgroup per emitted (MultiMesh, page) draw)
                vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, compactMultiMeshPipe.getVkPipeline());
                vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE,
                    compactMultiMeshStaticDescrSet.getVkPipelineLayout(), 0, 1,
                    &compactMultiMeshStaticDescrSet.getVkDescriptorSet(frameIndex), 0, nullptr);
                for (uint32_t slot = 0u; slot < multiMeshRasterPipeCount; ++slot) {
                    const glm::uvec4 compactPush(slot * VSM_MAX_MULTIMESH_DRAWS_PER_SLOT, frameIndex & 1u, 0u, 0u);
                    vkCmdPushConstants(cb, compactMultiMeshStaticDescrSet.getVkPipelineLayout(),
                        VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(glm::uvec4), &compactPush);
                    const VkDeviceSize dispatchOffset =
                        offsetof(VsmCountersGpu, mmStaticCompactCmd) + slot * sizeof(VkDispatchIndirectCommand);
                    vkCmdDispatchIndirect(cb, countersBuffer.getVkBuffer(0), dispatchOffset);
                }

                vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE,
                    compactMultiMeshDynamicDescrSet.getVkPipelineLayout(), 0, 1,
                    &compactMultiMeshDynamicDescrSet.getVkDescriptorSet(frameIndex), 0, nullptr);
                for (uint32_t slot = 0u; slot < multiMeshRasterPipeCount; ++slot) {
                    const glm::uvec4 compactPush(slot * VSM_MAX_MULTIMESH_DRAWS_PER_SLOT, frameIndex & 1u, 0u, 0u);
                    vkCmdPushConstants(cb, compactMultiMeshDynamicDescrSet.getVkPipelineLayout(),
                        VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(glm::uvec4), &compactPush);
                    const VkDeviceSize dispatchOffset =
                        offsetof(VsmCountersGpu, mmDynamicCompactCmd) + slot * sizeof(VkDispatchIndirectCommand);
                    vkCmdDispatchIndirect(cb, countersBuffer.getVkBuffer(0), dispatchOffset);
                }
            }

            recordMemoryBarrier(cb,
                VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT | VK_PIPELINE_STAGE_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                VK_ACCESS_SHADER_WRITE_BIT,
                VK_ACCESS_INDIRECT_COMMAND_READ_BIT | VK_ACCESS_SHADER_READ_BIT);

            const VkBuffer vb = meshGeometry.getVertexBuffer();
            const VkBuffer ib = meshGeometry.getIndexBuffer();
            const VkDeviceSize vbOffset = 0;

            // 7. Static Physical Atlas Pass (Clear dirty static tiles + Raster static meshes)
            recordImageBarrier(cb, staticAtlas.vkImage,
                VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL,
                VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
                VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
                VK_ACCESS_SHADER_READ_BIT,
                VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT);

            {
                VkRenderingAttachmentInfo depthAtt{};
                depthAtt.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
                depthAtt.imageView = staticAtlas.vkImageView;
                depthAtt.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
                depthAtt.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
                depthAtt.storeOp = VK_ATTACHMENT_STORE_OP_STORE;

                VkRenderingInfo ri{};
                ri.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
                ri.renderArea.offset = {0, 0};
                ri.renderArea.extent = {staticAtlas.width, staticAtlas.height};
                ri.layerCount = 1;
                ri.pDepthAttachment = &depthAtt;
                vkCmdBeginRendering(cb, &ri);

                VkViewport vp{0.0f, 0.0f, static_cast<float>(staticAtlas.width), static_cast<float>(staticAtlas.height), 0.0f, 1.0f};
                VkRect2D sc{{0, 0}, {staticAtlas.width, staticAtlas.height}};
                vkCmdSetViewport(cb, 0, 1, &vp);
                vkCmdSetScissor(cb, 0, 1, &sc);

                vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, clearTilePipe.getVkPipeline());
                vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS,
                    clearTileDescrSet.getVkPipelineLayout(), 0, 1,
                    &clearTileDescrSet.getVkDescriptorSet(frameIndex), 0, nullptr);
                vkCmdDrawIndirect(cb, countersBuffer.getVkBuffer(0), offsetof(VsmCountersGpu, clearTileCmd), 1u, sizeof(VkDrawIndirectCommand));

                if (meshBufferSize > 0u) {
                    const glm::uvec4 staticPush(config.staticPoolPagesX, config.staticPoolPagesY, 0u, 0u);
                    vkCmdPushConstants(cb, staticMeshRasterDescrSet.getVkPipelineLayout(),
                        VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(glm::uvec4), &staticPush);
                    vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS,
                        staticMeshRasterDescrSet.getVkPipelineLayout(), 0, 1,
                        &staticMeshRasterDescrSet.getVkDescriptorSet(frameIndex), 0, nullptr);
                    vkCmdBindVertexBuffers(cb, 0, 1, &vb, &vbOffset);
                    vkCmdBindIndexBuffer(cb, ib, 0, VK_INDEX_TYPE_UINT32);
                    for (uint32_t slot = 0u; slot < meshRasterPipeCount; ++slot) {
                        const VkDeviceSize indirectOffset =
                            static_cast<VkDeviceSize>(slot) * VSM_MAX_MESH_DRAWS_PER_SLOT * sizeof(VkDrawIndexedIndirectCommand);
                        const VkDeviceSize countOffset =
                            offsetof(VsmCountersGpu, staticDrawCount) + slot * sizeof(uint32_t);
                        vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, meshRasterPipes[slot].getVkPipeline());
                        vkCmdDrawIndexedIndirectCount(
                            cb,
                            staticIndirectBuffer.getVkBuffer(0), indirectOffset,
                            countersBuffer.getVkBuffer(0), countOffset,
                            VSM_MAX_MESH_DRAWS_PER_SLOT,
                            sizeof(VkDrawIndexedIndirectCommand));
                    }
                }

                // Phase 10.2A: Static MultiMesh shadow rasterization (per VSM pipeline slot)
                if (multiMeshBuffersBound && multiMeshBufferSize > 0u) {
                    vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS,
                        mmStaticRasterDescrSet.getVkPipelineLayout(), 0, 1,
                        &mmStaticRasterDescrSet.getVkDescriptorSet(frameIndex), 0, nullptr);
                    vkCmdBindVertexBuffers(cb, 0, 1, &vb, &vbOffset);
                    vkCmdBindIndexBuffer(cb, ib, 0, VK_INDEX_TYPE_UINT32);
                    for (uint32_t slot = 0u; slot < multiMeshRasterPipeCount; ++slot) {
                        const uint32_t drawDataBase = slot * VSM_MAX_MULTIMESH_DRAWS_PER_SLOT;
                        const glm::uvec4 mmStaticPush(
                            config.staticPoolPagesX,
                            config.staticPoolPagesY,
                            (frameIndex & 1u) << 1,
                            drawDataBase);
                        const VkDeviceSize indirectOffset =
                            static_cast<VkDeviceSize>(drawDataBase) * sizeof(VkDrawIndexedIndirectCommand);
                        const VkDeviceSize countOffset =
                            offsetof(VsmCountersGpu, mmStaticDrawCount) + slot * sizeof(uint32_t);
                        vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, multiMeshRasterPipes[slot].getVkPipeline());
                        vkCmdPushConstants(cb, mmStaticRasterDescrSet.getVkPipelineLayout(),
                            VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(glm::uvec4), &mmStaticPush);
                        vkCmdDrawIndexedIndirectCount(
                            cb,
                            mmStaticIndirectBuffer.getVkBuffer(0), indirectOffset,
                            countersBuffer.getVkBuffer(0), countOffset,
                            VSM_MAX_MULTIMESH_DRAWS_PER_SLOT,
                            sizeof(VkDrawIndexedIndirectCommand));
                    }
                }

                vkCmdEndRendering(cb);
            }

            recordImageBarrier(cb, staticAtlas.vkImage,
                VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
                VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL,
                VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
                VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                VK_ACCESS_SHADER_READ_BIT);

            // 8. Dynamic Physical Atlas Pass (Copy Static->Dynamic + Dynamic Meshes + Skinned Skeletons)
            recordImageBarrier(cb, dynamicAtlas.vkImage,
                VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL,
                VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
                VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
                VK_ACCESS_SHADER_READ_BIT,
                VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT);

            {
                VkRenderingAttachmentInfo depthAtt{};
                depthAtt.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
                depthAtt.imageView = dynamicAtlas.vkImageView;
                depthAtt.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
                depthAtt.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
                depthAtt.storeOp = VK_ATTACHMENT_STORE_OP_STORE;

                VkRenderingInfo ri{};
                ri.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
                ri.renderArea.offset = {0, 0};
                ri.renderArea.extent = {dynamicAtlas.width, dynamicAtlas.height};
                ri.layerCount = 1;
                ri.pDepthAttachment = &depthAtt;
                vkCmdBeginRendering(cb, &ri);

                VkViewport vp{0.0f, 0.0f, static_cast<float>(dynamicAtlas.width), static_cast<float>(dynamicAtlas.height), 0.0f, 1.0f};
                VkRect2D sc{{0, 0}, {dynamicAtlas.width, dynamicAtlas.height}};
                vkCmdSetViewport(cb, 0, 1, &vp);
                vkCmdSetScissor(cb, 0, 1, &sc);

                vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, copyTilePipe.getVkPipeline());
                vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS,
                    copyTileDescrSet.getVkPipelineLayout(), 0, 1,
                    &copyTileDescrSet.getVkDescriptorSet(frameIndex), 0, nullptr);
                vkCmdDrawIndirect(cb, countersBuffer.getVkBuffer(0), offsetof(VsmCountersGpu, copyTileCmd), 1u, sizeof(VkDrawIndirectCommand));

                const glm::uvec4 dynPush(config.dynamicPoolPagesX, config.dynamicPoolPagesY, 1u, 0u);

                if (meshBufferSize > 0u) {
                    vkCmdPushConstants(cb, dynamicMeshRasterDescrSet.getVkPipelineLayout(),
                        VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(glm::uvec4), &dynPush);
                    vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS,
                        dynamicMeshRasterDescrSet.getVkPipelineLayout(), 0, 1,
                        &dynamicMeshRasterDescrSet.getVkDescriptorSet(frameIndex), 0, nullptr);
                    vkCmdBindVertexBuffers(cb, 0, 1, &vb, &vbOffset);
                    vkCmdBindIndexBuffer(cb, ib, 0, VK_INDEX_TYPE_UINT32);
                    for (uint32_t slot = 0u; slot < meshRasterPipeCount; ++slot) {
                        const VkDeviceSize indirectOffset =
                            static_cast<VkDeviceSize>(slot) * VSM_MAX_MESH_DRAWS_PER_SLOT * sizeof(VkDrawIndexedIndirectCommand);
                        const VkDeviceSize countOffset =
                            offsetof(VsmCountersGpu, dynamicDrawCount) + slot * sizeof(uint32_t);
                        vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, meshRasterPipes[slot].getVkPipeline());
                        vkCmdDrawIndexedIndirectCount(
                            cb,
                            dynamicIndirectBuffer.getVkBuffer(0), indirectOffset,
                            countersBuffer.getVkBuffer(0), countOffset,
                            VSM_MAX_MESH_DRAWS_PER_SLOT,
                            sizeof(VkDrawIndexedIndirectCommand));
                    }
                }

                // Phase 9.2: Skinned Skeleton shadow rasterization (per VSM pipeline slot)
                if (skeletonBuffersBound && skeletonMeshBufferSize > 0u) {
                    const VkBuffer skelVb = skeletonGeometry.getVertexBuffer();
                    const VkBuffer skelIb = skeletonGeometry.getIndexBuffer();
                    vkCmdPushConstants(cb, skeletonRasterDescrSet.getVkPipelineLayout(),
                        VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(glm::uvec4), &dynPush);
                    vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS,
                        skeletonRasterDescrSet.getVkPipelineLayout(), 0, 1,
                        &skeletonRasterDescrSet.getVkDescriptorSet(frameIndex), 0, nullptr);
                    vkCmdBindVertexBuffers(cb, 0, 1, &skelVb, &vbOffset);
                    vkCmdBindIndexBuffer(cb, skelIb, 0, VK_INDEX_TYPE_UINT32);
                    for (uint32_t slot = 0u; slot < skeletonRasterPipeCount; ++slot) {
                        const VkDeviceSize indirectOffset =
                            static_cast<VkDeviceSize>(slot) * VSM_MAX_SKELETON_DRAWS_PER_SLOT * sizeof(VkDrawIndexedIndirectCommand);
                        const VkDeviceSize countOffset =
                            offsetof(VsmCountersGpu, skeletonDrawCount) + slot * sizeof(uint32_t);
                        vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, skeletonRasterPipes[slot].getVkPipeline());
                        vkCmdDrawIndexedIndirectCount(
                            cb,
                            skeletonIndirectBuffer.getVkBuffer(0), indirectOffset,
                            countersBuffer.getVkBuffer(0), countOffset,
                            VSM_MAX_SKELETON_DRAWS_PER_SLOT,
                            sizeof(VkDrawIndexedIndirectCommand));
                    }
                }

                // Phase 10.2B: Dynamic / Foliage MultiMesh shadow rasterization (per VSM pipeline slot)
                if (multiMeshBuffersBound && multiMeshBufferSize > 0u) {
                    vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS,
                        mmDynamicRasterDescrSet.getVkPipelineLayout(), 0, 1,
                        &mmDynamicRasterDescrSet.getVkDescriptorSet(frameIndex), 0, nullptr);
                    vkCmdBindVertexBuffers(cb, 0, 1, &vb, &vbOffset);
                    vkCmdBindIndexBuffer(cb, ib, 0, VK_INDEX_TYPE_UINT32);
                    for (uint32_t slot = 0u; slot < multiMeshRasterPipeCount; ++slot) {
                        const uint32_t drawDataBase = slot * VSM_MAX_MULTIMESH_DRAWS_PER_SLOT;
                        const glm::uvec4 mmDynPush(
                            config.dynamicPoolPagesX,
                            config.dynamicPoolPagesY,
                            1u | ((frameIndex & 1u) << 1),
                            drawDataBase);
                        const VkDeviceSize indirectOffset =
                            static_cast<VkDeviceSize>(drawDataBase) * sizeof(VkDrawIndexedIndirectCommand);
                        const VkDeviceSize countOffset =
                            offsetof(VsmCountersGpu, mmDynamicDrawCount) + slot * sizeof(uint32_t);
                        vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, multiMeshRasterPipes[slot].getVkPipeline());
                        vkCmdPushConstants(cb, mmDynamicRasterDescrSet.getVkPipelineLayout(),
                            VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(glm::uvec4), &mmDynPush);
                        vkCmdDrawIndexedIndirectCount(
                            cb,
                            mmDynamicIndirectBuffer.getVkBuffer(0), indirectOffset,
                            countersBuffer.getVkBuffer(0), countOffset,
                            VSM_MAX_MULTIMESH_DRAWS_PER_SLOT,
                            sizeof(VkDrawIndexedIndirectCommand));
                    }
                }

                vkCmdEndRendering(cb);
            }

            recordImageBarrier(cb, dynamicAtlas.vkImage,
                VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
                VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL,
                VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
                VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                VK_ACCESS_SHADER_READ_BIT);

            // Phase 12: Async frame-delayed copy of GPU counters -> host-visible telemetry buffer (zero stall)
            recordMemoryBarrier(cb,
                VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                VK_PIPELINE_STAGE_TRANSFER_BIT,
                VK_ACCESS_SHADER_WRITE_BIT,
                VK_ACCESS_TRANSFER_READ_BIT);
            VkBufferCopy statsRegion{0, 0, sizeof(VsmCountersGpu)};
            vkCmdCopyBuffer(cb, countersBuffer.getVkBuffer(0), telemetryReadback[frameIndex].vkBuffer, 1, &statsRegion);
            telemetrySubmitted[frameIndex] = true;
        }

        void VirtualShadowPackage::drawDebugOverlay(uint32_t frameIndex, const Command& cmd) const {
            if (!config.enabled()) return;
            const uint32_t mode = static_cast<uint32_t>(GetVsmDebugMode());
            if (mode == 0u) return;

            vkCmdBindPipeline(cmd.vkCommandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, debugOverlayPipe.getVkPipeline());
            vkCmdPushConstants(cmd.vkCommandBuffer, debugOverlayDescrSet.getVkPipelineLayout(),
                VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(uint32_t), &mode);
            vkCmdBindDescriptorSets(cmd.vkCommandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
                debugOverlayDescrSet.getVkPipelineLayout(), 0, 1,
                &debugOverlayDescrSet.getVkDescriptorSet(frameIndex), 0, nullptr);
            vkCmdDraw(cmd.vkCommandBuffer, 3u, 1u, 0u, 0u);
        }

        void VirtualShadowPackage::onSwapchainRecreated() {
            if (!config.enabled()) return;
            markPagesDescrSet.updateDescriptorSetWrites();
            debugOverlayDescrSet.updateDescriptorSetWrites();
        }

        void VirtualShadowPackage::recordMemoryBarrier(
            VkCommandBuffer cmd,
            VkPipelineStageFlags srcStage,
            VkPipelineStageFlags dstStage,
            VkAccessFlags srcAccess,
            VkAccessFlags dstAccess)
        {
            VkMemoryBarrier b{};
            b.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
            b.srcAccessMask = srcAccess;
            b.dstAccessMask = dstAccess;
            vkCmdPipelineBarrier(cmd, srcStage, dstStage, 0, 1, &b, 0, nullptr, 0, nullptr);
        }

        void VirtualShadowPackage::recordImageBarrier(
            VkCommandBuffer cmd,
            VkImage image,
            VkImageLayout oldLayout,
            VkImageLayout newLayout,
            VkPipelineStageFlags srcStage,
            VkPipelineStageFlags dstStage,
            VkAccessFlags srcAccess,
            VkAccessFlags dstAccess)
        {
            VkImageMemoryBarrier b{};
            b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
            b.srcAccessMask = srcAccess;
            b.dstAccessMask = dstAccess;
            b.oldLayout = oldLayout;
            b.newLayout = newLayout;
            b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            b.image = image;
            b.subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1};
            vkCmdPipelineBarrier(cmd, srcStage, dstStage, 0, 0, nullptr, 0, nullptr, 1, &b);
        }

    } // namespace Core
} // namespace Lu
