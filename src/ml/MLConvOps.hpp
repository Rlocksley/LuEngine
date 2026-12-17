#pragma once

#include "MLCoreOps.hpp"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace Lu::ML {

    // =========================================================================
    // Phase 4.1: Conv2D (im2col + Tiled/CoopMat GEMM + NCHW Layout, Atomic-Free Adjoint)
    // =========================================================================

    struct Conv2DConfig {
        uint32_t inChannels{1};
        uint32_t outChannels{6};
        uint32_t inH{32};
        uint32_t inW{32};
        uint32_t kH{5};
        uint32_t kW{5};
        uint32_t strideH{1};
        uint32_t strideW{1};
        uint32_t padH{0};
        uint32_t padW{0};
        bool     hasBias{true};
        GemmPrecision precision{GemmPrecision::FP32Tiled};

        uint32_t outH() const noexcept {
            return (inH + 2u * padH - kH) / strideH + 1u;
        }
        uint32_t outW() const noexcept {
            return (inW + 2u * padW - kW) / strideW + 1u;
        }
    };

    // im2col: X [N, inC, inH, inW] -> Col [N, outH*outW, inC*kH*kW]
    // Adjoint: atomic-free gather col2im: dCol -> dX [N, inC, inH, inW]
    class Im2Col2DOperator final : public ElementaryOperator {
    public:
        explicit Im2Col2DOperator(Conv2DConfig cfg) : cfg_(cfg) {}

        std::string opType() const override { return "Im2Col2D"; }
        std::string spirvPath() const override { return "shader/ml/ml_conv2d_im2col.comp.spv"; }
        uint32_t pushConstantSize() const override { return 72u; }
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
        Conv2DConfig cfg_;
    };

    // Conv2D GEMM stage: Col [N*HW_out, K] * W [outC, K]^T + b[outC] -> Y_nhwc [N, HW_out, outC]
    // Automatically uses VK_KHR_cooperative_matrix (16x16x16 FP16->FP32) when CoopMatFP16ToFP32 is selected.
    class Conv2DGemmOperator final : public ElementaryOperator {
    public:
        explicit Conv2DGemmOperator(Conv2DConfig cfg) : cfg_(cfg) {}

        std::string opType() const override { return "Conv2D_GEMM"; }
        std::string spirvPath() const override { return resolveGemmSpirv(cfg_.precision); }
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

    private:
        Conv2DConfig cfg_;
    };

    // Layout transpose: Y_nhwc [N, outH*outW, outC] -> Y_nchw [N, outC, outH, outW]
    // Adjoint: nchw -> nhwc transpose.
    class NHWCToNCHWOperator final : public ElementaryOperator {
    public:
        NHWCToNCHWOperator(uint32_t channels, uint32_t height, uint32_t width)
            : channels_(channels), height_(height), width_(width) {}

        std::string opType() const override { return "NHWCToNCHW"; }
        std::string spirvPath() const override { return "shader/ml/ml_conv2d_im2col.comp.spv"; }
        uint32_t pushConstantSize() const override { return 72u; }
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
        uint32_t channels_;
        uint32_t height_;
        uint32_t width_;
    };

    // High-level helper: creates W [outC, inC, kH, kW] (+ optional b [outC]) parameters and emits
    // Im2Col2D -> Conv2DGemm -> NHWCToNCHW, returning the NCHW output TensorId [N, outC, outH, outW].
    TensorId AddConv2DLayer(
        ComputationalGraphArchitecture& arch,
        const std::string& name,
        TensorId inputId,
        const Conv2DConfig& cfg);

    // =========================================================================
    // Phase 4.2: AvgPool2D, MaxPool2D, and Bell Labs Trainable Subsample2D
    // =========================================================================

    struct Pool2DConfig {
        uint32_t channels{6};
        uint32_t inH{28};
        uint32_t inW{28};
        uint32_t kH{2};
        uint32_t kW{2};
        uint32_t strideH{2};
        uint32_t strideW{2};
        uint32_t padH{0};
        uint32_t padW{0};

        uint32_t outH() const noexcept {
            return (inH + 2u * padH - kH) / strideH + 1u;
        }
        uint32_t outW() const noexcept {
            return (inW + 2u * padW - kW) / strideW + 1u;
        }
    };

    class AvgPool2DOperator final : public ElementaryOperator {
    public:
        explicit AvgPool2DOperator(Pool2DConfig cfg) : cfg_(cfg) {}

        std::string opType() const override { return "AvgPool2D"; }
        std::string spirvPath() const override { return "shader/ml/ml_pool2d.comp.spv"; }
        uint32_t pushConstantSize() const override { return 88u; }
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
        Pool2DConfig cfg_;
    };

    // MaxPool2D: outputs[0] = Y (FP32), outputs[1] = argmax indices (U32) for gather backward.
    class MaxPool2DOperator final : public ElementaryOperator {
    public:
        explicit MaxPool2DOperator(Pool2DConfig cfg) : cfg_(cfg) {}

        std::string opType() const override { return "MaxPool2D"; }
        std::string spirvPath() const override { return "shader/ml/ml_pool2d.comp.spv"; }
        uint32_t pushConstantSize() const override { return 88u; }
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
        Pool2DConfig cfg_;
    };

    // Yann LeCun's Bell Labs Trainable Subsampling Layer:
    //   y[n, c, oh, ow] = scale[c] * sum_{window} x + bias[c]
    // params[0] = scale [C] (named *_scale -> init 1.0), params[1] = bias [C] (init 0.0)
    class Subsample2DOperator final : public ElementaryOperator {
    public:
        explicit Subsample2DOperator(Pool2DConfig cfg) : cfg_(cfg) {}

        std::string opType() const override { return "Subsample2D"; }
        std::string spirvPath() const override { return "shader/ml/ml_pool2d.comp.spv"; }
        uint32_t pushConstantSize() const override { return 88u; }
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
        Pool2DConfig cfg_;
    };

    TensorId AddSubsample2DLayer(
        ComputationalGraphArchitecture& arch,
        const std::string& name,
        TensorId inputId,
        const Pool2DConfig& cfg);

    // =========================================================================
    // Phase 4.3: Zero-Copy Flatten / ReshapeView & Subgroup BatchNorm2D
    // =========================================================================

    // Zero-copy metadata reinterpretation of a BufferTensor BDA pointer (0 GPU dispatch cost!).
    class ReshapeViewOperator final : public ElementaryOperator {
    public:
        explicit ReshapeViewOperator(TensorShape targetSampleShape, std::string name = "ReshapeView")
            : targetShape_(targetSampleShape), opName_(std::move(name)) {}

        std::string opType() const override { return opName_; }
        std::string spirvPath() const override { return {}; }
        uint32_t pushConstantSize() const override { return 0u; }
        bool supportsAdjoint() const noexcept override { return true; }
        bool isZeroCopyView() const noexcept override { return true; }

        std::vector<TensorPortDesc> inferOutputs(
            const std::vector<TensorPortDesc>& inputs,
            const std::vector<TensorPortDesc>& params) const override;

        DispatchGrid computeWorkgroups(
            const ExecutionContext&,
            const std::vector<TensorView>&,
            const std::vector<TensorView>&,
            const std::vector<TensorView>&) const override { return {0, 0, 0}; }

        void writePushConstants(
            const ExecutionContext&,
            const std::vector<TensorView>&,
            const std::vector<TensorView>&,
            const std::vector<TensorView>&,
            void*) const override {}

        AdjointEmitResult emitAdjointNodes(
            ComputationalGraphArchitecture& trainArch,
            const std::string& nodeName,
            const std::vector<TensorId>& fwdInputs,
            const std::vector<TensorId>& fwdParams,
            const std::vector<TensorId>& fwdOutputs,
            const std::vector<TensorId>& dOutputs) const override;

    private:
        TensorShape targetShape_;
        std::string opName_;
    };

    // Convenience factory for zero-copy Flatten ([C, H, W] -> [C*H*W]).
    std::shared_ptr<ElementaryOperator> MakeFlattenOperator(uint32_t flatDim);

    struct BatchNorm2DConfig {
        uint32_t channels{6};
        uint32_t height{28};
        uint32_t width{28};
        float    eps{1e-5f};
        float    momentum{0.1f};
    };

    // High-level helper: creates gamma/beta parameters + runningMean/runningVar state tensors,
    // emits BatchNorm2D stats + normalize nodes (with exact analytic backward pass).
    TensorId AddBatchNorm2DLayer(
        ComputationalGraphArchitecture& arch,
        const std::string& name,
        TensorId inputId,
        const BatchNorm2DConfig& cfg);

    // =========================================================================
    // Phase 4.5 Helper: Feature-Map Grid Visualizer (NCHW Buffer -> Image2D)
    // =========================================================================

    struct FeatureMapVisConfig {
        uint32_t channels{6};
        uint32_t mapH{28};
        uint32_t mapW{28};
        uint32_t gridCols{6};
        uint32_t gridRows{1};
        uint32_t padPx{2};
        uint32_t mode{0}; // 0=Viridis(v*scale+bias), 1=Viridis(|v|*scale), 2=Grayscale(v*scale+bias)
        float    scale{0.5f};
        float    bias{0.5f};

        uint32_t outW() const noexcept { return gridCols * mapW + (gridCols > 0 ? (gridCols - 1u) * padPx : 0u); }
        uint32_t outH() const noexcept { return gridRows * mapH + (gridRows > 0 ? (gridRows - 1u) * padPx : 0u); }
    };

    class FeatureMapVisOperator final : public ElementaryOperator {
    public:
        explicit FeatureMapVisOperator(FeatureMapVisConfig cfg) : cfg_(cfg) {}

        std::string opType() const override { return "FeatureMapVis"; }
        std::string spirvPath() const override { return "shader/ml/ml_feature_map_vis.comp.spv"; }
        uint32_t pushConstantSize() const override { return 56u; }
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
        FeatureMapVisConfig cfg_;
    };

} // namespace Lu::ML
