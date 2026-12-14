#pragma once
#include "flecs.h"
#include "component/Transform.hpp"
#include "component/TransformGpu.hpp"

namespace Lu{
    enum class LightType : uint32_t{
        Point = 0,
        Spot = 1,
        Directional = 2
    };

    namespace Component{
        struct Light {
            LightType type{LightType::Point};
            glm::vec3 color{1.0f};
            float intensity{1.0f};
            float radius{10.0f};
            float innerCutoff{3.14f / 8.0f};
            float outerCutoff{3.14f / 4.0f};
            bool castShadows{false};
        };

        // Optional companion component attached to shadow-casting lights that override defaults.
        struct ShadowSettings {
            float sourceRadius{0.05f};       // Emitter radius / angular spread for soft shadow filtering
            float normalBias{1.0f};          // Texel-scaled normal offset bias multiplier
            float depthBias{0.0005f};        // Receiver depth bias
            float lodBias{0.0f};             // Virtual mip bias
            float maxShadowDistance{150.0f}; // Distance fade limit
            bool staticCacheEnabled{true};   // Set false for lights that move every frame
        };

        struct LightGpuDirty{};
    }
}
