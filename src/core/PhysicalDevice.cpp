#include "PhysicalDevice.hpp"
#include "Device.hpp"
#include "Window.hpp"
#include "Instance.hpp"
#include "Surface.hpp"

namespace Lu
{
    namespace Core
    {
        bool isComputeGraphicsPresent(VkPhysicalDevice device)
        {
            uint32_t numberPropertiess;
            vkGetPhysicalDeviceQueueFamilyProperties
            (device,&numberPropertiess, nullptr);
            
            if(numberPropertiess == 0)
            {
                return false;
            }

            std::vector<VkQueueFamilyProperties> propertiess(numberPropertiess);
            vkGetPhysicalDeviceQueueFamilyProperties
            (device,
            &numberPropertiess, propertiess.data());

            for(uint32_t i = 0; i < numberPropertiess; i++)
            {
                bool compute = false;
                bool graphics = false;
                bool present = false;
                
                if(propertiess[i].queueFlags & VK_QUEUE_COMPUTE_BIT)
                {
                    compute = true;
                }
                if(propertiess[i].queueFlags & VK_QUEUE_GRAPHICS_BIT)
                {
                    graphics = true;
                }
                
                VkBool32 vkPresent = false;
                vkGetPhysicalDeviceSurfaceSupportKHR
                (device, i,
                vkSurfaceKHR,
                &vkPresent);
                
                if(vkPresent)
                {
                    present = true;
                }

                if(compute&&graphics&&present)
                {
                    return true;
                }
            }

            return false;
        }

        bool hasVkSurfaceFormatKHRSupport(VkPhysicalDevice device)
        {
            uint32_t numberFormats;
            vkGetPhysicalDeviceSurfaceFormatsKHR
            (device,
            vkSurfaceKHR,
            &numberFormats,
            nullptr);

            return (numberFormats > 0);
        }

        bool hasVkPresentModeKHRSupport(VkPhysicalDevice device)
        {
            uint32_t numberModes;
            vkGetPhysicalDeviceSurfacePresentModesKHR
            (device,
            vkSurfaceKHR,
            &numberModes,
            nullptr);

            return (numberModes > 0);
        }

        bool hasRequiredDeviceExtensions(VkPhysicalDevice device)
        {
            uint32_t extensionCount = 0;
            vkEnumerateDeviceExtensionProperties(device, nullptr, &extensionCount, nullptr);

            std::vector<VkExtensionProperties> availableExtensions(extensionCount);
            vkEnumerateDeviceExtensionProperties
            (device, nullptr, &extensionCount, availableExtensions.data());

            for(const char* requiredExtension : deviceExtensions)
            {
                bool found = std::any_of
                (availableExtensions.begin(), availableExtensions.end(),
                [requiredExtension](const VkExtensionProperties& extension)
                {
                    return std::strcmp(extension.extensionName, requiredExtension) == 0;
                });

                if(!found)
                {
                    return false;
                }
            }

            return true;
        }

