#pragma once

#include "Global.hpp"
#include "Constant.hpp"
#include "Buffer.hpp"
#include "Command.hpp"
#include "ComputePipeline.hpp"
#include "DescriptorSet.hpp"
#include "DirtyTracker.hpp"
#include "flecs.h"
#include "instance/FontInstance.hpp"
#include "component/Text2D.hpp"
#include "FontPackage.hpp"
#include "TextLayout.hpp"
#include <limits>

namespace Lu{
    namespace Core{

        // Text entities -> Font structs in the FontBuffer (the 2D counterpart of MeshPackage).
        //
        //   CreateText(n characters) allocates a range of n Font structs in the FontBuffer
        //   (if the entity already has a text with a different n the old range is freed first)
        //   -> the structs are written to the CPU mirror and marked dirty
        //   -> FontInstanceBuffer (elements (Font, id)) --font_transfer.comp--> FontBuffer
        //   -> Transparent2DPackage culls each TextEntry's bounding box, sorts by Transform2D::positionZ
        //      interleaved with transparent Mesh2D instances, and draws valid glyph runs back-to-front.
        class TextPackage{
        public:
            using TextEntity = flecs::entity_t;
            using Range = RangeBuffer<Font>::Range;

            struct TextEntry {
                TextEntity entity{0};
                Range range{0, 0};
                Transform2DId transform2DId{0};
                FontPipeId pipeId{0};
                glm::vec2 localMin{0.0f};
                glm::vec2 localMax{0.0f};
                std::vector<Range> validRuns;
            };

        private:
            FontPackage& fonts;

            DualBuffer<FontInstance> instanceBuffer;
            std::array<uint32_t, MAX_FONT_PIPELINES> pipeCapacity{};

            DescriptorSet transferDescrSet;
            ComputePipeline transferPipe;

            std::vector<TextEntry> entries;
            std::unordered_map<TextEntity, uint32_t> entityToEntry;
            std::vector<Font> glyphs;                                  // CPU mirror of the FontBuffer, indexed by GlyphId
            DirtyTracker<GlyphId> dirty{MAX_FRAMES_IN_FLIGHT};
            uint64_t version{1};

            uint32_t instanceBufferSize{0};

        public:
            explicit TextPackage(FontPackage& fontPackage)
                : fonts(fontPackage),
                instanceBuffer(MAX_FONT_GLYPHS, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT)
            {
                createTransferPipe();
            }

