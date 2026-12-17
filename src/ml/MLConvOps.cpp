#include "MLConvOps.hpp"

#include <cstring>

namespace Lu::ML {

    namespace {

        struct Conv2DIm2ColPC {
            uint64_t srcAddr;
            uint64_t dstAddr;
            uint32_t batchSize;
            uint32_t channels;
            uint32_t inH;
            uint32_t inW;
            uint32_t outH;
            uint32_t outW;
            uint32_t kH;
            uint32_t kW;
            uint32_t strideH;
            uint32_t strideW;
            uint32_t padH;
            uint32_t padW;
            uint32_t mode;
            uint32_t pad;
        };
        static_assert(sizeof(Conv2DIm2ColPC) == 72u);

        struct ConvGemmPC {
            uint64_t aAddr;
            uint64_t bAddr;
            uint64_t biasAddr;
            uint64_t cAddr;
            uint32_t M;
            uint32_t N;
            uint32_t K;
            uint32_t flags;
        };
        static_assert(sizeof(ConvGemmPC) == 48u);

        struct ConvBiasGradPC {
            uint64_t dYAddr;
            uint64_t dBiasAddr;
            uint32_t M;
            uint32_t N;
            uint32_t accum;
            uint32_t pad;
        };
        static_assert(sizeof(ConvBiasGradPC) == 32u);

        struct Pool2DPC {
            uint64_t addr0;
            uint64_t addr1;
            uint64_t addr2;
            uint64_t addr3;
            uint32_t batchSize;
            uint32_t channels;
            uint32_t inH;
            uint32_t inW;
            uint32_t outH;
            uint32_t outW;
            uint32_t kH;
            uint32_t kW;
            uint32_t strideH;
            uint32_t strideW;
            uint32_t padH;
            uint32_t padW;
            uint32_t mode;
            uint32_t pad;
        };
        static_assert(sizeof(Pool2DPC) == 88u);

        struct BatchNorm2DPC {
            uint64_t addr0;
            uint64_t addr1;
            uint64_t addr2;
            uint64_t addr3;
            uint64_t addr4;
            uint64_t addr5;
            uint64_t addr6;
            uint64_t addr7;
            uint32_t batchSize;
            uint32_t channels;
            uint32_t spatialSize;
            uint32_t mode;
            uint32_t isTraining;
            float    eps;
            float    momentum;
            uint32_t pad;
        };
        static_assert(sizeof(BatchNorm2DPC) == 96u);

        struct FeatureMapVisPC {
            uint64_t bufAddr;
            uint32_t channels;
            uint32_t mapH;
            uint32_t mapW;
            uint32_t gridCols;
            uint32_t gridRows;
            uint32_t padPx;
            uint32_t outW;
            uint32_t outH;
            uint32_t mode;
            float    scale;
            float    bias;
            uint32_t pad;
        };
        static_assert(sizeof(FeatureMapVisPC) == 56u);

        // --- Internal Conv2D Adjoint Operators ---

        class Col2Im2DOp final : public ElementaryOperator {
        public:
            explicit Col2Im2DOp(Conv2DConfig cfg) : cfg_(cfg) {}
            std::string opType() const override { return "Col2Im2D_dX"; }
            std::string spirvPath() const override { return "shader/ml/ml_conv2d_im2col.comp.spv"; }
            uint32_t pushConstantSize() const override { return sizeof(Conv2DIm2ColPC); }

            std::vector<TensorPortDesc> inferOutputs(
                const std::vector<TensorPortDesc>&,
                const std::vector<TensorPortDesc>&) const override {
                TensorPortDesc out{};
                out.sampleShape = TensorShape::contiguous({cfg_.inChannels, cfg_.inH, cfg_.inW});
                out.dtype = DType::FP32;
                out.batchMode = BatchAxisMode::SampleBatched;
                return {out};
            }

            DispatchGrid computeWorkgroups(
                const ExecutionContext& ctx,
                const std::vector<TensorView>&,
                const std::vector<TensorView>&,
                const std::vector<TensorView>&) const override {
                const uint32_t total = ctx.activeBatchSize * cfg_.inChannels * cfg_.inH * cfg_.inW;
                return DispatchGrid{(total + 255u) / 256u, 1u, 1u};
            }

            void writePushConstants(
                const ExecutionContext& ctx,
                const std::vector<TensorView>& in,
                const std::vector<TensorView>&,
                const std::vector<TensorView>& out,
                void* dst) const override {
                Conv2DIm2ColPC pc{};
                pc.srcAddr = in[0].deviceAddress;
                pc.dstAddr = out[0].deviceAddress;
                pc.batchSize = ctx.activeBatchSize;
                pc.channels = cfg_.inChannels;
                pc.inH = cfg_.inH;
                pc.inW = cfg_.inW;
                pc.outH = cfg_.outH();
                pc.outW = cfg_.outW();
                pc.kH = cfg_.kH;
                pc.kW = cfg_.kW;
                pc.strideH = cfg_.strideH;
                pc.strideW = cfg_.strideW;
                pc.padH = cfg_.padH;
                pc.padW = cfg_.padW;
                pc.mode = 1u; // gather col2im
                std::memcpy(dst, &pc, sizeof(pc));
            }
        private:
            Conv2DConfig cfg_;
        };

        class Conv2DGemmAdjointOp final : public ElementaryOperator {
        public:
            enum class Role : uint8_t { DCol, DW };
            Conv2DGemmAdjointOp(Role role, Conv2DConfig cfg) : role_(role), cfg_(cfg) {}

            std::string opType() const override { return role_ == Role::DCol ? "Conv2D_dCol" : "Conv2D_dW"; }
            std::string spirvPath() const override { return resolveGemmSpirv(cfg_.precision); }
            uint32_t pushConstantSize() const override { return sizeof(ConvGemmPC); }

            std::vector<TensorPortDesc> inferOutputs(
                const std::vector<TensorPortDesc>&,
                const std::vector<TensorPortDesc>&) const override {
                TensorPortDesc out{};
                out.dtype = DType::FP32;
                if (role_ == Role::DCol) {
                    const uint32_t hwOut = cfg_.outH() * cfg_.outW();
                    const uint32_t K = cfg_.inChannels * cfg_.kH * cfg_.kW;
                    out.sampleShape = TensorShape::contiguous({hwOut, K});
                    out.batchMode = BatchAxisMode::SampleBatched;
                } else {
                    out.sampleShape = TensorShape::contiguous({cfg_.outChannels, cfg_.inChannels, cfg_.kH, cfg_.kW});
                    out.batchMode = BatchAxisMode::BatchIndependent;
                }
                return {out};
            }

