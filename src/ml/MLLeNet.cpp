#include "MLLeNet.hpp"

namespace Lu::ML {

    ComputationalGraphArchitecture MLPBuilder::build(
        const std::string& name,
        const std::vector<uint32_t>& layerWidths,
        ActivationKind hiddenActivation,
        GemmPrecision precision) {
        LU_ASSERT(layerWidths.size() >= 2, "MLPBuilder", "build", "MLP requires at least [inDim, outDim].");

        ComputationalGraphArchitecture arch(name);
        TensorId cur = arch.addInput("x", TensorShape::contiguous({layerWidths[0]}), DType::FP32);

        const size_t numLayers = layerWidths.size() - 1;
        for (size_t l = 0; l < numLayers; ++l) {
            const uint32_t inD = layerWidths[l];
            const uint32_t outD = layerWidths[l + 1];
            const std::string tag = "fc" + std::to_string(l + 1);

            const TensorId w = arch.addParameter(tag + "_W", TensorShape::contiguous({outD, inD}), DType::FP32);
            const TensorId b = arch.addParameter(tag + "_b", TensorShape::contiguous({outD}), DType::FP32);

            cur = arch.addNode(
                tag,
                std::make_shared<AffineMapOperator>(inD, outD, /*hasBias=*/true, precision),
                {cur}, {w, b})[0];

            if (l + 1 < numLayers) {
                cur = arch.addNode(
                    tag + "_act",
                    std::make_shared<ActivationOperator>(hiddenActivation),
                    {cur})[0];
            }
        }

        arch.markOutput(cur);
        return arch;
    }

    namespace {

        TensorId addPoolHelper(
            ComputationalGraphArchitecture& arch,
            const std::string& name,
            TensorId inputId,
            const Pool2DConfig& cfg,
            LeNetPoolKind kind) {
            if (kind == LeNetPoolKind::Subsample) {
                return AddSubsample2DLayer(arch, name, inputId, cfg);
            }
            if (kind == LeNetPoolKind::MaxPool) {
                return arch.addNode(name, std::make_shared<MaxPool2DOperator>(cfg), {inputId})[0];
            }
            return arch.addNode(name, std::make_shared<AvgPool2DOperator>(cfg), {inputId})[0];
        }

    } // namespace

    ComputationalGraphArchitecture LeNetBuilder::buildLeNet5(const LeNet5Config& cfg) {
        LU_ASSERT(cfg.inputSize == 32u || cfg.inputSize == 28u,
            "LeNetBuilder", "buildLeNet5", "LeNet-5 supports inputSize 32 (classic) or 28 (padded).");

        const ActivationKind actKind = cfg.useTanh ? ActivationKind::Tanh : ActivationKind::ReLU;
        const uint32_t pad1 = (cfg.inputSize == 28u) ? 2u : 0u;

        ComputationalGraphArchitecture arch(cfg.name);
        TensorId cur = arch.addInput("x", TensorShape::contiguous({1u, cfg.inputSize, cfg.inputSize}), DType::FP32);

        // C1: 1x32x32 (or padded 1x28x28) -> 6x28x28
        Conv2DConfig c1{};
        c1.inChannels = 1; c1.outChannels = 6;
        c1.inH = cfg.inputSize; c1.inW = cfg.inputSize;
        c1.kH = 5; c1.kW = 5;
        c1.strideH = 1; c1.strideW = 1;
        c1.padH = pad1; c1.padW = pad1;
        c1.hasBias = true;
        c1.precision = cfg.precision;
        cur = AddConv2DLayer(arch, "conv1", cur, c1);
        if (cfg.useBatchNorm) {
            cur = AddBatchNorm2DLayer(arch, "bn1", cur, BatchNorm2DConfig{6, c1.outH(), c1.outW()});
        }
        cur = arch.addNode("conv1_act", std::make_shared<ActivationOperator>(actKind), {cur})[0];

        // S2: 6x28x28 -> 6x14x14
        Pool2DConfig p1{6, c1.outH(), c1.outW(), 2, 2, 2, 2, 0, 0};
        cur = addPoolHelper(arch, "pool1", cur, p1, cfg.poolKind);

        // C3: 6x14x14 -> 16x10x10
        Conv2DConfig c2{};
        c2.inChannels = 6; c2.outChannels = 16;
        c2.inH = p1.outH(); c2.inW = p1.outW();
        c2.kH = 5; c2.kW = 5;
        c2.strideH = 1; c2.strideW = 1;
        c2.padH = 0; c2.padW = 0;
        c2.hasBias = true;
        c2.precision = cfg.precision;
        cur = AddConv2DLayer(arch, "conv2", cur, c2);
        if (cfg.useBatchNorm) {
            cur = AddBatchNorm2DLayer(arch, "bn2", cur, BatchNorm2DConfig{16, c2.outH(), c2.outW()});
        }
        cur = arch.addNode("conv2_act", std::make_shared<ActivationOperator>(actKind), {cur})[0];

        // S4: 16x10x10 -> 16x5x5
        Pool2DConfig p2{16, c2.outH(), c2.outW(), 2, 2, 2, 2, 0, 0};
        cur = addPoolHelper(arch, "pool2", cur, p2, cfg.poolKind);

        // C5: 16x5x5 -> 120x1x1
        Conv2DConfig c3{};
        c3.inChannels = 16; c3.outChannels = 120;
        c3.inH = p2.outH(); c3.inW = p2.outW();
        c3.kH = 5; c3.kW = 5;
        c3.strideH = 1; c3.strideW = 1;
        c3.padH = 0; c3.padW = 0;
        c3.hasBias = true;
        c3.precision = cfg.precision;
        cur = AddConv2DLayer(arch, "conv3", cur, c3);
        cur = arch.addNode("conv3_act", std::make_shared<ActivationOperator>(actKind), {cur})[0];

        // Zero-copy Flatten: [120, 1, 1] -> [120]
        cur = arch.addNode("flatten", MakeFlattenOperator(120u), {cur})[0];

        // F6: 120 -> 84
        const TensorId fc1W = arch.addParameter("fc1_W", TensorShape::contiguous({84u, 120u}), DType::FP32);
        const TensorId fc1B = arch.addParameter("fc1_b", TensorShape::contiguous({84u}), DType::FP32);
        cur = arch.addNode("fc1", std::make_shared<AffineMapOperator>(120u, 84u, true, cfg.precision), {cur}, {fc1W, fc1B})[0];
        cur = arch.addNode("fc1_act", std::make_shared<ActivationOperator>(actKind), {cur})[0];

        // Output: 84 -> numClasses
        const TensorId fc2W = arch.addParameter("fc2_W", TensorShape::contiguous({cfg.numClasses, 84u}), DType::FP32);
        const TensorId fc2B = arch.addParameter("fc2_b", TensorShape::contiguous({cfg.numClasses}), DType::FP32);
        cur = arch.addNode("fc2", std::make_shared<AffineMapOperator>(84u, cfg.numClasses, true, cfg.precision), {cur}, {fc2W, fc2B})[0];

        arch.markOutput(cur);
        return arch;
    }