            // ---------------------------------------------------------------- pipes
            void createTransferPipe(){
                transferDescrSet
                .addStorageBuffer(0, instanceBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(1, fonts.getFontBuffer(), VK_SHADER_STAGE_COMPUTE_BIT)
                .addPushConstantRange(VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(uint32_t))
                .build();

                transferPipe.create(
                    transferDescrSet.getVkPipelineLayout(),
                    ComputePipelineConfig{
                        .name = "font_transfer",
                        .computeShader = "shader/font_transfer.comp.spv"
                    }
                );
            }

            // Called by the Renderer right after FontPackage::createFontPipe: stores the max glyphs drawn per frame.
            void setPipeCapacity(const FontPipeId pipeId, const uint32_t capacity){
                LU_ASSERT(pipeId < MAX_FONT_PIPELINES, "TextPackage", "setPipeCapacity", "FontPipeId out of range")
                LU_ASSERT(capacity > 0, "TextPackage", "setPipeCapacity", "TransparentGraphics2DPipelineConfig::capacity must be bigger 0")
                pipeCapacity[pipeId] = capacity;
            }

            // ---------------------------------------------------------------- requests
            // EcsRequest::CreateText (upsert)
            void createText(const TextEntity entity, const Transform2DId transform2DId,
                            const FontId fontId, const FontPipeId pipeId,
                            const std::string& string, const glm::vec4& color,
                            const float size, const float lineSpacing, const TextAlign align,
                            const float maxWidth, const uint32_t clip2DId = UINT32_MAX)
            {
                LU_ASSERT(pipeId < fonts.getPipeCount(), "TextPackage", "createText", "Invalid font pipeline.")

                std::vector<uint32_t> codepoints = decodeUtf8(string);
                if(codepoints.size() > MAX_GLYPHS_PER_TEXT){
                    LU_LOGI("TextPackage", "createText", "Text is longer than MAX_GLYPHS_PER_TEXT and gets truncated.")
                    codepoints.resize(MAX_GLYPHS_PER_TEXT);
                }
                const uint32_t count = static_cast<uint32_t>(codepoints.size());

                Range range{0, 0};
                uint32_t entryIdx = 0;
                const auto it = entityToEntry.find(entity);
                if(it != entityToEntry.end()){
                    entryIdx = it->second;
                    range = entries[entryIdx].range;
                    if(range.size != count){
                        // size changed: free the old n Font structs, allocate new ones
                        if(range.size > 0) releaseRange(range);
                        range = Range{0, 0};
                    }
                } else {
                    entryIdx = static_cast<uint32_t>(entries.size());
                    entries.emplace_back();
                    entries[entryIdx].entity = entity;
                    entityToEntry.emplace(entity, entryIdx);
                }

                if(range.size == 0 && count > 0){
                    range = fonts.allocateGlyphs(count);
                    if(glyphs.size() < size_t{range.offset} + range.size){
                        glyphs.resize(size_t{range.offset} + range.size);
                    }
                }

                TextEntry& entry = entries[entryIdx];
                entry.range = range;
                entry.transform2DId = transform2DId;
                entry.pipeId = pipeId;
                entry.validRuns.clear();

                const std::vector<Font> laidOut = layoutText(
                    fonts.getFont(fontId), codepoints, transform2DId, pipeId, color, size, lineSpacing, align, maxWidth, clip2DId);

                glm::vec2 localMin(std::numeric_limits<float>::max());
                glm::vec2 localMax(std::numeric_limits<float>::lowest());
                uint32_t runStart = 0;
                uint32_t runLen = 0;
                for(uint32_t i = 0; i < count; ++i){
                    const Font& g = laidOut[i];
                    glyphs[range.offset + i] = g;
                    dirty.mark(range.offset + i);
                    if(g.valid != 0u){
                        if(runLen == 0) runStart = range.offset + i;
                        ++runLen;
                        localMin = glm::min(localMin, g.offset);
                        localMax = glm::max(localMax, g.offset + g.size);
                    } else if(runLen > 0){
                        entry.validRuns.push_back(Range{runStart, runLen});
                        runLen = 0;
                    }
                }
                if(runLen > 0){
                    entry.validRuns.push_back(Range{runStart, runLen});
                }
                entry.localMin = entry.validRuns.empty() ? glm::vec2(0.0f) : localMin;
                entry.localMax = entry.validRuns.empty() ? glm::vec2(0.0f) : localMax;
                ++version;
            }

            // EcsRequest::DestroyText
            void destroyText(const TextEntity entity){
                const auto it = entityToEntry.find(entity);
                if(it == entityToEntry.end()) return;

                const uint32_t idx = it->second;
                const Range oldRange = entries[idx].range;
                const uint32_t lastIdx = static_cast<uint32_t>(entries.size() - 1);
                if(idx != lastIdx){
                    entries[idx] = std::move(entries[lastIdx]);
                    entityToEntry[entries[idx].entity] = idx;
                }
                entries.pop_back();
                entityToEntry.erase(it);

                if(oldRange.size > 0) releaseRange(oldRange);
                ++version;
            }

            // ---------------------------------------------------------------- per frame
            void collectDirty(const uint32_t frameIndex){
                dirty.collect([&](GlyphId id){ instanceBuffer.push_back(frameIndex, FontInstance{glyphs[id], id}); });
            }

            void copy(const uint32_t frameIndex, const Command& cmd){
                if((instanceBufferSize = instanceBuffer.sizeCpu(frameIndex)) == 0){
                    return;
                }
                instanceBuffer.copyToGpu(frameIndex, cmd);
            }

            void transfer(const uint32_t frameIndex, const Command& cmd) const {
                if(instanceBufferSize == 0){
                    return;
                }

                vkCmdBindPipeline(
                    cmd.vkCommandBuffer,
                    VK_PIPELINE_BIND_POINT_COMPUTE,
                    transferPipe.getVkPipeline()
                );

                vkCmdPushConstants(
                    cmd.vkCommandBuffer,
                    transferDescrSet.getVkPipelineLayout(),
                    VK_SHADER_STAGE_COMPUTE_BIT,
                    0,
                    sizeof(uint32_t),
                    &instanceBufferSize
                );

                vkCmdBindDescriptorSets(
                    cmd.vkCommandBuffer,
                    VK_PIPELINE_BIND_POINT_COMPUTE,
                    transferDescrSet.getVkPipelineLayout(),
                    0,
                    1,
                    &transferDescrSet.getVkDescriptorSet(frameIndex),
                    0,
                    nullptr
                );

                vkCmdDispatch(
                    cmd.vkCommandBuffer,
                    (instanceBufferSize + 256 - 1) / 256,
                    1,
                    1
                );
            }

            bool hasTexts() const { return !entries.empty() && fonts.getPipeCount() > 0; }
            const std::vector<TextEntry>& getEntries() const { return entries; }
            uint32_t getPipeCapacity(const FontPipeId pipeId) const { return pipeCapacity[pipeId]; }
            uint64_t getVersion() const { return version; }

        private:
            // free a range and make every slot of it invalid (written to the GPU like any other dirty slot)
            void releaseRange(const Range range){
                if(range.size == 0) return;
                for(uint32_t i = 0; i < range.size; ++i){
                    glyphs[range.offset + i] = Font{};
                    dirty.mark(range.offset + i);
                }
                fonts.freeGlyphs(range);
            }
        };
    }
}
