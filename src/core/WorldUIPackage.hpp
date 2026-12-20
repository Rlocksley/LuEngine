#pragma once

#include "Global.hpp"
#include "Constant.hpp"
#include "Buffer.hpp"
#include "Command.hpp"
#include "ComputePipeline.hpp"
#include "DescriptorSet.hpp"
#include "DirtyTracker.hpp"
#include "GraphicsPipeline.hpp"
#include "CameraPackage.hpp"
#include "TransformPackage.hpp"
#include "FontPackage.hpp"
#include "TexturePackage.hpp"
#include "instance/WorldUIInstance.hpp"
#include "component/WorldUI.hpp"
#include "flecs.h"

#include <unordered_map>
#include <vector>

namespace Lu {
    namespace Core {

        // Dedicated GPU-driven subsystem for 2D UI & diegetic elements anchored in 3D space.
        // MANDATORY TransformGpu: reads live entity world transforms directly from
        // TransformPackage::getTransformBuffer()[transformId] — zero inline worldPos fallback.
        //
        // Section 1 provides the GPU buffer lifecycle, slot/range allocation, dirty tracking,
        // and RenderScene integration. Sections 2-4 attach the compute cull/transfer pipelines,
        // analytical SDF/texture sprite pipeline, SDF text pipeline, and depth occlusion pass.
        class WorldUIPackage {
        public:
            using EntityId = flecs::entity_t;
            using GlyphRange = RangeBuffer<WorldGlyphGpu>::Range;

            struct TextEntry {
                EntityId entity{0};
                EntityId ownerTransformEntity{0};
                TransformId transformId{0};
                GlyphRange range{0, 0};
                WorldSpriteId backdropSpriteId{UINT32_MAX};
                bool hasBackdrop{false};
            };

        private:
            CameraPackage& camera;
            TransformPackage& transforms;
            FontPackage& fonts;
            TexturePackage& textures;

            // GPU-mirrored sprite data (SlotBuffer + DualBuffer staging + DirtyTracker)
            SlotBuffer<WorldSpriteGpu> spriteBuffer;
            DualBuffer<WorldSpriteInstance> spriteInstanceBuffer;
            std::vector<WorldSpriteGpu> sprites;
            std::unordered_map<EntityId, WorldSpriteId> entityToSpriteId;
            DirtyTracker<WorldSpriteId> dirtySprites{MAX_FRAMES_IN_FLIGHT};
            uint32_t spriteInstanceCount{0};

            // GPU-mirrored text glyph data (RangeBuffer + DualBuffer staging + DirtyTracker)
            RangeBuffer<WorldGlyphGpu> glyphBuffer;
            DualBuffer<WorldGlyphInstance> glyphInstanceBuffer;
            std::vector<WorldGlyphGpu> glyphs;
            std::vector<TextEntry> textEntries;
            std::unordered_map<EntityId, uint32_t> entityToTextEntry;
            DirtyTracker<WorldGlyphId> dirtyGlyphs{MAX_FRAMES_IN_FLIGHT};
            uint32_t glyphInstanceCount{0};

            // Indirect draw buffers for Pass A (DepthTested / DepthTestedXRay) & Pass B (AlwaysOnTop / ScreenSpace)
            BufferGpu<VkDrawIndirectCommand> spriteIndirectPassA;
            BufferGpu<VkDrawIndirectCommand> spriteIndirectPassB;
            BufferGpu<uint32_t> spriteDrawCounts; // [0] = passA, [1] = passB

            BufferGpu<VkDrawIndirectCommand> glyphIndirectPassA;
            BufferGpu<VkDrawIndirectCommand> glyphIndirectPassB;
            BufferGpu<uint32_t> glyphDrawCounts;  // [0] = passA, [1] = passB

            uint32_t activeSpriteCount{0};
            uint32_t activeGlyphCount{0};

            // Sprite compute & graphics pipelines (Section 2)
            DescriptorSet spriteTransferDescrSet;
            ComputePipeline spriteTransferPipe;

            DescriptorSet spriteCullDescrSet;
            ComputePipeline spriteCullPipe;

            DescriptorSet spriteRenderDescrSet;
            GraphicsPipeline<Vertex::Glyph> spritePipe;

            // Text compute & graphics pipelines (Section 3)
            DescriptorSet textTransferDescrSet;
            ComputePipeline textTransferPipe;

            DescriptorSet textCullDescrSet;
            ComputePipeline textCullPipe;

            DescriptorSet textRenderDescrSet;
            GraphicsPipeline<Vertex::Glyph> textPipe;

            // Depth sampler for scene occlusion & X-Ray fade (Section 4)
            VkSampler depthSampler{VK_NULL_HANDLE};

            bool descriptorWritesDirty{true};

        public:
            WorldUIPackage(CameraPackage& cameraPkg,
                           TransformPackage& transformPkg,
                           FontPackage& fontPkg,
                           TexturePackage& texturePkg);
            ~WorldUIPackage();

            WorldUIPackage(const WorldUIPackage&) = delete;
            WorldUIPackage& operator=(const WorldUIPackage&) = delete;

            // ---- EcsRequest handlers (called from RenderScene::processEcsRequests) ----
            void upsertWorldSprite(const EntityId entity,
                                   const TransformId transformId,
                                   const Component::WorldAnchor3D& anchor,
                                   const Component::WorldSprite3D& sprite,
                                   const uint32_t textureId,
                                   const glm::vec3& animOffsetDelta,
                                   const glm::vec2& animScreenOffsetDelta,
                                   const glm::vec2& animScaleMul,
                                   const float animRotationOffset,
                                   const float animAlphaMul);

            void destroyWorldSprite(const EntityId entity);

            void upsertWorldText(const EntityId entity,
                                 const TransformId transformId,
                                 const Component::WorldAnchor3D& anchor,
                                 const Component::WorldText3D& text,
                                 const FontId fontId,
                                 const glm::vec3& animOffsetDelta,
                                 const glm::vec2& animScreenOffsetDelta,
                                 const glm::vec2& animScaleMul,
                                 const float animRotationOffset,
                                 const float animAlphaMul,
                                 const uint32_t revealCount);

            void destroyWorldText(const EntityId entity);

            // ---- Frame lifecycle hooks (called from RenderScene) ----
            void collectDirty(uint32_t frameIndex);
            void copy(uint32_t frameIndex, const Command& cmd);
            void transfer(uint32_t frameIndex, const Command& cmd);
            void cull(uint32_t frameIndex, const Command& cmd);
            void drawDepthTested(uint32_t frameIndex, const Command& cmd);
            void drawOverlay(uint32_t frameIndex, const Command& cmd);

            void updateDescriptorSetWrites(uint32_t frameIndex);
            void onSwapchainRecreated();

            bool hasActiveDraws() const { return activeSpriteCount > 0u || activeGlyphCount > 0u; }
            uint32_t getActiveSpriteCount() const { return activeSpriteCount; }
            uint32_t getActiveGlyphCount() const { return activeGlyphCount; }

            const SlotBuffer<WorldSpriteGpu>& getSpriteBuffer() const { return spriteBuffer; }
            const RangeBuffer<WorldGlyphGpu>& getGlyphBuffer() const { return glyphBuffer; }
        };

    } // namespace Core
} // namespace Lu
