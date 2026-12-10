#pragma once

#include "Global.hpp"
#include "Constant.hpp"
#include "DepthMaps.hpp"
#include "Image.hpp"
#include "Command.hpp"
#include "DescriptorSet.hpp"
#include "GraphicsPipeline.hpp"
#include "Device.hpp"
#include "Vertex.hpp"
#include <algorithm>
#include <array>

namespace Lu {
    namespace Core {

        // Manages the half-resolution offscreen volumetric render target (R16G16B16A16_SFLOAT, 1x MSAA)
        // and its depth-aware bilateral upsample & premultiplied composite pass.
        // Cuts fill-rate for SDF fire, smoke, glow, and volumetric effects by 4x (16x vs 4x MSAA).
        class VolumetricPackage {
        public:
            static constexpr VkFormat VOLUMETRIC_FORMAT = VK_FORMAT_R16G16B16A16_SFLOAT;

            VolumetricPackage() {
                createSamplers();
                createTargets();
                createCompositeDescriptorSet();
                createCompositePipeline();
            }

            ~VolumetricPackage() {
                if (linearSampler != VK_NULL_HANDLE) {
                    vkDestroySampler(vkDevice, linearSampler, nullptr);
                    linearSampler = VK_NULL_HANDLE;
                }
                if (nearestSampler != VK_NULL_HANDLE) {
                    vkDestroySampler(vkDevice, nearestSampler, nullptr);
                    nearestSampler = VK_NULL_HANDLE;
                }
            }

            VolumetricPackage(const VolumetricPackage&) = delete;
            VolumetricPackage& operator=(const VolumetricPackage&) = delete;

            void ensureTargets() {
                const VkExtent2D desired = computeHalfExtent();
                if (halfExtent.width == desired.width && halfExtent.height == desired.height) {
                    return;
                }
                createTargets();
                compositeDescrSet.updateDescriptorSetWrites();
            }

            void onSwapchainRecreated() {
                createTargets();
                compositeDescrSet.updateDescriptorSetWrites();
            }

            void beginPass(uint32_t frameIndex, const Command& cmd) {
                const bool prevRead = frameTargetsInitialized[frameIndex];

                VkImageMemoryBarrier barrier{};
                barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
                barrier.srcAccessMask = prevRead ? VK_ACCESS_SHADER_READ_BIT : 0u;
                barrier.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
                barrier.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
                barrier.newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
                barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                barrier.image = colorImages[frameIndex].vkImage;
                barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};

                vkCmdPipelineBarrier(
                    cmd.vkCommandBuffer,
                    prevRead ? VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT : VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                    VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                    0, 0, nullptr, 0, nullptr, 1, &barrier
                );

                VkRenderingAttachmentInfo colorAttachment{};
                colorAttachment.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
                colorAttachment.imageView = colorImages[frameIndex].vkImageView;
                colorAttachment.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
                colorAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
                colorAttachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
                colorAttachment.clearValue.color = {{0.0f, 0.0f, 0.0f, 0.0f}};

                VkRenderingInfo renderingInfo{};
                renderingInfo.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
                renderingInfo.renderArea.offset = {0, 0};
                renderingInfo.renderArea.extent = halfExtent;
                renderingInfo.layerCount = 1;
                renderingInfo.colorAttachmentCount = 1;
                renderingInfo.pColorAttachments = &colorAttachment;
                renderingInfo.pDepthAttachment = nullptr;

                vkCmdBeginRendering(cmd.vkCommandBuffer, &renderingInfo);

                VkViewport viewport{};
                viewport.x = 0.0f;
                viewport.y = 0.0f;
                viewport.width = static_cast<float>(halfExtent.width);
                viewport.height = static_cast<float>(halfExtent.height);
                viewport.minDepth = 0.0f;
                viewport.maxDepth = 1.0f;
                vkCmdSetViewport(cmd.vkCommandBuffer, 0, 1, &viewport);

                VkRect2D scissor{{0, 0}, halfExtent};
                vkCmdSetScissor(cmd.vkCommandBuffer, 0, 1, &scissor);
            }

            void endPass(uint32_t frameIndex, const Command& cmd) {
                vkCmdEndRendering(cmd.vkCommandBuffer);

                VkImageMemoryBarrier barrier{};
                barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
                barrier.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
                barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
                barrier.oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
                barrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
                barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                barrier.image = colorImages[frameIndex].vkImage;
                barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};

                vkCmdPipelineBarrier(
                    cmd.vkCommandBuffer,
                    VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                    VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                    0, 0, nullptr, 0, nullptr, 1, &barrier
                );

                frameTargetsInitialized[frameIndex] = true;
            }

