#pragma once

#include "MLTensor.hpp"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace Lu::ML {

    // Stable handles within a ComputationalGraphArchitecture / FunctionSpace.
    using TensorId        = uint32_t;
    using NodeId          = uint32_t;
    using FunctionSpaceId = uint32_t;
    using FunctionPointId = uint32_t;

    inline constexpr TensorId        kInvalidTensorId        = UINT32_MAX;
    inline constexpr NodeId          kInvalidNodeId          = UINT32_MAX;
    inline constexpr FunctionSpaceId kInvalidFunctionSpaceId = UINT32_MAX;
    inline constexpr FunctionPointId kInvalidFunctionPointId = UINT32_MAX;

    // Distinguishes sample-batched tensors (leading symbolic batch axis N) from
    // batch-independent tensors (parameters theta, global constants).
    enum class BatchAxisMode : uint8_t {
        SampleBatched    = 0, // Runtime shape is [activeBatchSize, sampleShape...]
        BatchIndependent = 1  // Runtime shape is exactly sampleShape (e.g. weights, biases)
    };

    enum class TensorRole : uint8_t {
        Input     = 0,
        Output    = 1,
        Parameter = 2,
        State     = 3,
        Transient = 4
    };

    struct TensorPortDesc {
        std::string name{};
        TensorShape sampleShape{}; // Shape of ONE sample (excluding leading batch axis N if SampleBatched)
        DType dtype{DType::FP32};
        TensorStorageKind storageKind{TensorStorageKind::BufferND};
        VkFormat imageFormat{VK_FORMAT_UNDEFINED}; // Used only when storageKind != BufferND
        BatchAxisMode batchMode{BatchAxisMode::SampleBatched};
        TensorRole role{TensorRole::Transient};

        // Returns concrete tensor shape for a given batchSize (prepending batchSize if SampleBatched).
        TensorShape concreteShape(uint32_t batchSize) const;
    };

    // Runtime execution parameters passed per dispatch (never baked into SPIR-V).
    // Enables running training batches (N=32/64), multi-agent batches (N=K), and
    // single-sample inference (N=1) through the exact same compiled FunctionSpace.
    struct ExecutionContext {
        uint32_t activeBatchSize{1};
        uint32_t maxBatchSize{1};
        bool isTraining{false};
        uint32_t frameIndex{0};
        uint64_t stepIndex{0};
        float deltaTime{0.0f};
    };

    // Slice of the contiguous parameter vector theta in R^P belonging to one named parameter tensor.
    struct ParameterSlice {
        std::string name{};
        TensorId tensorId{kInvalidTensorId};
        TensorShape shape{};
        DType dtype{DType::FP32};
        VkDeviceSize byteOffset{0};
        VkDeviceSize byteSize{0};
        uint64_t elementOffset{0};
        uint64_t elementCount{0};
    };

    // ParameterSpace Theta(G) ~= R^P: flat packed parameter domain shared by all points in F(G).
    struct ParameterSpace {
        std::vector<ParameterSlice> slices{};
        uint64_t totalElements{0};
        VkDeviceSize totalBytes{0};

        const ParameterSlice* find(const std::string& name) const noexcept {
            for (const auto& s : slices) {
                if (s.name == name) return &s;
            }
            return nullptr;
        }
    };

    // Decoupled execution cadence per FunctionPoint (e.g., 24 Hz ML inside 240 FPS render).
    enum class CadenceMode : uint8_t {
        EveryFrame    = 0,
        FixedHz       = 1,
        EveryNFrames  = 2,
        OnDemand      = 3,
        MaxThroughput = 4
    };

    struct ExecutionCadence {
        CadenceMode mode{CadenceMode::EveryFrame};
        float targetHz{24.0f};
        uint32_t frameInterval{1};

        static ExecutionCadence everyFrame() { return {CadenceMode::EveryFrame, 0.f, 1u}; }
        static ExecutionCadence fixedHz(float hz) { return {CadenceMode::FixedHz, hz, 1u}; }
        static ExecutionCadence everyNFrames(uint32_t n) { return {CadenceMode::EveryNFrames, 0.f, n > 0 ? n : 1u}; }
        static ExecutionCadence onDemand() { return {CadenceMode::OnDemand, 0.f, 1u}; }
        static ExecutionCadence maxThroughput() { return {CadenceMode::MaxThroughput, 0.f, 1u}; }
    };

    enum class MLStage : uint8_t {
        PreRender  = 0,
        PostRender = 1
    };

    // Forward declarations for functional-analysis abstractions.
    class FunctionSpace;
    class FunctionPoint;

    // NonlinearFunctional J : F(G) x D -> R (objective / loss / negative expected return).
    class NonlinearFunctional {
    public:
        virtual ~NonlinearFunctional() = default;
        virtual std::string name() const = 0;
        virtual bool isDifferentiable() const noexcept { return false; }
    };

    // OptimizationOperator U : F(G)^K x S -> F(G)^K x S (general iterative update rule).
    class OptimizationOperator {
    public:
        virtual ~OptimizationOperator() = default;
        virtual std::string name() const = 0;
        virtual void step(VkCommandBuffer cmd, const ExecutionContext& ctx) = 0;
    };

    // =========================================================================
    // First-Class Extension Interfaces for Future RL & Evolutionary Strategy Doc
    // =========================================================================

    // Collection of K points {f_{theta_1}, ..., f_{theta_K}} in F(G) sharing one FunctionSpace.
    struct PopulationSpace {
        FunctionSpaceId spaceId{kInvalidFunctionSpaceId};
        std::vector<FunctionPointId> members{};
        std::vector<float> fitnessValues{};
        uint64_t generation{0};

        uint32_t size() const noexcept { return static_cast<uint32_t>(members.size()); }
    };

    // Gradient-free functional-analytic evolutionary operator on a PopulationSpace.
    class EvolutionaryOperator : public OptimizationOperator {
    public:
        virtual void evolve(VkCommandBuffer cmd, PopulationSpace& population,
                            const ExecutionContext& ctx) = 0;
        void step(VkCommandBuffer, const ExecutionContext&) override {}
    };

    // Multi-step episode objective interface for Reinforcement Learning rollouts.
    class RolloutFunctional : public NonlinearFunctional {
    public:
        virtual void beginEpisode(uint32_t agentIndex) = 0;
        virtual void accumulateReward(uint32_t agentIndex, float reward, bool terminal) = 0;
        virtual float episodeReturn(uint32_t agentIndex) const = 0;
    };

} // namespace Lu::ML
