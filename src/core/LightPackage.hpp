#pragma once

#include "Global.hpp"
#include "Constant.hpp"
#include "PhysicalDevice.hpp"
#include "Buffer.hpp"
#include "Image.hpp"
#include "flecs.h"
#include "component/Light.hpp"
#include "instance/LightInstance.hpp"
#include "DescriptorSet.hpp"
#include "ComputePipeline.hpp"
#include "CameraPackage.hpp"
#include "TransformPackage.hpp"
#include "Texture.hpp"
#include "Device.hpp"
#include "DepthMaps.hpp"
#include <atomic>
#include <cstring>

namespace Lu{
    namespace Core{
        inline std::atomic<bool> gLightCull25DEnabled{true};
        inline void SetLightCull25DEnabled(bool enabled) { gLightCull25DEnabled.store(enabled, std::memory_order_relaxed); }
        inline bool GetLightCull25DEnabled() { return gLightCull25DEnabled.load(std::memory_order_relaxed); }

        class LightPackage{
        private:
            using LightEntity = flecs::entity_t;
            std::vector<Light> lights;
            std::vector<LightEntity> lightEntities;
            DualBuffer<Light> lightBuffer;
            DualBuffer<uint32_t> lightCountBuffer;
            BufferGpu<uint32_t> lightIndicesBuffer;
            BufferGpu<uint32_t> shadowVisGpuBuffer;
            std::array<BufferInterface<uint32_t>, MAX_FRAMES_IN_FLIGHT> shadowVisReadback;
            std::array<bool, MAX_FRAMES_IN_FLIGHT> shadowVisReadbackValid{};
            uint64_t revision{1};
            std::array<uint64_t, MAX_FRAMES_IN_FLIGHT> uploadedRevision{};

            template<size_t... Frames>
            static std::array<BufferInterface<uint32_t>, MAX_FRAMES_IN_FLIGHT> makeShadowVisReadback(
                std::index_sequence<Frames...>) {
                return {{(static_cast<void>(Frames),
                    BufferInterface<uint32_t>(8u, VK_BUFFER_USAGE_TRANSFER_DST_BIT))...}};
            }

            // Nearest sampler for the per-frame depth prepass images (binding 4 of the cull shader).
            VkSampler depthSampler{VK_NULL_HANDLE};
            DescriptorSet cullDescrSet;
            ComputePipeline cullPipe;


        public:
            LightPackage(const CameraPackage& camera, const TransformPackage& transforms)
                : lightBuffer(MAX_LIGHTS, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT),
                  lightCountBuffer(1, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT),
                  lightIndicesBuffer((
                                     ((vkExtent2D.width+TILE_WIDTH-1u)/TILE_WIDTH) *
                                     ((vkExtent2D.height+TILE_HEIGHT-1u)/TILE_HEIGHT) *
                                     (MAX_LIGHTS_PER_TILE+1u)
                                    ),
                                    VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT),
                  shadowVisGpuBuffer(8u,
                                     VK_BUFFER_USAGE_STORAGE_BUFFER_BIT |
                                     VK_BUFFER_USAGE_TRANSFER_DST_BIT |
                                     VK_BUFFER_USAGE_TRANSFER_SRC_BIT),
                  shadowVisReadback(makeShadowVisReadback(std::make_index_sequence<MAX_FRAMES_IN_FLIGHT>{}))
                  {
                    createDepthSampler();
                    createCullPipe(camera, transforms);
                  }

            ~LightPackage() {
                if (depthSampler != VK_NULL_HANDLE) {
                    vkDestroySampler(vkDevice, depthSampler, nullptr);
                    depthSampler = VK_NULL_HANDLE;
                }
            }

            LightPackage(const LightPackage&) = delete;
            LightPackage& operator=(const LightPackage&) = delete;

            void createDepthSampler(){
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
                    vkCreateSampler(vkDevice, &samplerInfo, nullptr, &depthSampler),
                    "LightPackage",
                    "vkCreateSampler"
                )
            }


