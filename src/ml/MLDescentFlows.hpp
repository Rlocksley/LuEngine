#pragma once

#include "MLFunctionSpace.hpp"

#include <cstdint>
#include <vector>

namespace Lu::ML {

    enum class InitKind : uint8_t {
        XavierUniform = 0, // Ideal for Tanh / Sigmoid (classic LeNet)
        XavierNormal  = 1,
        HeNormal      = 2, // Ideal for ReLU / LeakyReLU / GELU
        Zeros         = 3
    };

    // Generates deterministic initial parameters theta_0 in R^P matching ParameterSpace layout
    // (biases initialized to 0, weights initialized via Xavier/He using fan-in/fan-out).
    std::vector<float> InitializeParameters(
        const ParameterSpace& paramSpace,
        InitKind initKind = InitKind::HeNormal,
        uint32_t seed = 42u);

    // GPU SGD Descent Flow (with Momentum, Weight Decay, and Gradient Clipping).
    class SGDDescentFlow final : public OptimizationOperator {
    public:
        struct Config {
            float lr{0.05f};
            float momentum{0.9f};
            float weightDecay{1e-4f};
            float gradClip{5.0f};
        };

        explicit SGDDescentFlow(uint64_t totalParamElements, Config cfg = {});
        ~SGDDescentFlow() override;

        std::string name() const override { return "SGDDescentFlow"; }
        void step(VkCommandBuffer, const ExecutionContext&) override {}

        void recordSliceUpdate(
            VkCommandBuffer cmd,
            VkDeviceAddress paramAddr,
            VkDeviceAddress gradAddr,
            uint64_t paramElemOffset,
            uint32_t elemCount);

        void resetState(VkCommandBuffer cmd);

        Config& config() noexcept { return cfg_; }
        const Config& config() const noexcept { return cfg_; }

    private:
        Config cfg_{};
        BufferTensor velocityBuffer_{};
        VkPipelineLayout layout_{VK_NULL_HANDLE};
        VkPipeline pipeline_{VK_NULL_HANDLE};
    };

    // GPU AdamW Descent Flow (FP32 master weights, bias-corrected moments, decoupled weight decay).
    class AdamWDescentFlow final : public OptimizationOperator {
    public:
        struct Config {
            float lr{0.01f};
            float beta1{0.9f};
            float beta2{0.999f};
            float eps{1e-8f};
            float weightDecay{1e-4f};
            float gradClip{5.0f};
        };

        explicit AdamWDescentFlow(uint64_t totalParamElements, Config cfg = {});
        ~AdamWDescentFlow() override;

        std::string name() const override { return "AdamWDescentFlow"; }
        void step(VkCommandBuffer, const ExecutionContext&) override {}

        void beginStep() noexcept { ++stepCount_; }

        void recordSliceUpdate(
            VkCommandBuffer cmd,
            VkDeviceAddress paramAddr,
            VkDeviceAddress gradAddr,
            uint64_t paramElemOffset,
            uint32_t elemCount);

        void resetState(VkCommandBuffer cmd);

        Config& config() noexcept { return cfg_; }
        const Config& config() const noexcept { return cfg_; }
        uint64_t stepCount() const noexcept { return stepCount_; }

    private:
        Config cfg_{};
        uint64_t stepCount_{0};
        BufferTensor mBuffer_{};
        BufferTensor vBuffer_{};
        VkPipelineLayout layout_{VK_NULL_HANDLE};
        VkPipeline pipeline_{VK_NULL_HANDLE};
    };

} // namespace Lu::ML