        bool hasRequiredFeatures(VkPhysicalDevice device)
        {
            VkPhysicalDeviceMaintenance5FeaturesKHR maintenance5Features{};
            maintenance5Features.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_5_FEATURES_KHR;
            maintenance5Features.maintenance5 = VK_TRUE; 

            VkPhysicalDeviceDeviceGeneratedCommandsFeaturesEXT dgcFeatures{};
            dgcFeatures.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DEVICE_GENERATED_COMMANDS_FEATURES_EXT;
            dgcFeatures.deviceGeneratedCommands = VK_TRUE; 
            dgcFeatures.pNext = &maintenance5Features;

            VkPhysicalDeviceVulkan13Features vulkan13Features{};
            vulkan13Features.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
            vulkan13Features.dynamicRendering = VK_TRUE;
            vulkan13Features.synchronization2 = VK_TRUE;
            vulkan13Features.pNext = &dgcFeatures;

            VkPhysicalDeviceVulkan12Features vulkan12Features{};
            vulkan12Features.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
            vulkan12Features.runtimeDescriptorArray = VK_TRUE;
            vulkan12Features.shaderSampledImageArrayNonUniformIndexing = VK_TRUE;
            vulkan12Features.shaderStorageBufferArrayNonUniformIndexing = VK_TRUE;
            vulkan12Features.drawIndirectCount = VK_TRUE;
            vulkan12Features.bufferDeviceAddress = VK_TRUE;
            vulkan12Features.shaderOutputViewportIndex = VK_TRUE;
            vulkan12Features.timelineSemaphore = VK_TRUE;
            vulkan12Features.scalarBlockLayout = VK_TRUE;
            vulkan12Features.pNext = &vulkan13Features;

            VkPhysicalDeviceVulkan11Features vulkan11Features{};
            vulkan11Features.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES;
            vulkan11Features.shaderDrawParameters = VK_TRUE;
            vulkan11Features.multiview = VK_TRUE;
            vulkan11Features.pNext = &vulkan12Features;

            VkPhysicalDeviceFeatures2 deviceFeatures2{};
            deviceFeatures2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
            deviceFeatures2.features.samplerAnisotropy = VK_TRUE;
            deviceFeatures2.features.multiDrawIndirect = VK_TRUE;
            deviceFeatures2.features.shaderInt64 = VK_TRUE;
            deviceFeatures2.features.independentBlend = VK_TRUE;
            deviceFeatures2.features.shaderClipDistance = VK_TRUE;
            deviceFeatures2.features.depthClamp = VK_TRUE;
            deviceFeatures2.features.multiViewport = VK_TRUE;
            deviceFeatures2.pNext = &vulkan11Features;

            vkGetPhysicalDeviceFeatures2(device, &deviceFeatures2);

            return deviceFeatures2.features.samplerAnisotropy &&
                     deviceFeatures2.features.multiDrawIndirect &&
                     deviceFeatures2.features.shaderInt64 &&
                     deviceFeatures2.features.independentBlend &&
                     deviceFeatures2.features.shaderClipDistance &&
                     deviceFeatures2.features.depthClamp &&
                     deviceFeatures2.features.multiViewport &&
                   vulkan11Features.shaderDrawParameters &&
                   vulkan11Features.multiview &&
                   vulkan12Features.runtimeDescriptorArray &&
                   vulkan12Features.shaderSampledImageArrayNonUniformIndexing &&
                   vulkan12Features.shaderStorageBufferArrayNonUniformIndexing &&
                   vulkan12Features.drawIndirectCount &&
                   vulkan12Features.bufferDeviceAddress &&
                   vulkan12Features.shaderOutputViewportIndex &&
                   vulkan12Features.timelineSemaphore &&
                   vulkan12Features.scalarBlockLayout &&
                   vulkan13Features.dynamicRendering &&
                   vulkan13Features.synchronization2 &&
                   dgcFeatures.deviceGeneratedCommands &&
                   maintenance5Features.maintenance5;
        }

        bool fullfillsRequirements(VkPhysicalDevice device)
        {
            return (isComputeGraphicsPresent(device) &&
            hasVkSurfaceFormatKHRSupport(device) &&
            hasVkPresentModeKHRSupport(device) &&
            hasRequiredDeviceExtensions(device) &&
            hasRequiredFeatures(device));
        }

