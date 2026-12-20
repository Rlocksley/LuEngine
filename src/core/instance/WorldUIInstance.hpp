#pragma once

#include "Global.hpp"
#include "component/WorldUI.hpp"

#include <cstddef>
#include <cstdint>

namespace Lu {
    namespace Core {

        using WorldSpriteId = uint32_t;
        using WorldGlyphId  = uint32_t;

        // Packed bit layout for WorldSpriteGpu::flags and WorldGlyphGpu::flags:
        //   bits 0..1 : WorldUISpace      (0..3)
        //   bits 2..3 : WorldUIScaleMode  (0..2)
        //   bits 4..5 : WorldUIDepthMode  (0..2)
        //   bit  6    : clampToScreenEdge (0..1)
        //   bit  7    : valid             (0..1)
        inline uint32_t packWorldUIFlags(
            const WorldUISpace space,
            const WorldUIScaleMode scaleMode,
            const WorldUIDepthMode depthMode,
            const bool clampToScreenEdge,
            const bool valid
        ) {
            return (static_cast<uint32_t>(space) & 0x3u)
                 | ((static_cast<uint32_t>(scaleMode) & 0x3u) << 2u)
                 | ((static_cast<uint32_t>(depthMode) & 0x3u) << 4u)
                 | ((clampToScreenEdge ? 1u : 0u) << 6u)
                 | ((valid ? 1u : 0u) << 7u);
        }

        inline WorldUISpace unpackWorldUISpace(const uint32_t flags) {
            return static_cast<WorldUISpace>(flags & 0x3u);
        }

        inline WorldUIScaleMode unpackWorldUIScaleMode(const uint32_t flags) {
            return static_cast<WorldUIScaleMode>((flags >> 2u) & 0x3u);
        }

        inline WorldUIDepthMode unpackWorldUIDepthMode(const uint32_t flags) {
            return static_cast<WorldUIDepthMode>((flags >> 4u) & 0x3u);
        }

        inline bool unpackWorldUIClampEdge(const uint32_t flags) {
            return ((flags >> 6u) & 0x1u) != 0u;
        }

        inline bool unpackWorldUIValid(const uint32_t flags) {
            return ((flags >> 7u) & 0x1u) != 0u;
        }

        // 192 bytes, aligned 16 — one entry per WorldSprite3D instance (std430).
        // Reads live world position (and rotation for WorldOriented3D) directly from
        // TransformPackage::getTransformBuffer()[transformId] — NO inline worldPos fallback.
        struct alignas(16) WorldSpriteGpu {
            glm::vec4 anchorOffsetAndScale{0.0f, 0.0f, 0.0f, 1.0f}; // xyz = WorldAnchor3D::offset + anim delta, w = anim scale multiplier
            glm::vec4 offsetAndSize{0.0f, 0.0f, 1.0f, 1.0f};        // xy = screenOffsetPx, zw = size (x, y)
            glm::vec4 uvRect{0.0f, 0.0f, 1.0f, 1.0f};               // u0, v0, u1, v1
            glm::vec4 color{1.0f};                                  // primary tint * animAlpha
            glm::vec4 secondaryColor{0.12f, 0.12f, 0.15f, 0.85f};   // track / trail / gradient color
            glm::vec4 borderColor{0.0f, 0.0f, 0.0f, 0.9f};          // outline / border color
            glm::vec4 shapeParams{1.0f, 1.0f, 0.2f, 0.04f};         // x = fill, y = delayedFill, z = cornerRadius, w = borderWidth
            glm::vec4 animParams{0.5f, 0.5f, 0.0f, 0.25f};          // x = pivotX, y = pivotY, z = totalRotRad, w = xRayAlpha
            glm::vec4 distParams{25.0f, 40.0f, 45.0f, 10.0f};       // x = fadeStart, y = fadeEnd, z = maxDist, w = refDist
            glm::vec4 clampAndScale{0.5f, 1.5f, 48.0f, 0.0f};       // x = minScale, y = maxScale, z = screenMargin, w = extra
            uint32_t transformId{0};                                // MANDATORY slot in TransformPackage::TransformBuffer
            uint32_t kind{0};                                       // WorldSpriteKind
            uint32_t textureId{UINT32_MAX};                         // TexturePackage index (ignored for SDF kinds)
            uint32_t flags{0};                                      // packed via packWorldUIFlags(...)
            int32_t sortBias{0};
            uint32_t _pad[3]{0, 0, 0};
        };