            DispatchGrid computeWorkgroups(
                const ExecutionContext& ctx,
                const std::vector<TensorView>&,
                const std::vector<TensorView>&,
                const std::vector<TensorView>&) const override {
                const uint32_t hwOut = cfg_.outH() * cfg_.outW();
                const uint32_t K = cfg_.inChannels * cfg_.kH * cfg_.kW;
                const uint32_t M = (role_ == Role::DCol) ? (ctx.activeBatchSize * hwOut) : cfg_.outChannels;
                const uint32_t N = K;
                return DispatchGrid{(N + 15u) / 16u, (M + 15u) / 16u, 1u};
            }

            void writePushConstants(
                const ExecutionContext& ctx,
                const std::vector<TensorView>& in,
                const std::vector<TensorView>&,
                const std::vector<TensorView>& out,
                void* dst) const override {
                const uint32_t hwOut = cfg_.outH() * cfg_.outW();
                const uint32_t M_rows = ctx.activeBatchSize * hwOut;
                const uint32_t K = cfg_.inChannels * cfg_.kH * cfg_.kW;
                ConvGemmPC pc{};
                if (role_ == Role::DCol) {
                    // dCol [M_rows, K] = dY_nhwc [M_rows, outC] * W [outC, K]
                    pc.aAddr = in[0].deviceAddress;
                    pc.bAddr = in[1].deviceAddress;
                    pc.cAddr = out[0].deviceAddress;
                    pc.M = M_rows;
                    pc.N = K;
                    pc.K = cfg_.outChannels;
                    pc.flags = 0u;
                } else {
                    // dW [outC, K] = dY_nhwc^T [outC, M_rows] * Col [M_rows, K]
                    pc.aAddr = in[0].deviceAddress;
                    pc.bAddr = in[1].deviceAddress;
                    pc.cAddr = out[0].deviceAddress;
                    pc.M = cfg_.outChannels;
                    pc.N = K;
                    pc.K = M_rows;
                    pc.flags = 1u; // BIT0 = transA
                }
                std::memcpy(dst, &pc, sizeof(pc));
            }
        private:
            Role role_;
            Conv2DConfig cfg_;
        };

        class Conv2DBiasGradOp final : public ElementaryOperator {
        public:
            explicit Conv2DBiasGradOp(Conv2DConfig cfg) : cfg_(cfg) {}
            std::string opType() const override { return "Conv2D_dBias"; }
            std::string spirvPath() const override { return "shader/ml/ml_bias_grad.comp.spv"; }
            uint32_t pushConstantSize() const override { return sizeof(ConvBiasGradPC); }

            std::vector<TensorPortDesc> inferOutputs(
                const std::vector<TensorPortDesc>&,
                const std::vector<TensorPortDesc>&) const override {
                TensorPortDesc out{};
                out.sampleShape = TensorShape::contiguous({cfg_.outChannels});
                out.dtype = DType::FP32;
                out.batchMode = BatchAxisMode::BatchIndependent;
                return {out};
            }

            DispatchGrid computeWorkgroups(
                const ExecutionContext&,
                const std::vector<TensorView>&,
                const std::vector<TensorView>&,
                const std::vector<TensorView>&) const override {
                return DispatchGrid{cfg_.outChannels, 1u, 1u};
            }

            void writePushConstants(
                const ExecutionContext& ctx,
                const std::vector<TensorView>& in,
                const std::vector<TensorView>&,
                const std::vector<TensorView>& out,
                void* dst) const override {
                ConvBiasGradPC pc{};
                pc.dYAddr = in[0].deviceAddress;
                pc.dBiasAddr = out[0].deviceAddress;
                pc.M = ctx.activeBatchSize * cfg_.outH() * cfg_.outW();
                pc.N = cfg_.outChannels;
                pc.accum = 0u;
                std::memcpy(dst, &pc, sizeof(pc));
            }
        private:
            Conv2DConfig cfg_;
        };

        class NCHWToNHWCOp final : public ElementaryOperator {
        public:
            NCHWToNHWCOp(uint32_t c, uint32_t h, uint32_t w) : c_(c), h_(h), w_(w) {}
            std::string opType() const override { return "NCHWToNHWC"; }
            std::string spirvPath() const override { return "shader/ml/ml_conv2d_im2col.comp.spv"; }
            uint32_t pushConstantSize() const override { return sizeof(Conv2DIm2ColPC); }

            std::vector<TensorPortDesc> inferOutputs(
                const std::vector<TensorPortDesc>&,
                const std::vector<TensorPortDesc>&) const override {
                TensorPortDesc out{};
                out.sampleShape = TensorShape::contiguous({h_ * w_, c_});
                out.dtype = DType::FP32;
                out.batchMode = BatchAxisMode::SampleBatched;
                return {out};
            }

            DispatchGrid computeWorkgroups(
                const ExecutionContext& ctx,
                const std::vector<TensorView>&,
                const std::vector<TensorView>&,
                const std::vector<TensorView>&) const override {
                const uint32_t total = ctx.activeBatchSize * c_ * h_ * w_;
                return DispatchGrid{(total + 255u) / 256u, 1u, 1u};
            }

            void writePushConstants(
                const ExecutionContext& ctx,
                const std::vector<TensorView>& in,
                const std::vector<TensorView>&,
                const std::vector<TensorView>& out,
                void* dst) const override {
                Conv2DIm2ColPC pc{};
                pc.srcAddr = in[0].deviceAddress;
                pc.dstAddr = out[0].deviceAddress;
                pc.batchSize = ctx.activeBatchSize;
                pc.channels = c_;
                pc.outH = h_;
                pc.outW = w_;
                pc.mode = 3u; // nchw2nhwc
                std::memcpy(dst, &pc, sizeof(pc));
            }
        private:
            uint32_t c_, h_, w_;
        };

        // --- Internal Pool2D / Subsample2D Adjoint Operators ---

        class Pool2DBackwardDXOp final : public ElementaryOperator {
        public:
            Pool2DBackwardDXOp(Pool2DConfig cfg, uint32_t mode, std::string name)
                : cfg_(cfg), mode_(mode), name_(std::move(name)) {}
            std::string opType() const override { return name_; }
            std::string spirvPath() const override { return "shader/ml/ml_pool2d.comp.spv"; }
            uint32_t pushConstantSize() const override { return sizeof(Pool2DPC); }

