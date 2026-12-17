#pragma once

#include "MLGraph.hpp"

#include <cstdint>
#include <vector>

namespace Lu::ML {

    // Precompiled Vulkan 1.3 synchronization2 barrier plan between DAG execution waves.
    struct WaveBarrierPlan {
        bool needsComputeToComputeBarrier{false};
        std::vector<TensorId> imageTensorsToGeneralBeforeWave{};
        std::vector<TensorId> outputImagesToShaderReadAfterGraph{};
    };

    class BarrierPlanner {
    public:
        static std::vector<WaveBarrierPlan> buildPlan(
            const ComputationalGraphArchitecture& arch,
            const CompiledSchedule& schedule);

        // Emits a Vulkan 1.3 compute-to-compute memory barrier via vkCmdPipelineBarrier2.
        static void recordComputeBarrier(VkCommandBuffer cmd);
    };

} // namespace Lu::ML
