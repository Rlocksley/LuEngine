#pragma once

#include "Global.hpp"
#include <algorithm>
#include <cstdint>

namespace Lu{
    namespace Component{

        enum class Clip2DMode : uint8_t {
            Intersect = 0,  // Default: effective rect = intersect(nearestAncestorEffectiveClip, localRect)
            Override  = 1,  // Ignores ancestor clips; sets effective rect = localRect for this subtree
            Unclipped = 2   // Ignores all ancestor clips; disables clipping for this entire subtree
        };

        struct Clip2D{
            glm::vec2 position{0.f, 0.f}; // top-left corner in world pixels (ignored when Unclipped)
            glm::vec2 size{0.f, 0.f};     // width, height in world pixels (ignored when Unclipped)
            Clip2DMode mode{Clip2DMode::Intersect};
        };

        // Maintained automatically by Module::Clip2D (mirrors Transform2D -> WorldTransform2D).
        struct EffectiveClip2D{
            glm::vec2 position{0.f, 0.f};
            glm::vec2 size{0.f, 0.f};
            bool unclipped{false};

            bool operator==(const EffectiveClip2D& other) const {
                return position == other.position && size == other.size && unclipped == other.unclipped;
            }
            bool operator!=(const EffectiveClip2D& other) const { return !(*this == other); }
        };

        // Tag attached automatically to Mesh2D / Text2D leaves that inherit their nearest ancestor Clip2D
        // (rather than specifying an explicit manual clip entity). Enables dynamic subtree clip rebinding.
        struct AutoClip2D{};

        inline EffectiveClip2D intersectEffectiveClip2D(const EffectiveClip2D& a, const EffectiveClip2D& b) {
            if (a.unclipped) return b;
            if (b.unclipped) return a;
            const glm::vec2 minP = glm::max(a.position, b.position);
            const glm::vec2 maxP = glm::min(a.position + a.size, b.position + b.size);
            const glm::vec2 sz = glm::max(maxP - minP, glm::vec2(0.f));
            return EffectiveClip2D{minP, sz, false};
        }
    }
}