            std::vector<TensorPortDesc> inferOutputs(
                const std::vector<TensorPortDesc>&,
                const std::vector<TensorPortDesc>&) const override {
                TensorPortDesc out{};
                out.sampleShape = TensorShape::contiguous({cfg_.channels, cfg_.inH, cfg_.inW});
                out.dtype = DType::FP32;
                out.batchMode = BatchAxisMode::SampleBatched;
                return {out};
            }

            DispatchGrid computeWorkgroups(
                const ExecutionContext& ctx,
                const std::vector<TensorView>&,
                const std::vector<TensorView>&,
                const std::vector<TensorView>&) const override {
                const uint32_t total = ctx.activeBatchSize * cfg_.channels * cfg_.inH * cfg_.inW;
                return DispatchGrid{(total + 63u) / 64u, 1u, 1u};
            }

            void writePushConstants(
                const ExecutionContext& ctx,
                const std::vector<TensorView>& in,
                const std::vector<TensorView>&,
                const std::vector<TensorView>& out,
                void* dst) const override {
                Pool2DPC pc{};
                pc.addr0 = in[0].deviceAddress; // dY
                pc.addr1 = out[0].deviceAddress; // dX
                pc.addr2 = (in.size() > 1) ? in[1].deviceAddress : 0ull; // argmax (mode 3) or scale (mode 5)
                pc.batchSize = ctx.activeBatchSize;
                pc.channels = cfg_.channels;
                pc.inH = cfg_.inH;
                pc.inW = cfg_.inW;
                pc.outH = cfg_.outH();
                pc.outW = cfg_.outW();
                pc.kH = cfg_.kH;
                pc.kW = cfg_.kW;
                pc.strideH = cfg_.strideH;
                pc.strideW = cfg_.strideW;
                pc.padH = cfg_.padH;
                pc.padW = cfg_.padW;
                pc.mode = mode_;
                std::memcpy(dst, &pc, sizeof(pc));
            }
        private:
            Pool2DConfig cfg_;
            uint32_t mode_;
            std::string name_;
        };

        class Subsample2DBackwardParamOp final : public ElementaryOperator {
        public:
            explicit Subsample2DBackwardParamOp(Pool2DConfig cfg) : cfg_(cfg) {}
            std::string opType() const override { return "Subsample2D_dParam"; }
            std::string spirvPath() const override { return "shader/ml/ml_pool2d.comp.spv"; }
            uint32_t pushConstantSize() const override { return sizeof(Pool2DPC); }

            std::vector<TensorPortDesc> inferOutputs(
                const std::vector<TensorPortDesc>&,
                const std::vector<TensorPortDesc>&) const override {
                TensorPortDesc dA{};
                dA.sampleShape = TensorShape::contiguous({cfg_.channels});
                dA.dtype = DType::FP32;
                dA.batchMode = BatchAxisMode::BatchIndependent;

                TensorPortDesc dB = dA;
                return {dA, dB};
            }

            DispatchGrid computeWorkgroups(
                const ExecutionContext&,
                const std::vector<TensorView>&,
                const std::vector<TensorView>&,
                const std::vector<TensorView>&) const override {
                return DispatchGrid{cfg_.channels, 1u, 1u};
            }

            void writePushConstants(
                const ExecutionContext& ctx,
                const std::vector<TensorView>& in,
                const std::vector<TensorView>&,
                const std::vector<TensorView>& out,
                void* dst) const override {
                Pool2DPC pc{};
                pc.addr0 = in[0].deviceAddress; // X
                pc.addr1 = in[1].deviceAddress; // dY
                pc.addr2 = out[0].deviceAddress; // dScale
                pc.addr3 = out[1].deviceAddress; // dBias
                pc.batchSize = ctx.activeBatchSize;
                pc.channels = cfg_.channels;
                pc.inH = cfg_.inH;
                pc.inW = cfg_.inW;
                pc.outH = cfg_.outH();
                pc.outW = cfg_.outW();
                pc.kH = cfg_.kH;
                pc.kW = cfg_.kW;
                pc.strideH = cfg_.strideH;
                pc.strideW = cfg_.strideW;
                pc.padH = cfg_.padH;
                pc.padW = cfg_.padW;
                pc.mode = 6u;
                std::memcpy(dst, &pc, sizeof(pc));
            }
        private:
            Pool2DConfig cfg_;
        };

        // --- Internal BatchNorm2D Operators ---

        class BatchNorm2DStatsOp final : public ElementaryOperator {
        public:
            explicit BatchNorm2DStatsOp(BatchNorm2DConfig cfg) : cfg_(cfg) {}
            std::string opType() const override { return "BatchNorm2D_Stats"; }
            std::string spirvPath() const override { return "shader/ml/ml_batchnorm2d.comp.spv"; }
            uint32_t pushConstantSize() const override { return sizeof(BatchNorm2DPC); }
            bool supportsAdjoint() const noexcept override { return false; } // total derivative handled in NormOp

            std::vector<TensorPortDesc> inferOutputs(
                const std::vector<TensorPortDesc>&,
                const std::vector<TensorPortDesc>&) const override {
                TensorPortDesc mean{};
                mean.sampleShape = TensorShape::contiguous({cfg_.channels});
                mean.dtype = DType::FP32;
                mean.batchMode = BatchAxisMode::BatchIndependent;
                TensorPortDesc invStd = mean;
                return {mean, invStd};
            }

            DispatchGrid computeWorkgroups(
                const ExecutionContext&,
                const std::vector<TensorView>&,
                const std::vector<TensorView>&,
                const std::vector<TensorView>&) const override {
                return DispatchGrid{cfg_.channels, 1u, 1u};
            }

