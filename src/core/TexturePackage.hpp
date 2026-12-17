#pragma once

#include "Global.hpp"
#include "Constant.hpp"
#include "flecs.h"
#include "Buffer.hpp"
#include "Texture.hpp"
#include "instance/TextureInstance.hpp"
#include "Command.hpp"
#include "DeferredDeletionQueue.hpp"

namespace Lu{
    namespace Core{

        class TexturePackage{
        private:
            std::vector<TextureCpuInstance> textureCpuInstances;
            std::array<std::shared_ptr<Texture>, MAX_TEXTURES> textureArray;
            std::shared_ptr<Texture> fallbackTexture;
            TextureCpu fallbackTextureCpu;
            std::array<std::vector<BufferInterface<uint8_t>>, MAX_FRAMES_IN_FLIGHT> frameStaging;
            uint32_t textureCount{0};
            bool fallbackCopyPending{true};

            using TextureEntity = flecs::entity_t;
            using TextureId = uint32_t;
            std::unordered_map<TextureEntity, TextureId> entityToTextureId;
            std::vector<TextureId> freeIds;

        public:
            TexturePackage() {
                std::shared_ptr<uint8_t[]> whitePixel(
                    new uint8_t[4]{255, 255, 255, 255},
                    std::default_delete<uint8_t[]>());
                fallbackTextureCpu = TextureCpu(1, 1, std::move(whitePixel));
                fallbackTexture = std::make_shared<Texture>(
                    fallbackTextureCpu.width,
                    fallbackTextureCpu.height,
                    fallbackTextureCpu.vkFormat,
                    VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                    VK_IMAGE_ASPECT_COLOR_BIT);
                textureArray.fill(fallbackTexture);
            }

            void createTexture(TextureEntity entity, const std::string& filePath) {
                TextureCpu cpuTexture(filePath);
                createTexture(entity, std::move(cpuTexture));
            }

            void createTexture(TextureEntity entity, TextureCpu&& cpuTexture) {
                LU_ASSERT(entityToTextureId.find(entity) == entityToTextureId.end(),
                    "TexturePackage", "createTexture", "Entity already has a texture.")

                TextureId id;
                if (!freeIds.empty()) {
                    id = freeIds.back();
                    freeIds.pop_back();
                } else {
                    LU_ASSERT(textureCount < MAX_TEXTURES,
                        "TexturePackage", "createTexture", "Texture capacity exceeded.")
                    id = textureCount++;
                }

                auto texture = std::make_shared<Texture>(
                    cpuTexture.width,
                    cpuTexture.height,
                    cpuTexture.vkFormat,
                    VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                    VK_IMAGE_ASPECT_COLOR_BIT);
                textureArray[id] = std::move(texture);
                textureCpuInstances.emplace_back(cpuTexture, id);
                entityToTextureId.emplace(entity, id);
            }

            // Registers or updates a non-owning external VkImageView (e.g., an ML ImageTensor)
            // so 2D UI panels and 3D meshes can sample it directly with zero CPU readback.
            TextureId registerExternalImageView(
                TextureEntity entity,
                uint32_t width, uint32_t height,
                VkFormat format,
                VkImage image,
                VkImageView imageView,
                const TextureParameters& params = {}) {
                auto extTex = Texture::createExternal(width, height, format, image, imageView, params);
                const auto it = entityToTextureId.find(entity);
                if (it != entityToTextureId.end()) {
                    textureArray[it->second] = std::move(extTex);
                    return it->second;
                }

                TextureId id;
                if (!freeIds.empty()) {
                    id = freeIds.back();
                    freeIds.pop_back();
                } else {
                    LU_ASSERT(textureCount < MAX_TEXTURES,
                        "TexturePackage", "registerExternalImageView", "Texture capacity exceeded.")
                    id = textureCount++;
                }
                textureArray[id] = std::move(extTex);
                entityToTextureId.emplace(entity, id);
                return id;
            }

            bool hasTexture(TextureEntity entity) const {
                return entityToTextureId.find(entity) != entityToTextureId.end();
            }

            bool destroyTexture(TextureEntity entity, uint32_t frameIndex, DeferredDeletionQueue& deletionQueue) {
                const auto it = entityToTextureId.find(entity);
                if (it == entityToTextureId.end()) return false;

                const TextureId id = it->second;
                entityToTextureId.erase(it);

                std::erase_if(textureCpuInstances, [&](const TextureCpuInstance& inst) { return inst.id == id; });

                std::shared_ptr<Texture> oldTexture = std::move(textureArray[id]);
                textureArray[id] = fallbackTexture;
                freeIds.push_back(id);

                if (oldTexture && oldTexture != fallbackTexture) {
                    deletionQueue.enqueue(frameIndex, [tex = std::move(oldTexture)]() mutable {
                        tex.reset();
                    });
                }
                return true;
            }

            void copy(uint32_t frameIndex, const Command& cmd) {
                LU_ASSERT(frameIndex < MAX_FRAMES_IN_FLIGHT,
                    "TexturePackage", "copy", "Frame index is out of range.")
                frameStaging[frameIndex].clear();

                if(fallbackCopyPending) {
                    BufferInterface<uint8_t> staging(4, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
                    std::memcpy(staging.pMemory, fallbackTextureCpu.pixels.get(), 4);
                    fallbackTexture->recordCopy(cmd.vkCommandBuffer, staging.vkBuffer);
                    frameStaging[frameIndex].push_back(std::move(staging));
                    fallbackCopyPending = false;
                }

                for(const TextureCpuInstance& textureInstance : textureCpuInstances) {
                    const uint32_t pixelByteCount =
                        textureInstance.texture.width * textureInstance.texture.height * 4;
                    BufferInterface<uint8_t> staging(
                        pixelByteCount,
                        VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
                    std::memcpy(staging.pMemory, textureInstance.texture.pixels.get(), pixelByteCount);
                    textureArray[textureInstance.id]->recordCopy(cmd.vkCommandBuffer, staging.vkBuffer);
                    frameStaging[frameIndex].push_back(std::move(staging));
                }
                textureCpuInstances.clear();
            }

            const std::array<std::shared_ptr<Texture>, MAX_TEXTURES>& getTextureArray() const{
                return textureArray;
            }

            TextureId getTextureId(TextureEntity entity) const{
                auto it = entityToTextureId.find(entity);
                LU_ASSERT(it != entityToTextureId.end(), "TexturePackage", "getTextureId", "No TextureId for TextureEntity");
                return it->second; 
            }
        };

    }
}