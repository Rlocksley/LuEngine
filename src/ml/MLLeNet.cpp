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

} // namespace Lu::ML
