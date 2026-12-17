#pragma once

#include "MLConvOps.hpp"
#include "MLCoreOps.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace Lu::ML {

    // Classical MLP Architecture Builder -> ComputationalGraphArchitecture G.
    class MLPBuilder {
    public:
        static ComputationalGraphArchitecture build(
            const std::string& name,
            const std::vector<uint32_t>& layerWidths,
            ActivationKind hiddenActivation = ActivationKind::Tanh,
            GemmPrecision precision = GemmPrecision::FP32Tiled);
    };

    enum class LeNetPoolKind : uint8_t {
        AvgPool   = 0, // Classic LeNet average pooling
        Subsample = 1, // Yann LeCun's Bell Labs trainable subsampling (a * sum + b)
        MaxPool   = 2  // Modern max pooling with argmax routing
    };

    struct LeNet5Config {
        std::string   name{"LeNet5"};
        uint32_t      numClasses{10};
        uint32_t      inputSize{32}; // 32x32 classic LeNet-5 (also supports 28x28 via pad=2 on conv1)
        bool          useTanh{true}; // true=Tanh (classic Bell Labs), false=ReLU
        LeNetPoolKind poolKind{LeNetPoolKind::AvgPool};
        bool          useBatchNorm{false};
        GemmPrecision precision{GemmPrecision::FP32Tiled};
    };

    // Classical Bell Labs Convolutional Neural Network Builders (LeNet-1 & LeNet-5).
    class LeNetBuilder {
    public:
        // Bell Labs LeNet-5 (1998):
        //   [1, 32, 32] -> Conv1(1->6, 5x5) -> Act -> Pool1(2x2)
        //               -> Conv2(6->16, 5x5) -> Act -> Pool2(2x2)
        //               -> Conv3(16->120, 5x5) -> Act -> Flatten(120)
        //               -> FC1(120->84) -> Act -> FC2(84->numClasses)
        static ComputationalGraphArchitecture buildLeNet5(const LeNet5Config& cfg = {});

        static ComputationalGraphArchitecture buildLeNet5(
            uint32_t numClasses,
            uint32_t inputSize = 32,
            bool useTanh = true,
            GemmPrecision precision = GemmPrecision::FP32Tiled);

        // Bell Labs LeNet-1 (1989):
        //   [1, 28, 28] -> Conv1(1->4, 5x5) -> Act -> Pool1(2x2)
        //               -> Conv2(4->12, 5x5) -> Act -> Pool2(2x2)
        //               -> Flatten(192) -> FC(192->numClasses)
        static ComputationalGraphArchitecture buildLeNet1(
            uint32_t numClasses = 10,
            uint32_t inputSize = 28,
            bool useTanh = true,
            LeNetPoolKind poolKind = LeNetPoolKind::AvgPool,
            GemmPrecision precision = GemmPrecision::FP32Tiled);
    };

} // namespace Lu::ML
