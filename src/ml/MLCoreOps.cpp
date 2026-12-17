#include "MLCoreOps.hpp"

#include <cstring>

namespace Lu::ML {

    namespace {

        struct GemmPC {
            uint64_t aAddr;
            uint64_t bAddr;
            uint64_t biasAddr;
            uint64_t cAddr;
            uint32_t M;
            uint32_t N;
            uint32_t K;
            uint32_t flags; // BIT0=transA, BIT1=transB, BIT2=addBias, BIT3=accumC
        };
        static_assert(sizeof(GemmPC) == 48u);

        struct BiasGradPC {
            uint64_t dYAddr;
            uint64_t dBiasAddr;
            uint32_t M;
            uint32_t N;
            uint32_t accum;
            uint32_t pad;
        };
        static_assert(sizeof(BiasGradPC) == 32u);

        struct ElemPC {
            uint64_t xAddr;
            uint64_t dyAddr;
            uint64_t outAddr;
            uint32_t count;
            uint32_t opKind;
            uint32_t isBackward;
            float    alpha;
        };
        static_assert(sizeof(ElemPC) == 40u);

        struct AddPC {
            uint64_t aAddr;
            uint64_t bAddr;
            uint64_t outAddr;
            uint32_t count;
            uint32_t pad;
        };
        static_assert(sizeof(AddPC) == 32u);

        struct SoftmaxCEPC {
            uint64_t logitsAddr;
            uint64_t targetAddr;
            uint64_t probsAddr;
            uint64_t dLogitsAddr;
            uint64_t sampleLossAddr;
            uint64_t sampleAccAddr;
            uint32_t batchSize;
            uint32_t numClasses;
            uint32_t passMode;
            uint32_t pad;
        };
        static_assert(sizeof(SoftmaxCEPC) == 64u);

        struct MSEPC {
            uint64_t predAddr;
            uint64_t targetAddr;
            uint64_t dPredAddr;
            uint64_t lossOutAddr;
            uint32_t count;
            uint32_t pad;
        };
        static_assert(sizeof(MSEPC) == 40u);

        struct ImgBufPC {
            uint64_t bufAddr;
            uint32_t width;
            uint32_t height;
            uint32_t mode;
            float    scale;
            float    bias;
            uint32_t pad;
        };
        static_assert(sizeof(ImgBufPC) == 32u);

        // Internal adjoint GEMM operator for dX = dY * W and dW = dY^T * X
        class GemmAdjointOp final : public ElementaryOperator {
        public:
            enum class Role : uint8_t { InputGradDX, WeightGradDW };

            GemmAdjointOp(Role role, uint32_t inDim, uint32_t outDim, GemmPrecision precision)
                : role_(role), inDim_(inDim), outDim_(outDim), precision_(precision) {}

            std::string opType() const override {
                return (role_ == Role::InputGradDX) ? "AffineMap_dX" : "AffineMap_dW";
            }
            std::string spirvPath() const override { return resolveGemmSpirv(precision_); }
            uint32_t pushConstantSize() const override { return sizeof(GemmPC); }

            std::vector<TensorPortDesc> inferOutputs(
                const std::vector<TensorPortDesc>&,
                const std::vector<TensorPortDesc>&) const override {
                TensorPortDesc out{};
                out.dtype = DType::FP32;
                out.storageKind = TensorStorageKind::BufferND;
                if (role_ == Role::InputGradDX) {
                    out.sampleShape = TensorShape::contiguous({inDim_});
                    out.batchMode = BatchAxisMode::SampleBatched;
                } else {
                    out.sampleShape = TensorShape::contiguous({outDim_, inDim_});
                    out.batchMode = BatchAxisMode::BatchIndependent;
                }
                return {out};
            }

            DispatchGrid computeWorkgroups(
                const ExecutionContext& ctx,
                const std::vector<TensorView>&,
                const std::vector<TensorView>&,
                const std::vector<TensorView>&) const override {
                const uint32_t M = (role_ == Role::InputGradDX) ? ctx.activeBatchSize : outDim_;
                const uint32_t N = inDim_;
                return DispatchGrid{(N + 15u) / 16u, (M + 15u) / 16u, 1u};
            }

