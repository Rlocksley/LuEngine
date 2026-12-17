#include "MLDeviceCapabilities.hpp"

#include <sstream>

namespace Lu::ML {

    MLDeviceCapabilities QueryDeviceCapabilities() {
        MLDeviceCapabilities caps{};
        caps.deviceName = Core::vkPhysicalDeviceProperties.deviceName;
        caps.apiVersion = Core::vkPhysicalDeviceProperties.apiVersion;
        caps.graphicsComputeQueueFamily = Core::queueFamilyIndex;
        caps.computeQueueFamily = Core::computeQueueFamilyIndex;
        caps.hasDedicatedComputeQueue = Core::hasDedicatedComputeQueue;

        caps.supportsSynchronization2 = Core::supportsSynchronization2;
        caps.supportsTimelineSemaphore = Core::supportsTimelineSemaphore;
        caps.supportsScalarBlockLayout = Core::supportsScalarBlockLayout;
        caps.supportsBufferDeviceAddress = true;
        caps.supportsShaderFloat16 = Core::supportsShaderFloat16;
        caps.supportsStorageBuffer16BitAccess = Core::supportsStorageBuffer16BitAccess;
        caps.supportsUniformAndStorageBuffer16BitAccess = Core::supportsUniformAndStorageBuffer16BitAccess;

        caps.subgroupSize = Core::subgroupSize;
        caps.subgroupSupportedOperations = Core::subgroupSupportedOperations;

        caps.supportsCooperativeMatrixKHR = Core::supportsCooperativeMatrixKHR;
        caps.coopMatM = Core::coopMatM;
        caps.coopMatN = Core::coopMatN;
        caps.coopMatK = Core::coopMatK;

        caps.maxComputeWorkGroupInvocations =
            Core::vkPhysicalDeviceProperties.limits.maxComputeWorkGroupInvocations;
        caps.maxComputeSharedMemorySize =
            Core::vkPhysicalDeviceProperties.limits.maxComputeSharedMemorySize;
        caps.timestampPeriodNs =
            Core::vkPhysicalDeviceProperties.limits.timestampPeriod;
        return caps;
    }

    std::string MLDeviceCapabilities::summaryString() const {
        std::ostringstream os;
        os << "GPU: " << deviceName << "\n"
           << "Vulkan API: " << VK_VERSION_MAJOR(apiVersion) << "."
           << VK_VERSION_MINOR(apiVersion) << "." << VK_VERSION_PATCH(apiVersion) << "\n"
           << "Sync2: " << (supportsSynchronization2 ? "YES" : "NO")
           << " | TimelineSem: " << (supportsTimelineSemaphore ? "YES" : "NO")
           << " | BDA: " << (supportsBufferDeviceAddress ? "YES" : "NO") << "\n"
           << "FP16 Compute+16bitBuf: " << (supportsMixedPrecisionFP16() ? "YES" : "NO")
           << " | ScalarLayout: " << (supportsScalarBlockLayout ? "YES" : "NO") << "\n"
           << "Subgroup: size=" << subgroupSize
           << " arith=" << (supportsSubgroupArithmetic() ? "YES" : "NO") << "\n"
           << "VK_KHR_cooperative_matrix: "
           << (supportsCooperativeMatrixKHR
                   ? ("YES (" + std::to_string(coopMatM) + "x" +
                      std::to_string(coopMatN) + "x" + std::to_string(coopMatK) + " FP16->FP32)")
                   : "NO (tiled fallback)")
           << "\n"
           << "Async Compute Queue: "
           << (hasDedicatedComputeQueue
                   ? ("YES (family " + std::to_string(computeQueueFamily) + ")")
                   : ("NO (shared family " + std::to_string(graphicsComputeQueueFamily) + ")"))
           << " | SharedMem: " << (maxComputeSharedMemorySize / 1024u) << " KB";
        return os.str();
    }

} // namespace Lu::ML