        void pickQueueFamilyIndex()
        {

            uint32_t numberPropertiess;
            vkGetPhysicalDeviceQueueFamilyProperties
            (vkPhysicalDevice,&numberPropertiess, NULL);
            
            if(numberPropertiess == 0)
            {
                LU_LOGE("pickVkPhysicalDevice", "no VkQueueFamilyPropertiess", "found")
            }

            std::vector<VkQueueFamilyProperties> propertiess(numberPropertiess);
            vkGetPhysicalDeviceQueueFamilyProperties
            (vkPhysicalDevice,
            &numberPropertiess, propertiess.data());

            queueFamilyIndex = UINT32_MAX;
            for(uint32_t i = 0; i < numberPropertiess; i++)
            {
                bool compute = false;
                bool graphics = false;
                bool present = false;
                
                if(propertiess[i].queueFlags & VK_QUEUE_COMPUTE_BIT)
                {
                    compute = true;
                }
                if(propertiess[i].queueFlags & VK_QUEUE_GRAPHICS_BIT)
                {
                    graphics = true;
                }
                
                VkBool32 vkPresent = false;
                vkGetPhysicalDeviceSurfaceSupportKHR
                (vkPhysicalDevice, i,
                vkSurfaceKHR,
                &vkPresent);
                
                if(vkPresent)
                {
                    present = true;
                }

                if(compute&&graphics&&present)
                {
                    queueFamilyIndex = i;
                    break;
                }
            }

            if(queueFamilyIndex == UINT32_MAX)
            {
                LU_LOGE("pickQueueFamilyIndex", "no suitable queueFamilyIndex", "found")
            }

            // Probe optional dedicated async compute queue family (COMPUTE without GRAPHICS)
            computeQueueFamilyIndex = queueFamilyIndex;
            hasDedicatedComputeQueue = false;
            for(uint32_t i = 0; i < numberPropertiess; i++)
            {
                if((propertiess[i].queueFlags & VK_QUEUE_COMPUTE_BIT) &&
                   !(propertiess[i].queueFlags & VK_QUEUE_GRAPHICS_BIT))
                {
                    computeQueueFamilyIndex = i;
                    hasDedicatedComputeQueue = true;
                    break;
                }
            }
        }

        static void probeMLComputeCapabilities()
        {
            // Core Vulkan 1.3 / 1.2 / 1.1 features
            VkPhysicalDeviceVulkan13Features vk13{};
            vk13.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;

            VkPhysicalDeviceVulkan12Features vk12{};
            vk12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
            vk12.pNext = &vk13;

            VkPhysicalDeviceVulkan11Features vk11{};
            vk11.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES;
            vk11.pNext = &vk12;

            VkPhysicalDeviceFeatures2 features2{};
            features2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
            features2.pNext = &vk11;
            vkGetPhysicalDeviceFeatures2(vkPhysicalDevice, &features2);

            supportsSynchronization2 = (vk13.synchronization2 == VK_TRUE);
            supportsTimelineSemaphore = (vk12.timelineSemaphore == VK_TRUE);
            supportsScalarBlockLayout = (vk12.scalarBlockLayout == VK_TRUE);
            supportsShaderFloat16 = (vk12.shaderFloat16 == VK_TRUE);
            supportsStorageBuffer16BitAccess = (vk11.storageBuffer16BitAccess == VK_TRUE);
            supportsUniformAndStorageBuffer16BitAccess = (vk11.uniformAndStorageBuffer16BitAccess == VK_TRUE);
            supportsVulkanMemoryModel = (vk12.vulkanMemoryModel == VK_TRUE);
            supportsVulkanMemoryModelDeviceScope = (vk12.vulkanMemoryModelDeviceScope == VK_TRUE);

            // Subgroup properties
            VkPhysicalDeviceSubgroupProperties subgroupProps{};
            subgroupProps.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_PROPERTIES;
            VkPhysicalDeviceProperties2 props2{};
            props2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
            props2.pNext = &subgroupProps;
            vkGetPhysicalDeviceProperties2(vkPhysicalDevice, &props2);

            subgroupSize = subgroupProps.subgroupSize;
            subgroupSupportedOperations = subgroupProps.supportedOperations;

            // Optional VK_KHR_cooperative_matrix (strictly KHR, never VK_NV_*)
            supportsCooperativeMatrixKHR = false;
            coopMatM = coopMatN = coopMatK = 0;

            #ifdef VK_KHR_COOPERATIVE_MATRIX_EXTENSION_NAME
            uint32_t extCount = 0;
            vkEnumerateDeviceExtensionProperties(vkPhysicalDevice, nullptr, &extCount, nullptr);
            std::vector<VkExtensionProperties> exts(extCount);
            vkEnumerateDeviceExtensionProperties(vkPhysicalDevice, nullptr, &extCount, exts.data());

            bool hasCoopMatExt = std::any_of(exts.begin(), exts.end(), [](const VkExtensionProperties& e) {
                return std::strcmp(e.extensionName, VK_KHR_COOPERATIVE_MATRIX_EXTENSION_NAME) == 0;
            });

            if (hasCoopMatExt && supportsVulkanMemoryModel) {
                VkPhysicalDeviceCooperativeMatrixFeaturesKHR coopFeatures{};
                coopFeatures.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_COOPERATIVE_MATRIX_FEATURES_KHR;
                VkPhysicalDeviceFeatures2 coopFeat2{};
                coopFeat2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
                coopFeat2.pNext = &coopFeatures;
                vkGetPhysicalDeviceFeatures2(vkPhysicalDevice, &coopFeat2);

                auto pfnGetCoopMatProps = reinterpret_cast<PFN_vkGetPhysicalDeviceCooperativeMatrixPropertiesKHR>(
                    vkGetInstanceProcAddr(vkInstance, "vkGetPhysicalDeviceCooperativeMatrixPropertiesKHR"));

                if (coopFeatures.cooperativeMatrix && pfnGetCoopMatProps) {
                    uint32_t propCount = 0;
                    pfnGetCoopMatProps(vkPhysicalDevice, &propCount, nullptr);
                    std::vector<VkCooperativeMatrixPropertiesKHR> matProps(propCount);
                    for (auto& p : matProps) {
                        p.sType = VK_STRUCTURE_TYPE_COOPERATIVE_MATRIX_PROPERTIES_KHR;
                    }
                    if (propCount > 0 && pfnGetCoopMatProps(vkPhysicalDevice, &propCount, matProps.data()) == VK_SUCCESS) {
                        for (const auto& p : matProps) {
                            if (p.scope == VK_SCOPE_SUBGROUP_KHR &&
                                p.AType == VK_COMPONENT_TYPE_FLOAT16_KHR &&
                                p.BType == VK_COMPONENT_TYPE_FLOAT16_KHR &&
                                p.CType == VK_COMPONENT_TYPE_FLOAT32_KHR &&
                                p.ResultType == VK_COMPONENT_TYPE_FLOAT32_KHR) {
                                // Prefer 16x16x16 (native Turing / RTX 2060 Super Tensor Core tile)
                                if (p.MSize == 16 && p.NSize == 16 && p.KSize == 16) {
                                    supportsCooperativeMatrixKHR = true;
                                    coopMatM = p.MSize;
                                    coopMatN = p.NSize;
                                    coopMatK = p.KSize;
                                    break;
                                }
                                if (!supportsCooperativeMatrixKHR) {
                                    supportsCooperativeMatrixKHR = true;
                                    coopMatM = p.MSize;
                                    coopMatN = p.NSize;
                                    coopMatK = p.KSize;
                                }
                            }
                        }
                    }
                }
            }
            #endif
        }