            void writePushConstants(
                const ExecutionContext& ctx,
                const std::vector<TensorView>& in,
                const std::vector<TensorView>&,
                const std::vector<TensorView>& out,
                void* dst) const override {
                GemmPC pc{};
                if (role_ == Role::InputGradDX) {
                    // in[0] = dY [B, outDim], in[1] = W [outDim, inDim] -> dX [B, inDim]
                    pc.aAddr = in[0].deviceAddress;
                    pc.bAddr = in[1].deviceAddress;
                    pc.biasAddr = 0;
                    pc.cAddr = out[0].deviceAddress;
                    pc.M = ctx.activeBatchSize;
                    pc.N = inDim_;
                    pc.K = outDim_;
                    pc.flags = 0u;
                } else {
                    // in[0] = dY [B, outDim] (transA=1), in[1] = X [B, inDim] -> dW [outDim, inDim]
                    pc.aAddr = in[0].deviceAddress;
                    pc.bAddr = in[1].deviceAddress;
                    pc.biasAddr = 0;
                    pc.cAddr = out[0].deviceAddress;
                    pc.M = outDim_;
                    pc.N = inDim_;
                    pc.K = ctx.activeBatchSize;
                    pc.flags = 1u; // BIT0 = transA
                }
                std::memcpy(dst, &pc, sizeof(pc));
            }

        private:
            Role role_;
            uint32_t inDim_;
            uint32_t outDim_;
            GemmPrecision precision_;
        };

        class BiasGradOp final : public ElementaryOperator {
        public:
            explicit BiasGradOp(uint32_t outDim) : outDim_(outDim) {}
            std::string opType() const override { return "AffineMap_dBias"; }
            std::string spirvPath() const override { return "shader/ml/ml_bias_grad.comp.spv"; }
            uint32_t pushConstantSize() const override { return sizeof(BiasGradPC); }

            std::vector<TensorPortDesc> inferOutputs(
                const std::vector<TensorPortDesc>&,
                const std::vector<TensorPortDesc>&) const override {
                TensorPortDesc out{};
                out.sampleShape = TensorShape::contiguous({outDim_});
                out.dtype = DType::FP32;
                out.storageKind = TensorStorageKind::BufferND;
                out.batchMode = BatchAxisMode::BatchIndependent;
                return {out};
            }

            DispatchGrid computeWorkgroups(
                const ExecutionContext&,
                const std::vector<TensorView>&,
                const std::vector<TensorView>&,
                const std::vector<TensorView>&) const override {
                return DispatchGrid{outDim_, 1u, 1u};
            }

            void writePushConstants(
                const ExecutionContext& ctx,
                const std::vector<TensorView>& in,
                const std::vector<TensorView>&,
                const std::vector<TensorView>& out,
                void* dst) const override {
                BiasGradPC pc{};
                pc.dYAddr = in[0].deviceAddress;
                pc.dBiasAddr = out[0].deviceAddress;
                pc.M = ctx.activeBatchSize;
                pc.N = outDim_;
                pc.accum = 0u;
                std::memcpy(dst, &pc, sizeof(pc));
            }

        private:
            uint32_t outDim_;
        };

        class ActivationBackwardOp final : public ElementaryOperator {
        public:
            ActivationBackwardOp(ActivationKind kind, float alpha) : kind_(kind), alpha_(alpha) {}
            std::string opType() const override { return std::string(activationName(kind_)) + "_Backward"; }
            std::string spirvPath() const override { return "shader/ml/ml_elementwise.comp.spv"; }
            uint32_t pushConstantSize() const override { return sizeof(ElemPC); }

            std::vector<TensorPortDesc> inferOutputs(
                const std::vector<TensorPortDesc>& inputs,
                const std::vector<TensorPortDesc>&) const override {
                TensorPortDesc out = inputs[0];
                out.name.clear();
                out.role = TensorRole::Transient;
                return {out};
            }

