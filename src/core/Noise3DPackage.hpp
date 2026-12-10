#pragma once

#include "Global.hpp"
#include "Allocator.hpp"
#include "Command.hpp"
#include "ComputePipeline.hpp"
#include "Constant.hpp"
#include "Device.hpp"
#include "PipelineConfig.hpp"
#include <array>

namespace Lu {
    namespace Core {

        // Pre-baked tileable 64^3 3D noise texture (RGBA8_UNORM) baked once at startup via compute:
        //   R = smooth 3D value noise (period 8)
        //   G = 3-octave tileable FBM (periods 8, 16, 32)
        //   B = high-frequency turbulent ridge/streak noise
        //   A = tileable 3D Worley cellular noise
        // Replaces expensive pure-ALU 3D lattice noise (56+ hashes/frag) with hardware trilinear fetches.
        class Noise3DPackage {
        public:
            static constexpr uint32_t NOISE_DIM = 64u;

            Noise3DPackage() {
                createImage();
                createSampler();
                bakeNoiseVolume();
                views.fill(vkImageView);
            }

            ~Noise3DPackage() {
                if (vkSampler != VK_NULL_HANDLE) {
                    vkDestroySampler(vkDevice, vkSampler, nullptr);
                    vkSampler = VK_NULL_HANDLE;
                }
                if (vkImageView != VK_NULL_HANDLE) {
                    vkDestroyImageView(vkDevice, vkImageView, nullptr);
                    vkImageView = VK_NULL_HANDLE;
                }
                if (vkImage != VK_NULL_HANDLE && vmaAllocation != nullptr) {
                    vmaDestroyImage(vmaAllocator, vkImage, vmaAllocation);
                    vkImage = VK_NULL_HANDLE;
                    vmaAllocation = nullptr;
                }
            }

            Noise3DPackage(const Noise3DPackage&) = delete;
            Noise3DPackage& operator=(const Noise3DPackage&) = delete;

            VkSampler getSampler() const { return vkSampler; }
            const std::array<VkImageView, MAX_FRAMES_IN_FLIGHT>& getViews() const { return views; }

        private:
            void createImage() {
                VkImageCreateInfo imageInfo{};
                imageInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
                imageInfo.imageType = VK_IMAGE_TYPE_3D;
                imageInfo.extent = {NOISE_DIM, NOISE_DIM, NOISE_DIM};
                imageInfo.mipLevels = 1;
                imageInfo.arrayLayers = 1;
                imageInfo.format = VK_FORMAT_R8G8B8A8_UNORM;
                imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
                imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
                imageInfo.usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
                imageInfo.samples = VK_SAMPLE_COUNT_1_BIT;
                imageInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

                VmaAllocationCreateInfo allocInfo{};
                allocInfo.usage = VMA_MEMORY_USAGE_AUTO;

                LU_CHECK_VULKAN(
                    vmaCreateImage(vmaAllocator, &imageInfo, &allocInfo, &vkImage, &vmaAllocation, nullptr),
                    "Noise3DPackage", "vmaCreateImage"
                );

                VkImageViewCreateInfo viewInfo{};
                viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
                viewInfo.image = vkImage;
                viewInfo.viewType = VK_IMAGE_VIEW_TYPE_3D;
                viewInfo.format = VK_FORMAT_R8G8B8A8_UNORM;
                viewInfo.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};

                LU_CHECK_VULKAN(
                    vkCreateImageView(vkDevice, &viewInfo, nullptr, &vkImageView),
                    "Noise3DPackage", "vkCreateImageView"
                );
            }

            void createSampler() {
                VkSamplerCreateInfo samplerInfo{};
                samplerInfo.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
                samplerInfo.magFilter = VK_FILTER_LINEAR;
                samplerInfo.minFilter = VK_FILTER_LINEAR;
                samplerInfo.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
                samplerInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_REPEAT;
                samplerInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_REPEAT;
                samplerInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
                samplerInfo.maxAnisotropy = 1.0f;

                LU_CHECK_VULKAN(
                    vkCreateSampler(vkDevice, &samplerInfo, nullptr, &vkSampler),
                    "Noise3DPackage", "vkCreateSampler"
                );
            }

