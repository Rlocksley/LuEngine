#pragma once

#include "MLCoreOps.hpp"
#include "MLDescentFlows.hpp"
#include "MLFunctionSpace.hpp"
#include "MLTensorTransfer.hpp"

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace Lu::ML {

    enum class LossKind : uint8_t {
        SoftmaxCrossEntropy = 0, // Targets are [N] U32 class indices; lossOut[0]=meanLoss, lossOut[1]=accuracy
        MSE                 = 1  // Targets are [N, outDim] FP32; lossOut[0]=meanMSE
    };

    // Result of AdjointGraphBuilder::buildTrainingGraph:
    // Unified Forward + Loss + Reverse-Mode Fréchet Adjoint DAG G_train.
    struct TrainingGraphDesc {
        ComputationalGraphArchitecture trainArch{};
        LossKind lossKind{LossKind::SoftmaxCrossEntropy};

        TensorId inputId{kInvalidTensorId};
        TensorId inputGradId{kInvalidTensorId}; // Cotangent dJ/dx for input sensitivity inspection
        TensorId targetId{kInvalidTensorId};
        TensorId logitsOutputId{kInvalidTensorId};
        TensorId probsOutputId{kInvalidTensorId};
        TensorId lossOutputId{kInvalidTensorId};

        // Maps each parameter slice index in ParameterSpace to its gradient TensorId in trainArch.
        std::vector<TensorId> paramGradIds{};
    };

    // Reverse-Mode Fréchet Differentiation Builder (Backpropagation as a specialization
    // of the Riesz-represented Fréchet differential operator DJ[theta] = <grad J(theta), .>).
    class AdjointGraphBuilder {
    public:
        static TrainingGraphDesc buildTrainingGraph(
            const ComputationalGraphArchitecture& forwardArch,
            LossKind lossKind = LossKind::SoftmaxCrossEntropy);
    };

    // Self-contained GPU Training + Inference Session for a differentiable FunctionPoint f_theta.
    // Shares ONE parameter buffer theta in R^P between forward-only inference (any batch size N=1..maxBatch)
    // and full Forward+Adjoint+DescentFlow training steps.
    class DifferentiableTrainer {
    public:
        enum class OptimizerKind : uint8_t {
            AdamW = 0,
            SGD   = 1
        };

        DifferentiableTrainer(
            const ComputationalGraphArchitecture& forwardArch,
            LossKind lossKind,
            uint32_t maxTrainBatchSize,
            InitKind initKind = InitKind::HeNormal,
            uint32_t seed = 42u);

        // Uploads initial (or reset) parameters theta_0 and zeros optimizer moments on GPU.
        void recordResetParameters(VkCommandBuffer cmd, StagingRing& staging, uint32_t frameIndex,
                                   InitKind initKind, uint32_t seed);

        // Records 1 complete Forward + Loss + Reverse-Adjoint + Optimizer Descent Flow step on GPU!
        void recordTrainStep(VkCommandBuffer cmd, uint32_t activeBatchSize, uint32_t frameIndex);

        // Records forward+loss+adjoint WITHOUT updating parameters (used by gradient verifier & eval).
        void recordForwardAndAdjoint(VkCommandBuffer cmd, uint32_t activeBatchSize, uint32_t frameIndex,
                                     bool isTraining = false);

        FunctionPoint& trainPoint() noexcept { return *trainPoint_; }
        const FunctionPoint& trainPoint() const noexcept { return *trainPoint_; }
        const TrainingGraphDesc& desc() const noexcept { return desc_; }

        OptimizerKind& optimizerKind() noexcept { return optKind_; }
        SGDDescentFlow& sgd() noexcept { return *sgd_; }
        AdamWDescentFlow& adamW() noexcept { return *adamW_; }
        uint64_t stepCount() const noexcept { return stepCount_; }

    private:
        TrainingGraphDesc desc_{};
        std::shared_ptr<FunctionSpace> trainSpace_{};
        std::unique_ptr<FunctionPoint> trainPoint_{};
        std::unique_ptr<SGDDescentFlow> sgd_{};
        std::unique_ptr<AdamWDescentFlow> adamW_{};
        OptimizerKind optKind_{OptimizerKind::AdamW};
        uint64_t stepCount_{0};
    };

    struct FrechetGradCheckResult {
        bool passed{false};
        uint32_t checkedCoords{0};
        float maxAbsError{0.0f};
        float maxRelError{0.0f};
        float baselineLoss{0.0f};
        std::string summary{};
    };

    // Numerically verifies the GPU reverse-mode Fréchet adjoint gradient grad J(theta) against
    // central finite differences (J(theta + eps*e_k) - J(theta - eps*e_k)) / (2*eps) on GPU.
    FrechetGradCheckResult VerifyFrechetAdjoint(
        const ComputationalGraphArchitecture& forwardArch,
        LossKind lossKind,
        uint32_t batchSize = 8u,
        uint32_t numSamplesToCheck = 24u,
        float eps = 1e-3f,
        float relTolerance = 1e-2f,
        uint32_t seed = 123u);

} // namespace Lu::ML
