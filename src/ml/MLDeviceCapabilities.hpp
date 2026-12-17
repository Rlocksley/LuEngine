#pragma once

#include "Global.hpp"
#include "PhysicalDevice.hpp"
#include "Queue.hpp"

#include <cstdint>
#include <string>

namespace Lu::ML {

    // Immutable snapshot of probed Vulkan 1.3 / VK_KHR_* ML compute capabilities
    // (strictly core Vulkan 1.3 + VK_KHR_* extensions; zero VK_NV_* vendor extensions).
    struct MLDeviceCapabilities {
        std::string deviceName{};
        uint32_t apiVersion{0};
        uint32_t graphicsComputeQueueFamily{UINT32_MAX};
        uint32_t computeQueueFamily{UINT32_MAX};
        bool hasDedicatedComputeQueue{false};

        bool supportsSynchronization2{false};
        bool supportsTimelineSemaphore{false};
        bool supportsScalarBlockLayout{false};
        bool supportsBufferDeviceAddress{true};
        bool supportsShaderFloat16{false};
        bool supportsStorageBuffer16BitAccess{false};
        bool supportsUniformAndStorageBuffer16BitAccess{false};

        uint32_t subgroupSize{0};
        VkSubgroupFeatureFlags subgroupSupportedOperations{0};

        bool supportsCooperativeMatrixKHR{false};
        uint32_t coopMatM{0};
        uint32_t coopMatN{0};
        uint32_t coopMatK{0};

        uint32_t maxComputeWorkGroupInvocations{0};
        uint32_t maxComputeSharedMemorySize{0};
        float timestampPeriodNs{1.0f};

        bool supportsMixedPrecisionFP16() const noexcept {
            return supportsShaderFloat16 && supportsStorageBuffer16BitAccess;
        }

        bool supportsSubgroupArithmetic() const noexcept {
            constexpr VkSubgroupFeatureFlags kReq =
                VK_SUBGROUP_FEATURE_BASIC_BIT |
                VK_SUBGROUP_FEATURE_ARITHMETIC_BIT |
                VK_SUBGROUP_FEATURE_SHUFFLE_BIT |
                VK_SUBGROUP_FEATURE_BALLOT_BIT;
            return (subgroupSupportedOperations & kReq) == kReq;
        }

        std::string summaryString() const;
    };

    // Queries the currently initialized Lu::Core Vulkan physical device state.
    MLDeviceCapabilities QueryDeviceCapabilities();

} // namespace Lu::ML