            DispatchGrid computeWorkgroups(
                const ExecutionContext&,
                const std::vector<TensorView>& in,
                const std::vector<TensorView>&,
                const std::vector<TensorView>&) const override {
                const uint32_t count = static_cast<uint32_t>(in[0].shape.elementCount());
                return DispatchGrid{(count + 255u) / 256u, 1u, 1u};
            }

            void writePushConstants(
                const ExecutionContext&,
                const std::vector<TensorView>& in,
                const std::vector<TensorView>&,
                const std::vector<TensorView>& out,
                void* dst) const override {
                ElemPC pc{};
                pc.xAddr = in[0].deviceAddress;
                pc.dyAddr = in[1].deviceAddress;
                pc.outAddr = out[0].deviceAddress;
                pc.count = static_cast<uint32_t>(in[0].shape.elementCount());
                pc.opKind = static_cast<uint32_t>(kind_);
                pc.isBackward = 1u;
                pc.alpha = alpha_;
                std::memcpy(dst, &pc, sizeof(pc));
            }

        private:
            ActivationKind kind_;
            float alpha_;
        };

    } // namespace

    // =========================================================================
    // AffineMapOperator
    // =========================================================================

    std::vector<TensorPortDesc> AffineMapOperator::inferOutputs(
        const std::vector<TensorPortDesc>&,
        const std::vector<TensorPortDesc>&) const {
        TensorPortDesc out{};
        out.sampleShape = TensorShape::contiguous({outDim_});
        out.dtype = DType::FP32;
        out.storageKind = TensorStorageKind::BufferND;
        out.batchMode = BatchAxisMode::SampleBatched;
        return {out};
    }

    DispatchGrid AffineMapOperator::computeWorkgroups(
        const ExecutionContext& ctx,
        const std::vector<TensorView>&,
        const std::vector<TensorView>&,
        const std::vector<TensorView>&) const {
        return DispatchGrid{(outDim_ + 15u) / 16u, (ctx.activeBatchSize + 15u) / 16u, 1u};
    }

    void AffineMapOperator::writePushConstants(
        const ExecutionContext& ctx,
        const std::vector<TensorView>& inputs,
        const std::vector<TensorView>& params,
        const std::vector<TensorView>& outputs,
        void* dst) const {
        GemmPC pc{};
        pc.aAddr = inputs[0].deviceAddress;
        pc.bAddr = params[0].deviceAddress;
        pc.biasAddr = (hasBias_ && params.size() > 1) ? params[1].deviceAddress : 0ull;
        pc.cAddr = outputs[0].deviceAddress;
        pc.M = ctx.activeBatchSize;
        pc.N = outDim_;
        pc.K = inDim_;
        pc.flags = 2u | (hasBias_ ? 4u : 0u); // BIT1=transB, BIT2=addBias
        std::memcpy(dst, &pc, sizeof(pc));
    }

    AdjointEmitResult AffineMapOperator::emitAdjointNodes(
        ComputationalGraphArchitecture& trainArch,
        const std::string& nodeName,
        const std::vector<TensorId>& fwdInputs,
        const std::vector<TensorId>& fwdParams,
        const std::vector<TensorId>&,
        const std::vector<TensorId>& dOutputs) const {
        AdjointEmitResult res{};
        const TensorId dY = dOutputs[0];
        const TensorId X  = fwdInputs[0];
        const TensorId W  = fwdParams[0];

        // dX = dY * W
        const TensorId dX = trainArch.addNode(
            nodeName + "_dX",
            std::make_shared<GemmAdjointOp>(GemmAdjointOp::Role::InputGradDX, inDim_, outDim_, precision_),
            {dY, W})[0];
        res.dInputs.push_back(dX);

        // dW = dY^T * X
        const TensorId dW = trainArch.addNode(
            nodeName + "_dW",
            std::make_shared<GemmAdjointOp>(GemmAdjointOp::Role::WeightGradDW, inDim_, outDim_, precision_),
            {dY, X})[0];
        res.dParams.push_back(dW);

        if (hasBias_ && fwdParams.size() > 1) {
            const TensorId dB = trainArch.addNode(
                nodeName + "_dB",
                std::make_shared<BiasGradOp>(outDim_),
                {dY})[0];
            res.dParams.push_back(dB);
        }
        return res;
    }