            void composite(uint32_t frameIndex, const Command& cmd) const {
                vkCmdBindPipeline(
                    cmd.vkCommandBuffer,
                    VK_PIPELINE_BIND_POINT_GRAPHICS,
                    compositePipe.getVkPipeline()
                );
                vkCmdBindDescriptorSets(
                    cmd.vkCommandBuffer,
                    VK_PIPELINE_BIND_POINT_GRAPHICS,
                    compositeDescrSet.getVkPipelineLayout(),
                    0, 1,
                    &compositeDescrSet.getVkDescriptorSet(frameIndex),
                    0, nullptr
                );
                vkCmdDraw(cmd.vkCommandBuffer, 3, 1, 0, 0);
            }

            VkExtent2D getHalfExtent() const { return halfExtent; }

        private:
            static VkExtent2D computeHalfExtent() {
                return VkExtent2D{
                    std::max(1u, (vkExtent2D.width + 1u) / 2u),
                    std::max(1u, (vkExtent2D.height + 1u) / 2u)
                };
            }

            void createSamplers() {
                VkSamplerCreateInfo linearInfo{};
                linearInfo.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
                linearInfo.magFilter = VK_FILTER_LINEAR;
                linearInfo.minFilter = VK_FILTER_LINEAR;
                linearInfo.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
                linearInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
                linearInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
                linearInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
                linearInfo.maxAnisotropy = 1.0f;
                LU_CHECK_VULKAN(
                    vkCreateSampler(vkDevice, &linearInfo, nullptr, &linearSampler),
                    "VolumetricPackage", "vkCreateSampler(linear)"
                );

                VkSamplerCreateInfo nearestInfo = linearInfo;
                nearestInfo.magFilter = VK_FILTER_NEAREST;
                nearestInfo.minFilter = VK_FILTER_NEAREST;
                LU_CHECK_VULKAN(
                    vkCreateSampler(vkDevice, &nearestInfo, nullptr, &nearestSampler),
                    "VolumetricPackage", "vkCreateSampler(nearest)"
                );
            }

            void createTargets() {
                halfExtent = computeHalfExtent();
                frameTargetsInitialized.fill(false);

                for (uint32_t i = 0; i < MAX_FRAMES_IN_FLIGHT; ++i) {
                    colorImages[i] = Image(
                        halfExtent.width, halfExtent.height,
                        VOLUMETRIC_FORMAT,
                        VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                        VK_SAMPLE_COUNT_1_BIT,
                        VK_IMAGE_ASPECT_COLOR_BIT
                    );
                    colorViews[i] = colorImages[i].vkImageView;
                }
            }

            void createCompositeDescriptorSet() {
                compositeDescrSet
                    .addSampledImagePerFrame(
                        0, linearSampler, colorViews,
                        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                        VK_SHADER_STAGE_FRAGMENT_BIT
                    )
                    .addSampledImagePerFrame(
                        1, nearestSampler, depthMaps.views,
                        VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL,
                        VK_SHADER_STAGE_FRAGMENT_BIT
                    )
                    .build();
            }

            void createCompositePipeline() {
                InternalGraphicsPipelineConfig config{};
                config.vertexShader = "shader/oit_composite.vert.spv";
                config.fragmentShader = "shader/volumetric_upsample.frag.spv";
                config.cullMode = VK_CULL_MODE_NONE;
                config.depthTestEnable = false;
                config.depthWriteEnable = false;
                config.depthAttachmentFormat = depthVkFormat;
                config.colorAttachments = {vkSurfaceFormatKHR.format};

                // Premultiplied alpha composite: result = vol.rgb + dst.rgb * (1 - vol.a)
                VkPipelineColorBlendAttachmentState blend{};
                blend.colorWriteMask =
                    VK_COLOR_COMPONENT_R_BIT |
                    VK_COLOR_COMPONENT_G_BIT |
                    VK_COLOR_COMPONENT_B_BIT |
                    VK_COLOR_COMPONENT_A_BIT;
                blend.blendEnable = VK_TRUE;
                blend.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
                blend.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
                blend.colorBlendOp = VK_BLEND_OP_ADD;
                blend.srcAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
                blend.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
                blend.alphaBlendOp = VK_BLEND_OP_ADD;
                config.colorBlendAttachments = {blend};

                compositePipe.create(compositeDescrSet.getVkPipelineLayout(), false, config);
            }

            VkExtent2D halfExtent{0, 0};
            std::array<bool, MAX_FRAMES_IN_FLIGHT> frameTargetsInitialized{};
            VkSampler linearSampler{VK_NULL_HANDLE};
            VkSampler nearestSampler{VK_NULL_HANDLE};

            std::array<Image, MAX_FRAMES_IN_FLIGHT> colorImages{};
            std::array<VkImageView, MAX_FRAMES_IN_FLIGHT> colorViews{};

            DescriptorSet compositeDescrSet{};
            GraphicsPipeline<Vertex::Glyph> compositePipe{};
        };

    }
}
