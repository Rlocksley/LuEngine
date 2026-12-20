#pragma once

#include "Global.hpp"
#include "Constant.hpp"
#include "Image.hpp"
#include "Command.hpp"
#include "DescriptorSet.hpp"
#include "GraphicsPipeline.hpp"
#include "PhysicalDevice.hpp"
#include "Device.hpp"
#include "Vertex.hpp"

namespace Lu {
    namespace Core {

        // Manages Weighted Blended Order-Independent Transparency (WBOIT) render targets
        // and the full-screen composite pass.
        class OitPackage {
        public:
            OitPackage() {
                createSampler();
                createTargets();
                createCompositeDescriptorSet();
                createCompositePipeline();
            }

            ~OitPackage() {
                if (sampler != VK_NULL_HANDLE) {
                    vkDestroySampler(vkDevice, sampler, nullptr);
                    sampler = VK_NULL_HANDLE;
                }
            }

            OitPackage(const OitPackage&) = delete;
            OitPackage& operator=(const OitPackage&) = delete;

            // Recreates offscreen WBOIT targets if the swapchain extent or MSAA sample count changed.
            void ensureTargets() {
                if (targetExtent.width == vkExtent2D.width &&
                    targetExtent.height == vkExtent2D.height &&
                    targetSamples == vkSampleCountFlagBits) {
                    return;
                }
                createTargets();
                compositeDescrSet.updateDescriptorSetWrites();
            }

            // Transitions WBOIT targets + shared depth buffer and begins the dynamic rendering accumulation pass.
            void beginAccumulation(
                uint32_t frameIndex,
                const Command& cmd,
                VkImage depthImage,
                VkImageView depthImageView,
                bool preserveDepth = false)
            {
                const bool multisampled = targetSamples != VK_SAMPLE_COUNT_1_BIT;
                const bool prevRead = frameTargetsInitialized[frameIndex];

                std::array<VkImageMemoryBarrier, 5> barriers{};
                uint32_t barrierCount = 0;

                auto pushColorBarrier = [&](
                    VkImage image,
                    VkPipelineStageFlags srcStage,
                    VkAccessFlags srcAccess)
                {
                    VkImageMemoryBarrier& b = barriers[barrierCount++];
                    b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
                    b.srcAccessMask = srcAccess;
                    b.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
                    b.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
                    b.newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
                    b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                    b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                    b.image = image;
                    b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
                    (void)srcStage;
                };

                const VkPipelineStageFlags prevSampledStage = prevRead
                    ? VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT
                    : VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
                const VkAccessFlags prevSampledAccess = prevRead
                    ? VK_ACCESS_SHADER_READ_BIT
                    : 0u;

                pushColorBarrier(
                    accumImages[frameIndex].vkImage,
                    multisampled ? VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT : prevSampledStage,
                    multisampled ? 0u : prevSampledAccess);
                pushColorBarrier(
                    revealImages[frameIndex].vkImage,
                    multisampled ? VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT : prevSampledStage,
                    multisampled ? 0u : prevSampledAccess);

                if (multisampled) {
                    pushColorBarrier(accumResolveImages[frameIndex].vkImage, prevSampledStage, prevSampledAccess);
                    pushColorBarrier(revealResolveImages[frameIndex].vkImage, prevSampledStage, prevSampledAccess);
                }

                // Wait for the opaque pass's depth writes before reading depth in the WBOIT pass.
                VkImageMemoryBarrier& depthBarrier = barriers[barrierCount++];
                depthBarrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
                depthBarrier.srcAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
                depthBarrier.dstAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT;
                depthBarrier.oldLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
                depthBarrier.newLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
                depthBarrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                depthBarrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                depthBarrier.image = depthImage;
                depthBarrier.subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1};

                const VkPipelineStageFlags srcStageMask =
                    VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
                    VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT |
                    (prevRead ? VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT : VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT);
                const VkPipelineStageFlags dstStageMask =
                    VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
                    VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
                    VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;

                vkCmdPipelineBarrier(
                    cmd.vkCommandBuffer,
                    srcStageMask,
                    dstStageMask,
                    0,
                    0, nullptr,
                    0, nullptr,
                    barrierCount, barriers.data()
                );