    // =========================================================================
    // ActivationOperator
    // =========================================================================

    std::vector<TensorPortDesc> ActivationOperator::inferOutputs(
        const std::vector<TensorPortDesc>& inputs,
        const std::vector<TensorPortDesc>&) const {
        TensorPortDesc out = inputs[0];
        out.name.clear();
        out.role = TensorRole::Transient;
        return {out};
    }

    DispatchGrid ActivationOperator::computeWorkgroups(
        const ExecutionContext&,
        const std::vector<TensorView>& inputs,
        const std::vector<TensorView>&,
        const std::vector<TensorView>&) const {
        const uint32_t count = static_cast<uint32_t>(inputs[0].shape.elementCount());
        return DispatchGrid{(count + 255u) / 256u, 1u, 1u};
    }

    void ActivationOperator::writePushConstants(
        const ExecutionContext&,
        const std::vector<TensorView>& inputs,
        const std::vector<TensorView>&,
        const std::vector<TensorView>& outputs,
        void* dst) const {
        ElemPC pc{};
        pc.xAddr = inputs[0].deviceAddress;
        pc.dyAddr = 0;
        pc.outAddr = outputs[0].deviceAddress;
        pc.count = static_cast<uint32_t>(inputs[0].shape.elementCount());
        pc.opKind = static_cast<uint32_t>(kind_);
        pc.isBackward = 0u;
        pc.alpha = leakyAlpha_;
        std::memcpy(dst, &pc, sizeof(pc));
    }

    AdjointEmitResult ActivationOperator::emitAdjointNodes(
        ComputationalGraphArchitecture& trainArch,
        const std::string& nodeName,
        const std::vector<TensorId>& fwdInputs,
        const std::vector<TensorId>&,
        const std::vector<TensorId>&,
        const std::vector<TensorId>& dOutputs) const {
        const TensorId dX = trainArch.addNode(
            nodeName + "_dX",
            std::make_shared<ActivationBackwardOp>(kind_, leakyAlpha_),
            {fwdInputs[0], dOutputs[0]})[0];
        return AdjointEmitResult{{dX}, {}};
    }

    // =========================================================================
    // AddOperator
    // =========================================================================

    std::vector<TensorPortDesc> AddOperator::inferOutputs(
        const std::vector<TensorPortDesc>& inputs,
        const std::vector<TensorPortDesc>&) const {
        TensorPortDesc out = inputs[0];
        out.name.clear();
        out.role = TensorRole::Transient;
        return {out};
    }

    DispatchGrid AddOperator::computeWorkgroups(
        const ExecutionContext&,
        const std::vector<TensorView>& inputs,
        const std::vector<TensorView>&,
        const std::vector<TensorView>&) const {
        const uint32_t count = static_cast<uint32_t>(inputs[0].shape.elementCount());
        return DispatchGrid{(count + 255u) / 256u, 1u, 1u};
    }

    void AddOperator::writePushConstants(
        const ExecutionContext&,
        const std::vector<TensorView>& inputs,
        const std::vector<TensorView>&,
        const std::vector<TensorView>& outputs,
        void* dst) const {
        AddPC pc{};
        pc.aAddr = inputs[0].deviceAddress;
        pc.bAddr = inputs[1].deviceAddress;
        pc.outAddr = outputs[0].deviceAddress;
        pc.count = static_cast<uint32_t>(inputs[0].shape.elementCount());
        std::memcpy(dst, &pc, sizeof(pc));
    }

    AdjointEmitResult AddOperator::emitAdjointNodes(
        ComputationalGraphArchitecture&,
        const std::string&,
        const std::vector<TensorId>&,
        const std::vector<TensorId>&,
        const std::vector<TensorId>&,
        const std::vector<TensorId>& dOutputs) const {
        // Pullback of (a + b) routes dOut identically to both inputs.
        return AdjointEmitResult{{dOutputs[0], dOutputs[0]}, {}};
    }

