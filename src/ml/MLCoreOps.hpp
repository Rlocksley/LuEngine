#pragma once

#include "MLGraph.hpp"
#include "PhysicalDevice.hpp"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace Lu::ML {

    enum class GemmPrecision : uint8_t {
        FP32Tiled          = 0,
        CoopMatFP16ToFP32  = 1 // Uses VK_KHR_cooperative_matrix (16x16x16) if supported, else FP32Tiled
    };

    enum class ActivationKind : uint32_t {
        ReLU      = 0,
        LeakyReLU = 1,
        Tanh      = 2,
        Sigmoid   = 3,
        GELU      = 4
    };

    inline const char* activationName(ActivationKind kind) noexcept {
        switch (kind) {
            case ActivationKind::ReLU:      return "ReLU";
            case ActivationKind::LeakyReLU: return "LeakyReLU";
            case ActivationKind::Tanh:      return "Tanh";
            case ActivationKind::Sigmoid:   return "Sigmoid";
            case ActivationKind::GELU:      return "GELU";
        }
        return "Unknown";
    }

    // Resolves the SPIR-V path for GEMM, automatically falling back to FP32 tiled if CoopMat is unavailable.
    inline std::string resolveGemmSpirv(GemmPrecision precision) {
        if (precision == GemmPrecision::CoopMatFP16ToFP32 && Core::supportsCooperativeMatrixKHR) {
            return "shader/ml/ml_gemm_coopmat.comp.spv";
        }
        return "shader/ml/ml_gemm_tiled.comp.spv";
    }

    // AffineMapOperator: Y[N, outDim] = X[N, inDim] * W[outDim, inDim]^T + b[outDim]
    class AffineMapOperator final : public ElementaryOperator {
    public:
        AffineMapOperator(uint32_t inDim, uint32_t outDim, bool hasBias = true,
                          GemmPrecision precision = GemmPrecision::FP32Tiled)
            : inDim_(inDim), outDim_(outDim), hasBias_(hasBias), precision_(precision) {}

        std::string opType() const override { return "AffineMap"; }
        std::string spirvPath() const override { return resolveGemmSpirv(precision_); }
        uint32_t pushConstantSize() const override { return 48u; }
        bool supportsAdjoint() const noexcept override { return true; }

        std::vector<TensorPortDesc> inferOutputs(
            const std::vector<TensorPortDesc>& inputs,
            const std::vector<TensorPortDesc>& params) const override;

        DispatchGrid computeWorkgroups(
            const ExecutionContext& ctx,
            const std::vector<TensorView>& inputs,
            const std::vector<TensorView>& params,
            const std::vector<TensorView>& outputs) const override;

        void writePushConstants(
            const ExecutionContext& ctx,
            const std::vector<TensorView>& inputs,
            const std::vector<TensorView>& params,
            const std::vector<TensorView>& outputs,
            void* dstPushConstants) const override;

        AdjointEmitResult emitAdjointNodes(
            ComputationalGraphArchitecture& trainArch,
            const std::string& nodeName,
            const std::vector<TensorId>& fwdInputs,
            const std::vector<TensorId>& fwdParams,
            const std::vector<TensorId>& fwdOutputs,
            const std::vector<TensorId>& dOutputs) const override;

        uint32_t inDim() const noexcept { return inDim_; }
        uint32_t outDim() const noexcept { return outDim_; }
        bool hasBias() const noexcept { return hasBias_; }
        GemmPrecision precision() const noexcept { return precision_; }

    private:
        uint32_t inDim_;
        uint32_t outDim_;
        bool hasBias_;
        GemmPrecision precision_;
    };

    // Elementwise Activation Operator (forward + reverse-mode VJP).
    class ActivationOperator final : public ElementaryOperator {
    public:
        explicit ActivationOperator(ActivationKind kind, float leakyAlpha = 0.01f)
            : kind_(kind), leakyAlpha_(leakyAlpha) {}

        std::string opType() const override { return activationName(kind_); }
        std::string spirvPath() const override { return "shader/ml/ml_elementwise.comp.spv"; }
        uint32_t pushConstantSize() const override { return 40u; }
        bool supportsAdjoint() const noexcept override { return true; }

        std::vector<TensorPortDesc> inferOutputs(
            const std::vector<TensorPortDesc>& inputs,
            const std::vector<TensorPortDesc>& params) const override;

        DispatchGrid computeWorkgroups(
            const ExecutionContext& ctx,
            const std::vector<TensorView>& inputs,
            const std::vector<TensorView>& params,
            const std::vector<TensorView>& outputs) const override;

        void writePushConstants(
            const ExecutionContext& ctx,
            const std::vector<TensorView>& inputs,
            const std::vector<TensorView>& params,
            const std::vector<TensorView>& outputs,
            void* dstPushConstants) const override;

        AdjointEmitResult emitAdjointNodes(
            ComputationalGraphArchitecture& trainArch,
            const std::string& nodeName,
            const std::vector<TensorId>& fwdInputs,
            const std::vector<TensorId>& fwdParams,
            const std::vector<TensorId>& fwdOutputs,
            const std::vector<TensorId>& dOutputs) const override;

    private:
        ActivationKind kind_;
        float leakyAlpha_;
    };

    // Elementwise Tensor Add Operator (Z = A + B, used for fan-out cotangent accumulation & residuals).
    class AddOperator final : public ElementaryOperator {
    public:
        std::string opType() const override { return "Add"; }
        std::string spirvPath() const override { return "shader/ml/ml_add.comp.spv"; }
        uint32_t pushConstantSize() const override { return 32u; }
        bool supportsAdjoint() const noexcept override { return true; }

        std::vector<TensorPortDesc> inferOutputs(
            const std::vector<TensorPortDesc>& inputs,
            const std::vector<TensorPortDesc>& params) const override;

        DispatchGrid computeWorkgroups(
            const ExecutionContext& ctx,
            const std::vector<TensorView>& inputs,
            const std::vector<TensorView>& params,
            const std::vector<TensorView>& outputs) const override;

        void writePushConstants(
            const ExecutionContext& ctx,
            const std::vector<TensorView>& inputs,
            const std::vector<TensorView>& params,
            const std::vector<TensorView>& outputs,
            void* dstPushConstants) const override;

        AdjointEmitResult emitAdjointNodes(
            ComputationalGraphArchitecture& trainArch,
            const std::string& nodeName,
            const std::vector<TensorId>& fwdInputs,
            const std::vector<TensorId>& fwdParams,
            const std::vector<TensorId>& fwdOutputs,
            const std::vector<TensorId>& dOutputs) const override;
    };

    // Image2D <-> BufferND bridge operator (mode 0 = ImageToBuffer, 1 = BufferToImage Viridis, 2 = Grayscale).
    class ImageBufferBridgeOperator final : public ElementaryOperator {
    public:
        ImageBufferBridgeOperator(uint32_t width, uint32_t height, uint32_t mode,
                                  float scale = 1.0f, float bias = 0.0f)
            : width_(width), height_(height), mode_(mode), scale_(scale), bias_(bias) {}

        std::string opType() const override { return mode_ == 0 ? "ImageToBuffer" : "BufferToImage"; }
        std::string spirvPath() const override { return "shader/ml/ml_image_buffer_bridge.comp.spv"; }
        uint32_t pushConstantSize() const override { return 32u; }
        uint32_t storageImageBindingCount() const override { return 1u; }
        bool supportsAdjoint() const noexcept override { return false; }

        std::vector<TensorPortDesc> inferOutputs(
            const std::vector<TensorPortDesc>& inputs,
            const std::vector<TensorPortDesc>& params) const override;

        DispatchGrid computeWorkgroups(
            const ExecutionContext& ctx,
            const std::vector<TensorView>& inputs,
            const std::vector<TensorView>& params,
            const std::vector<TensorView>& outputs) const override;

        void writePushConstants(
            const ExecutionContext& ctx,
            const std::vector<TensorView>& inputs,
            const std::vector<TensorView>& params,
            const std::vector<TensorView>& outputs,
            void* dstPushConstants) const override;

    private:
        uint32_t width_;
        uint32_t height_;
        uint32_t mode_;
        float scale_;
        float bias_;
    };

    // Softmax + Cross-Entropy Functional operators (Pass 0: per-sample softmax/loss/dLogits, Pass 1: mean reduce).
    std::shared_ptr<ElementaryOperator> MakeSoftmaxCrossEntropySampleOp(uint32_t numClasses);
    std::shared_ptr<ElementaryOperator> MakeSoftmaxCrossEntropyReduceOp();

    // MSE Functional operator (scalar mean MSE + analytic pullback dPred).
    std::shared_ptr<ElementaryOperator> MakeMSELossOp();

} // namespace Lu::ML
