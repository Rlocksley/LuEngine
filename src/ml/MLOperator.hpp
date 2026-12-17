#pragma once

#include "MLFunctionalTypes.hpp"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace Lu::ML {

    struct DispatchGrid {
        uint32_t x{1};
        uint32_t y{1};
        uint32_t z{1};
    };

    // Compiled Vulkan compute pipeline handle owned by a FunctionSpace for one ElementaryOperator.
    struct CompiledOperatorPipeline {
        VkDescriptorSetLayout descriptorSetLayout{VK_NULL_HANDLE};
        VkPipelineLayout pipelineLayout{VK_NULL_HANDLE};
        VkPipeline pipeline{VK_NULL_HANDLE};
        uint32_t storageImageBindingCount{0};

        void destroy();
    };

    // Context passed to ElementaryOperator::emitAdjointNodes when AdjointGraphBuilder
    // constructs the reverse-mode Fréchet adjoint DAG G*.
    class ComputationalGraphArchitecture;
    struct AdjointEmitResult {
        std::vector<TensorId> dInputs{}; // same size as forward node.inputs (kInvalidTensorId if unused)
        std::vector<TensorId> dParams{}; // same size as forward node.params (kInvalidTensorId if unused)
    };

    // ElementaryOperator g_v : prod T_{v,i} -> prod T'_{v,j}
    // Represents a single Vulkan compute shader node in a ComputationalGraphArchitecture.
    class ElementaryOperator {
    public:
        virtual ~ElementaryOperator() = default;

        virtual std::string opType() const = 0;
        virtual std::string spirvPath() const = 0;
        virtual uint32_t pushConstantSize() const = 0;
        virtual uint32_t storageImageBindingCount() const { return 0; }
        virtual bool supportsAdjoint() const noexcept { return false; }
        virtual bool isZeroCopyView() const noexcept { return false; }

        // Emits reverse-mode Fréchet pullback nodes (VJP) into `trainArch`.
        virtual AdjointEmitResult emitAdjointNodes(
            ComputationalGraphArchitecture& /*trainArch*/,
            const std::string& /*nodeName*/,
            const std::vector<TensorId>& /*fwdInputs*/,
            const std::vector<TensorId>& /*fwdParams*/,
            const std::vector<TensorId>& /*fwdOutputs*/,
            const std::vector<TensorId>& /*dOutputs*/) const {
            LU_ASSERT(false, "ElementaryOperator", "emitAdjointNodes",
                "Operator does not implement reverse-mode Fréchet adjoint.");
            return {};
        }

        // Infers output port descriptors given the resolved input/parameter port descriptors.
        virtual std::vector<TensorPortDesc> inferOutputs(
            const std::vector<TensorPortDesc>& inputs,
            const std::vector<TensorPortDesc>& params) const = 0;

        // Computes vkCmdDispatch(x, y, z) for the current ExecutionContext (scales with activeBatchSize).
        virtual DispatchGrid computeWorkgroups(
            const ExecutionContext& ctx,
            const std::vector<TensorView>& inputs,
            const std::vector<TensorView>& params,
            const std::vector<TensorView>& outputs) const = 0;

        // Fills the push constant byte buffer (size == pushConstantSize()) for this dispatch.
        virtual void writePushConstants(
            const ExecutionContext& ctx,
            const std::vector<TensorView>& inputs,
            const std::vector<TensorView>& params,
            const std::vector<TensorView>& outputs,
            void* dstPushConstants) const = 0;
    };

    // Convenient lambda-backed ElementaryOperator for custom compute shaders in Games or tests.
    class CustomComputeOperator final : public ElementaryOperator {
    public:
        using InferFn = std::function<std::vector<TensorPortDesc>(
            const std::vector<TensorPortDesc>&, const std::vector<TensorPortDesc>&)>;
        using GridFn = std::function<DispatchGrid(
            const ExecutionContext&,
            const std::vector<TensorView>&,
            const std::vector<TensorView>&,
            const std::vector<TensorView>&)>;
        using PushFn = std::function<void(
            const ExecutionContext&,
            const std::vector<TensorView>&,
            const std::vector<TensorView>&,
            const std::vector<TensorView>&,
            void*)>;

        CustomComputeOperator(
            std::string typeName,
            std::string spvPath,
            uint32_t pcSize,
            uint32_t imageBindings,
            InferFn inferFn,
            GridFn gridFn,
            PushFn pushFn)
            : typeName_(std::move(typeName))
            , spvPath_(std::move(spvPath))
            , pcSize_(pcSize)
            , imageBindings_(imageBindings)
            , inferFn_(std::move(inferFn))
            , gridFn_(std::move(gridFn))
            , pushFn_(std::move(pushFn)) {}

        std::string opType() const override { return typeName_; }
        std::string spirvPath() const override { return spvPath_; }
        uint32_t pushConstantSize() const override { return pcSize_; }
        uint32_t storageImageBindingCount() const override { return imageBindings_; }

        std::vector<TensorPortDesc> inferOutputs(
            const std::vector<TensorPortDesc>& inputs,
            const std::vector<TensorPortDesc>& params) const override {
            return inferFn_(inputs, params);
        }

        DispatchGrid computeWorkgroups(
            const ExecutionContext& ctx,
            const std::vector<TensorView>& inputs,
            const std::vector<TensorView>& params,
            const std::vector<TensorView>& outputs) const override {
            return gridFn_(ctx, inputs, params, outputs);
        }

        void writePushConstants(
            const ExecutionContext& ctx,
            const std::vector<TensorView>& inputs,
            const std::vector<TensorView>& params,
            const std::vector<TensorView>& outputs,
            void* dstPushConstants) const override {
            pushFn_(ctx, inputs, params, outputs, dstPushConstants);
        }

    private:
        std::string typeName_;
        std::string spvPath_;
        uint32_t pcSize_;
        uint32_t imageBindings_;
        InferFn inferFn_;
        GridFn gridFn_;
        PushFn pushFn_;
    };

    // Compiles an ElementaryOperator's SPIR-V into a Vulkan compute pipeline.
    CompiledOperatorPipeline CompileOperatorPipeline(const ElementaryOperator& op);

} // namespace Lu::ML