        void pickVkSurfaceFormatKHR()
        {   
            uint32_t numberFormats;
            vkGetPhysicalDeviceSurfaceFormatsKHR
            (vkPhysicalDevice, vkSurfaceKHR, &numberFormats, NULL);

            std::vector<VkSurfaceFormatKHR> formats(numberFormats);
            vkGetPhysicalDeviceSurfaceFormatsKHR
            (vkPhysicalDevice, vkSurfaceKHR, &numberFormats, formats.data());

            // Prefer SRGB swapchain so the hardware encodes linear→sRGB on write,
            // matching the sRGB textures sampled in the shaders (VK_FORMAT_R8G8B8A8_SRGB).
            for(uint32_t i = 0; i < numberFormats; i++)
            {
                if(formats[i].format == VK_FORMAT_B8G8R8A8_SRGB &&
                formats[i].colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR)
                {
                    vkSurfaceFormatKHR = formats[i];
                    return;
                }
            }
            // Fallback: BGRA_UNORM with SRGB colorspace
            for(uint32_t i = 0; i < numberFormats; i++)
            {
                if(formats[i].format == VK_FORMAT_B8G8R8A8_UNORM &&
                formats[i].colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR)
                {
                    vkSurfaceFormatKHR = formats[i];
                    return;
                }
            }
            vkSurfaceFormatKHR = formats[0];
        }