    // =========================================================================
    // ImageBufferBridgeOperator
    // =========================================================================

    std::vector<TensorPortDesc> ImageBufferBridgeOperator::inferOutputs(
        const std::vector<TensorPortDesc>&,
        const std::vector<TensorPortDesc>&) const {
        TensorPortDesc out{};
        if (mode_ == 0u) {
            out.sampleShape = TensorShape::contiguous({1u, height_, width_});
            out.dtype = DType::FP32;
            out.storageKind = TensorStorageKind::BufferND;
            out.batchMode = BatchAxisMode::SampleBatched;
        } else {
            out.sampleShape = TensorShape::contiguous({height_, width_});
            out.dtype = DType::U8Norm;
            out.storageKind = TensorStorageKind::Image2D;
            out.imageFormat = VK_FORMAT_R8G8B8A8_UNORM;
            out.batchMode = BatchAxisMode::BatchIndependent;
        }
        return {out};
    }

    DispatchGrid ImageBufferBridgeOperator::computeWorkgroups(
        const ExecutionContext&,
        const std::vector<TensorView>&,
        const std::vector<TensorView>&,
        const std::vector<TensorView>&) const {
        return DispatchGrid{(width_ + 15u) / 16u, (height_ + 15u) / 16u, 1u};
    }

    void ImageBufferBridgeOperator::writePushConstants(
        const ExecutionContext&,
        const std::vector<TensorView>& inputs,
        const std::vector<TensorView>&,
        const std::vector<TensorView>& outputs,
        void* dst) const {
        ImgBufPC pc{};
        pc.bufAddr = (mode_ == 0u) ? outputs[0].deviceAddress : inputs[0].deviceAddress;
        pc.width = width_;
        pc.height = height_;
        pc.mode = mode_;
        pc.scale = scale_;
        pc.bias = bias_;
        std::memcpy(dst, &pc, sizeof(pc));
    }

    // =========================================================================
    // Loss Functional Operators (SoftmaxCrossEntropy & MSE)
    // =========================================================================

    std::shared_ptr<ElementaryOperator> MakeSoftmaxCrossEntropySampleOp(uint32_t numClasses) {
        return std::make_shared<CustomComputeOperator>(
            "SoftmaxCE_Sample", "shader/ml/ml_softmax_ce.comp.spv",
            static_cast<uint32_t>(sizeof(SoftmaxCEPC)), 0u,
            [numClasses](const std::vector<TensorPortDesc>&, const std::vector<TensorPortDesc>&) {
                TensorPortDesc probs{};
                probs.name = "softmax_probs";
                probs.sampleShape = TensorShape::contiguous({numClasses});
                probs.dtype = DType::FP32;
                probs.batchMode = BatchAxisMode::SampleBatched;

                TensorPortDesc dLogits{};
                dLogits.name = "dLogits";
                dLogits.sampleShape = TensorShape::contiguous({numClasses});
                dLogits.dtype = DType::FP32;
                dLogits.batchMode = BatchAxisMode::SampleBatched;

                TensorPortDesc sampleLoss{};
                sampleLoss.name = "sample_loss";
                sampleLoss.sampleShape = TensorShape::contiguous({2}); // [0]=loss (and final meanLoss, acc)
                sampleLoss.dtype = DType::FP32;
                sampleLoss.batchMode = BatchAxisMode::SampleBatched;

                TensorPortDesc sampleAcc{};
                sampleAcc.name = "sample_acc";
                sampleAcc.sampleShape = TensorShape::contiguous({1});
                sampleAcc.dtype = DType::FP32;
                sampleAcc.batchMode = BatchAxisMode::SampleBatched;

                return std::vector<TensorPortDesc>{probs, dLogits, sampleLoss, sampleAcc};
            },
            [](const ExecutionContext& ctx,
               const std::vector<TensorView>&,
               const std::vector<TensorView>&,
               const std::vector<TensorView>&) {
                return DispatchGrid{ctx.activeBatchSize, 1u, 1u};
            },
            [numClasses](const ExecutionContext& ctx,
                         const std::vector<TensorView>& in,
                         const std::vector<TensorView>&,
                         const std::vector<TensorView>& out,
                         void* dst) {
                SoftmaxCEPC pc{};
                pc.logitsAddr = in[0].deviceAddress;
                pc.targetAddr = in[1].deviceAddress;
                pc.probsAddr = out[0].deviceAddress;
                pc.dLogitsAddr = out[1].deviceAddress;
                pc.sampleLossAddr = out[2].deviceAddress;
                pc.sampleAccAddr = out[3].deviceAddress;
                pc.batchSize = ctx.activeBatchSize;
                pc.numClasses = numClasses;
                pc.passMode = 0u;
                std::memcpy(dst, &pc, sizeof(pc));
            });
    }

