#pragma once

#include "Global.hpp"
#include "Constant.hpp"
#include "Image.hpp"
#include "Command.hpp"
#include "DescriptorSet.hpp"
#include "GraphicsPipeline.hpp"
#include "PhysicalDevice.hpp"
#include "Device.hpp"
#include "Swapchain.hpp"
#include "Vertex.hpp"

#include <array>

namespace Lu {
    namespace Core {

        struct alignas(16) PostProcessPush {
            glm::vec2 rcpScreenSize{1.0f / 1280.0f, 1.0f / 720.0f};
            float fxaaSpanMax{8.0f};
            float fxaaReduceMul{1.0f / 8.0f};
            float fxaaReduceMin{1.0f / 128.0f};
            uint32_t enableFxaa{1u};
        };

        // Lightweight 1x offscreen scene color target + fullscreen FXAA composite pass.
        // Mirrors OitPackage's lifecycle so it stays compatible with swapchain resize & dynamic rendering.
        class PostProcessPackage {
        public:
            PostProcessPackage() {
                createSampler();
                createTargets();
                createDescriptorSet();
                createPipeline();
            }

            ~PostProcessPackage() {
                if (sampler != VK_NULL_HANDLE) {
                    vkDestroySampler(vkDevice, sampler, nullptr);
                    sampler = VK_NULL_HANDLE;
                }
            }

            PostProcessPackage(const PostProcessPackage&) = delete;
            PostProcessPackage& operator=(const PostProcessPackage&) = delete;

            void ensureTargets() {
                if (targetExtent.width == vkExtent2D.width &&
                    targetExtent.height == vkExtent2D.height &&
                    targetFormat == vkSurfaceFormatKHR.format) {
                    return;
                }
                createTargets();
                fxaaDescrSet.updateDescriptorSetWrites();
            }

            VkImage getSceneImage(uint32_t frameIndex) const { return sceneColorImages[frameIndex].vkImage; }
            VkImageView getSceneImageView(uint32_t frameIndex) const { return sceneColorImages[frameIndex].vkImageView; }

            void transitionForSceneWrite(uint32_t frameIndex, const Command& cmd) {
                const bool prevRead = frameTargetsInitialized[frameIndex];
                VkImageMemoryBarrier barrier{};
                barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
                barrier.srcAccessMask = prevRead ? VK_ACCESS_SHADER_READ_BIT : 0u;
                barrier.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
                barrier.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
                barrier.newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
                barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                barrier.image = sceneColorImages[frameIndex].vkImage;
                barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};

                vkCmdPipelineBarrier(
                    cmd.vkCommandBuffer,
                    prevRead ? VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT : VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                    VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                    0, 0, nullptr, 0, nullptr, 1, &barrier
                );
            }

            void transitionForSample(uint32_t frameIndex, const Command& cmd) {
                VkImageMemoryBarrier barrier{};
                barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
                barrier.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
                barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
                barrier.oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
                barrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
                barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                barrier.image = sceneColorImages[frameIndex].vkImage;
                barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};

                vkCmdPipelineBarrier(
                    cmd.vkCommandBuffer,
                    VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                    VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                    0, 0, nullptr, 0, nullptr, 1, &barrier
                );
                frameTargetsInitialized[frameIndex] = true;
            }