            void writePushConstants(
                const ExecutionContext& ctx,
                const std::vector<TensorView>& in,
                const std::vector<TensorView>&,
                const std::vector<TensorView>& out,
                void* dst) const override {
                BatchNorm2DPC pc{};
                pc.addr0 = in[0].deviceAddress; // X
                pc.addr1 = out[0].deviceAddress; // mean
                pc.addr2 = out[1].deviceAddress; // invStd
                pc.addr3 = in[1].deviceAddress; // runningMean
                pc.addr4 = in[2].deviceAddress; // runningVar
                pc.batchSize = ctx.activeBatchSize;
                pc.channels = cfg_.channels;
                pc.spatialSize = cfg_.height * cfg_.width;
                pc.mode = 0u;
                pc.isTraining = ctx.isTraining ? 1u : 0u;
                pc.eps = cfg_.eps;
                pc.momentum = cfg_.momentum;
                std::memcpy(dst, &pc, sizeof(pc));
            }
        private:
            BatchNorm2DConfig cfg_;
        };

        class BatchNorm2DGradReduceOp final : public ElementaryOperator {
        public:
            explicit BatchNorm2DGradReduceOp(BatchNorm2DConfig cfg) : cfg_(cfg) {}
            std::string opType() const override { return "BatchNorm2D_dParam"; }
            std::string spirvPath() const override { return "shader/ml/ml_batchnorm2d.comp.spv"; }
            uint32_t pushConstantSize() const override { return sizeof(BatchNorm2DPC); }

            std::vector<TensorPortDesc> inferOutputs(
                const std::vector<TensorPortDesc>&,
                const std::vector<TensorPortDesc>&) const override {
                TensorPortDesc dG{};
                dG.sampleShape = TensorShape::contiguous({cfg_.channels});
                dG.dtype = DType::FP32;
                dG.batchMode = BatchAxisMode::BatchIndependent;
                TensorPortDesc dB = dG;
                return {dG, dB};
            }

            DispatchGrid computeWorkgroups(
                const ExecutionContext&,
                const std::vector<TensorView>&,
                const std::vector<TensorView>&,
                const std::vector<TensorView>&) const override {
                return DispatchGrid{cfg_.channels, 1u, 1u};
            }

            void writePushConstants(
                const ExecutionContext& ctx,
                const std::vector<TensorView>& in,
                const std::vector<TensorView>&,
                const std::vector<TensorView>& out,
                void* dst) const override {
                BatchNorm2DPC pc{};
                pc.addr0 = in[0].deviceAddress; // X
                pc.addr1 = in[1].deviceAddress; // mean
                pc.addr2 = in[2].deviceAddress; // invStd
                pc.addr3 = in[3].deviceAddress; // dY
                pc.addr4 = out[0].deviceAddress; // dGamma
                pc.addr5 = out[1].deviceAddress; // dBeta
                pc.batchSize = ctx.activeBatchSize;
                pc.channels = cfg_.channels;
                pc.spatialSize = cfg_.height * cfg_.width;
                pc.mode = 2u;
                std::memcpy(dst, &pc, sizeof(pc));
            }
        private:
            BatchNorm2DConfig cfg_;
        };

        class BatchNorm2DBackwardDXOp final : public ElementaryOperator {
        public:
            explicit BatchNorm2DBackwardDXOp(BatchNorm2DConfig cfg) : cfg_(cfg) {}
            std::string opType() const override { return "BatchNorm2D_dX"; }
            std::string spirvPath() const override { return "shader/ml/ml_batchnorm2d.comp.spv"; }
            uint32_t pushConstantSize() const override { return sizeof(BatchNorm2DPC); }

            std::vector<TensorPortDesc> inferOutputs(
                const std::vector<TensorPortDesc>&,
                const std::vector<TensorPortDesc>&) const override {
                TensorPortDesc dX{};
                dX.sampleShape = TensorShape::contiguous({cfg_.channels, cfg_.height, cfg_.width});
                dX.dtype = DType::FP32;
                dX.batchMode = BatchAxisMode::SampleBatched;
                return {dX};
            }

            DispatchGrid computeWorkgroups(
                const ExecutionContext& ctx,
                const std::vector<TensorView>&,
                const std::vector<TensorView>&,
                const std::vector<TensorView>&) const override {
                const uint32_t total = ctx.activeBatchSize * cfg_.channels * cfg_.height * cfg_.width;
                return DispatchGrid{(total + 63u) / 64u, 1u, 1u};
            }

            void writePushConstants(
                const ExecutionContext& ctx,
                const std::vector<TensorView>& in,
                const std::vector<TensorView>&,
                const std::vector<TensorView>& out,
                void* dst) const override {
                BatchNorm2DPC pc{};
                pc.addr0 = in[0].deviceAddress; // X
                pc.addr1 = in[1].deviceAddress; // mean
                pc.addr2 = in[2].deviceAddress; // invStd
                pc.addr3 = in[3].deviceAddress; // gamma
                pc.addr4 = in[4].deviceAddress; // dGamma
                pc.addr5 = in[5].deviceAddress; // dBeta
                pc.addr6 = in[6].deviceAddress; // dY
                pc.addr7 = out[0].deviceAddress; // dX
                pc.batchSize = ctx.activeBatchSize;
                pc.channels = cfg_.channels;
                pc.spatialSize = cfg_.height * cfg_.width;
                pc.mode = 3u;
                std::memcpy(dst, &pc, sizeof(pc));
            }
        private:
            BatchNorm2DConfig cfg_;
        };

        class BatchNorm2DNormOp final : public ElementaryOperator {
        public:
            explicit BatchNorm2DNormOp(BatchNorm2DConfig cfg) : cfg_(cfg) {}
            std::string opType() const override { return "BatchNorm2D"; }
            std::string spirvPath() const override { return "shader/ml/ml_batchnorm2d.comp.spv"; }
            uint32_t pushConstantSize() const override { return sizeof(BatchNorm2DPC); }
            bool supportsAdjoint() const noexcept override { return true; }

            std::vector<TensorPortDesc> inferOutputs(
                const std::vector<TensorPortDesc>&,
                const std::vector<TensorPortDesc>&) const override {
                TensorPortDesc out{};
                out.sampleShape = TensorShape::contiguous({cfg_.channels, cfg_.height, cfg_.width});
                out.dtype = DType::FP32;
                out.batchMode = BatchAxisMode::SampleBatched;
                return {out};
            }

            DispatchGrid computeWorkgroups(
                const ExecutionContext& ctx,
                const std::vector<TensorView>&,
                const std::vector<TensorView>&,
                const std::vector<TensorView>&) const override {
                const uint32_t total = ctx.activeBatchSize * cfg_.channels * cfg_.height * cfg_.width;
                return DispatchGrid{(total + 63u) / 64u, 1u, 1u};
            }