                std::array<VkRenderingAttachmentInfo, 2> colorAttachments{};
                colorAttachments[0].sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
                colorAttachments[0].imageView = accumImages[frameIndex].vkImageView;
                colorAttachments[0].imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
                colorAttachments[0].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
                colorAttachments[0].storeOp = multisampled ? VK_ATTACHMENT_STORE_OP_DONT_CARE : VK_ATTACHMENT_STORE_OP_STORE;
                colorAttachments[0].clearValue.color = {{0.0f, 0.0f, 0.0f, 0.0f}};
                if (multisampled) {
                    colorAttachments[0].resolveMode = VK_RESOLVE_MODE_AVERAGE_BIT;
                    colorAttachments[0].resolveImageView = accumResolveImages[frameIndex].vkImageView;
                    colorAttachments[0].resolveImageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
                }

                colorAttachments[1].sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
                colorAttachments[1].imageView = revealImages[frameIndex].vkImageView;
                colorAttachments[1].imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
                colorAttachments[1].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
                colorAttachments[1].storeOp = multisampled ? VK_ATTACHMENT_STORE_OP_DONT_CARE : VK_ATTACHMENT_STORE_OP_STORE;
                colorAttachments[1].clearValue.color = {{1.0f, 1.0f, 1.0f, 1.0f}};
                if (multisampled) {
                    colorAttachments[1].resolveMode = VK_RESOLVE_MODE_AVERAGE_BIT;
                    colorAttachments[1].resolveImageView = revealResolveImages[frameIndex].vkImageView;
                    colorAttachments[1].resolveImageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
                }

                VkRenderingAttachmentInfo depthAttachment{};
                depthAttachment.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
                depthAttachment.imageView = depthImageView;
                depthAttachment.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
                depthAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
                depthAttachment.storeOp = preserveDepth
                    ? VK_ATTACHMENT_STORE_OP_STORE
                    : VK_ATTACHMENT_STORE_OP_DONT_CARE;

                VkRenderingInfo renderingInfo{};
                renderingInfo.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
                renderingInfo.renderArea.offset = {0, 0};
                renderingInfo.renderArea.extent = targetExtent;
                renderingInfo.layerCount = 1;
                renderingInfo.colorAttachmentCount = static_cast<uint32_t>(colorAttachments.size());
                renderingInfo.pColorAttachments = colorAttachments.data();
                renderingInfo.pDepthAttachment = &depthAttachment;

                vkCmdBeginRendering(cmd.vkCommandBuffer, &renderingInfo);
            }

            // Ends the WBOIT accumulation pass and transitions sampled targets to SHADER_READ_ONLY_OPTIMAL.
            void endAccumulation(uint32_t frameIndex, const Command& cmd) {
                vkCmdEndRendering(cmd.vkCommandBuffer);

                const bool multisampled = targetSamples != VK_SAMPLE_COUNT_1_BIT;
                const VkImage accumSampled = multisampled
                    ? accumResolveImages[frameIndex].vkImage
                    : accumImages[frameIndex].vkImage;
                const VkImage revealSampled = multisampled
                    ? revealResolveImages[frameIndex].vkImage
                    : revealImages[frameIndex].vkImage;

                std::array<VkImageMemoryBarrier, 2> barriers{};
                for (uint32_t i = 0; i < 2; ++i) {
                    barriers[i].sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
                    barriers[i].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
                    barriers[i].dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
                    barriers[i].oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
                    barriers[i].newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
                    barriers[i].srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                    barriers[i].dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                    barriers[i].image = (i == 0) ? accumSampled : revealSampled;
                    barriers[i].subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
                }

                vkCmdPipelineBarrier(
                    cmd.vkCommandBuffer,
                    VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                    VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                    0,
                    0, nullptr,
                    0, nullptr,
                    static_cast<uint32_t>(barriers.size()), barriers.data()
                );

                frameTargetsInitialized[frameIndex] = true;
            }

            // Draws the full-screen WBOIT composite triangle into the active color attachment.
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

        private:
            void createSampler() {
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
                    vkCreateSampler(vkDevice, &samplerInfo, nullptr, &sampler),
                    "OitPackage",
                    "vkCreateSampler"
                )
            }