            void drawFxaa(uint32_t frameIndex, const Command& cmd, bool enabled = true) {
                VkViewport viewport{};
                viewport.x = 0.0f;
                viewport.y = 0.0f;
                viewport.width = static_cast<float>(vkExtent2D.width);
                viewport.height = static_cast<float>(vkExtent2D.height);
                viewport.minDepth = 0.0f;
                viewport.maxDepth = 1.0f;
                vkCmdSetViewport(cmd.vkCommandBuffer, 0, 1, &viewport);

                VkRect2D scissor{};
                scissor.offset = {0, 0};
                scissor.extent = vkExtent2D;
                vkCmdSetScissor(cmd.vkCommandBuffer, 0, 1, &scissor);

                vkCmdBindPipeline(cmd.vkCommandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, fxaaPipe.getVkPipeline());
                vkCmdBindDescriptorSets(
                    cmd.vkCommandBuffer,
                    VK_PIPELINE_BIND_POINT_GRAPHICS,
                    fxaaDescrSet.getVkPipelineLayout(),
                    0, 1,
                    &fxaaDescrSet.getVkDescriptorSet(frameIndex),
                    0, nullptr
                );

                PostProcessPush pc{};
                pc.rcpScreenSize = glm::vec2(
                    1.0f / std::max(static_cast<float>(vkExtent2D.width), 1.0f),
                    1.0f / std::max(static_cast<float>(vkExtent2D.height), 1.0f)
                );
                pc.enableFxaa = enabled ? 1u : 0u;
                vkCmdPushConstants(
                    cmd.vkCommandBuffer,
                    fxaaDescrSet.getVkPipelineLayout(),
                    VK_SHADER_STAGE_FRAGMENT_BIT,
                    0, sizeof(pc), &pc
                );

                vkCmdDraw(cmd.vkCommandBuffer, 3, 1, 0, 0);
            }

        private:
            std::array<Image, MAX_FRAMES_IN_FLIGHT> sceneColorImages{};
            std::array<VkImageView, MAX_FRAMES_IN_FLIGHT> sceneColorViews{};
            std::array<bool, MAX_FRAMES_IN_FLIGHT> frameTargetsInitialized{};
            VkSampler sampler{VK_NULL_HANDLE};
            VkExtent2D targetExtent{0, 0};
            VkFormat targetFormat{VK_FORMAT_UNDEFINED};
            DescriptorSet fxaaDescrSet;
            GraphicsPipeline<Vertex::Mesh> fxaaPipe;

            void createSampler() {
                VkSamplerCreateInfo info{};
                info.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
                info.magFilter = VK_FILTER_LINEAR;
                info.minFilter = VK_FILTER_LINEAR;
                info.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
                info.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
                info.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
                info.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
                info.maxAnisotropy = 1.0f;
                LU_CHECK_VULKAN(
                    vkCreateSampler(vkDevice, &info, nullptr, &sampler),
                    "PostProcessPackage", "vkCreateSampler"
                );
            }

            void createTargets() {
                targetExtent = vkExtent2D;
                targetFormat = vkSurfaceFormatKHR.format;
                for (uint32_t i = 0; i < MAX_FRAMES_IN_FLIGHT; ++i) {
                    sceneColorImages[i].destroy();
                    sceneColorImages[i] = Image(
                        targetExtent.width,
                        targetExtent.height,
                        targetFormat,
                        VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                        VK_SAMPLE_COUNT_1_BIT,
                        VK_IMAGE_ASPECT_COLOR_BIT
                    );
                    sceneColorViews[i] = sceneColorImages[i].vkImageView;
                    frameTargetsInitialized[i] = false;
                }
            }

            void createDescriptorSet() {
                fxaaDescrSet
                    .addSampledImagePerFrame(
                        0, sampler, sceneColorViews,
                        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                        VK_SHADER_STAGE_FRAGMENT_BIT
                    )
                    .addPushConstantRange(VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(PostProcessPush))
                    .build();
            }

            void createPipeline() {
                InternalGraphicsPipelineConfig config{};
                config.vertexShader = "shader/postprocess_fxaa.vert.spv";
                config.fragmentShader = "shader/postprocess_fxaa.frag.spv";
                config.cullMode = VK_CULL_MODE_NONE;
                config.sampleCount = VK_SAMPLE_COUNT_1_BIT;
                config.depthTestEnable = false;
                config.depthWriteEnable = false;
                config.depthAttachmentFormat = depthVkFormat;
                config.colorAttachments = {vkSurfaceFormatKHR.format};
                fxaaPipe.create(fxaaDescrSet.getVkPipelineLayout(), false, config);
            }
        };

    } // namespace Core
} // namespace Lu