        struct alignas(16) WorldSpriteInstance {
            WorldSpriteGpu sprite{};
            WorldSpriteId id{0};
            uint32_t _pad[3]{0, 0, 0};

            WorldSpriteInstance() = default;
            WorldSpriteInstance(const WorldSpriteGpu& s, const WorldSpriteId i) : sprite(s), id(i) {}
        };

        // 160 bytes, aligned 16 — one entry per rendered WorldText3D glyph (std430).
        // Reads live world position directly from TransformPackage::getTransformBuffer()[transformId].
        struct alignas(16) WorldGlyphGpu {
            glm::vec4 anchorOffsetAndScale{0.0f, 0.0f, 0.0f, 1.0f}; // xyz = WorldAnchor3D::offset + anim delta, w = anim scale multiplier
            glm::vec4 glyphRect{0.0f};                              // xy = local offset (already laid out), zw = glyph size
            glm::vec4 uvRect{0.0f};                                 // u0, v0, u1, v1 in FontAtlas
            glm::vec4 color{1.0f};                                  // glyph fill color * animAlpha
            glm::vec4 outlineColor{0.0f, 0.0f, 0.0f, 0.95f};        // SDF outline color
            glm::vec4 shadowColor{0.0f, 0.0f, 0.0f, 0.55f};         // SDF drop shadow color
            glm::vec4 params{0.12f, 1.5f, 1.5f, 1.0f};              // x = outlineWidth, y = shadowOffX, z = shadowOffY, w = sdfFlag
            glm::vec4 anchorMeta{0.0f, 0.25f, 25.0f, 40.0f};        // x = totalRotRad, y = xRayAlpha, z = fadeStart, w = fadeEnd
            uint32_t transformId{0};                                // MANDATORY slot in TransformPackage::TransformBuffer
            uint32_t textureId{0};                                  // FontAtlas TextureId
            uint32_t flags{0};                                      // packed via packWorldUIFlags(...)
            uint32_t glyphIndex{0};                                 // Index within string (for Typewriter reveal)
            uint32_t revealCount{UINT32_MAX};                       // Visible glyph count (UINT32_MAX = all visible)
            float screenOffsetPxX{0.0f};                            // Stacking offset + anim offset X
            float screenOffsetPxY{0.0f};                            // Stacking offset + anim offset Y
            float maxDist{45.0f};
            int32_t sortBias{0};
            uint32_t _pad[3]{0, 0, 0};
        };

        struct alignas(16) WorldGlyphInstance {
            WorldGlyphGpu glyph{};
            WorldGlyphId id{0};
            uint32_t _pad[3]{0, 0, 0};

            WorldGlyphInstance() = default;
            WorldGlyphInstance(const WorldGlyphGpu& g, const WorldGlyphId i) : glyph(g), id(i) {}
        };

        static_assert(sizeof(WorldSpriteGpu) == 192);
        static_assert(offsetof(WorldSpriteGpu, transformId) == 160);
        static_assert(sizeof(WorldSpriteInstance) == 208);
        static_assert(offsetof(WorldSpriteInstance, id) == 192);

        static_assert(sizeof(WorldGlyphGpu) == 176);
        static_assert(offsetof(WorldGlyphGpu, transformId) == 128);
        static_assert(sizeof(WorldGlyphInstance) == 192);
        static_assert(offsetof(WorldGlyphInstance, id) == 176);

    } // namespace Core
} // namespace Lu