            void writePushConstants(
                const ExecutionContext& ctx,
                const std::vector<TensorView>& in,
                const std::vector<TensorView>& params,
                const std::vector<TensorView>& out,
                void* dst) const override {
                BatchNorm2DPC pc{};
                pc.addr0 = in[0].deviceAddress;     // X
                pc.addr1 = in[1].deviceAddress;     // mean
                pc.addr2 = in[2].deviceAddress;     // invStd
                pc.addr3 = params[0].deviceAddress; // gamma
                pc.addr4 = params[1].deviceAddress; // beta
                pc.addr5 = out[0].deviceAddress;    // Y
                pc.batchSize = ctx.activeBatchSize;
                pc.channels = cfg_.channels;
                pc.spatialSize = cfg_.height * cfg_.width;
                pc.mode = 1u;
                std::memcpy(dst, &pc, sizeof(pc));
            }

            AdjointEmitResult emitAdjointNodes(
                ComputationalGraphArchitecture& trainArch,
                const std::string& nodeName,
                const std::vector<TensorId>& fwdInputs,
                const std::vector<TensorId>& fwdParams,
                const std::vector<TensorId>&,
                const std::vector<TensorId>& dOutputs) const override {
                const TensorId X = fwdInputs[0];
                const TensorId mean = fwdInputs[1];
                const TensorId invStd = fwdInputs[2];
                const TensorId gamma = fwdParams[0];
                const TensorId dY = dOutputs[0];

                auto dParams = trainArch.addNode(
                    nodeName + "_dParam",
                    std::make_shared<BatchNorm2DGradReduceOp>(cfg_),
                    {X, mean, invStd, dY});
                const TensorId dGamma = dParams[0];
                const TensorId dBeta  = dParams[1];

                const TensorId dX = trainArch.addNode(
                    nodeName + "_dX",
                    std::make_shared<BatchNorm2DBackwardDXOp>(cfg_),
                    {X, mean, invStd, gamma, dGamma, dBeta, dY})[0];

                return AdjointEmitResult{
                    {dX, kInvalidTensorId, kInvalidTensorId},
                    {dGamma, dBeta}
                };
            }
        private:
            BatchNorm2DConfig cfg_;
        };

    } // namespace

    // =========================================================================
    // Im2Col2DOperator
    // =========================================================================

    std::vector<TensorPortDesc> Im2Col2DOperator::inferOutputs(
        const std::vector<TensorPortDesc>&,
        const std::vector<TensorPortDesc>&) const {
        TensorPortDesc out{};
        out.sampleShape = TensorShape::contiguous({cfg_.outH() * cfg_.outW(), cfg_.inChannels * cfg_.kH * cfg_.kW});
        out.dtype = DType::FP32;
        out.batchMode = BatchAxisMode::SampleBatched;
        return {out};
    }

    DispatchGrid Im2Col2DOperator::computeWorkgroups(
        const ExecutionContext& ctx,
        const std::vector<TensorView>&,
        const std::vector<TensorView>&,
        const std::vector<TensorView>&) const {
        const uint32_t total = ctx.activeBatchSize * cfg_.outH() * cfg_.outW() * cfg_.inChannels * cfg_.kH * cfg_.kW;
        return DispatchGrid{(total + 255u) / 256u, 1u, 1u};
    }

    void Im2Col2DOperator::writePushConstants(
        const ExecutionContext& ctx,
        const std::vector<TensorView>& inputs,
        const std::vector<TensorView>&,
        const std::vector<TensorView>& outputs,
        void* dst) const {
        Conv2DIm2ColPC pc{};
        pc.srcAddr = inputs[0].deviceAddress;
        pc.dstAddr = outputs[0].deviceAddress;
        pc.batchSize = ctx.activeBatchSize;
        pc.channels = cfg_.inChannels;
        pc.inH = cfg_.inH;
        pc.inW = cfg_.inW;
        pc.outH = cfg_.outH();
        pc.outW = cfg_.outW();
        pc.kH = cfg_.kH;
        pc.kW = cfg_.kW;
        pc.strideH = cfg_.strideH;
        pc.strideW = cfg_.strideW;
        pc.padH = cfg_.padH;
        pc.padW = cfg_.padW;
        pc.mode = 0u;
        std::memcpy(dst, &pc, sizeof(pc));
    }

    AdjointEmitResult Im2Col2DOperator::emitAdjointNodes(
        ComputationalGraphArchitecture& trainArch,
        const std::string& nodeName,
        const std::vector<TensorId>&,
        const std::vector<TensorId>&,
        const std::vector<TensorId>&,
        const std::vector<TensorId>& dOutputs) const {
        const TensorId dX = trainArch.addNode(
            nodeName + "_col2im",
            std::make_shared<Col2Im2DOp>(cfg_),
            {dOutputs[0]})[0];
        return AdjointEmitResult{{dX}, {}};
    }

    // =========================================================================
    // Conv2DGemmOperator
    // =========================================================================

    std::vector<TensorPortDesc> Conv2DGemmOperator::inferOutputs(
        const std::vector<TensorPortDesc>&,
        const std::vector<TensorPortDesc>&) const {
        TensorPortDesc out{};
        out.sampleShape = TensorShape::contiguous({cfg_.outH() * cfg_.outW(), cfg_.outChannels});
        out.dtype = DType::FP32;
        out.batchMode = BatchAxisMode::SampleBatched;
        return {out};
    }

    DispatchGrid Conv2DGemmOperator::computeWorkgroups(
        const ExecutionContext& ctx,
        const std::vector<TensorView>&,
        const std::vector<TensorView>&,
        const std::vector<TensorView>&) const {
        const uint32_t M = ctx.activeBatchSize * cfg_.outH() * cfg_.outW();
        const uint32_t N = cfg_.outChannels;
        return DispatchGrid{(N + 15u) / 16u, (M + 15u) / 16u, 1u};
    }

    void Conv2DGemmOperator::writePushConstants(
        const ExecutionContext& ctx,
        const std::vector<TensorView>& inputs,
        const std::vector<TensorView>& params,
        const std::vector<TensorView>& outputs,
        void* dst) const {
        ConvGemmPC pc{};
        pc.aAddr = inputs[0].deviceAddress;
        pc.bAddr = params[0].deviceAddress;
        pc.biasAddr = (cfg_.hasBias && params.size() > 1) ? params[1].deviceAddress : 0ull;
        pc.cAddr = outputs[0].deviceAddress;
        pc.M = ctx.activeBatchSize * cfg_.outH() * cfg_.outW();
        pc.N = cfg_.outChannels;
        pc.K = cfg_.inChannels * cfg_.kH * cfg_.kW;
        pc.flags = 2u | (cfg_.hasBias ? 4u : 0u); // BIT1=transB, BIT2=addBias
        std::memcpy(dst, &pc, sizeof(pc));
    }

