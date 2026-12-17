#include "Device.hpp"
#include "PhysicalDevice.hpp"

namespace Lu
{
    namespace Core
    {

        void createDevice()
        {
            float priority = 1.f;
            std::vector<VkDeviceQueueCreateInfo> queueCreateInfos;
            {
                VkDeviceQueueCreateInfo queueCreateInfo{};
                queueCreateInfo.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
                queueCreateInfo.queueFamilyIndex = queueFamilyIndex;
                queueCreateInfo.queueCount = 1;
                queueCreateInfo.pQueuePriorities = &priority;
                queueCreateInfos.push_back(queueCreateInfo);
            }
            if (hasDedicatedComputeQueue && computeQueueFamilyIndex != queueFamilyIndex) {
                VkDeviceQueueCreateInfo computeQueueInfo{};
                computeQueueInfo.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
                computeQueueInfo.queueFamilyIndex = computeQueueFamilyIndex;
                computeQueueInfo.queueCount = 1;
                computeQueueInfo.pQueuePriorities = &priority;
                queueCreateInfos.push_back(computeQueueInfo);
            }

            std::vector<const char*> enabledExtensions = deviceExtensions;
            #ifdef VK_KHR_COOPERATIVE_MATRIX_EXTENSION_NAME
            if (supportsCooperativeMatrixKHR) {
                enabledExtensions.push_back(VK_KHR_COOPERATIVE_MATRIX_EXTENSION_NAME);
            }
            #endif

            // Enforce strictly zero VK_NV_* vendor extensions.
            for (const char* ext : enabledExtensions) {
                LU_ASSERT(std::strncmp(ext, "VK_NV_", 6) != 0,
                    "Device", "createDevice", "VK_NV_* vendor extensions are forbidden by MLStrategy.");
            }

            void* pNextTail = nullptr;

            #ifdef VK_KHR_COOPERATIVE_MATRIX_EXTENSION_NAME
            VkPhysicalDeviceCooperativeMatrixFeaturesKHR coopMatFeatures{};
            if (supportsCooperativeMatrixKHR) {
                coopMatFeatures.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_COOPERATIVE_MATRIX_FEATURES_KHR;
                coopMatFeatures.cooperativeMatrix = VK_TRUE;
                coopMatFeatures.pNext = pNextTail;
                pNextTail = &coopMatFeatures;
            }
            #endif

            VkPhysicalDeviceMaintenance5FeaturesKHR maintenance5Features{};
            maintenance5Features.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_5_FEATURES_KHR;
            maintenance5Features.maintenance5 = VK_TRUE;
            maintenance5Features.pNext = pNextTail;

            VkPhysicalDeviceDeviceGeneratedCommandsFeaturesEXT dgcFeatures{};
            dgcFeatures.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DEVICE_GENERATED_COMMANDS_FEATURES_EXT;
            dgcFeatures.deviceGeneratedCommands = VK_TRUE;
            dgcFeatures.pNext = &maintenance5Features;

            VkPhysicalDeviceVulkan13Features vulkan13Features{};
            vulkan13Features.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
            vulkan13Features.dynamicRendering = VK_TRUE;
            vulkan13Features.synchronization2 = VK_TRUE;
            vulkan13Features.shaderDemoteToHelperInvocation = VK_TRUE;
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
            vulkan12Features.shaderFloat16 = supportsShaderFloat16 ? VK_TRUE : VK_FALSE;
            vulkan12Features.vulkanMemoryModel = supportsVulkanMemoryModel ? VK_TRUE : VK_FALSE;
            vulkan12Features.vulkanMemoryModelDeviceScope = supportsVulkanMemoryModelDeviceScope ? VK_TRUE : VK_FALSE;
            vulkan12Features.pNext = &vulkan13Features;
            
            // Enable Vulkan 1.1 features (multiview is a promoted feature, so enable it here)
            VkPhysicalDeviceVulkan11Features vulkan11Features{};
            vulkan11Features.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES;
            vulkan11Features.shaderDrawParameters = VK_TRUE;
            vulkan11Features.multiview = VK_TRUE; // Enable multiview (promoted to core in Vulkan 1.1)
            vulkan11Features.storageBuffer16BitAccess = supportsStorageBuffer16BitAccess ? VK_TRUE : VK_FALSE;
            vulkan11Features.uniformAndStorageBuffer16BitAccess = supportsUniformAndStorageBuffer16BitAccess ? VK_TRUE : VK_FALSE;
            vulkan11Features.pNext = &vulkan12Features;

            VkDeviceCreateInfo createInfo{};
            createInfo.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
            createInfo.enabledLayerCount = 0;
            createInfo.ppEnabledLayerNames = nullptr;
            createInfo.queueCreateInfoCount = static_cast<uint32_t>(queueCreateInfos.size());
            createInfo.pQueueCreateInfos = queueCreateInfos.data();
            createInfo.pEnabledFeatures = nullptr;
            createInfo.enabledExtensionCount = static_cast<uint32_t>(enabledExtensions.size()); 
            createInfo.ppEnabledExtensionNames = enabledExtensions.data();

            VkPhysicalDeviceFeatures2 enabledFeatures2{};
            enabledFeatures2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
            enabledFeatures2.features.samplerAnisotropy = VK_TRUE;
            enabledFeatures2.features.multiDrawIndirect = VK_TRUE;
            enabledFeatures2.features.shaderInt64 = VK_TRUE;
            enabledFeatures2.features.independentBlend = VK_TRUE;
            enabledFeatures2.features.shaderClipDistance = VK_TRUE;
            enabledFeatures2.features.depthClamp = VK_TRUE;
            enabledFeatures2.features.multiViewport = VK_TRUE;
            enabledFeatures2.pNext = &vulkan11Features;
            createInfo.pNext = &enabledFeatures2;

            LU_CHECK_VULKAN
            (vkCreateDevice
            (vkPhysicalDevice,
            &createInfo,
            nullptr,
            &vkDevice),
            "createDevice",
            "vkCreateDevice")

            vkCreateIndirectCommandsLayoutEXT = reinterpret_cast<PFN_vkCreateIndirectCommandsLayoutEXT>(
                vkGetDeviceProcAddr(vkDevice, "vkCreateIndirectCommandsLayoutEXT"));
            vkDestroyIndirectCommandsLayoutEXT = reinterpret_cast<PFN_vkDestroyIndirectCommandsLayoutEXT>(
                vkGetDeviceProcAddr(vkDevice, "vkDestroyIndirectCommandsLayoutEXT"));
            vkGetGeneratedCommandsMemoryRequirementsEXT = reinterpret_cast<PFN_vkGetGeneratedCommandsMemoryRequirementsEXT>(
                vkGetDeviceProcAddr(vkDevice, "vkGetGeneratedCommandsMemoryRequirementsEXT"));
            vkCmdExecuteGeneratedCommandsEXT = reinterpret_cast<PFN_vkCmdExecuteGeneratedCommandsEXT>(
                vkGetDeviceProcAddr(vkDevice, "vkCmdExecuteGeneratedCommandsEXT"));
            LU_ASSERT(vkCreateIndirectCommandsLayoutEXT && vkDestroyIndirectCommandsLayoutEXT &&
                vkGetGeneratedCommandsMemoryRequirementsEXT && vkCmdExecuteGeneratedCommandsEXT,
                "Device", "createDevice", "DGC extension procedures are unavailable.")

            #ifdef LU_DEBUG
            LU_LOGI("Device", "created", "")
            #endif
        }

        void destroyDevice()
        {
            vkDestroyDevice
            (vkDevice,
            nullptr);

            vkDevice = VK_NULL_HANDLE;
        }
    }
}