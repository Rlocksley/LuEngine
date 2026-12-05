#pragma once

#include "Global.hpp"
#include <algorithm>
#include <cstdint>

namespace Lu{
    namespace Component{
        enum class Clip2DMode : uint8_t {
            Intersect = 0, // Default: effective rect = intersect(nearestAncestorEffectiveClip, localRect)
            Override  = 1, // Ignores ancestor Clip2D; sets effective rect = localRect for this subtree
            Unclipped = 2  // Ignores all ancestor Clip2Ds; disables clipping for this entire subtree
        };

        struct Clip2D{
            glm::vec2 position{0.f, 0.f}; // top-left corner in world pixels (ignored when mode == Unclipped)
            glm::vec2 size{0.f, 0.f};     // width, height in world pixels (ignored when mode == Unclipped)
            Clip2DMode mode{Clip2DMode::Intersect};
        };

        // Maintained automatically by Module::Clip2D (mirrors Transform2D -> WorldTransform2D).
        struct EffectiveClip2D{
            glm::vec2 position{0.f, 0.f};
            glm::vec2 size{0.f, 0.f};
            bool unclipped{false};

            bool operator==(const EffectiveClip2D& other) const {
                return unclipped == other.unclipped &&
                       position == other.position &&
                       size == other.size;
            }
            bool operator!=(const EffectiveClip2D& other) const { return !(*this == other); }
        };

        // Tag on Mesh2D / Text2D leaves that inherit their nearest ancestor Clip2D automatically.
        struct AutoClip2D{};

        // Engine-managed auto-inherited GPU clip entity for AutoClip2D leaves.
        // Keeps Mesh2D::clip / Text2D::clip strictly for explicit user overrides so runtime
        // .set<Mesh2D>(...) / .set<Text2D>(...) mutations never strip AutoClip2D.
        struct ResolvedClip2D{
            flecs::entity clip{};
        };

        // Tag queued on a Clip2D root when Clip2D is added, changed, or removed so a post-flush system
        // rebinds AutoClip2D descendants safely without reading deferred hierarchy inside observers.
        struct Clip2DSubtreeDirty{};

        inline EffectiveClip2D intersectEffectiveClip2D(const EffectiveClip2D& a, const EffectiveClip2D& b) {
            if (a.unclipped) return b;
            if (b.unclipped) return a;
            const glm::vec2 minP = glm::max(a.position, b.position);
            const glm::vec2 maxP = glm::min(a.position + a.size, b.position + b.size);
            const glm::vec2 sz   = glm::max(maxP - minP, glm::vec2(0.f));
            return EffectiveClip2D{minP, sz, false};
        }
    }
}