            void createTargets() {
                targetExtent = vkExtent2D;
                targetSamples = vkSampleCountFlagBits;
                frameTargetsInitialized.fill(false);

                const bool multisampled = targetSamples != VK_SAMPLE_COUNT_1_BIT;
                const VkImageUsageFlags mainUsage = multisampled
                    ? (VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT)
                    : (VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT);

                for (uint32_t i = 0; i < MAX_FRAMES_IN_FLIGHT; ++i) {
                    accumImages[i] = Image(
                        targetExtent.width, targetExtent.height,
                        oitAccumVkFormat, mainUsage, targetSamples, VK_IMAGE_ASPECT_COLOR_BIT
                    );
                    revealImages[i] = Image(
                        targetExtent.width, targetExtent.height,
                        oitRevealVkFormat, mainUsage, targetSamples, VK_IMAGE_ASPECT_COLOR_BIT
                    );

                    if (multisampled) {
                        accumResolveImages[i] = Image(
                            targetExtent.width, targetExtent.height,
                            oitAccumVkFormat,
                            VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                            VK_SAMPLE_COUNT_1_BIT,
                            VK_IMAGE_ASPECT_COLOR_BIT
                        );
                        revealResolveImages[i] = Image(
                            targetExtent.width, targetExtent.height,
                            oitRevealVkFormat,
                            VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                            VK_SAMPLE_COUNT_1_BIT,
                            VK_IMAGE_ASPECT_COLOR_BIT
                        );
                        sampledAccumViews[i] = accumResolveImages[i].vkImageView;
                        sampledRevealViews[i] = revealResolveImages[i].vkImageView;
                    } else {
                        accumResolveImages[i].destroy();
                        revealResolveImages[i].destroy();
                        sampledAccumViews[i] = accumImages[i].vkImageView;
                        sampledRevealViews[i] = revealImages[i].vkImageView;
                    }
                }
            }

            void createCompositeDescriptorSet() {
                compositeDescrSet
                    .addSampledImagePerFrame(
                        0, sampler, sampledAccumViews,
                        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                        VK_SHADER_STAGE_FRAGMENT_BIT
                    )
                    .addSampledImagePerFrame(
                        1, sampler, sampledRevealViews,
                        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                        VK_SHADER_STAGE_FRAGMENT_BIT
                    )
                    .build();
            }

            void createCompositePipeline() {
                InternalGraphicsPipelineConfig config{};
                config.vertexShader = "shader/oit_composite.vert.spv";
                config.fragmentShader = "shader/oit_composite.frag.spv";
                config.cullMode = VK_CULL_MODE_NONE;
                config.depthTestEnable = false;
                config.depthWriteEnable = false;
                config.depthAttachmentFormat = depthVkFormat;
                config.colorAttachments = {vkSurfaceFormatKHR.format};

                VkPipelineColorBlendAttachmentState blend{};
                blend.colorWriteMask =
                    VK_COLOR_COMPONENT_R_BIT |
                    VK_COLOR_COMPONENT_G_BIT |
                    VK_COLOR_COMPONENT_B_BIT |
                    VK_COLOR_COMPONENT_A_BIT;
                blend.blendEnable = VK_TRUE;
                blend.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
                blend.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
                blend.colorBlendOp = VK_BLEND_OP_ADD;
                blend.srcAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
                blend.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
                blend.alphaBlendOp = VK_BLEND_OP_ADD;
                config.colorBlendAttachments = {blend};

                compositePipe.create(compositeDescrSet.getVkPipelineLayout(), false, config);
            }

            VkExtent2D targetExtent{0, 0};
            VkSampleCountFlagBits targetSamples{VK_SAMPLE_COUNT_1_BIT};
            std::array<bool, MAX_FRAMES_IN_FLIGHT> frameTargetsInitialized{};
            VkSampler sampler{VK_NULL_HANDLE};

            std::array<Image, MAX_FRAMES_IN_FLIGHT> accumImages{};
            std::array<Image, MAX_FRAMES_IN_FLIGHT> revealImages{};
            std::array<Image, MAX_FRAMES_IN_FLIGHT> accumResolveImages{};
            std::array<Image, MAX_FRAMES_IN_FLIGHT> revealResolveImages{};
            std::array<VkImageView, MAX_FRAMES_IN_FLIGHT> sampledAccumViews{};
            std::array<VkImageView, MAX_FRAMES_IN_FLIGHT> sampledRevealViews{};

            DescriptorSet compositeDescrSet{};
            GraphicsPipeline<Vertex::Glyph> compositePipe{};
        };

    }
}
