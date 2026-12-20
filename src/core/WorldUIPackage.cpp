#include "WorldUIPackage.hpp"
#include "DepthMaps.hpp"
#include "TextLayout.hpp"

#include <algorithm>
#include <array>

namespace Lu {
    namespace Core {

        namespace {
            struct SpriteCullPushConstants {
                uint32_t spriteCapacity;
                uint32_t passACapacity;
                uint32_t passBCapacity;
            };

            void recordWorldUIBarrier(VkCommandBuffer cmdBuf,
                                      VkPipelineStageFlags srcStage,
                                      VkPipelineStageFlags dstStage,
                                      VkAccessFlags srcAccess,
                                      VkAccessFlags dstAccess) {
                VkMemoryBarrier barrier{};
                barrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
                barrier.srcAccessMask = srcAccess;
                barrier.dstAccessMask = dstAccess;
                vkCmdPipelineBarrier(cmdBuf, srcStage, dstStage, 0, 1, &barrier, 0, nullptr, 0, nullptr);
            }
        }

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
            // Zero sprite & glyph buffers so untouched slots have flags == 0 (invalid).
            Command initCmd;
            initCmd.begin();
            for (uint32_t fi = 0; fi < MAX_FRAMES_IN_FLIGHT; ++fi) {
                vkCmdFillBuffer(initCmd.vkCommandBuffer, spriteBuffer.getVkBuffer(fi), 0, VK_WHOLE_SIZE, 0);
                vkCmdFillBuffer(initCmd.vkCommandBuffer, glyphBuffer.getVkBuffer(fi), 0, VK_WHOLE_SIZE, 0);
            }
            recordWorldUIBarrier(
                initCmd.vkCommandBuffer,
                VK_PIPELINE_STAGE_TRANSFER_BIT,
                VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_VERTEX_SHADER_BIT,
                VK_ACCESS_TRANSFER_WRITE_BIT,
                VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT
            );
            initCmd.end();
            initCmd.submit();
            initCmd.waitForFence();
            initCmd.resetFence();

