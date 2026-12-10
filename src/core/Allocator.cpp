#include "Allocator.hpp"
#include "Instance.hpp"
#include "PhysicalDevice.hpp"
#include "Device.hpp"

#define VMA_IMPLEMENTATION
#include "vma/vk_mem_alloc.h"

namespace Lu
{
    namespace Core
    {
        void createAllocator()
        {
            VmaAllocatorCreateInfo createInfo{};
            createInfo.vulkanApiVersion = VK_API_VERSION_1_3;
            createInfo.instance = vkInstance;
            createInfo.physicalDevice = vkPhysicalDevice;
            createInfo.device = vkDevice;
            // Do NOT set VMA_ALLOCATOR_CREATE_EXTERNALLY_SYNCHRONIZED_BIT: both the Active Render
            // Thread and the Background Render Worker Thread allocate/free VMA buffers & images concurrently.
            createInfo.flags = VMA_ALLOCATOR_CREATE_BUFFER_DEVICE_ADDRESS_BIT;
            LU_CHECK_VULKAN
            (vmaCreateAllocator
            (&createInfo,&vmaAllocator),
            "createAllocator",
            "vmaCreateAllocator");

            #ifdef LU_DEBUG
            LU_LOGI("Allocator", "created", "")
            #endif
        }

        void destroyAllocator()
        {
            vmaDestroyAllocator(vmaAllocator);
        }
    }
}