    ComputationalGraphArchitecture LeNetBuilder::buildLeNet5(
        uint32_t numClasses,
        uint32_t inputSize,
        bool useTanh,
        GemmPrecision precision) {
        LeNet5Config cfg{};
        cfg.numClasses = numClasses;
        cfg.inputSize = inputSize;
        cfg.useTanh = useTanh;
        cfg.precision = precision;
        return buildLeNet5(cfg);
    }

    ComputationalGraphArchitecture LeNetBuilder::buildLeNet1(
        uint32_t numClasses,
        uint32_t inputSize,
        bool useTanh,
        LeNetPoolKind poolKind,
        GemmPrecision precision) {
        LU_ASSERT(inputSize >= 16u && (inputSize % 4u) == 0u,
            "LeNetBuilder", "buildLeNet1", "LeNet-1 requires inputSize >= 16 and divisible by 4 (e.g. 28).");

        const ActivationKind actKind = useTanh ? ActivationKind::Tanh : ActivationKind::ReLU;
        ComputationalGraphArchitecture arch("LeNet1");
        TensorId cur = arch.addInput("x", TensorShape::contiguous({1u, inputSize, inputSize}), DType::FP32);

        // C1: 1x28x28 -> 4x24x24
        Conv2DConfig c1{};
        c1.inChannels = 1; c1.outChannels = 4;
        c1.inH = inputSize; c1.inW = inputSize;
        c1.kH = 5; c1.kW = 5;
        c1.strideH = 1; c1.strideW = 1;
        c1.hasBias = true;
        c1.precision = precision;
        cur = AddConv2DLayer(arch, "conv1", cur, c1);
        cur = arch.addNode("conv1_act", std::make_shared<ActivationOperator>(actKind), {cur})[0];

        // S2: 4x24x24 -> 4x12x12
        Pool2DConfig p1{4, c1.outH(), c1.outW(), 2, 2, 2, 2, 0, 0};
        cur = addPoolHelper(arch, "pool1", cur, p1, poolKind);

        // C3: 4x12x12 -> 12x8x8
        Conv2DConfig c2{};
        c2.inChannels = 4; c2.outChannels = 12;
        c2.inH = p1.outH(); c2.inW = p1.outW();
        c2.kH = 5; c2.kW = 5;
        c2.strideH = 1; c2.strideW = 1;
        c2.hasBias = true;
        c2.precision = precision;
        cur = AddConv2DLayer(arch, "conv2", cur, c2);
        cur = arch.addNode("conv2_act", std::make_shared<ActivationOperator>(actKind), {cur})[0];

        // S4: 12x8x8 -> 12x4x4
        Pool2DConfig p2{12, c2.outH(), c2.outW(), 2, 2, 2, 2, 0, 0};
        cur = addPoolHelper(arch, "pool2", cur, p2, poolKind);

        const uint32_t flatDim = 12u * p2.outH() * p2.outW();
        cur = arch.addNode("flatten", MakeFlattenOperator(flatDim), {cur})[0];

        const TensorId fcW = arch.addParameter("fc1_W", TensorShape::contiguous({numClasses, flatDim}), DType::FP32);
        const TensorId fcB = arch.addParameter("fc1_b", TensorShape::contiguous({numClasses}), DType::FP32);
        cur = arch.addNode("fc1", std::make_shared<AffineMapOperator>(flatDim, numClasses, true, precision), {cur}, {fcW, fcB})[0];

        arch.markOutput(cur);
        return arch;
    }

} // namespace Lu::ML