    std::shared_ptr<ElementaryOperator> MakeSoftmaxCrossEntropyReduceOp() {
        return std::make_shared<CustomComputeOperator>(
            "SoftmaxCE_Reduce", "shader/ml/ml_softmax_ce.comp.spv",
            static_cast<uint32_t>(sizeof(SoftmaxCEPC)), 0u,
            [](const std::vector<TensorPortDesc>&, const std::vector<TensorPortDesc>&) {
                TensorPortDesc dummy{};
                dummy.name = "loss_reduce_sync";
                dummy.sampleShape = TensorShape::contiguous({2});
                dummy.dtype = DType::FP32;
                dummy.batchMode = BatchAxisMode::BatchIndependent;
                return std::vector<TensorPortDesc>{dummy};
            },
            [](const ExecutionContext&,
               const std::vector<TensorView>&,
               const std::vector<TensorView>&,
               const std::vector<TensorView>&) {
                return DispatchGrid{1u, 1u, 1u};
            },
            [](const ExecutionContext& ctx,
               const std::vector<TensorView>& in,
               const std::vector<TensorView>&,
               const std::vector<TensorView>&,
               void* dst) {
                SoftmaxCEPC pc{};
                pc.sampleLossAddr = in[0].deviceAddress;
                pc.sampleAccAddr = in[1].deviceAddress;
                pc.batchSize = ctx.activeBatchSize;
                pc.passMode = 1u;
                std::memcpy(dst, &pc, sizeof(pc));
            });
    }

    std::shared_ptr<ElementaryOperator> MakeMSELossOp() {
        return std::make_shared<CustomComputeOperator>(
            "MSELoss", "shader/ml/ml_mse_loss.comp.spv",
            static_cast<uint32_t>(sizeof(MSEPC)), 0u,
            [](const std::vector<TensorPortDesc>& inputs, const std::vector<TensorPortDesc>&) {
                TensorPortDesc dPred = inputs[0];
                dPred.name = "dPred";
                dPred.role = TensorRole::Transient;

                TensorPortDesc loss{};
                loss.name = "mse_loss";
                loss.sampleShape = TensorShape::contiguous({1});
                loss.dtype = DType::FP32;
                loss.batchMode = BatchAxisMode::BatchIndependent;
                return std::vector<TensorPortDesc>{dPred, loss};
            },
            [](const ExecutionContext&,
               const std::vector<TensorView>&,
               const std::vector<TensorView>&,
               const std::vector<TensorView>&) {
                return DispatchGrid{1u, 1u, 1u};
            },
            [](const ExecutionContext&,
               const std::vector<TensorView>& in,
               const std::vector<TensorView>&,
               const std::vector<TensorView>& out,
               void* dst) {
                MSEPC pc{};
                pc.predAddr = in[0].deviceAddress;
                pc.targetAddr = in[1].deviceAddress;
                pc.dPredAddr = out[0].deviceAddress;
                pc.lossOutAddr = out[1].deviceAddress;
                pc.count = static_cast<uint32_t>(in[0].shape.elementCount());
                std::memcpy(dst, &pc, sizeof(pc));
            });
    }

} // namespace Lu::ML