        void pickVkPresentModeKHR()
        {
            uint32_t numberPresentModes;
            vkGetPhysicalDeviceSurfacePresentModesKHR
            (vkPhysicalDevice, vkSurfaceKHR, &numberPresentModes, NULL);

            if(numberPresentModes == 0)
            {
                LU_LOGE("pickVkPresentModeKHR", "no VkPresentModeKHR", "found")
            }

            std::vector<VkPresentModeKHR> modes(numberPresentModes);
            vkGetPhysicalDeviceSurfacePresentModesKHR
            (vkPhysicalDevice, vkSurfaceKHR, &numberPresentModes, modes.data());

            // Prefer tear-free low-latency MAILBOX when supported; fall back to guaranteed FIFO.
            vkPresentModeKHR = VK_PRESENT_MODE_FIFO_KHR;
            for (const VkPresentModeKHR mode : modes) {
                if (mode == VK_PRESENT_MODE_MAILBOX_KHR) {
                    vkPresentModeKHR = VK_PRESENT_MODE_MAILBOX_KHR;
                    break;
                }
            }
        }

        void getVkPhysicalDeviceProperties()
        {
            vkGetPhysicalDeviceProperties                                     
            (vkPhysicalDevice,
            &vkPhysicalDeviceProperties);
        }

        void getVkPhysicalDeviceMemoryProperties()
        {
            vkGetPhysicalDeviceMemoryProperties
            (vkPhysicalDevice,
            &vkPhysicalDeviceMemoryProperties);
        }

        void getVkSurfaceCapabilitiesKHR()
        {
            vkGetPhysicalDeviceSurfaceCapabilitiesKHR
            (vkPhysicalDevice,
            vkSurfaceKHR,
            &vkSurfaceCapabilitiesKHR);
        }

        uint32_t clamp(uint32_t value, uint32_t minValue, uint32_t maxValue)
        {
            return (value)*(minValue<=value&&value<=maxValue)+
            (minValue)*(value<minValue) + (maxValue)*(maxValue<value);
        }

        void chooseVkExtent2D()
        {

            if(vkSurfaceCapabilitiesKHR.currentExtent.width != UINT32_MAX &&
            vkSurfaceCapabilitiesKHR.currentExtent.height != UINT32_MAX)
            {
                vkExtent2D =  vkSurfaceCapabilitiesKHR.currentExtent;
                return;
            }

            int width, height;
            glfwGetFramebufferSize
            (pGLFWwindow, &width, &height);

            vkExtent2D.width = static_cast<uint32_t>(width);
            vkExtent2D.height = static_cast<uint32_t>(height);

            vkExtent2D.width =
            clamp(vkExtent2D.width,
            vkSurfaceCapabilitiesKHR.minImageExtent.width,
            vkSurfaceCapabilitiesKHR.maxImageExtent.width);
            vkExtent2D.height =
            clamp(vkExtent2D.height,
            vkSurfaceCapabilitiesKHR.minImageExtent.height,
            vkSurfaceCapabilitiesKHR.maxImageExtent.height);
        }

        void refreshSurfaceState()
        {
            getVkSurfaceCapabilitiesKHR();
            pickVkSurfaceFormatKHR();
            pickVkPresentModeKHR();
            chooseVkExtent2D();
        }

        void checkVkSampleCountFlagBits()
        {
            VkSampleCountFlags counts = 
            vkPhysicalDeviceProperties.limits.framebufferColorSampleCounts &
            vkPhysicalDeviceProperties.limits.framebufferDepthSampleCounts;

            if(counts & VK_SAMPLE_COUNT_64_BIT){maxVkSampleCountFlagBits = VK_SAMPLE_COUNT_64_BIT;}
            else if(counts & VK_SAMPLE_COUNT_32_BIT){maxVkSampleCountFlagBits = VK_SAMPLE_COUNT_32_BIT;}
            else if(counts & VK_SAMPLE_COUNT_16_BIT){maxVkSampleCountFlagBits = VK_SAMPLE_COUNT_16_BIT;}
            else if(counts & VK_SAMPLE_COUNT_8_BIT){maxVkSampleCountFlagBits = VK_SAMPLE_COUNT_8_BIT;}
            else if(counts & VK_SAMPLE_COUNT_4_BIT){maxVkSampleCountFlagBits = VK_SAMPLE_COUNT_4_BIT;}
            else if(counts & VK_SAMPLE_COUNT_2_BIT){maxVkSampleCountFlagBits = VK_SAMPLE_COUNT_2_BIT;}
            else {maxVkSampleCountFlagBits = VK_SAMPLE_COUNT_1_BIT;}
 
            if(vkSampleCountFlagBits > maxVkSampleCountFlagBits)
            {
                vkSampleCountFlagBits = maxVkSampleCountFlagBits;
            }
        }

