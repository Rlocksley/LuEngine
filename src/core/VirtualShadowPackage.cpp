#include "VirtualShadowPackage.hpp"
#include "Device.hpp"
#include "PhysicalDevice.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace Lu {
    namespace Core {

        namespace {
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

            uint32_t safeDrawCount(const VsmConfig& cfg) {
                return cfg.enabled() ? VSM_MAX_DRAWS_PER_PASS : kMinBufElems;
            }
        } // namespace

        VirtualShadowPackage::VirtualShadowPackage(
            const VsmConfig& vsmConfig,
            const CameraPackage& camera,
            const LightPackage& lights,
            const TransformPackage& transforms,
            const GeometryPackage<Vertex::Mesh>& meshGeometry)
            : config(vsmConfig),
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
                  VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                  nullptr, 1u),
              staticIndirectBuffer(
                  safeDrawCount(vsmConfig),
                  VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT,
                  nullptr, 1u),
              staticDrawDataBuffer(
                  safeDrawCount(vsmConfig),
                  VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                  nullptr, 1u),
              dynamicIndirectBuffer(
                  safeDrawCount(vsmConfig),
                  VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT,
                  nullptr, 1u),
              dynamicDrawDataBuffer(
                  safeDrawCount(vsmConfig),
                  VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                  nullptr, 1u),
              transformRef(&transforms),
              meshGeometryRef(&meshGeometry)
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

            // Initialize page table: every uint32 = 0x0000FFFFu (staticPhysIdx=0xFFFF, flags=0, dynPhysIdx=0xFFFF)
            vkCmdFillBuffer(cmd.vkCommandBuffer, pageTableBuffer.getVkBuffer(0), 0, VK_WHOLE_SIZE, VSM_INVALID_PHYS_PAGE);
            // Initialize physical page metadata to 0 (state = 0 = FREE)
            vkCmdFillBuffer(cmd.vkCommandBuffer, physicalMetaBuffer.getVkBuffer(0), 0, VK_WHOLE_SIZE, 0u);
            vkCmdFillBuffer(cmd.vkCommandBuffer, pageHzbBuffer.getVkBuffer(0), 0, VK_WHOLE_SIZE, 0u);

            VsmCountersGpu initCounters{};
            vkCmdUpdateBuffer(cmd.vkCommandBuffer, countersBuffer.getVkBuffer(0), 0, sizeof(VsmCountersGpu), &initCounters);

            // Clear both atlases to reverse-Z far (0.0f) and transition to DEPTH_STENCIL_READ_ONLY_OPTIMAL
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

            // Upload initial disabled/default config to both frames in flight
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
            const TransformPackage& transforms,
            const GeometryPackage<Vertex::Mesh>& /*meshGeometry*/)
        {
            // 1. Invalidate & per-frame flag reset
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

            // 2. Tile-aware screen-space page marking (Phase 4)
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

            // 3. Physical page pool LRU management (Phase 5.2)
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

            // 4. Physical page allocator (Phase 5.3)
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

            // 5. Page-Table HZB builder (Phase 5.4)
            buildHzbDescrSet
                .addUniformBuffer(0, configBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(1, pageTableBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(2, pageHzbBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                .build();
            buildHzbPipe.create(
                buildHzbDescrSet.getVkPipelineLayout(),
                ComputePipelineConfig{
                    .name = "vsm_build_page_hzb",
                    .computeShader = "shader/vsm_build_page_hzb.comp.spv"
                });

            (void)transforms;
        }

        void VirtualShadowPackage::createRasterPipelines(const TransformPackage& /*transforms*/) {
            // Clear dirty static tiles pipeline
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

            // Copy static -> dynamic tiles pipeline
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
        }

        void VirtualShadowPackage::bindMeshBuffer(const IBufferResource& meshBuffer) {
            if (!config.enabled() || meshBufferBound) return;
            LU_ASSERT(transformRef != nullptr && meshGeometryRef != nullptr,
                "VirtualShadowPackage", "bindMeshBuffer", "Package references are null.")

            // Compute: vsm_cull_mesh.comp (Phase 6.1)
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
                .addPushConstantRange(VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(uint32_t))
                .build();

            cullMeshPipe.create(
                cullMeshDescrSet.getVkPipelineLayout(),
                ComputePipelineConfig{
                    .name = "vsm_cull_mesh",
                    .computeShader = "shader/vsm_cull_mesh.comp.spv"
                });

            // Graphics: vsm_mesh.vert (Static & Dynamic descriptor sets share identical layout)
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

            InternalGraphicsPipelineConfig rasterCfg{};
            rasterCfg.vertexShader = "shader/vsm_mesh.vert.spv";
            rasterCfg.cullMode = VK_CULL_MODE_BACK_BIT;
            rasterCfg.frontFace = VK_FRONT_FACE_CLOCKWISE;
            rasterCfg.sampleCount = VK_SAMPLE_COUNT_1_BIT;
            rasterCfg.depthTestEnable = true;
            rasterCfg.depthWriteEnable = true;
            rasterCfg.depthCompareOp = VK_COMPARE_OP_GREATER_OR_EQUAL; // Reverse-Z
            rasterCfg.hasColorAttachments = false;
            rasterCfg.depthAttachmentFormat = VK_FORMAT_D32_SFLOAT;
            rasterCfg.dynamicViewportScissor = true;
            rasterCfg.depthClampEnable = true;
            rasterCfg.depthBiasEnable = true;
            rasterCfg.depthBiasConstantFactor = -1.5f; // Negative in Reverse-Z pushes depth slightly farther
            rasterCfg.depthBiasSlopeFactor = -1.75f;
            meshRasterPipe.create(staticMeshRasterDescrSet.getVkPipelineLayout(), true/*depthVertexMode*/, rasterCfg);

            meshBufferBound = true;
        }

        uint32_t VirtualShadowPackage::registerOrUpdateLight(
            flecs::entity_t entity,
            const Component::Light& light,
            const Component::ShadowSettings& settings)
        {
            if (!config.enabled() || !light.castShadows) {
                unregisterLight(entity);
                return 0xFFFFFFFFu;
            }

            // Phases 1-6 support Directional and Spot lights (1 virtual map each); Point cubemaps arrive in Phase 8.
            if (light.type == LightType::Point) {
                unregisterLight(entity);
                return 0xFFFFFFFFu;
            }

            auto it = shadowLights.find(entity);
            if (it != shadowLights.end()) {
                it->second.light = light;
                it->second.settings = settings;
                return it->second.vsmId;
            }

            uint32_t vsmId = 0xFFFFFFFFu;
            if (!freeVsmIds.empty()) {
                vsmId = freeVsmIds.back();
                freeVsmIds.pop_back();
            } else if (nextVsmId < config.maxVirtualMaps) {
                vsmId = nextVsmId++;
            } else {
                return 0xFFFFFFFFu;
            }

            ShadowLightRecord rec{};
            rec.entity = entity;
            rec.vsmId = vsmId;
            rec.light = light;
            rec.settings = settings;
            rec.hasPrevViewProj = false;
            shadowLights[entity] = rec;
            return vsmId;
        }

        void VirtualShadowPackage::unregisterLight(flecs::entity_t entity) {
            auto it = shadowLights.find(entity);
            if (it == shadowLights.end()) return;
            freeVsmIds.push_back(it->second.vsmId);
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
            // Reverse-Z: z_view = -nearPlane -> 1.0, z_view = -farPlane -> 0.0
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
                glm::vec3 lightDir = glm::vec3(lt.model * glm::vec4(0.0f, 0.0f, -1.0f, 0.0f));
                const float dirLen = glm::length(lightDir);
                lightDir = (dirLen > 1e-5f) ? (lightDir / dirLen) : glm::vec3(0.0f, -1.0f, 0.0f);

                const glm::vec3 up = (std::abs(lightDir.y) > 0.99f)
                    ? glm::vec3(0.0f, 0.0f, 1.0f)
                    : glm::vec3(0.0f, 1.0f, 0.0f);

                VsmProjectionData p{};
                float texelWorldSize = 0.01f;

                if (gpuLight.type == static_cast<uint32_t>(LightType::Directional)) {
                    // Phase 6 single-level directional virtual map (48m x 48m snapped to page grid; Phase 7 expands to clipmaps).
                    const float worldSpan = 48.0f;
                    const float halfExtent = worldSpan * 0.5f;
                    const float halfDepth = 100.0f;
                    const float pageWorldSize = worldSpan / static_cast<float>(dim);
                    texelWorldSize = worldSpan / static_cast<float>(dim * VSM_PAGE_SIZE);

                    // Center ahead of camera and snap X/Y to page grid and Z to a 32m step so the
                    // orthographic projection stays bit-for-bit identical between snaps (zero shadow swimming or Z drift).
                    const glm::vec3 focusWorld = glm::vec3(cam.camPos) + glm::vec3(cam.camDir) * 12.0f;
                    const glm::mat4 baseView = glm::lookAtRH(glm::vec3(0.0f), lightDir, up);
                    const glm::vec3 camLightSpace = glm::vec3(baseView * glm::vec4(focusWorld, 1.0f));
                    constexpr float zSnapStep = 32.0f;
                    const glm::vec3 snappedLightSpace(
                        std::floor(camLightSpace.x / pageWorldSize) * pageWorldSize,
                        std::floor(camLightSpace.y / pageWorldSize) * pageWorldSize,
                        std::floor(camLightSpace.z / zSnapStep) * zSnapStep);
                    const glm::vec3 snappedWorldCenter = glm::vec3(glm::inverse(baseView) * glm::vec4(snappedLightSpace, 1.0f));

                    p.view = glm::lookAtRH(snappedWorldCenter - lightDir * halfDepth, snappedWorldCenter, up);
                    p.proj = makeReverseZOrtho(halfExtent, 0.0f, halfDepth * 2.0f);
                } else if (gpuLight.type == static_cast<uint32_t>(LightType::Spot)) {
                    const glm::vec3 pos = glm::vec3(lt.position);
                    const float radius = std::max(0.5f, rec.light.radius);
                    const float outerCone = std::clamp(rec.light.outerCutoff, 0.05f, 1.45f);
                    const float nearPlane = std::max(0.05f, radius * 0.005f);
                    p.view = glm::lookAtRH(pos, pos + lightDir, up);
                    p.proj = makeReverseZPerspective(outerCone * 2.0f, 1.0f, nearPlane, radius);
                    texelWorldSize = (2.0f * radius * std::tan(outerCone)) / static_cast<float>(dim * VSM_PAGE_SIZE);
                } else {
                    continue;
                }

                p.viewProj = p.proj * p.view;
                extractFrustumPlanes(p.viewProj, p.frustumPlanes);

                // Detect if light projection changed since last cached rasterization -> invalidate static pages.
                // Only update prevViewProj when invalidating so tiny per-frame deltas can never silently drift.
                bool projChanged = !rec.hasPrevViewProj;
                if (!projChanged) {
                    float maxDiff = 0.0f;
                    for (int c = 0; c < 4; ++c) {
                        for (int r = 0; r < 4; ++r) {
                            maxDiff = std::max(maxDiff, std::abs(p.viewProj[c][r] - rec.prevViewProj[c][r]));
                        }
                    }
                    projChanged = (maxDiff > 1e-7f);
                }
                if (projChanged || !rec.settings.staticCacheEnabled || pendingInvalidateAll) {
                    rec.prevViewProj = p.viewProj;
                    rec.hasPrevViewProj = true;
                }

                uint32_t mapFlags = 0u;
                if (projChanged || !rec.settings.staticCacheEnabled || pendingInvalidateAll) {
                    mapFlags |= 1u; // BIT0 = invalidate all static pages of this vsmId
                }
                if (!rec.settings.staticCacheEnabled) {
                    mapFlags |= 2u; // BIT1 = dynamic light
                }

                const uint32_t vsmId = gpuLight.vsmId;
                p.meta = glm::uvec4(
                    static_cast<uint32_t>(lightIdx),
                    gpuLight.type,
                    vsmId * pagesPerMap,
                    vsmId * VSM_HZB_STRIDE);
                p.pageOffsetFlags = glm::ivec4(0, 0, static_cast<int32_t>(dim), static_cast<int32_t>(mapFlags));
                p.shadowParams = glm::vec4(
                    rec.settings.sourceRadius,
                    rec.settings.normalBias,
                    rec.settings.depthBias,
                    texelWorldSize);

                projections[vsmId] = p;
                maxActiveVsm = std::max(maxActiveVsm, vsmId + 1u);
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
            cfgGpu.filterMode = 0u; // Phase 6: crisp 1-tap verification (PCF/SMRT in Phase 11)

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

            pendingInvalidations.clear();
            pendingInvalidateAll = false;
        }

        void VirtualShadowPackage::copy(uint32_t frameIndex, const Command& cmd) {
            if (!config.enabled()) return;
            configBuffer.copyToGpu(frameIndex, cmd);
            projectionBuffer.copyToGpu(frameIndex, cmd);
            invalidationBuffer.copyToGpu(frameIndex, cmd);
        }

        void VirtualShadowPackage::execute(
            uint32_t frameIndex,
            const GeometryPackage<Vertex::Mesh>& meshGeometry,
            uint32_t meshBufferSize,
            const Command& cmd)
        {
            if (!config.enabled() || !meshBufferBound || shadowLights.empty()) {
                return;
            }

            const uint32_t activeVsmCount = std::min(nextVsmId, config.maxVirtualMaps);
            if (activeVsmCount == 0u) return;

            const uint32_t dim = config.virtualPagesDim;
            const uint32_t totalVirtualPages = activeVsmCount * dim * dim;
            const uint32_t totalStaticPages = config.totalStaticPages();
            VkCommandBuffer cb = cmd.vkCommandBuffer;

            // -----------------------------------------------------------------
            // 1. Invalidate dirty static pages & clear per-frame request flags
            // -----------------------------------------------------------------
            vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, invalidatePipe.getVkPipeline());
            vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE,
                invalidateDescrSet.getVkPipelineLayout(), 0, 1,
                &invalidateDescrSet.getVkDescriptorSet(frameIndex), 0, nullptr);
            vkCmdDispatch(cb, (totalVirtualPages + 63u) / 64u, 1u, 1u);

            recordMemoryBarrier(cb,
                VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);

            // -----------------------------------------------------------------
            // 2. Phase 4: Tile-aware screen-space page marking
            // -----------------------------------------------------------------
            vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, markPagesPipe.getVkPipeline());
            vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE,
                markPagesDescrSet.getVkPipelineLayout(), 0, 1,
                &markPagesDescrSet.getVkDescriptorSet(frameIndex), 0, nullptr);
            vkCmdDispatch(cb,
                (vkExtent2D.width + TILE_WIDTH - 1u) / TILE_WIDTH,
                (vkExtent2D.height + TILE_HEIGHT - 1u) / TILE_HEIGHT,
                1u);

            // Reset GPU counters inline before page management
            VsmCountersGpu zeroCounters{};
            vkCmdUpdateBuffer(cb, countersBuffer.getVkBuffer(0), 0, sizeof(VsmCountersGpu), &zeroCounters);

            recordMemoryBarrier(cb,
                VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT,
                VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT,
                VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);

            // -----------------------------------------------------------------
            // 3. Phase 5.2: Physical page pool LRU management
            // -----------------------------------------------------------------
            vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, pageManagePipe.getVkPipeline());
            vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE,
                pageManageDescrSet.getVkPipelineLayout(), 0, 1,
                &pageManageDescrSet.getVkDescriptorSet(frameIndex), 0, nullptr);
            vkCmdDispatch(cb, (totalStaticPages + 63u) / 64u, 1u, 1u);

            recordMemoryBarrier(cb,
                VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);

            // -----------------------------------------------------------------
            // 4. Phase 5.3: Allocate static physical pages for misses
            // -----------------------------------------------------------------
            vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, allocPagesPipe.getVkPipeline());
            vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE,
                allocPagesDescrSet.getVkPipelineLayout(), 0, 1,
                &allocPagesDescrSet.getVkDescriptorSet(frameIndex), 0, nullptr);
            vkCmdDispatch(cb, (totalVirtualPages + 63u) / 64u, 1u, 1u);

            recordMemoryBarrier(cb,
                VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);

            // -----------------------------------------------------------------
            // 5. Phase 5.4: Build Page-Table HZB (1 workgroup of 16x16 per vsmId)
            // -----------------------------------------------------------------
            vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, buildHzbPipe.getVkPipeline());
            vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE,
                buildHzbDescrSet.getVkPipelineLayout(), 0, 1,
                &buildHzbDescrSet.getVkDescriptorSet(frameIndex), 0, nullptr);
            vkCmdDispatch(cb, activeVsmCount, 1u, 1u);

            recordMemoryBarrier(cb,
                VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);

            // -----------------------------------------------------------------
            // 6. Phase 6.1: GPU-driven shadow mesh culling & page binning
            // -----------------------------------------------------------------
            if (meshBufferSize > 0u) {
                vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, cullMeshPipe.getVkPipeline());
                vkCmdPushConstants(cb, cullMeshDescrSet.getVkPipelineLayout(),
                    VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(uint32_t), &meshBufferSize);
                vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE,
                    cullMeshDescrSet.getVkPipelineLayout(), 0, 1,
                    &cullMeshDescrSet.getVkDescriptorSet(frameIndex), 0, nullptr);
                vkCmdDispatch(cb, (meshBufferSize + 63u) / 64u, 1u, 1u);
            }

            recordMemoryBarrier(cb,
                VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT | VK_PIPELINE_STAGE_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                VK_ACCESS_SHADER_WRITE_BIT,
                VK_ACCESS_INDIRECT_COMMAND_READ_BIT | VK_ACCESS_SHADER_READ_BIT);

            const VkBuffer vb = meshGeometry.getVertexBuffer();
            const VkBuffer ib = meshGeometry.getIndexBuffer();
            const VkDeviceSize vbOffset = 0;

            // -----------------------------------------------------------------
            // 7. Phase 6.2 & 6.3A: Static Physical Atlas Pass (Clear dirty tiles + Raster static meshes)
            // -----------------------------------------------------------------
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

                // Clear only dirty static 128x128 tiles to 0.0f (reverse-Z far)
                vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, clearTilePipe.getVkPipeline());
                vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS,
                    clearTileDescrSet.getVkPipelineLayout(), 0, 1,
                    &clearTileDescrSet.getVkDescriptorSet(frameIndex), 0, nullptr);
                vkCmdDrawIndirect(cb, countersBuffer.getVkBuffer(0), offsetof(VsmCountersGpu, clearTileCmd), 1u, sizeof(VkDrawIndirectCommand));

                // Rasterize static meshes into dirty static tiles
                if (meshBufferSize > 0u) {
                    const glm::uvec4 staticPush(config.staticPoolPagesX, config.staticPoolPagesY, 0u, 0u);
                    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, meshRasterPipe.getVkPipeline());
                    vkCmdPushConstants(cb, staticMeshRasterDescrSet.getVkPipelineLayout(),
                        VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(glm::uvec4), &staticPush);
                    vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS,
                        staticMeshRasterDescrSet.getVkPipelineLayout(), 0, 1,
                        &staticMeshRasterDescrSet.getVkDescriptorSet(frameIndex), 0, nullptr);
                    vkCmdBindVertexBuffers(cb, 0, 1, &vb, &vbOffset);
                    vkCmdBindIndexBuffer(cb, ib, 0, VK_INDEX_TYPE_UINT32);
                    vkCmdDrawIndexedIndirectCount(
                        cb,
                        staticIndirectBuffer.getVkBuffer(0), 0,
                        countersBuffer.getVkBuffer(0), offsetof(VsmCountersGpu, staticDrawCount),
                        VSM_MAX_DRAWS_PER_PASS,
                        sizeof(VkDrawIndexedIndirectCommand));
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

            // -----------------------------------------------------------------
            // 8. Phase 6.2 & 6.3B: Dynamic Physical Atlas Pass (Copy Static->Dynamic + Raster dynamic meshes)
            // -----------------------------------------------------------------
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

                // Copy cached static depth -> dynamic tiles for pages touched by dynamic casters
                vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, copyTilePipe.getVkPipeline());
                vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS,
                    copyTileDescrSet.getVkPipelineLayout(), 0, 1,
                    &copyTileDescrSet.getVkDescriptorSet(frameIndex), 0, nullptr);
                vkCmdDrawIndirect(cb, countersBuffer.getVkBuffer(0), offsetof(VsmCountersGpu, copyTileCmd), 1u, sizeof(VkDrawIndirectCommand));

                // Rasterize dynamic meshes into dynamic tiles
                if (meshBufferSize > 0u) {
                    const glm::uvec4 dynPush(config.dynamicPoolPagesX, config.dynamicPoolPagesY, 1u, 0u);
                    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, meshRasterPipe.getVkPipeline());
                    vkCmdPushConstants(cb, dynamicMeshRasterDescrSet.getVkPipelineLayout(),
                        VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(glm::uvec4), &dynPush);
                    vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS,
                        dynamicMeshRasterDescrSet.getVkPipelineLayout(), 0, 1,
                        &dynamicMeshRasterDescrSet.getVkDescriptorSet(frameIndex), 0, nullptr);
                    vkCmdBindVertexBuffers(cb, 0, 1, &vb, &vbOffset);
                    vkCmdBindIndexBuffer(cb, ib, 0, VK_INDEX_TYPE_UINT32);
                    vkCmdDrawIndexedIndirectCount(
                        cb,
                        dynamicIndirectBuffer.getVkBuffer(0), 0,
                        countersBuffer.getVkBuffer(0), offsetof(VsmCountersGpu, dynamicDrawCount),
                        VSM_MAX_DRAWS_PER_PASS,
                        sizeof(VkDrawIndexedIndirectCommand));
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
        }

        void VirtualShadowPackage::onSwapchainRecreated() {
            if (!config.enabled()) return;
            markPagesDescrSet.updateDescriptorSetWrites();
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