    AdjointEmitResult Conv2DGemmOperator::emitAdjointNodes(
        ComputationalGraphArchitecture& trainArch,
        const std::string& nodeName,
        const std::vector<TensorId>& fwdInputs,
        const std::vector<TensorId>& fwdParams,
        const std::vector<TensorId>&,
        const std::vector<TensorId>& dOutputs) const {
        AdjointEmitResult res{};
        const TensorId dY = dOutputs[0];
        const TensorId Col = fwdInputs[0];
        const TensorId W = fwdParams[0];

        const TensorId dCol = trainArch.addNode(
            nodeName + "_dCol",
            std::make_shared<Conv2DGemmAdjointOp>(Conv2DGemmAdjointOp::Role::DCol, cfg_),
            {dY, W})[0];
        res.dInputs.push_back(dCol);

        const TensorId dW = trainArch.addNode(
            nodeName + "_dW",
            std::make_shared<Conv2DGemmAdjointOp>(Conv2DGemmAdjointOp::Role::DW, cfg_),
            {dY, Col})[0];
        res.dParams.push_back(dW);

        if (cfg_.hasBias && fwdParams.size() > 1) {
            const TensorId dB = trainArch.addNode(
                nodeName + "_dB",
                std::make_shared<Conv2DBiasGradOp>(cfg_),
                {dY})[0];
            res.dParams.push_back(dB);
        }
        return res;
    }

    // =========================================================================
    // NHWCToNCHWOperator & AddConv2DLayer
    // =========================================================================

    std::vector<TensorPortDesc> NHWCToNCHWOperator::inferOutputs(
        const std::vector<TensorPortDesc>&,
        const std::vector<TensorPortDesc>&) const {
        TensorPortDesc out{};
        out.sampleShape = TensorShape::contiguous({channels_, height_, width_});
        out.dtype = DType::FP32;
        out.batchMode = BatchAxisMode::SampleBatched;
        return {out};
    }

    DispatchGrid NHWCToNCHWOperator::computeWorkgroups(
        const ExecutionContext& ctx,
        const std::vector<TensorView>&,
        const std::vector<TensorView>&,
        const std::vector<TensorView>&) const {
        const uint32_t total = ctx.activeBatchSize * channels_ * height_ * width_;
        return DispatchGrid{(total + 255u) / 256u, 1u, 1u};
    }

    void NHWCToNCHWOperator::writePushConstants(
        const ExecutionContext& ctx,
        const std::vector<TensorView>& inputs,
        const std::vector<TensorView>&,
        const std::vector<TensorView>& outputs,
        void* dst) const {
        Conv2DIm2ColPC pc{};
        pc.srcAddr = inputs[0].deviceAddress;
        pc.dstAddr = outputs[0].deviceAddress;
        pc.batchSize = ctx.activeBatchSize;
        pc.channels = channels_;
        pc.outH = height_;
        pc.outW = width_;
        pc.mode = 2u;
        std::memcpy(dst, &pc, sizeof(pc));
    }

    AdjointEmitResult NHWCToNCHWOperator::emitAdjointNodes(
        ComputationalGraphArchitecture& trainArch,
        const std::string& nodeName,
        const std::vector<TensorId>&,
        const std::vector<TensorId>&,
        const std::vector<TensorId>&,
        const std::vector<TensorId>& dOutputs) const {
        const TensorId dY_nhwc = trainArch.addNode(
            nodeName + "_toNHWC",
            std::make_shared<NCHWToNHWCOp>(channels_, height_, width_),
            {dOutputs[0]})[0];
        return AdjointEmitResult{{dY_nhwc}, {}};
    }

    TensorId AddConv2DLayer(
        ComputationalGraphArchitecture& arch,
        const std::string& name,
        TensorId inputId,
        const Conv2DConfig& cfg) {
        const TensorId w = arch.addParameter(
            name + "_W", TensorShape::contiguous({cfg.outChannels, cfg.inChannels, cfg.kH, cfg.kW}), DType::FP32);
        std::vector<TensorId> params{w};
        if (cfg.hasBias) {
            const TensorId b = arch.addParameter(
                name + "_b", TensorShape::contiguous({cfg.outChannels}), DType::FP32);
            params.push_back(b);
        }

        const TensorId col = arch.addNode(
            name + "_im2col", std::make_shared<Im2Col2DOperator>(cfg), {inputId})[0];
        const TensorId yNhwc = arch.addNode(
            name + "_gemm", std::make_shared<Conv2DGemmOperator>(cfg), {col}, params)[0];
        const TensorId yNchw = arch.addNode(
            name, std::make_shared<NHWCToNCHWOperator>(cfg.outChannels, cfg.outH(), cfg.outW()), {yNhwc})[0];
        return yNchw;
    }

    // =========================================================================
    // AvgPool2DOperator
    // =========================================================================

    std::vector<TensorPortDesc> AvgPool2DOperator::inferOutputs(
        const std::vector<TensorPortDesc>&,
        const std::vector<TensorPortDesc>&) const {
        TensorPortDesc out{};
        out.sampleShape = TensorShape::contiguous({cfg_.channels, cfg_.outH(), cfg_.outW()});
        out.dtype = DType::FP32;
        out.batchMode = BatchAxisMode::SampleBatched;
        return {out};
    }

    DispatchGrid AvgPool2DOperator::computeWorkgroups(
        const ExecutionContext& ctx,
        const std::vector<TensorView>&,
        const std::vector<TensorView>&,
        const std::vector<TensorView>&) const {
        const uint32_t total = ctx.activeBatchSize * cfg_.channels * cfg_.outH() * cfg_.outW();
        return DispatchGrid{(total + 63u) / 64u, 1u, 1u};
    }