            void bakeNoiseVolume() {
                VkDescriptorSetLayoutBinding binding{};
                binding.binding = 0;
                binding.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
                binding.descriptorCount = 1;
                binding.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;

                VkDescriptorSetLayoutCreateInfo layoutInfo{};
                layoutInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
                layoutInfo.bindingCount = 1;
                layoutInfo.pBindings = &binding;

                VkDescriptorSetLayout setLayout = VK_NULL_HANDLE;
                LU_CHECK_VULKAN(
                    vkCreateDescriptorSetLayout(vkDevice, &layoutInfo, nullptr, &setLayout),
                    "Noise3DPackage", "vkCreateDescriptorSetLayout"
                );

                VkPipelineLayoutCreateInfo pipeLayoutInfo{};
                pipeLayoutInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
                pipeLayoutInfo.setLayoutCount = 1;
                pipeLayoutInfo.pSetLayouts = &setLayout;

                VkPipelineLayout pipeLayout = VK_NULL_HANDLE;
                LU_CHECK_VULKAN(
                    vkCreatePipelineLayout(vkDevice, &pipeLayoutInfo, nullptr, &pipeLayout),
                    "Noise3DPackage", "vkCreatePipelineLayout"
                );

                VkDescriptorPoolSize poolSize{VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1};
                VkDescriptorPoolCreateInfo poolInfo{};
                poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
                poolInfo.maxSets = 1;
                poolInfo.poolSizeCount = 1;
                poolInfo.pPoolSizes = &poolSize;

                VkDescriptorPool tempPool = VK_NULL_HANDLE;
                LU_CHECK_VULKAN(
                    vkCreateDescriptorPool(vkDevice, &poolInfo, nullptr, &tempPool),
                    "Noise3DPackage", "vkCreateDescriptorPool"
                );

                VkDescriptorSetAllocateInfo allocSetInfo{};
                allocSetInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
                allocSetInfo.descriptorPool = tempPool;
                allocSetInfo.descriptorSetCount = 1;
                allocSetInfo.pSetLayouts = &setLayout;

                VkDescriptorSet tempSet = VK_NULL_HANDLE;
                LU_CHECK_VULKAN(
                    vkAllocateDescriptorSets(vkDevice, &allocSetInfo, &tempSet),
                    "Noise3DPackage", "vkAllocateDescriptorSets"
                );

                VkDescriptorImageInfo imgInfo{};
                imgInfo.imageView = vkImageView;
                imgInfo.imageLayout = VK_IMAGE_LAYOUT_GENERAL;

                VkWriteDescriptorSet write{};
                write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
                write.dstSet = tempSet;
                write.dstBinding = 0;
                write.descriptorCount = 1;
                write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
                write.pImageInfo = &imgInfo;
                vkUpdateDescriptorSets(vkDevice, 1, &write, 0, nullptr);

                ComputePipeline bakerPipe;
                bakerPipe.create(pipeLayout, ComputePipelineConfig{
                    .name = "generate_noise3d",
                    .computeShader = "shader/generate_noise3d.comp.spv"
                });

                Command cmd;
                cmd.begin();

                VkImageMemoryBarrier toGeneral{};
                toGeneral.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
                toGeneral.srcAccessMask = 0;
                toGeneral.dstAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
                toGeneral.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
                toGeneral.newLayout = VK_IMAGE_LAYOUT_GENERAL;
                toGeneral.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                toGeneral.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                toGeneral.image = vkImage;
                toGeneral.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};

                vkCmdPipelineBarrier(
                    cmd.vkCommandBuffer,
                    VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                    VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                    0, 0, nullptr, 0, nullptr, 1, &toGeneral
                );

                vkCmdBindPipeline(cmd.vkCommandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE, bakerPipe.getVkPipeline());
                vkCmdBindDescriptorSets(cmd.vkCommandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE, pipeLayout, 0, 1, &tempSet, 0, nullptr);
                const uint32_t groups = NOISE_DIM / 4u;
                vkCmdDispatch(cmd.vkCommandBuffer, groups, groups, groups);

                VkImageMemoryBarrier toReadOnly{};
                toReadOnly.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
                toReadOnly.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
                toReadOnly.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
                toReadOnly.oldLayout = VK_IMAGE_LAYOUT_GENERAL;
                toReadOnly.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
                toReadOnly.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                toReadOnly.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                toReadOnly.image = vkImage;
                toReadOnly.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};

                vkCmdPipelineBarrier(
                    cmd.vkCommandBuffer,
                    VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                    VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                    0, 0, nullptr, 0, nullptr, 1, &toReadOnly
                );

                cmd.end();
                cmd.submit();
                cmd.waitForFence();
                cmd.resetFence();

                vkDestroyDescriptorPool(vkDevice, tempPool, nullptr);
                vkDestroyPipelineLayout(vkDevice, pipeLayout, nullptr);
                vkDestroyDescriptorSetLayout(vkDevice, setLayout, nullptr);
            }

            VkImage vkImage{VK_NULL_HANDLE};
            VkImageView vkImageView{VK_NULL_HANDLE};
            VmaAllocation vmaAllocation{nullptr};
            VkSampler vkSampler{VK_NULL_HANDLE};
            std::array<VkImageView, MAX_FRAMES_IN_FLIGHT> views{};
        };

    }
}
