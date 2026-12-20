#include "WorldUIPackage.hpp"
#include "TextLayout.hpp"

#include <algorithm>

namespace Lu {
    namespace Core {

        WorldUIPackage::WorldUIPackage(CameraPackage& cameraPkg,
                                       TransformPackage& transformPkg,
                                       FontPackage& fontPkg,
                                       TexturePackage& texturePkg)
            : camera(cameraPkg),
              transforms(transformPkg),
              fonts(fontPkg),
              textures(texturePkg),
              spriteBuffer(MAX_WORLD_SPRITES, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT),
              spriteInstanceBuffer(MAX_WORLD_SPRITES, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT),
              glyphBuffer(MAX_WORLD_TEXT_GLYPHS, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT),
              glyphInstanceBuffer(MAX_WORLD_TEXT_GLYPHS, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT),
              spriteIndirectPassA(MAX_WORLD_SPRITES, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT),
              spriteIndirectPassB(MAX_WORLD_SPRITES, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT),
              spriteDrawCounts(2, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT),
              glyphIndirectPassA(MAX_WORLD_TEXT_GLYPHS, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT),
              glyphIndirectPassB(MAX_WORLD_TEXT_GLYPHS, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT),
              glyphDrawCounts(2, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT)
        {
            (void)camera;
            (void)transforms;
            (void)textures;
            (void)descriptorWritesDirty;
        }

        void WorldUIPackage::upsertWorldSprite(const EntityId entity,
                                               const TransformId transformId,
                                               const Component::WorldAnchor3D& anchor,
                                               const Component::WorldSprite3D& sprite,
                                               const uint32_t textureId,
                                               const glm::vec3& animOffsetDelta,
                                               const glm::vec2& animScreenOffsetDelta,
                                               const glm::vec2& animScaleMul,
                                               const float animRotationOffset,
                                               const float animAlphaMul) {
            WorldSpriteId id = 0;
            const auto it = entityToSpriteId.find(entity);
            if (it == entityToSpriteId.end()) {
                id = spriteBuffer.allocate();
                if (id >= sprites.size()) {
                    sprites.resize(static_cast<size_t>(id) + 1u);
                }
                entityToSpriteId.emplace(entity, id);
                ++activeSpriteCount;
            } else {
                id = it->second;
            }

            WorldSpriteGpu gpu{};
            gpu.anchorOffsetAndScale = glm::vec4(anchor.offset + animOffsetDelta, animScaleMul.x);
            gpu.offsetAndSize = glm::vec4(sprite.screenOffsetPx + animScreenOffsetDelta, sprite.size);
            gpu.uvRect = sprite.uvRect;
            gpu.color = glm::vec4(sprite.color.r, sprite.color.g, sprite.color.b, sprite.color.a * animAlphaMul);
            gpu.secondaryColor = glm::vec4(sprite.secondaryColor.r, sprite.secondaryColor.g, sprite.secondaryColor.b, sprite.secondaryColor.a * animAlphaMul);
            gpu.borderColor = glm::vec4(sprite.borderColor.r, sprite.borderColor.g, sprite.borderColor.b, sprite.borderColor.a * animAlphaMul);
            gpu.shapeParams = glm::vec4(sprite.fillAmount, sprite.delayedFillAmount, sprite.cornerRadius, sprite.borderWidth);
            gpu.animParams = glm::vec4(sprite.pivot.x, sprite.pivot.y, sprite.rotationRad + animRotationOffset, anchor.xRayAlpha);
            gpu.distParams = glm::vec4(anchor.fadeStartDistance, anchor.fadeEndDistance, anchor.maxDistance, anchor.referenceDistance);
            gpu.clampAndScale = glm::vec4(anchor.minScale, anchor.maxScale, anchor.screenEdgeMargin, animScaleMul.y);
            gpu.transformId = transformId;
            gpu.kind = static_cast<uint32_t>(sprite.kind);
            gpu.textureId = textureId;
            gpu.flags = packWorldUIFlags(
                anchor.space,
                anchor.scaleMode,
                anchor.depthMode,
                anchor.clampToScreenEdge,
                anchor.visible
            );
            gpu.sortBias = anchor.sortBias;

            sprites[id] = gpu;
            dirtySprites.mark(id);
        }

        void WorldUIPackage::destroyWorldSprite(const EntityId entity) {
            const auto it = entityToSpriteId.find(entity);
            if (it == entityToSpriteId.end()) {
                return;
            }
            const WorldSpriteId id = it->second;
            entityToSpriteId.erase(it);
            if (id < sprites.size()) {
                sprites[id].flags = 0u;
                dirtySprites.mark(id);
            }
            spriteBuffer.free(id);
            if (activeSpriteCount > 0u) {
                --activeSpriteCount;
            }
        }