    void AvgPool2DOperator::writePushConstants(
        const ExecutionContext& ctx,
        const std::vector<TensorView>& inputs,
        const std::vector<TensorView>&,
        const std::vector<TensorView>& outputs,
        void* dst) const {
        Pool2DPC pc{};
        pc.addr0 = inputs[0].deviceAddress;
        pc.addr1 = outputs[0].deviceAddress;
        pc.batchSize = ctx.activeBatchSize;
        pc.channels = cfg_.channels;
        pc.inH = cfg_.inH;
        pc.inW = cfg_.inW;
        pc.outH = cfg_.outH();
        pc.outW = cfg_.outW();
        pc.kH = cfg_.kH;
        pc.kW = cfg_.kW;
        pc.strideH = cfg_.strideH;
        pc.strideW = cfg_.strideW;
        pc.padH = cfg_.padH;
        pc.padW = cfg_.padW;
        pc.mode = 0u;
        std::memcpy(dst, &pc, sizeof(pc));
    }

    AdjointEmitResult AvgPool2DOperator::emitAdjointNodes(
        ComputationalGraphArchitecture& trainArch,
        const std::string& nodeName,
        const std::vector<TensorId>&,
        const std::vector<TensorId>&,
        const std::vector<TensorId>&,
        const std::vector<TensorId>& dOutputs) const {
        const TensorId dX = trainArch.addNode(
            nodeName + "_dX",
            std::make_shared<Pool2DBackwardDXOp>(cfg_, 1u, "AvgPool2D_dX"),
            {dOutputs[0]})[0];
        return AdjointEmitResult{{dX}, {}};
    }

    // =========================================================================
    // MaxPool2DOperator
    // =========================================================================

    std::vector<TensorPortDesc> MaxPool2DOperator::inferOutputs(
        const std::vector<TensorPortDesc>&,
        const std::vector<TensorPortDesc>&) const {
        TensorPortDesc y{};
        y.sampleShape = TensorShape::contiguous({cfg_.channels, cfg_.outH(), cfg_.outW()});
        y.dtype = DType::FP32;
        y.batchMode = BatchAxisMode::SampleBatched;

        TensorPortDesc argmax{};
        argmax.sampleShape = y.sampleShape;
        argmax.dtype = DType::U32;
        argmax.batchMode = BatchAxisMode::SampleBatched;
        return {y, argmax};
    }

    DispatchGrid MaxPool2DOperator::computeWorkgroups(
        const ExecutionContext& ctx,
        const std::vector<TensorView>&,
        const std::vector<TensorView>&,
        const std::vector<TensorView>&) const {
        const uint32_t total = ctx.activeBatchSize * cfg_.channels * cfg_.outH() * cfg_.outW();
        return DispatchGrid{(total + 63u) / 64u, 1u, 1u};
    }

    void MaxPool2DOperator::writePushConstants(
        const ExecutionContext& ctx,
        const std::vector<TensorView>& inputs,
        const std::vector<TensorView>&,
        const std::vector<TensorView>& outputs,
        void* dst) const {
        Pool2DPC pc{};
        pc.addr0 = inputs[0].deviceAddress;
        pc.addr1 = outputs[0].deviceAddress;
        pc.addr2 = outputs[1].deviceAddress; // argmax
        pc.batchSize = ctx.activeBatchSize;
        pc.channels = cfg_.channels;
        pc.inH = cfg_.inH;
        pc.inW = cfg_.inW;
        pc.outH = cfg_.outH();
        pc.outW = cfg_.outW();
        pc.kH = cfg_.kH;
        pc.kW = cfg_.kW;
        pc.strideH = cfg_.strideH;
        pc.strideW = cfg_.strideW;
        pc.padH = cfg_.padH;
        pc.padW = cfg_.padW;
        pc.mode = 2u;
        std::memcpy(dst, &pc, sizeof(pc));
    }

    AdjointEmitResult MaxPool2DOperator::emitAdjointNodes(
        ComputationalGraphArchitecture& trainArch,
        const std::string& nodeName,
        const std::vector<TensorId>&,
        const std::vector<TensorId>&,
        const std::vector<TensorId>& fwdOutputs,
        const std::vector<TensorId>& dOutputs) const {
        const TensorId dX = trainArch.addNode(
            nodeName + "_dX",
            std::make_shared<Pool2DBackwardDXOp>(cfg_, 3u, "MaxPool2D_dX"),
            {dOutputs[0], fwdOutputs[1]})[0];
        return AdjointEmitResult{{dX}, {}};
    }

    // =========================================================================
    // Subsample2DOperator & AddSubsample2DLayer
    // =========================================================================

    std::vector<TensorPortDesc> Subsample2DOperator::inferOutputs(
        const std::vector<TensorPortDesc>&,
        const std::vector<TensorPortDesc>&) const {
        TensorPortDesc out{};
        out.sampleShape = TensorShape::contiguous({cfg_.channels, cfg_.outH(), cfg_.outW()});
        out.dtype = DType::FP32;
        out.batchMode = BatchAxisMode::SampleBatched;
        return {out};
    }

    DispatchGrid Subsample2DOperator::computeWorkgroups(
        const ExecutionContext& ctx,
        const std::vector<TensorView>&,
        const std::vector<TensorView>&,
        const std::vector<TensorView>&) const {
        const uint32_t total = ctx.activeBatchSize * cfg_.channels * cfg_.outH() * cfg_.outW();
        return DispatchGrid{(total + 63u) / 64u, 1u, 1u};
    }

    void Subsample2DOperator::writePushConstants(
        const ExecutionContext& ctx,
        const std::vector<TensorView>& inputs,
        const std::vector<TensorView>& params,
        const std::vector<TensorView>& outputs,
        void* dst) const {
        Pool2DPC pc{};
        pc.addr0 = inputs[0].deviceAddress;
        pc.addr1 = outputs[0].deviceAddress;
        pc.addr2 = params[0].deviceAddress; // scale
        pc.addr3 = params[1].deviceAddress; // bias
        pc.batchSize = ctx.activeBatchSize;
        pc.channels = cfg_.channels;
        pc.inH = cfg_.inH;
        pc.inW = cfg_.inW;
        pc.outH = cfg_.outH();
        pc.outW = cfg_.outW();
        pc.kH = cfg_.kH;
        pc.kW = cfg_.kW;
        pc.strideH = cfg_.strideH;
        pc.strideW = cfg_.strideW;
        pc.padH = cfg_.padH;
        pc.padW = cfg_.padW;
        pc.mode = 4u;
        std::memcpy(dst, &pc, sizeof(pc));
    }