            // 1. Sprite transfer compute pipeline
            spriteTransferDescrSet
                .addStorageBuffer(0, spriteInstanceBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(1, spriteBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                .addPushConstantRange(VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(uint32_t))
                .build();

            spriteTransferPipe.create(
                spriteTransferDescrSet.getVkPipelineLayout(),
                ComputePipelineConfig{
                    .name = "world_ui_sprite_transfer",
                    .computeShader = "shader/world_ui_sprite_transfer.comp.spv"
                }
            );

            // 2. Sprite cull compute pipeline
            spriteCullDescrSet
                .addUniformBuffer(0, camera.getCameraBuffer(), VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(1, transforms.getTransformBuffer(), VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(2, spriteBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(3, spriteIndirectPassA, VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(4, spriteIndirectPassB, VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(5, spriteDrawCounts, VK_SHADER_STAGE_COMPUTE_BIT)
                .addPushConstantRange(VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(SpriteCullPushConstants))
                .build();

            spriteCullPipe.create(
                spriteCullDescrSet.getVkPipelineLayout(),
                ComputePipelineConfig{
                    .name = "world_ui_sprite_cull",
                    .computeShader = "shader/world_ui_sprite_cull.comp.spv"
                }
            );

            // Create nearest-neighbor clamp-to-edge sampler for depthMaps occlusion reads (Section 4)
            VkSamplerCreateInfo samplerCi{};
            samplerCi.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
            samplerCi.magFilter = VK_FILTER_NEAREST;
            samplerCi.minFilter = VK_FILTER_NEAREST;
            samplerCi.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
            samplerCi.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
            samplerCi.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
            samplerCi.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
            samplerCi.maxAnisotropy = 1.0f;
            samplerCi.maxLod = 1.0f;
            const VkResult samplerRes = vkCreateSampler(vkDevice, &samplerCi, nullptr, &depthSampler);
            LU_ASSERT(samplerRes == VK_SUCCESS,
                      "WorldUIPackage", "WorldUIPackage", "Failed to create depth occlusion sampler.");

            // 3. Sprite billboard/SDF graphics pipeline (vertexless quad, premultiplied alpha)
            spriteRenderDescrSet
                .addUniformBuffer(0, camera.getCameraBuffer(), VK_SHADER_STAGE_VERTEX_BIT)
                .addStorageBuffer(1, transforms.getTransformBuffer(), VK_SHADER_STAGE_VERTEX_BIT)
                .addStorageBuffer(2, spriteBuffer, VK_SHADER_STAGE_VERTEX_BIT)
                .addTextureArray(3, textures.getTextureArray(), VK_SHADER_STAGE_FRAGMENT_BIT)
                .addSampledImagePerFrame(4, depthSampler, depthMaps.views, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL, VK_SHADER_STAGE_FRAGMENT_BIT)
                .build();

            InternalGraphicsPipelineConfig spriteCfg{};
            spriteCfg.vertexShader = "shader/world_ui_sprite.vert.spv";
            spriteCfg.fragmentShader = "shader/world_ui_sprite.frag.spv";
            spriteCfg.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
            spriteCfg.cullMode = VK_CULL_MODE_NONE;
            spriteCfg.sampleCount = VK_SAMPLE_COUNT_1_BIT;
            spriteCfg.depthTestEnable = false;
            spriteCfg.depthWriteEnable = false;
            spriteCfg.depthAttachmentFormat = depthVkFormat;
            spriteCfg.blendEnable = true;
            spriteCfg.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
            spriteCfg.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
            spriteCfg.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
            spriteCfg.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
            spritePipe.create(spriteRenderDescrSet.getVkPipelineLayout(), false, spriteCfg);

            // 4. Text transfer compute pipeline
            textTransferDescrSet
                .addStorageBuffer(0, glyphInstanceBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(1, glyphBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                .addPushConstantRange(VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(uint32_t))
                .build();

            textTransferPipe.create(
                textTransferDescrSet.getVkPipelineLayout(),
                ComputePipelineConfig{
                    .name = "world_ui_text_transfer",
                    .computeShader = "shader/world_ui_text_transfer.comp.spv"
                }
            );

            // 5. Text cull compute pipeline
            textCullDescrSet
                .addUniformBuffer(0, camera.getCameraBuffer(), VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(1, transforms.getTransformBuffer(), VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(2, glyphBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(3, glyphIndirectPassA, VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(4, glyphIndirectPassB, VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(5, glyphDrawCounts, VK_SHADER_STAGE_COMPUTE_BIT)
                .addPushConstantRange(VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(SpriteCullPushConstants))
                .build();

            textCullPipe.create(
                textCullDescrSet.getVkPipelineLayout(),
                ComputePipelineConfig{
                    .name = "world_ui_text_cull",
                    .computeShader = "shader/world_ui_text_cull.comp.spv"
                }
            );

            // 6. Text SDF graphics pipeline (vertexless quad, premultiplied alpha)
            textRenderDescrSet
                .addUniformBuffer(0, camera.getCameraBuffer(), VK_SHADER_STAGE_VERTEX_BIT)
                .addStorageBuffer(1, transforms.getTransformBuffer(), VK_SHADER_STAGE_VERTEX_BIT)
                .addStorageBuffer(2, glyphBuffer, VK_SHADER_STAGE_VERTEX_BIT)
                .addTextureArray(3, textures.getTextureArray(), VK_SHADER_STAGE_FRAGMENT_BIT)
                .addSampledImagePerFrame(4, depthSampler, depthMaps.views, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL, VK_SHADER_STAGE_FRAGMENT_BIT)
                .build();

            InternalGraphicsPipelineConfig textCfg = spriteCfg;
            textCfg.vertexShader = "shader/world_ui_text.vert.spv";
            textCfg.fragmentShader = "shader/world_ui_text.frag.spv";
            textPipe.create(textRenderDescrSet.getVkPipelineLayout(), false, textCfg);
        }

        WorldUIPackage::~WorldUIPackage() {
            if (depthSampler != VK_NULL_HANDLE) {
                vkDestroySampler(vkDevice, depthSampler, nullptr);
                depthSampler = VK_NULL_HANDLE;
            }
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

            if (hasBounds) {
                const glm::vec2 size = localMax - localMin;
                const glm::vec2 shift = -(localMin + size * text.pivot);
                for (uint32_t i = 0; i < count; ++i) {
                    const WorldGlyphId gid = range.offset + i;
                    glyphs[gid].glyphRect.x += shift.x;
                    glyphs[gid].glyphRect.y += shift.y;
                }

                // Automatic companion SDF pill backdrop behind the text block
                if (text.showBackground) {
                    if (!entry.hasBackdrop) {
                        entry.backdropSpriteId = spriteBuffer.allocate();
                        if (entry.backdropSpriteId >= sprites.size()) {
                            sprites.resize(static_cast<size_t>(entry.backdropSpriteId) + 1u);
                        }
                        entry.hasBackdrop = true;
                        ++activeSpriteCount;
                    }
                    const glm::vec2 pillSize = (size + 2.0f * text.backgroundPadding) * animScaleMul.x;
                    WorldSpriteGpu pill{};
                    pill.anchorOffsetAndScale = glm::vec4(anchor.offset + animOffsetDelta, 1.0f);
                    pill.offsetAndSize = glm::vec4(text.screenOffsetPx + animScreenOffsetDelta, pillSize);
                    pill.color = glm::vec4(
                        text.backgroundColor.r,
                        text.backgroundColor.g,
                        text.backgroundColor.b,
                        text.backgroundColor.a * animAlphaMul
                    );
                    pill.borderColor = glm::vec4(0.0f);
                    const float minDim = std::max(std::min(pillSize.x, pillSize.y), 1.0f);
                    const float normR = std::clamp(text.backgroundCornerRadius / minDim, 0.0f, 0.5f);
                    pill.shapeParams = glm::vec4(1.0f, 1.0f, normR, 0.0f);
                    pill.animParams = glm::vec4(0.5f, 0.5f, text.rotationRad + animRotationOffset, anchor.xRayAlpha);
                    pill.distParams = glm::vec4(anchor.fadeStartDistance, anchor.fadeEndDistance, anchor.maxDistance, anchor.referenceDistance);
                    pill.clampAndScale = glm::vec4(anchor.minScale, anchor.maxScale, anchor.screenEdgeMargin, 1.0f);
                    pill.transformId = transformId;
                    pill.kind = static_cast<uint32_t>(WorldSpriteKind::SdfRoundedRect);
                    pill.textureId = UINT32_MAX;
                    pill.flags = flags;
                    pill.sortBias = anchor.sortBias - 1;
                    sprites[entry.backdropSpriteId] = pill;
                    dirtySprites.mark(entry.backdropSpriteId);
                } else if (entry.hasBackdrop) {
                    if (entry.backdropSpriteId < sprites.size()) {
                        sprites[entry.backdropSpriteId].flags = 0u;
                        dirtySprites.mark(entry.backdropSpriteId);
                    }
                    spriteBuffer.free(entry.backdropSpriteId);
                    entry.backdropSpriteId = UINT32_MAX;
                    entry.hasBackdrop = false;
                    if (activeSpriteCount > 0u) --activeSpriteCount;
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
            if (entry.hasBackdrop) {
                if (entry.backdropSpriteId < sprites.size()) {
                    sprites[entry.backdropSpriteId].flags = 0u;
                    dirtySprites.mark(entry.backdropSpriteId);
                }
                spriteBuffer.free(entry.backdropSpriteId);
                entry.backdropSpriteId = UINT32_MAX;
                entry.hasBackdrop = false;
                if (activeSpriteCount > 0u) --activeSpriteCount;
            }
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

        void WorldUIPackage::transfer(uint32_t frameIndex, const Command& cmd) {
            if (spriteInstanceCount > 0u) {
                vkCmdBindPipeline(cmd.vkCommandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE, spriteTransferPipe.getVkPipeline());
                vkCmdBindDescriptorSets(
                    cmd.vkCommandBuffer,
                    VK_PIPELINE_BIND_POINT_COMPUTE,
                    spriteTransferDescrSet.getVkPipelineLayout(),
                    0, 1,
                    &spriteTransferDescrSet.getVkDescriptorSet(frameIndex),
                    0, nullptr
                );
                vkCmdPushConstants(
                    cmd.vkCommandBuffer,
                    spriteTransferDescrSet.getVkPipelineLayout(),
                    VK_SHADER_STAGE_COMPUTE_BIT,
                    0, sizeof(uint32_t),
                    &spriteInstanceCount
                );
                const uint32_t groups = (spriteInstanceCount + 255u) / 256u;
                vkCmdDispatch(cmd.vkCommandBuffer, groups, 1u, 1u);
            }

            if (glyphInstanceCount > 0u) {
                vkCmdBindPipeline(cmd.vkCommandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE, textTransferPipe.getVkPipeline());
                vkCmdBindDescriptorSets(
                    cmd.vkCommandBuffer,
                    VK_PIPELINE_BIND_POINT_COMPUTE,
                    textTransferDescrSet.getVkPipelineLayout(),
                    0, 1,
                    &textTransferDescrSet.getVkDescriptorSet(frameIndex),
                    0, nullptr
                );
                vkCmdPushConstants(
                    cmd.vkCommandBuffer,
                    textTransferDescrSet.getVkPipelineLayout(),
                    VK_SHADER_STAGE_COMPUTE_BIT,
                    0, sizeof(uint32_t),
                    &glyphInstanceCount
                );
                const uint32_t groups = (glyphInstanceCount + 255u) / 256u;
                vkCmdDispatch(cmd.vkCommandBuffer, groups, 1u, 1u);
            }
        }

        void WorldUIPackage::cull(uint32_t frameIndex, const Command& cmd) {
            const bool doSprites = !sprites.empty();
            const bool doGlyphs = !glyphs.empty();
            if (!doSprites && !doGlyphs) {
                return;
            }

            if (doSprites) {
                vkCmdFillBuffer(cmd.vkCommandBuffer, spriteDrawCounts.getVkBuffer(frameIndex), 0, sizeof(uint32_t) * 2, 0);
            }
            if (doGlyphs) {
                vkCmdFillBuffer(cmd.vkCommandBuffer, glyphDrawCounts.getVkBuffer(frameIndex), 0, sizeof(uint32_t) * 2, 0);
            }
            recordWorldUIBarrier(
                cmd.vkCommandBuffer,
                VK_PIPELINE_STAGE_TRANSFER_BIT,
                VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                VK_ACCESS_TRANSFER_WRITE_BIT,
                VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT
            );

            if (doSprites) {
                const uint32_t cap = static_cast<uint32_t>(std::min<size_t>(sprites.size(), MAX_WORLD_SPRITES));
                const SpriteCullPushConstants pc{cap, MAX_WORLD_SPRITES, MAX_WORLD_SPRITES};
                vkCmdBindPipeline(cmd.vkCommandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE, spriteCullPipe.getVkPipeline());
                vkCmdBindDescriptorSets(
                    cmd.vkCommandBuffer,
                    VK_PIPELINE_BIND_POINT_COMPUTE,
                    spriteCullDescrSet.getVkPipelineLayout(),
                    0, 1,
                    &spriteCullDescrSet.getVkDescriptorSet(frameIndex),
                    0, nullptr
                );
                vkCmdPushConstants(
                    cmd.vkCommandBuffer,
                    spriteCullDescrSet.getVkPipelineLayout(),
                    VK_SHADER_STAGE_COMPUTE_BIT,
                    0, sizeof(SpriteCullPushConstants),
                    &pc
                );
                const uint32_t groups = (cap + 255u) / 256u;
                vkCmdDispatch(cmd.vkCommandBuffer, groups, 1u, 1u);
            }

            if (doGlyphs) {
                const uint32_t cap = static_cast<uint32_t>(std::min<size_t>(glyphs.size(), MAX_WORLD_TEXT_GLYPHS));
                const SpriteCullPushConstants pc{cap, MAX_WORLD_TEXT_GLYPHS, MAX_WORLD_TEXT_GLYPHS};
                vkCmdBindPipeline(cmd.vkCommandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE, textCullPipe.getVkPipeline());
                vkCmdBindDescriptorSets(
                    cmd.vkCommandBuffer,
                    VK_PIPELINE_BIND_POINT_COMPUTE,
                    textCullDescrSet.getVkPipelineLayout(),
                    0, 1,
                    &textCullDescrSet.getVkDescriptorSet(frameIndex),
                    0, nullptr
                );
                vkCmdPushConstants(
                    cmd.vkCommandBuffer,
                    textCullDescrSet.getVkPipelineLayout(),
                    VK_SHADER_STAGE_COMPUTE_BIT,
                    0, sizeof(SpriteCullPushConstants),
                    &pc
                );
                const uint32_t groups = (cap + 255u) / 256u;
                vkCmdDispatch(cmd.vkCommandBuffer, groups, 1u, 1u);
            }
        }

        void WorldUIPackage::drawDepthTested(uint32_t frameIndex, const Command& cmd) {
            if (activeSpriteCount > 0u) {
                vkCmdBindPipeline(cmd.vkCommandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, spritePipe.getVkPipeline());
                vkCmdBindDescriptorSets(
                    cmd.vkCommandBuffer,
                    VK_PIPELINE_BIND_POINT_GRAPHICS,
                    spriteRenderDescrSet.getVkPipelineLayout(),
                    0, 1,
                    &spriteRenderDescrSet.getVkDescriptorSet(frameIndex),
                    0, nullptr
                );
                vkCmdDrawIndirectCount(
                    cmd.vkCommandBuffer,
                    spriteIndirectPassA.getVkBuffer(frameIndex), 0,
                    spriteDrawCounts.getVkBuffer(frameIndex), 0,
                    MAX_WORLD_SPRITES,
                    sizeof(VkDrawIndirectCommand)
                );
            }

            if (activeGlyphCount > 0u) {
                vkCmdBindPipeline(cmd.vkCommandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, textPipe.getVkPipeline());
                vkCmdBindDescriptorSets(
                    cmd.vkCommandBuffer,
                    VK_PIPELINE_BIND_POINT_GRAPHICS,
                    textRenderDescrSet.getVkPipelineLayout(),
                    0, 1,
                    &textRenderDescrSet.getVkDescriptorSet(frameIndex),
                    0, nullptr
                );
                vkCmdDrawIndirectCount(
                    cmd.vkCommandBuffer,
                    glyphIndirectPassA.getVkBuffer(frameIndex), 0,
                    glyphDrawCounts.getVkBuffer(frameIndex), 0,
                    MAX_WORLD_TEXT_GLYPHS,
                    sizeof(VkDrawIndirectCommand)
                );
            }
        }

        void WorldUIPackage::drawOverlay(uint32_t frameIndex, const Command& cmd) {
            if (activeSpriteCount > 0u) {
                vkCmdBindPipeline(cmd.vkCommandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, spritePipe.getVkPipeline());
                vkCmdBindDescriptorSets(
                    cmd.vkCommandBuffer,
                    VK_PIPELINE_BIND_POINT_GRAPHICS,
                    spriteRenderDescrSet.getVkPipelineLayout(),
                    0, 1,
                    &spriteRenderDescrSet.getVkDescriptorSet(frameIndex),
                    0, nullptr
                );
                vkCmdDrawIndirectCount(
                    cmd.vkCommandBuffer,
                    spriteIndirectPassB.getVkBuffer(frameIndex), 0,
                    spriteDrawCounts.getVkBuffer(frameIndex), sizeof(uint32_t),
                    MAX_WORLD_SPRITES,
                    sizeof(VkDrawIndirectCommand)
                );
            }

            if (activeGlyphCount > 0u) {
                vkCmdBindPipeline(cmd.vkCommandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, textPipe.getVkPipeline());
                vkCmdBindDescriptorSets(
                    cmd.vkCommandBuffer,
                    VK_PIPELINE_BIND_POINT_GRAPHICS,
                    textRenderDescrSet.getVkPipelineLayout(),
                    0, 1,
                    &textRenderDescrSet.getVkDescriptorSet(frameIndex),
                    0, nullptr
                );
                vkCmdDrawIndirectCount(
                    cmd.vkCommandBuffer,
                    glyphIndirectPassB.getVkBuffer(frameIndex), 0,
                    glyphDrawCounts.getVkBuffer(frameIndex), sizeof(uint32_t),
                    MAX_WORLD_TEXT_GLYPHS,
                    sizeof(VkDrawIndirectCommand)
                );
            }
        }

        void WorldUIPackage::updateDescriptorSetWrites(uint32_t frameIndex) {
            spriteRenderDescrSet.updateDescriptorSetWrites(frameIndex);
            textRenderDescrSet.updateDescriptorSetWrites(frameIndex);
            descriptorWritesDirty = false;
        }

        void WorldUIPackage::onSwapchainRecreated() {
            spriteRenderDescrSet.updateDescriptorSetWrites();
            textRenderDescrSet.updateDescriptorSetWrites();
            descriptorWritesDirty = false;
        }

    } // namespace Core
} // namespace Lu
