#include "MLBarrierPlanner.hpp"

#include <algorithm>

namespace Lu::ML {

    std::vector<WaveBarrierPlan> BarrierPlanner::buildPlan(
        const ComputationalGraphArchitecture& arch,
        const CompiledSchedule& schedule) {
        const size_t numWaves = schedule.waves.size();
        std::vector<WaveBarrierPlan> plans(numWaves);
        const auto& tensors = arch.tensors();
        const auto& nodes = arch.nodes();

        for (size_t w = 0; w < numWaves; ++w) {
            auto& plan = plans[w];
            // Between consecutive waves, emit a compute->compute memory barrier (waves are non-empty DAG stages).
            plan.needsComputeToComputeBarrier = (w > 0);

            for (NodeId nid : schedule.waves[w]) {
                const auto& node = nodes[nid];
                auto collectImg = [&](TensorId tid) {
                    if (tensors[tid].storageKind != TensorStorageKind::BufferND) {
                        if (std::find(plan.imageTensorsToGeneralBeforeWave.begin(),
                                      plan.imageTensorsToGeneralBeforeWave.end(), tid) ==
                            plan.imageTensorsToGeneralBeforeWave.end()) {
                            plan.imageTensorsToGeneralBeforeWave.push_back(tid);
                        }
                    }
                };
                for (TensorId tid : node.inputs) collectImg(tid);
                for (TensorId tid : node.outputs) collectImg(tid);
            }
        }

        if (numWaves > 0) {
            auto& lastPlan = plans.back();
            for (TensorId outId : arch.outputIds()) {
                if (tensors[outId].storageKind != TensorStorageKind::BufferND) {
                    lastPlan.outputImagesToShaderReadAfterGraph.push_back(outId);
                }
            }
        }

        return plans;
    }

    void BarrierPlanner::recordComputeBarrier(VkCommandBuffer cmd) {
        VkMemoryBarrier2 barrier{};
        barrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2;
        barrier.srcStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
        barrier.srcAccessMask = VK_ACCESS_2_SHADER_WRITE_BIT;
        barrier.dstStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
        barrier.dstAccessMask = VK_ACCESS_2_SHADER_READ_BIT | VK_ACCESS_2_SHADER_WRITE_BIT;

        VkDependencyInfo dep{};
        dep.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
        dep.memoryBarrierCount = 1;
        dep.pMemoryBarriers = &barrier;
        vkCmdPipelineBarrier2(cmd, &dep);
    }

} // namespace Lu::ML