        VkFormat findSupportedFormat(std::vector<VkFormat>& vkFormats, const VkFormatFeatureFlags vkFormatFeatureFlags)
        {

            for(size_t i = 0; i < vkFormats.size(); i++)
            {
                VkFormatProperties properties;
                vkGetPhysicalDeviceFormatProperties
                (vkPhysicalDevice,
                vkFormats[i], &properties);

                if((properties.optimalTilingFeatures & vkFormatFeatureFlags) ==
                vkFormatFeatureFlags)
                {
                    return vkFormats[i];
                }    
            }
            LU_LOGE("findSupportedFormat", "no suitable VkFormat found", "")
        }

        void pickPhysicalDevice()
        {
            uint32_t count = 0;
            vkEnumeratePhysicalDevices
            (vkInstance, &count, nullptr);

            if(count == 0)
            {
                LU_LOGE("pickPhysicalDevice", "no vkPhysicalDevices", "found")
            }

            std::vector<VkPhysicalDevice> devices(count);

            vkEnumeratePhysicalDevices
            (vkInstance, &count, devices.data());

            bool found = false;
            for(size_t i = 0; i < devices.size(); i++)
            {
                if(fullfillsRequirements(devices[i]))
                {
                    vkPhysicalDevice = devices[i];
                    found = true;
                    break;
                }
            }

            if(!found)
            {
                LU_LOGE("pickPhysicalDevice", "no VkPhysicalDevice fullfills requirements", "")
            }

            pickQueueFamilyIndex();
            probeMLComputeCapabilities();
            pickVkSurfaceFormatKHR();
            pickVkPresentModeKHR();

            getVkPhysicalDeviceProperties();
            maxShadowViewports = std::min(vkPhysicalDeviceProperties.limits.maxViewports, 16u);
            getVkPhysicalDeviceMemoryProperties();
            getVkSurfaceCapabilitiesKHR();

            chooseVkExtent2D();

            checkVkSampleCountFlagBits();
            
            std::vector<VkFormat> depthVkFormats = 
            {
                VK_FORMAT_D32_SFLOAT,
                VK_FORMAT_D32_SFLOAT_S8_UINT,
                VK_FORMAT_D24_UNORM_S8_UINT
            };
            depthVkFormat = findSupportedFormat(
            depthVkFormats,
            VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT);

            std::vector<VkFormat> oitAccumFormats =
            {
                VK_FORMAT_R16G16B16A16_SFLOAT,
                VK_FORMAT_R32G32B32A32_SFLOAT
            };
            oitAccumVkFormat = findSupportedFormat(
                oitAccumFormats,
                VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT |
                VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT |
                VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT);

            std::vector<VkFormat> oitRevealFormats =
            {
                VK_FORMAT_R16_SFLOAT,
                VK_FORMAT_R8_UNORM
            };
            oitRevealVkFormat = findSupportedFormat(
                oitRevealFormats,
                VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT |
                VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT |
                VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT);
            
            #ifdef LU_DEBUG
            LU_LOGI("PhysicalDevice", vkPhysicalDeviceProperties.deviceName, "picked")
            #endif
        }

        uint32_t findMemoryType
        (uint32_t typeFilter, VkMemoryPropertyFlags properties,
        VkPhysicalDevice vkPhysicalDevice)
        {

            for(uint32_t i = 0; i < vkPhysicalDeviceMemoryProperties.memoryTypeCount; i++)
            {
                if((typeFilter&(1<<i)) &&
                (vkPhysicalDeviceMemoryProperties.memoryTypes[i].propertyFlags & properties)
                == properties)
                {
                    return i;
                }
            }

            LU_LOGE("findMemoryType", "failed to find suitable memory type", "")
        }
    }
}