            void createCullPipe(const CameraPackage& camera, const TransformPackage& transforms){
                cullDescrSet
                .addUniformBuffer(0, camera.getCameraBuffer(), VK_SHADER_STAGE_COMPUTE_BIT)
                .addUniformBuffer(1, lightCountBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(2, lightBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(3, lightIndicesBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                .addSampledImagePerFrame(
                    4, depthSampler, depthMaps.views,
                    VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL,
                    VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(5, transforms.getTransformBuffer(), VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(6, shadowVisGpuBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                .addPushConstantRange(VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(uint32_t))
                .build();

                cullPipe.create(
                    cullDescrSet.getVkPipelineLayout(),
                    ComputePipelineConfig{
                        .name = "light_cull",
                        .computeShader = "shader/light_cull.comp.spv"
                    }
                );
            }

            void createLight(LightEntity entity, const Component::Light& light, const uint32_t transformId,
                             const uint32_t shadowIndex = 0xFFFFFFFFu,
                             const Component::ShadowSettings& shadowSettings = {},
                             const uint32_t shadowMapCount = 0u) {
                const auto it = std::find(lightEntities.begin(), lightEntities.end(), entity);
                if(it == lightEntities.end()) {
                    LU_ASSERT(lights.size() < MAX_LIGHTS,
                        "LightPackage", "createLight", "Light capacity exceeded.")
                    lights.push_back(Light(light, transformId, shadowIndex, shadowSettings, shadowMapCount));
                    lightEntities.push_back(entity);
                } else {
                    lights[static_cast<size_t>(it - lightEntities.begin())] = Light(light, transformId, shadowIndex, shadowSettings, shadowMapCount);
                }
                ++revision;
            }

            void setLightShadowIndex(LightEntity entity, uint32_t shadowIndex) {
                const auto it = std::find(lightEntities.begin(), lightEntities.end(), entity);
                if (it == lightEntities.end()) return;
                const size_t idx = static_cast<size_t>(it - lightEntities.begin());
                if (lights[idx].shadowIndex != shadowIndex) {
                    lights[idx].shadowIndex = shadowIndex;
                    ++revision;
                }
            }

            void destroyLight(LightEntity entity) {
                const auto it = std::find(lightEntities.begin(), lightEntities.end(), entity);
                if (it == lightEntities.end()) return;
                const size_t index = static_cast<size_t>(it - lightEntities.begin());
                lights.erase(lights.begin() + static_cast<ptrdiff_t>(index));
                lightEntities.erase(it);
                ++revision;
            }

            void copy(uint32_t frameIndex, const Command& command) {
                LU_ASSERT(frameIndex < MAX_FRAMES_IN_FLIGHT,
                    "LightPackage", "copy", "Frame index is out of range.")
                if(uploadedRevision[frameIndex] == revision) return;

                lightBuffer.clearCpu(frameIndex);
                if(!lights.empty()) {
                    lightBuffer.push_range_back(frameIndex, lights);
                    lightBuffer.copyToGpu(frameIndex, command);
                }

                lightCountBuffer.clearCpu(frameIndex);
                lightCountBuffer.push_back(frameIndex, static_cast<uint32_t>(lights.size()));
                lightCountBuffer.copyToGpu(frameIndex, command);
                uploadedRevision[frameIndex] = revision;

                vkCmdFillBuffer(
                    command.vkCommandBuffer, 
                    lightIndicesBuffer.getVkBuffer(frameIndex), 
                    0, 
                    VK_WHOLE_SIZE, 
                    0
                );
            }

            void cull(uint32_t frameIndex, const Command& command){
                VkCommandBuffer cb = command.vkCommandBuffer;

                // Zero out the 32-byte GPU shadow-light visibility bitmask for this frame.
                vkCmdFillBuffer(cb, shadowVisGpuBuffer.getVkBuffer(frameIndex), 0, 8u * sizeof(uint32_t), 0u);
                {
                    VkMemoryBarrier fillBar{};
                    fillBar.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
                    fillBar.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
                    fillBar.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
                    vkCmdPipelineBarrier(
                        cb,
                        VK_PIPELINE_STAGE_TRANSFER_BIT,
                        VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                        0, 1, &fillBar, 0, nullptr, 0, nullptr
                    );
                }

                vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, cullPipe.getVkPipeline());
                vkCmdBindDescriptorSets(
                    cb,
                    VK_PIPELINE_BIND_POINT_COMPUTE,
                    cullDescrSet.getVkPipelineLayout(),
                    0, 1,
                    &cullDescrSet.getVkDescriptorSet(frameIndex),
                    0, nullptr
                );

                const uint32_t enable25D = GetLightCull25DEnabled() ? 1u : 0u;
                vkCmdPushConstants(cb, cullDescrSet.getVkPipelineLayout(),
                                   VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(uint32_t), &enable25D);

                vkCmdDispatch(
                    cb,
                    (vkExtent2D.width + TILE_WIDTH - 1u) / TILE_WIDTH,
                    (vkExtent2D.height + TILE_HEIGHT - 1u) / TILE_HEIGHT,
                    1
                );

                // Copy 32-byte visibility bitmask to host-visible readback buffer (zero-stall next cycle).
                {
                    VkMemoryBarrier visBar{};
                    visBar.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
                    visBar.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
                    visBar.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
                    vkCmdPipelineBarrier(
                        cb,
                        VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                        VK_PIPELINE_STAGE_TRANSFER_BIT,
                        0, 1, &visBar, 0, nullptr, 0, nullptr
                    );
                    VkBufferCopy copyRegion{0, 0, 8u * sizeof(uint32_t)};
                    vkCmdCopyBuffer(cb,
                                    shadowVisGpuBuffer.getVkBuffer(frameIndex),
                                    shadowVisReadback[frameIndex].vkBuffer,
                                    1, &copyRegion);
                    shadowVisReadbackValid[frameIndex] = true;
                }
            }

            // Reads the completed frame's 256-bit GPU shadow-light visibility mask (zero stall).
            bool tryReadShadowVisibilityMask(uint32_t frameIndex, std::array<uint32_t, 8>& outMask) const {
                if (frameIndex >= MAX_FRAMES_IN_FLIGHT || !shadowVisReadbackValid[frameIndex]) {
                    return false;
                }
                std::memcpy(outMask.data(), shadowVisReadback[frameIndex].pMemory, 8u * sizeof(uint32_t));
                return true;
            }

            // Must be called after the swapchain (and therefore the depth maps) was recreated
            // and the device is idle: re-sizes the tile buffer and rebinds the depth maps.
            void onSwapchainRecreated() {
                const uint32_t tileCountX = (vkExtent2D.width + TILE_WIDTH - 1u) / TILE_WIDTH;
                const uint32_t tileCountY = (vkExtent2D.height + TILE_HEIGHT - 1u) / TILE_HEIGHT;
                const uint32_t requiredIndexCount =
                    tileCountX * tileCountY * (MAX_LIGHTS_PER_TILE + 1u);
                if (lightIndicesBuffer.getSize() < requiredIndexCount) {
                    lightIndicesBuffer = BufferGpu<uint32_t>(
                        requiredIndexCount,
                        VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT
                    );
                }
                cullDescrSet.updateDescriptorSetWrites();
            }

            const DualBuffer<Light>& getLightBuffer() const { return lightBuffer; }
            const DualBuffer<uint32_t>& getLightCountBuffer() const { return lightCountBuffer; }
            const BufferGpu<uint32_t>& getLightIndicesBuffer() const { return lightIndicesBuffer; }
            const std::vector<Light>& getLights() const { return lights; }
            const std::vector<LightEntity>& getLightEntities() const { return lightEntities; }
        };
    }
}