#include "FontPackage.hpp"

namespace Lu{
    namespace Core{

        FontPackage::FontPackage(const Camera2DPackage& camera2D, const Transform2DPackage& transforms2D, const Clip2DPackage& clips2D, const TexturePackage& textures)
            : fontBuffer(MAX_FONT_GLYPHS, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT)
        {
            // Zero the FontBuffer: valid == 0 everywhere, so slots that were never written draw nothing.
            {
                Command command;
                command.begin();
                for(uint32_t frameIndex = 0; frameIndex < MAX_FRAMES_IN_FLIGHT; ++frameIndex){
                    vkCmdFillBuffer(command.vkCommandBuffer, fontBuffer.getVkBuffer(frameIndex), 0, VK_WHOLE_SIZE, 0);
                }
                VkMemoryBarrier barrier{};
                barrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
                barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
                barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
                vkCmdPipelineBarrier(command.vkCommandBuffer, VK_PIPELINE_STAGE_TRANSFER_BIT,
                    VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_VERTEX_SHADER_BIT,
                    0, 1, &barrier, 0, nullptr, 0, nullptr);
                command.end();
                command.submit();
                command.waitForFence();
                command.resetFence();
            }

            fontDescrSet
            .addUniformBuffer(0, camera2D.getCameraBuffer(), VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT)
            .addStorageBuffer(1, transforms2D.getTransform2DBuffer(), VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT)
            .addStorageBuffer(2, fontBuffer, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT)
            .addTextureArray(3, textures.getTextureArray(), VK_SHADER_STAGE_FRAGMENT_BIT)
            .addStorageBuffer(4, clips2D.getClip2DBuffer(), VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT)
            .build();
        }

        FontPipeId FontPackage::createFontPipe(const FontPipeEntity entity, const TransparentGraphics2DPipelineConfig& config){
            LU_ASSERT(entityToPipeId.find(entity) == entityToPipeId.end(), "FontPackage", "createFontPipe", "Entity already is a font pipeline.")

            FontPipeId pipeId;
            if (!freePipeIds.empty()) {
                pipeId = freePipeIds.back();
                freePipeIds.pop_back();
            } else {
                LU_ASSERT(pipeArraySize < MAX_FONT_PIPELINES, "FontPackage", "createFontPipe", "FontPipelineArray size overflow")
                pipeId = pipeArraySize++;
            }
            entityToPipeId[entity] = pipeId;
            fontPipes[pipeId].createTransparent2D(fontDescrSet.getVkPipelineLayout(), config);
            return pipeId;
        }

        bool FontPackage::destroyFontPipe(const FontPipeEntity entity, uint32_t frameIndex, DeferredDeletionQueue& deletionQueue) {
            const auto it = entityToPipeId.find(entity);
            if (it == entityToPipeId.end()) return false;

            const FontPipeId pipeId = it->second;
            entityToPipeId.erase(it);
            if (VkPipeline old = fontPipes[pipeId].detach(); old != VK_NULL_HANDLE) {
                deletionQueue.enqueue(frameIndex, [old]() { vkDestroyPipeline(vkDevice, old, nullptr); });
            }
            freePipeIds.push_back(pipeId);
            return true;
        }

        FontId FontPackage::createFont(const FontEntity entity, const TextureEntity atlasEntity,
                                       FontAtlas&& prebuiltAtlas, const std::string& debugName, TexturePackage& textures)
        {
            LU_ASSERT(entityToFontId.find(entity) == entityToFontId.end(), "FontPackage", "createFont", "Entity already is a font.")
            LU_ASSERT(prebuiltAtlas.width > 0 && prebuiltAtlas.height > 0 && prebuiltAtlas.pixels != nullptr,
                "FontPackage", "createFont", "Prebuilt FontAtlas is empty.")

            FontId id;
            if (!freeFontIds.empty()) {
                id = freeFontIds.back();
                freeFontIds.pop_back();
            } else {
                LU_ASSERT(fonts.size() < MAX_FONTS, "FontPackage", "createFont", "Font capacity exceeded.")
                id = static_cast<FontId>(fonts.size());
                fonts.emplace_back();
            }

            const uint32_t atlasWidth = prebuiltAtlas.width;
            const uint32_t atlasHeight = prebuiltAtlas.height;
            FontData font = std::move(prebuiltAtlas.font);
            font.id = id;

            // atlas -> global texture array
            textures.createTexture(atlasEntity, TextureCpu(atlasWidth, atlasHeight, std::move(prebuiltAtlas.pixels)));
            font.textureId = textures.getTextureId(atlasEntity);

            const size_t glyphCount = font.glyphs.size();
            const bool isSdf = font.sdf;
            fonts[id] = std::move(font);
            entityToFontId[entity] = id;

#ifdef LU_DEBUG
            LU_LOGI("FontPackage", "createFont", debugName + ": " + std::to_string(glyphCount) + " glyphs, atlas " +
                std::to_string(atlasWidth) + "x" + std::to_string(atlasHeight) + (isSdf ? " (sdf)" : ""))
#endif
            return id;
        }

        bool FontPackage::destroyFont(const FontEntity entity, const TextureEntity atlasEntity,
                                      TexturePackage& textures, uint32_t frameIndex, DeferredDeletionQueue& deletionQueue)
        {
            const auto it = entityToFontId.find(entity);
            if (it == entityToFontId.end()) return false;

            const FontId id = it->second;
            entityToFontId.erase(it);
            fonts[id] = FontData{};
            freeFontIds.push_back(id);
            return textures.destroyTexture(atlasEntity, frameIndex, deletionQueue);
        }
    }
}
