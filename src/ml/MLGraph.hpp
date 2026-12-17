#pragma once

#include "MLOperator.hpp"

#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace Lu::ML {

    struct GraphNodeDesc {
        NodeId id{kInvalidNodeId};
        std::string name{};
        std::shared_ptr<ElementaryOperator> op{};
        std::vector<TensorId> inputs{};
        std::vector<TensorId> params{};
        std::vector<TensorId> outputs{};
    };

    // Wave-grouped topological schedule + liveness-interval memory pooling plan.
    struct CompiledSchedule {
        // Each wave contains nodes with no intra-wave dependencies (can run in parallel).
        std::vector<std::vector<NodeId>> waves{};

        // Liveness interval [firstWave, lastWave] for every TensorId in the graph.
        struct Liveness {
            uint32_t firstWave{UINT32_MAX};
            uint32_t lastWave{0};
        };
        std::vector<Liveness> tensorLiveness{};

        // Transient BufferND tensors are assigned to reusable pool slots to minimize VRAM.
        // poolSlot[tensorId] == UINT32_MAX for non-transient or Image tensors.
        std::vector<uint32_t> transientPoolSlot{};
        uint32_t numTransientPoolSlots{0};

        // Zero-copy view aliasing: aliasOf[tensorId] == root TensorId (or kInvalidTensorId if owning).
        std::vector<TensorId> aliasOf{};
    };

    // ComputationalGraphArchitecture G = (V, E, tau_in, tau_out, Theta)
    // Pure architecture descriptor (no GPU allocations). Mapped to FunctionSpace F(G) by FunctionSpaceFunctor.
    class ComputationalGraphArchitecture {
    public:
        explicit ComputationalGraphArchitecture(std::string name = "UnnamedGraph")
            : name_(std::move(name)) {}

        TensorId addInput(
            const std::string& name,
            const TensorShape& sampleShape,
            DType dtype = DType::FP32,
            TensorStorageKind storageKind = TensorStorageKind::BufferND,
            VkFormat imageFormat = VK_FORMAT_UNDEFINED,
            BatchAxisMode batchMode = BatchAxisMode::SampleBatched);

        TensorId addParameter(
            const std::string& name,
            const TensorShape& shape,
            DType dtype = DType::FP32);

        TensorId addState(
            const std::string& name,
            const TensorShape& sampleShape,
            DType dtype = DType::FP32,
            TensorStorageKind storageKind = TensorStorageKind::BufferND,
            VkFormat imageFormat = VK_FORMAT_UNDEFINED,
            BatchAxisMode batchMode = BatchAxisMode::SampleBatched);

        // Appends an ElementaryOperator node and creates its inferred output TensorIds.
        std::vector<TensorId> addNode(
            const std::string& name,
            std::shared_ptr<ElementaryOperator> op,
            const std::vector<TensorId>& inputs,
            const std::vector<TensorId>& params = {});

        void markOutput(TensorId tensorId);

        // Runs Kahn's topological sort, parallel wave grouping, and liveness-based transient pooling.
        CompiledSchedule compileSchedule() const;

        // Builds the flat ParameterSpace Theta(G) ~= R^P with 16-byte aligned slice offsets.
        ParameterSpace buildParameterSpace() const;

        const std::string& name() const noexcept { return name_; }
        const std::vector<TensorPortDesc>& tensors() const noexcept { return tensors_; }
        const std::vector<GraphNodeDesc>& nodes() const noexcept { return nodes_; }
        const std::vector<TensorId>& inputIds() const noexcept { return inputIds_; }
        const std::vector<TensorId>& parameterIds() const noexcept { return parameterIds_; }
        const std::vector<TensorId>& stateIds() const noexcept { return stateIds_; }
        const std::vector<TensorId>& outputIds() const noexcept { return outputIds_; }

        TensorId findTensorByName(const std::string& name) const noexcept;

    private:
        std::string name_{};
        std::vector<TensorPortDesc> tensors_{};
        std::vector<GraphNodeDesc> nodes_{};
        std::vector<TensorId> inputIds_{};
        std::vector<TensorId> parameterIds_{};
        std::vector<TensorId> stateIds_{};
        std::vector<TensorId> outputIds_{};
        std::unordered_map<std::string, TensorId> nameToTensor_{};
    };

} // namespace Lu::ML