        void WorldUIPackage::upsertWorldText(const EntityId entity,
                                             const TransformId transformId,
                                             const Component::WorldAnchor3D& anchor,
                                             const Component::WorldText3D& text,
                                             const FontId fontId,
                                             const glm::vec3& animOffsetDelta,
                                             const glm::vec2& animScreenOffsetDelta,
                                             const glm::vec2& animScaleMul,
                                             const float animRotationOffset,
                                             const float animAlphaMul,
                                             const uint32_t revealCount) {
            std::vector<uint32_t> codepoints = decodeUtf8(text.text);
            if (codepoints.size() > MAX_WORLD_GLYPHS_PER_TEXT) {
                codepoints.resize(MAX_WORLD_GLYPHS_PER_TEXT);
            }
            const uint32_t count = static_cast<uint32_t>(codepoints.size());

            uint32_t entryIdx = 0;
            GlyphRange range{0, 0};
            const auto it = entityToTextEntry.find(entity);
            if (it != entityToTextEntry.end()) {
                entryIdx = it->second;
                range = textEntries[entryIdx].range;
                if (range.size != count) {
                    if (range.size > 0u) {
                        for (uint32_t i = 0; i < range.size; ++i) {
                            const WorldGlyphId gid = range.offset + i;
                            if (gid < glyphs.size()) {
                                glyphs[gid].flags = 0u;
                                dirtyGlyphs.mark(gid);
                            }
                        }
                        glyphBuffer.free(range);
                        activeGlyphCount = activeGlyphCount >= range.size ? activeGlyphCount - range.size : 0u;
                    }
                    range = GlyphRange{0, 0};
                }
            } else {
                entryIdx = static_cast<uint32_t>(textEntries.size());
                textEntries.push_back(TextEntry{});
                entityToTextEntry.emplace(entity, entryIdx);
            }

            if (count > 0u && range.size == 0u) {
                range = glyphBuffer.allocate(count);
                if (static_cast<size_t>(range.offset + range.size) > glyphs.size()) {
                    glyphs.resize(static_cast<size_t>(range.offset + range.size));
                }
                activeGlyphCount += count;
            }

            TextEntry& entry = textEntries[entryIdx];
            entry.entity = entity;
            entry.transformId = transformId;
            entry.range = range;

            const FontData& fontData = fonts.getFont(fontId);
            const float scale = fontData.pixelSize > 0.0f ? (text.fontSize / fontData.pixelSize) : 1.0f;
            const uint32_t flags = packWorldUIFlags(
                anchor.space,
                anchor.scaleMode,
                anchor.depthMode,
                anchor.clampToScreenEdge,
                anchor.visible
            );

            // Lay out glyphs using FontData metrics (Section 3 refines full multi-line wrap + pill backdrop)
            float penX = 0.0f;
            float penY = 0.0f;
            const float lineAdvance = fontData.lineHeight * scale * text.lineSpacing;
            uint32_t prevCodepoint = 0;
            glm::vec2 localMin{0.0f, 0.0f};
            glm::vec2 localMax{0.0f, 0.0f};
            bool hasBounds = false;

            for (uint32_t i = 0; i < count; ++i) {
                const uint32_t cp = codepoints[i];
                WorldGlyphGpu gpu{};
                gpu.transformId = transformId;
                gpu.textureId = fontData.textureId;
                gpu.glyphIndex = i;
                gpu.revealCount = revealCount;
                gpu.maxDist = anchor.maxDistance;
                gpu.sortBias = anchor.sortBias;
                gpu.screenOffsetPxX = text.screenOffsetPx.x + animScreenOffsetDelta.x;
                gpu.screenOffsetPxY = text.screenOffsetPx.y + animScreenOffsetDelta.y;
                gpu.anchorOffsetAndScale = glm::vec4(anchor.offset + animOffsetDelta, animScaleMul.x);
                gpu.color = glm::vec4(text.color.r, text.color.g, text.color.b, text.color.a * animAlphaMul);
                gpu.outlineColor = glm::vec4(text.outlineColor.r, text.outlineColor.g, text.outlineColor.b, text.outlineColor.a * animAlphaMul);
                gpu.shadowColor = glm::vec4(text.shadowColor.r, text.shadowColor.g, text.shadowColor.b, text.shadowColor.a * animAlphaMul);
                gpu.params = glm::vec4(text.outlineWidth, text.shadowOffsetPx.x, text.shadowOffsetPx.y, fontData.sdf ? 1.0f : 0.0f);
                gpu.anchorMeta = glm::vec4(text.rotationRad + animRotationOffset, anchor.xRayAlpha, anchor.fadeStartDistance, anchor.fadeEndDistance);

                if (cp == '\n') {
                    penX = 0.0f;
                    penY += lineAdvance;
                    prevCodepoint = 0;
                    gpu.flags = 0u;
                } else {
                    if (prevCodepoint != 0) {
                        penX += fontData.kern(prevCodepoint, cp) * scale;
                    }
                    const GlyphInfo& g = fontData.glyph(cp);
                    const glm::vec2 gSize = g.size * scale;
                    const glm::vec2 gOffset{
                        penX + g.bearing.x * scale,
                        penY + (fontData.ascender - g.bearing.y) * scale
                    };
                    penX += g.advance * scale;
                    prevCodepoint = cp;

                    if (gSize.x > 0.0f && gSize.y > 0.0f) {
                        gpu.glyphRect = glm::vec4(gOffset.x, gOffset.y, gSize.x, gSize.y);
                        gpu.uvRect = g.uv;
                        gpu.flags = flags;
                        if (!hasBounds) {
                            localMin = gOffset;
                            localMax = gOffset + gSize;
                            hasBounds = true;
                        } else {
                            localMin = glm::min(localMin, gOffset);
                            localMax = glm::max(localMax, gOffset + gSize);
                        }
                    } else {
                        gpu.flags = 0u;
                    }
                }

                const WorldGlyphId gid = range.offset + i;
                glyphs[gid] = gpu;
                dirtyGlyphs.mark(gid);
            }

            // Apply pivot shift so the whole text block rotates/anchors around text.pivot
            if (hasBounds) {
                const glm::vec2 size = localMax - localMin;
                const glm::vec2 shift = -(localMin + size * text.pivot);
                for (uint32_t i = 0; i < count; ++i) {
                    const WorldGlyphId gid = range.offset + i;
                    glyphs[gid].glyphRect.x += shift.x;
                    glyphs[gid].glyphRect.y += shift.y;
                }
            }
        }

