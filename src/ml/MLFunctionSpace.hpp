#pragma once

#include "MLGraph.hpp"
#include "MLBarrierPlanner.hpp"
#include "MLTensorTransfer.hpp"

#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace Lu::ML {

    // FunctionSpace F(G) = Phi(G)
    // Owns the compiled Vulkan compute pipelines, wave schedule, barrier plan, and ParameterSpace layout
    // shared by any number of FunctionPoint instances (agents/models) with architecture G.
    class FunctionSpace {
    public:
        FunctionSpace(ComputationalGraphArchitecture architecture,
                      CompiledSchedule schedule,
                      std::vector<WaveBarrierPlan> barrierPlans,
                      ParameterSpace parameterSpace,
                      std::vector<CompiledOperatorPipeline> pipelines);
        ~FunctionSpace();

        FunctionSpace(const FunctionSpace&) = delete;
        FunctionSpace& operator=(const FunctionSpace&) = delete;
        FunctionSpace(FunctionSpace&&) noexcept = default;
        FunctionSpace& operator=(FunctionSpace&&) noexcept = default;

        const ComputationalGraphArchitecture& architecture() const noexcept { return architecture_; }
        const CompiledSchedule& schedule() const noexcept { return schedule_; }
        const std::vector<WaveBarrierPlan>& barrierPlans() const noexcept { return barrierPlans_; }
        const ParameterSpace& parameterSpace() const noexcept { return parameterSpace_; }
        const CompiledOperatorPipeline& pipelineForNode(NodeId nid) const noexcept { return pipelines_[nid]; }

    private:
        ComputationalGraphArchitecture architecture_;
        CompiledSchedule schedule_;
        std::vector<WaveBarrierPlan> barrierPlans_;
        ParameterSpace parameterSpace_;
        std::vector<CompiledOperatorPipeline> pipelines_;
    };

    // Realization Functor Phi : CompGraph -> FuncSpace
    class FunctionSpaceFunctor {
    public:
        static std::shared_ptr<FunctionSpace> realize(const ComputationalGraphArchitecture& arch);
    };

    // Point f_theta = Phi_G(theta) in F(G).
    // Holds a specific GPU parameter vector theta in R^P, input/output/state tensors, pooled transient
    // buffers (sized for maxBatchSize), and dispatches at any runtime activeBatchSize in [1..maxBatchSize].
    class FunctionPoint {
    public:
        FunctionPoint(std::shared_ptr<FunctionSpace> space, uint32_t maxBatchSize = 1);
        ~FunctionPoint();

        FunctionPoint(const FunctionPoint&) = delete;
        FunctionPoint& operator=(const FunctionPoint&) = delete;

        // Records the entire DAG execution (waves + vkCmdPipelineBarrier2) into cmd for ctx.activeBatchSize.
        void recordExecute(VkCommandBuffer cmd, const ExecutionContext& ctx);

        // Accessors for GPU tensors by TensorId or name.
        BufferTensor& parameterBuffer() noexcept { return parameterBuffer_; }
        const BufferTensor& parameterBuffer() const noexcept { return parameterBuffer_; }
        bool hasParameters() const noexcept { return parameterBuffer_.valid(); }

        BufferTensor* bufferTensor(TensorId id) noexcept;
        const BufferTensor* bufferTensor(TensorId id) const noexcept;
        ImageTensor* imageTensor(TensorId id) noexcept;
        const ImageTensor* imageTensor(TensorId id) const noexcept;

        TensorView resolveTensorView(TensorId id, uint32_t activeBatchSize) const;

        const std::shared_ptr<FunctionSpace>& space() const noexcept { return space_; }
        uint32_t maxBatchSize() const noexcept { return maxBatchSize_; }

    private:
        void allocateTensors();
        void createImageDescriptors();

        std::shared_ptr<FunctionSpace> space_;
        uint32_t maxBatchSize_{1};

        // Single flat GPU buffer holding theta in R^P (all parameters packed).
        BufferTensor parameterBuffer_{};

        // Pooled transient BufferND allocations indexed by transientPoolSlot.
        std::vector<BufferTensor> transientPoolBuffers_{};

        // Dedicated BufferTensor / ImageTensor per non-pooled TensorId.
        std::unordered_map<TensorId, BufferTensor> dedicatedBuffers_{};
        std::unordered_map<TensorId, ImageTensor> imageTensors_{};

        // Descriptor pool & per-node descriptor sets for nodes that bind storage ImageTensors.
        VkDescriptorPool descriptorPool_{VK_NULL_HANDLE};
        std::vector<VkDescriptorSet> nodeDescriptorSets_{};
    };

} // namespace Lu::ML
