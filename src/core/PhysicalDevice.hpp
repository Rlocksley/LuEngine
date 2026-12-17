#pragma once

#include "Global.hpp"

namespace Lu
{
    namespace Core
    {
        //PhysicalDeviceInfo
        inline uint32_t queueFamilyIndex;
        inline VkPresentModeKHR vkPresentModeKHR;
        inline VkPhysicalDeviceProperties vkPhysicalDeviceProperties;
        inline VkPhysicalDeviceMemoryProperties vkPhysicalDeviceMemoryProperties;
        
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
