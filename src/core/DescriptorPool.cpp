#include "DescriptorPool.hpp"
#include "Device.hpp"

namespace Lu
{
    namespace Core
    {

        void createDescriptorPool()
        {
            uint32_t i = 0;
            std::vector<VkDescriptorPoolSize> sizes(4);

            if(maxNumberUniformBuffers > 0)
            {
                sizes[i].type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
                sizes[i].descriptorCount = maxNumberUniformBuffers;
                i++;
            }

            if(maxNumberStorageBuffers > 0)
            {
                sizes[i].type = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
                sizes[i].descriptorCount = maxNumberStorageBuffers;
                i++;
            }

            if(maxNumberCombinedImageSamplers > 0)
            {
                sizes[i].type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
                sizes[i].descriptorCount = maxNumberCombinedImageSamplers;
                i++;
            }

            if(maxNumberStorageImages > 0)
            {
                sizes[i].type = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
                sizes[i].descriptorCount = maxNumberStorageImages;
                i++;
            }

            VkDescriptorPoolCreateInfo createInfo;
            createInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
            createInfo.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
            createInfo.poolSizeCount = i;
            createInfo.pPoolSizes = sizes.data();
            createInfo.maxSets = maxNumberDescriptorSets;
            createInfo.pNext = NULL;

            LU_CHECK_VULKAN
            (vkCreateDescriptorPool
            (vkDevice,
            &createInfo,
            NULL,
            &vkDescriptorPool),
            "createVkDescriptorPool",
            "vkCreateDescriptorPool")
            
            #ifdef LU_DEBUG
            LU_LOGI("DescriptorPool", "created", "")
            #endif            
        }

        void destroyDescriptorPool()
        {
            vkDestroyDescriptorPool
            (vkDevice,
            vkDescriptorPool,
            nullptr);

            vkDescriptorPool = VK_NULL_HANDLE;
        }

        SceneDescriptorPool::SceneDescriptorPool(uint32_t maxSets, uint32_t maxUniforms,
                                                 uint32_t maxStorages, uint32_t maxSamplers,
                                                 uint32_t maxStorageImages)
        {
            std::vector<VkDescriptorPoolSize> sizes;
            if (maxUniforms > 0) sizes.push_back({VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, maxUniforms});
            if (maxStorages > 0) sizes.push_back({VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, maxStorages});
            if (maxSamplers > 0) sizes.push_back({VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, maxSamplers});
            if (maxStorageImages > 0) sizes.push_back({VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, maxStorageImages});

            VkDescriptorPoolCreateInfo createInfo{};
            createInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
            createInfo.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
            createInfo.poolSizeCount = static_cast<uint32_t>(sizes.size());
            createInfo.pPoolSizes = sizes.data();
            createInfo.maxSets = maxSets;

            LU_CHECK_VULKAN(
                vkCreateDescriptorPool(vkDevice, &createInfo, nullptr, &pool),
                "SceneDescriptorPool::SceneDescriptorPool",
                "vkCreateDescriptorPool")
        }

        SceneDescriptorPool::~SceneDescriptorPool()
        {
            if (pool != VK_NULL_HANDLE) {
                vkDestroyDescriptorPool(vkDevice, pool, nullptr);
                pool = VK_NULL_HANDLE;
            }
        }

    }
}