    AdjointEmitResult Subsample2DOperator::emitAdjointNodes(
        ComputationalGraphArchitecture& trainArch,
        const std::string& nodeName,
        const std::vector<TensorId>& fwdInputs,
        const std::vector<TensorId>& fwdParams,
        const std::vector<TensorId>&,
        const std::vector<TensorId>& dOutputs) const {
        const TensorId dX = trainArch.addNode(
            nodeName + "_dX",
            std::make_shared<Pool2DBackwardDXOp>(cfg_, 5u, "Subsample2D_dX"),
            {dOutputs[0], fwdParams[0]})[0];
        auto dP = trainArch.addNode(
            nodeName + "_dP",
            std::make_shared<Subsample2DBackwardParamOp>(cfg_),
            {fwdInputs[0], dOutputs[0]});
        return AdjointEmitResult{{dX}, {dP[0], dP[1]}};
    }

    TensorId AddSubsample2DLayer(
        ComputationalGraphArchitecture& arch,
        const std::string& name,
        TensorId inputId,
        const Pool2DConfig& cfg) {
        const TensorId scale = arch.addParameter(name + "_scale", TensorShape::contiguous({cfg.channels}), DType::FP32);
        const TensorId bias  = arch.addParameter(name + "_b", TensorShape::contiguous({cfg.channels}), DType::FP32);
        return arch.addNode(name, std::make_shared<Subsample2DOperator>(cfg), {inputId}, {scale, bias})[0];
    }

    // =========================================================================
    // Zero-Copy ReshapeViewOperator & MakeFlattenOperator
    // =========================================================================

    std::vector<TensorPortDesc> ReshapeViewOperator::inferOutputs(
        const std::vector<TensorPortDesc>& inputs,
        const std::vector<TensorPortDesc>&) const {
        LU_ASSERT(inputs[0].sampleShape.elementCount() == targetShape_.elementCount(),
            "ReshapeViewOperator", "inferOutputs",
            "Element count mismatch between input and target reshape dimensions.");
        TensorPortDesc out = inputs[0];
        out.name.clear();
        out.role = TensorRole::Transient;
        out.sampleShape = targetShape_;
        return {out};
    }

    AdjointEmitResult ReshapeViewOperator::emitAdjointNodes(
        ComputationalGraphArchitecture& trainArch,
        const std::string& nodeName,
        const std::vector<TensorId>& fwdInputs,
        const std::vector<TensorId>&,
        const std::vector<TensorId>&,
        const std::vector<TensorId>& dOutputs) const {
        const TensorShape origShape = trainArch.tensors()[fwdInputs[0]].sampleShape;
        const TensorId dX = trainArch.addNode(
            nodeName + "_unreshape",
            std::make_shared<ReshapeViewOperator>(origShape, "ReshapeView_Adj"),
            {dOutputs[0]})[0];
        return AdjointEmitResult{{dX}, {}};
    }

    std::shared_ptr<ElementaryOperator> MakeFlattenOperator(uint32_t flatDim) {
        return std::make_shared<ReshapeViewOperator>(TensorShape::contiguous({flatDim}), "Flatten");
    }

    // =========================================================================
    // AddBatchNorm2DLayer
    // =========================================================================

    TensorId AddBatchNorm2DLayer(
        ComputationalGraphArchitecture& arch,
        const std::string& name,
        TensorId inputId,
        const BatchNorm2DConfig& cfg) {
        const TensorId gamma = arch.addParameter(name + "_gamma", TensorShape::contiguous({cfg.channels}), DType::FP32);
        const TensorId beta  = arch.addParameter(name + "_beta", TensorShape::contiguous({cfg.channels}), DType::FP32);
        const TensorId runMean = arch.addState(
            name + "_runMean", TensorShape::contiguous({cfg.channels}), DType::FP32,
            TensorStorageKind::BufferND, VK_FORMAT_UNDEFINED, BatchAxisMode::BatchIndependent);
        const TensorId runVar = arch.addState(
            name + "_runVar", TensorShape::contiguous({cfg.channels}), DType::FP32,
            TensorStorageKind::BufferND, VK_FORMAT_UNDEFINED, BatchAxisMode::BatchIndependent);

        auto stats = arch.addNode(
            name + "_stats", std::make_shared<BatchNorm2DStatsOp>(cfg), {inputId, runMean, runVar});
        return arch.addNode(
            name, std::make_shared<BatchNorm2DNormOp>(cfg), {inputId, stats[0], stats[1]}, {gamma, beta})[0];
    }

    // =========================================================================
    // FeatureMapVisOperator
    // =========================================================================

    std::vector<TensorPortDesc> FeatureMapVisOperator::inferOutputs(
        const std::vector<TensorPortDesc>&,
        const std::vector<TensorPortDesc>&) const {
        TensorPortDesc out{};
        out.sampleShape = TensorShape::contiguous({cfg_.outH(), cfg_.outW()});
        out.dtype = DType::U8Norm;
        out.storageKind = TensorStorageKind::Image2D;
        out.imageFormat = VK_FORMAT_R8G8B8A8_UNORM;
        out.batchMode = BatchAxisMode::BatchIndependent;
        return {out};
    }

    DispatchGrid FeatureMapVisOperator::computeWorkgroups(
        const ExecutionContext&,
        const std::vector<TensorView>&,
        const std::vector<TensorView>&,
        const std::vector<TensorView>&) const {
        return DispatchGrid{(cfg_.outW() + 15u) / 16u, (cfg_.outH() + 15u) / 16u, 1u};
    }

    void FeatureMapVisOperator::writePushConstants(
        const ExecutionContext&,
        const std::vector<TensorView>& inputs,
        const std::vector<TensorView>&,
        const std::vector<TensorView>&,
        void* dst) const {
        FeatureMapVisPC pc{};
        pc.bufAddr = inputs[0].deviceAddress;
        pc.channels = cfg_.channels;
        pc.mapH = cfg_.mapH;
        pc.mapW = cfg_.mapW;
        pc.gridCols = cfg_.gridCols;
        pc.gridRows = cfg_.gridRows;
        pc.padPx = cfg_.padPx;
        pc.outW = cfg_.outW();
        pc.outH = cfg_.outH();
        pc.mode = cfg_.mode;
        pc.scale = cfg_.scale;
        pc.bias = cfg_.bias;
        std::memcpy(dst, &pc, sizeof(pc));
    }

} // namespace Lu::ML
