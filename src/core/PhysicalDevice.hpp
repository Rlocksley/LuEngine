#pragma once

#include "Global.hpp"

namespace Lu
{
    namespace Core
    {
        //PhysicalDeviceInfo
        inline uint32_t queueFamilyIndex;
        inline uint32_t computeQueueFamilyIndex{UINT32_MAX};
        inline bool hasDedicatedComputeQueue{false};
        inline VkPresentModeKHR vkPresentModeKHR;
        inline VkPhysicalDeviceProperties vkPhysicalDeviceProperties;
        inline VkPhysicalDeviceMemoryProperties vkPhysicalDeviceMemoryProperties;

        // ML / Compute Capabilities (strictly core Vulkan 1.3 + VK_KHR_*, zero VK_NV_*)
        inline bool supportsSynchronization2{false};
        inline bool supportsTimelineSemaphore{false};
        inline bool supportsScalarBlockLayout{false};
        inline bool supportsShaderFloat16{false};
        inline bool supportsStorageBuffer16BitAccess{false};
        inline bool supportsUniformAndStorageBuffer16BitAccess{false};
        inline bool supportsVulkanMemoryModel{false};
        inline bool supportsVulkanMemoryModelDeviceScope{false};
        inline bool supportsCooperativeMatrixKHR{false};
        inline uint32_t subgroupSize{0};
        inline VkSubgroupFeatureFlags subgroupSupportedOperations{0};
        inline uint32_t coopMatM{0};
        inline uint32_t coopMatN{0};
        inline uint32_t coopMatK{0};
        
        //SurfaceInfo
        inline VkSurfaceFormatKHR vkSurfaceFormatKHR;
        inline VkExtent2D vkExtent2D;
        inline VkSurfaceCapabilitiesKHR vkSurfaceCapabilitiesKHR;
        inline VkSampleCountFlagBits maxVkSampleCountFlagBits;
        inline VkSampleCountFlagBits vkSampleCountFlagBits;

        //Depth Format
        inline VkFormat depthVkFormat;

        // Shadow multi-viewport limit (clamped to <= 16)
        inline uint32_t maxShadowViewports{1u};

        //WBOIT Formats
        inline VkFormat oitAccumVkFormat;
        inline VkFormat oitRevealVkFormat;

        //PhysicalDevice
        inline VkPhysicalDevice vkPhysicalDevice;

        void pickPhysicalDevice();
        void refreshSurfaceState();

        uint32_t findMemoryType
        (uint32_t typeFilter, VkMemoryPropertyFlags properties,
        VkPhysicalDevice vkPhysicalDevice);
        
        VkFormat findSupportedFormat(std::vector<VkFormat>& vkFormats, const VkFormatFeatureFlags vkFormatFeatureFlags);
        
    }
}