        void WorldUIPackage::destroyWorldText(const EntityId entity) {
            const auto it = entityToTextEntry.find(entity);
            if (it == entityToTextEntry.end()) {
                return;
            }
            const uint32_t entryIdx = it->second;
            TextEntry& entry = textEntries[entryIdx];
            if (entry.range.size > 0u) {
                for (uint32_t i = 0; i < entry.range.size; ++i) {
                    const WorldGlyphId gid = entry.range.offset + i;
                    if (gid < glyphs.size()) {
                        glyphs[gid].flags = 0u;
                        dirtyGlyphs.mark(gid);
                    }
                }
                glyphBuffer.free(entry.range);
                activeGlyphCount = activeGlyphCount >= entry.range.size ? activeGlyphCount - entry.range.size : 0u;
                entry.range = GlyphRange{0, 0};
            }
            entityToTextEntry.erase(it);
        }

        void WorldUIPackage::collectDirty(uint32_t frameIndex) {
            dirtySprites.collect([&](const WorldSpriteId id) {
                const WorldSpriteGpu& s = id < sprites.size() ? sprites[id] : WorldSpriteGpu{};
                spriteInstanceBuffer.push_back(frameIndex, WorldSpriteInstance{s, id});
            });

            dirtyGlyphs.collect([&](const WorldGlyphId id) {
                const WorldGlyphGpu& g = id < glyphs.size() ? glyphs[id] : WorldGlyphGpu{};
                glyphInstanceBuffer.push_back(frameIndex, WorldGlyphInstance{g, id});
            });
        }

        void WorldUIPackage::copy(uint32_t frameIndex, const Command& cmd) {
            spriteInstanceCount = static_cast<uint32_t>(spriteInstanceBuffer.sizeCpu(frameIndex));
            if (spriteInstanceCount > 0u) {
                spriteInstanceBuffer.copyToGpu(frameIndex, cmd);
            }

            glyphInstanceCount = static_cast<uint32_t>(glyphInstanceBuffer.sizeCpu(frameIndex));
            if (glyphInstanceCount > 0u) {
                glyphInstanceBuffer.copyToGpu(frameIndex, cmd);
            }
        }

        void WorldUIPackage::transfer(uint32_t /*frameIndex*/, const Command& /*cmd*/) {
            // Section 2 & 3 will dispatch world_ui_sprite_transfer.comp & world_ui_text_transfer.comp
        }

        void WorldUIPackage::cull(uint32_t /*frameIndex*/, const Command& /*cmd*/) {
            // Section 2 & 3 will dispatch world_ui_sprite_cull.comp & world_ui_text_cull.comp
        }

        void WorldUIPackage::drawDepthTested(uint32_t /*frameIndex*/, const Command& /*cmd*/) {
            // Section 2, 3 & 4 will record Pass A (DepthTested / DepthTestedXRay) indirect draws
        }

        void WorldUIPackage::drawOverlay(uint32_t /*frameIndex*/, const Command& /*cmd*/) {
            // Section 2, 3 & 4 will record Pass B (AlwaysOnTop / ScreenSpaceProjected) indirect draws
        }

        void WorldUIPackage::updateDescriptorSetWrites(uint32_t /*frameIndex*/) {
            descriptorWritesDirty = false;
        }

    } // namespace Core
} // namespace Lu
