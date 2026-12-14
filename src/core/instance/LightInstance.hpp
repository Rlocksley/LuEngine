#pragma once
#include "Global.hpp"
#include "component/Light.hpp"

namespace Lu{
    namespace Core{
 
        struct Light{
            glm::vec4 color{0.0f};  // rgb = color, a = intensity
            glm::vec4 params{0.0f}; // x = radius, y = cos(innerCutoff), z = cos(outerCutoff), w = sourceRadius
            uint32_t type{0};   // 0 = point, 1 = spot, 2 = directional
            uint32_t transformId{0}; // ID of the transform associated with this light
            uint32_t vsmId{0xFFFFFFFFu}; // Base virtual shadow map index (0xFFFFFFFFu = non-shadow-casting)
            uint32_t shadowFlags{0};     // BIT0=CastShadows, BIT1=StaticCacheEnabled, bits[8..15]=vsmMapCount

            Light() = default;

            Light(const Component::Light& light, const uint32_t transformId,
                  const uint32_t inVsmId = 0xFFFFFFFFu,
                  const Component::ShadowSettings& shadow = {},
                  const uint32_t vsmMapCount = 0u):
                color(glm::vec4(light.color, light.intensity)),
                params(glm::vec4(light.radius, cos(light.innerCutoff), cos(light.outerCutoff), shadow.sourceRadius)),
                type(static_cast<uint32_t>(light.type)),
                transformId(transformId),
                vsmId(light.castShadows ? inVsmId : 0xFFFFFFFFu),
                shadowFlags((light.castShadows ? 1u : 0u) |
                            (shadow.staticCacheEnabled ? 2u : 0u) |
                            ((vsmMapCount & 0xFFu) << 8))
                {}
        };

        static_assert(sizeof(Light) == 48);



    }
}