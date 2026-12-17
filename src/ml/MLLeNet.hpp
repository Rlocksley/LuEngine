#pragma once

#include "MLCoreOps.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace Lu::ML {

    // Classical MLP Architecture Builder -> ComputationalGraphArchitecture G.
    // (LeNet-1 / LeNet-5 CNN builders will be added alongside this in Section 4.)
    class MLPBuilder {
    public:
        static ComputationalGraphArchitecture build(
            const std::string& name,
            const std::vector<uint32_t>& layerWidths,
            ActivationKind hiddenActivation = ActivationKind::Tanh,
            GemmPrecision precision = GemmPrecision::FP32Tiled);
    };

} // namespace Lu::ML
