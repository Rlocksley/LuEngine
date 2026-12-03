#pragma once

#include "Global.hpp"
#include "Constant.hpp"
#include "Buffer.hpp"
#include "Command.hpp"
#include "Camera2DPackage.hpp"
#include "Transform2DPackage.hpp"
#include "GeometryPackage.hpp"
#include "Mesh2DPackage.hpp"
#include "FontPackage.hpp"
#include "TextPackage.hpp"
#include <algorithm>
#include <array>
#include <vector>

namespace Lu{
    namespace Core{

        // Pass 2 of the 2D renderer: exact back-to-front Z-sorted compositing for all transparent
        // Mesh2D pipelines and all Font pipelines, interleaved by Transform2D::positionZ.
        //
        //   prepare()  culls visible transparent Mesh2D slots and TextEntry bounding boxes against
        //              Camera2D, sorts by ascending (positionZ, isFont, pipeId, stableId), enforces
        //              per-pipeline capacities, writes coalesced VkDraw*IndirectCommand runs into
        //              per-frame StagedBuffers, and records pipeline draw batches.
        //   copy()     copies the per-frame indirect buffers to device-local GPU memory.
        //   draw()     records batched vkCmdDrawIndexedIndirect / vkCmdDrawIndirect calls after
        //              Pass 1 (Mesh2DPackage::drawOpaque), depth-tested against opaque 2D depth
        //              with depth writes disabled.
        class Transparent2DPackage{
        private:
            struct SortItem {
                uint64_t sortKey{0};
                uint32_t entryIndex{0};
                uint32_t pipeId{0};
                bool isFont{false};
            };

            struct DrawBatch {
                bool isFont{false};
                uint32_t pipeId{0};
                uint32_t firstCommand{0};
                uint32_t commandCount{0};
            };

            struct FrameData {
                std::vector<DrawBatch> batches;
                uint32_t meshCommandCount{0};
                uint32_t fontCommandCount{0};
                uint64_t builtTransformVersion{0};
                uint64_t builtMeshVersion{0};
                uint64_t builtTextVersion{0};
                glm::mat4 builtViewProj{0.0f};
                glm::vec2 builtScreenSize{0.0f};
                float builtZoom{0.0f};
                bool needsCopy{false};
            };

            StagedBuffer<VkDrawIndexedIndirectCommand> meshIndirectBuffer;
            StagedBuffer<VkDrawIndirectCommand> fontIndirectBuffer;
            std::array<FrameData, MAX_FRAMES_IN_FLIGHT> frames;
            std::vector<SortItem> scratchItems;

            static uint64_t makeSortKey(const uint32_t positionZ, const bool isFont,
                                        const uint32_t pipeId, const uint32_t stableId) {
                const uint64_t clampedZ = static_cast<uint64_t>(std::min(positionZ, TRANSFORM_2D_LAYER_COUNT - 1u));
                const uint64_t domainBit = isFont ? 1ull : 0ull;
                const uint64_t pipeBits = static_cast<uint64_t>(pipeId & 0x7Fu);
                const uint64_t tieBits = static_cast<uint64_t>(stableId) & 0xFFFFFFFFFFull;
                return (clampedZ << 48) | (domainBit << 47) | (pipeBits << 40) | tieBits;
            }

        public:
            Transparent2DPackage()
                : meshIndirectBuffer(MAX_MESHES_2D, VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT),
                  fontIndirectBuffer(MAX_FONT_GLYPHS, VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT)
            {}

            void prepare(
                const uint32_t frameIndex,
                const Camera2D& cam,
                const Transform2DPackage& transform2D,
                const GeometryPackage<Vertex::Vertex2D>& geometry,
                const Mesh2DPackage& mesh2D,
                const TextPackage& text
            ) {
                FrameData& frame = frames[frameIndex];
                const uint64_t tVer = transform2D.getVersion();
                const uint64_t mVer = mesh2D.getTransparentVersion();
                const uint64_t xVer = text.getVersion();

                // Dirty-tracked fast path: when transforms, transparent meshes, texts, and camera
                // are unchanged since this frame slot was last prepared, reuse cached batches & GPU buffers.
                if (frame.builtTransformVersion == tVer &&
                    frame.builtMeshVersion == mVer &&
                    frame.builtTextVersion == xVer &&
                    frame.builtViewProj == cam.viewProjection &&
                    frame.builtScreenSize == cam.screenSize &&
                    frame.builtZoom == cam.zoom) {
                    frame.needsCopy = false;
                    return;
                }

                frame.builtTransformVersion = tVer;
                frame.builtMeshVersion = mVer;
                frame.builtTextVersion = xVer;
                frame.builtViewProj = cam.viewProjection;
                frame.builtScreenSize = cam.screenSize;
                frame.builtZoom = cam.zoom;
                frame.batches.clear();
                frame.meshCommandCount = 0;
                frame.fontCommandCount = 0;
                frame.needsCopy = false;

                const bool hasMeshes = mesh2D.hasTransparentMeshes();
                const bool hasTexts = text.hasTexts();
                if (!hasMeshes && !hasTexts) {
                    return;
                }

                scratchItems.clear();
                const size_t transformCount = transform2D.getTransformCount();
                const glm::vec2 invScreen = 2.0f / glm::max(cam.screenSize, glm::vec2(1.0f));
                const glm::vec2 padClip = 2.0f * invScreen; // 2 px margin for SDF 1 px quad expansion

                // ---- 1. Collect visible transparent Mesh2D slots ----
                if (hasMeshes) {
                    const auto& transparentIds = mesh2D.getTransparentMeshIds();
                    for (const Mesh2DId id : transparentIds) {
                        const Mesh2D& m = mesh2D.getMesh(id);
                        if (m.valid == 0u || m.transform2DId >= transformCount) {
                            continue;
                        }
                        const Transform2D& t = transform2D.getTransform(m.transform2DId);
                        const GeometryInfo& info = geometry.getGeometryInfo(m.meshInfoId);

                        const glm::vec4 clipCenter = cam.viewProjection *
                            (t.model * glm::vec4(info.boundingSphere.x, info.boundingSphere.y, 0.0f, 1.0f));
                        const float sx = glm::length(glm::vec2(t.model[0].x, t.model[0].y));
                        const float sy = glm::length(glm::vec2(t.model[1].x, t.model[1].y));
                        const float worldRadius = info.boundingSphere.w * std::max(sx, sy);
                        const glm::vec2 clipRadius = glm::vec2(worldRadius * cam.zoom) * invScreen + padClip;

                        if (clipCenter.x + clipRadius.x < -1.0f || clipCenter.x - clipRadius.x > 1.0f ||
                            clipCenter.y + clipRadius.y < -1.0f || clipCenter.y - clipRadius.y > 1.0f) {
                            continue;
                        }

                        scratchItems.push_back(SortItem{
                            makeSortKey(t.positionZ, false, m.pipelineId, id),
                            id,
                            m.pipelineId,
                            false
                        });
                    }
                }

                // ---- 2. Collect visible Text2D entries ----
                if (hasTexts) {
                    const auto& textEntries = text.getEntries();
                    const uint32_t entryCount = static_cast<uint32_t>(textEntries.size());
                    for (uint32_t idx = 0; idx < entryCount; ++idx) {
                        const TextPackage::TextEntry& entry = textEntries[idx];
                        if (entry.validRuns.empty() || entry.transform2DId >= transformCount) {
                            continue;
                        }
                        const Transform2D& t = transform2D.getTransform(entry.transform2DId);
                        const glm::mat4 mvp = cam.viewProjection * t.model;

                        const glm::vec2 c0 = glm::vec2(mvp * glm::vec4(entry.localMin.x, entry.localMin.y, 0.0f, 1.0f));
                        const glm::vec2 c1 = glm::vec2(mvp * glm::vec4(entry.localMax.x, entry.localMin.y, 0.0f, 1.0f));
                        const glm::vec2 c2 = glm::vec2(mvp * glm::vec4(entry.localMin.x, entry.localMax.y, 0.0f, 1.0f));
                        const glm::vec2 c3 = glm::vec2(mvp * glm::vec4(entry.localMax.x, entry.localMax.y, 0.0f, 1.0f));
                        const glm::vec2 lo = glm::min(glm::min(c0, c1), glm::min(c2, c3));
                        const glm::vec2 hi = glm::max(glm::max(c0, c1), glm::max(c2, c3));

                        if (hi.x < -1.0f || lo.x > 1.0f || hi.y < -1.0f || lo.y > 1.0f) {
                            continue;
                        }

                        scratchItems.push_back(SortItem{
                            makeSortKey(t.positionZ, true, entry.pipeId, entry.range.offset),
                            idx,
                            entry.pipeId,
                            true
                        });
                    }
                }

                if (scratchItems.empty()) {
                    return;
                }

                // ---- 3. Sort back-to-front by (positionZ, isFont, pipeId, stableId) ----
                std::sort(scratchItems.begin(), scratchItems.end(),
                    [](const SortItem& a, const SortItem& b) { return a.sortKey < b.sortKey; });

                // ---- 4. Emit coalesced indirect draw commands and pipeline batches ----
                VkDrawIndexedIndirectCommand* meshCmds = meshIndirectBuffer.map(frameIndex);
                VkDrawIndirectCommand* fontCmds = fontIndirectBuffer.map(frameIndex);

                std::array<uint32_t, MAX_MESH2D_PIPELINES> meshPipeDrawn{};
                std::array<uint32_t, MAX_FONT_PIPELINES> fontPipeGlyphsDrawn{};
                const auto& textEntries = text.getEntries();

                uint32_t meshCount = 0;
                uint32_t fontCount = 0;

                for (const SortItem& item : scratchItems) {
                    if (!item.isFont) {
                        const uint32_t pipeCap = mesh2D.getPipeCapacity(item.pipeId);
                        if (meshPipeDrawn[item.pipeId] >= pipeCap || meshCount >= MAX_MESHES_2D) {
                            continue;
                        }
                        const Mesh2D& m = mesh2D.getMesh(item.entryIndex);
                        const GeometryInfo& info = geometry.getGeometryInfo(m.meshInfoId);

                        VkDrawIndexedIndirectCommand cmd{};
                        cmd.indexCount = info.indexCount;
                        cmd.instanceCount = 1u;
                        cmd.firstIndex = info.firstIndex;
                        cmd.vertexOffset = info.vertexOffset;
                        cmd.firstInstance = item.entryIndex; // Mesh2D slot = gl_InstanceIndex
                        meshCmds[meshCount] = cmd;

                        if (!frame.batches.empty() && !frame.batches.back().isFont &&
                            frame.batches.back().pipeId == item.pipeId) {
                            ++frame.batches.back().commandCount;
                        } else {
                            frame.batches.push_back(DrawBatch{false, item.pipeId, meshCount, 1u});
                        }
                        ++meshCount;
                        ++meshPipeDrawn[item.pipeId];
                    } else {
                        const uint32_t pipeCap = text.getPipeCapacity(item.pipeId);
                        uint32_t& drawnGlyphs = fontPipeGlyphsDrawn[item.pipeId];
                        if (drawnGlyphs >= pipeCap || fontCount >= MAX_FONT_GLYPHS) {
                            continue;
                        }

                        const TextPackage::TextEntry& entry = textEntries[item.entryIndex];
                        for (const TextPackage::Range& run : entry.validRuns) {
                            if (drawnGlyphs >= pipeCap || fontCount >= MAX_FONT_GLYPHS) {
                                break;
                            }
                            const uint32_t emitGlyphs = std::min(run.size, pipeCap - drawnGlyphs);
                            VkDrawIndirectCommand cmd{};
                            cmd.vertexCount = emitGlyphs * 6u;
                            cmd.instanceCount = 1u;
                            cmd.firstVertex = run.offset * 6u;
                            cmd.firstInstance = 0u;
                            fontCmds[fontCount] = cmd;

                            if (!frame.batches.empty() && frame.batches.back().isFont &&
                                frame.batches.back().pipeId == item.pipeId) {
                                ++frame.batches.back().commandCount;
                            } else {
                                frame.batches.push_back(DrawBatch{true, item.pipeId, fontCount, 1u});
                            }
                            ++fontCount;
                            drawnGlyphs += emitGlyphs;
                        }
                    }
                }

                frame.meshCommandCount = meshCount;
                frame.fontCommandCount = fontCount;
                frame.needsCopy = (meshCount > 0 || fontCount > 0);
            }

            void copy(const uint32_t frameIndex, const Command& cmd) {
                const FrameData& frame = frames[frameIndex];
                if (!frame.needsCopy) {
                    return;
                }
                meshIndirectBuffer.copyToGpu(frameIndex, frame.meshCommandCount, cmd);
                fontIndirectBuffer.copyToGpu(frameIndex, frame.fontCommandCount, cmd);
            }

            bool hasDraws(const uint32_t frameIndex) const {
                return !frames[frameIndex].batches.empty();
            }

            // Pass 2: draws all transparent Mesh2D and Font batches in ascending positionZ order.
            void draw(
                const uint32_t frameIndex,
                const GeometryPackage<Vertex::Vertex2D>& geometry,
                const Mesh2DPackage& mesh2D,
                const FontPackage& font,
                const Command& cmd
            ) const {
                const FrameData& frame = frames[frameIndex];
                if (frame.batches.empty()) {
                    return;
                }

                const VkBuffer vertexBuffer = geometry.getVertexBuffer();
                const VkBuffer indexBuffer = geometry.getIndexBuffer();
                const VkDeviceSize zeroOffset = 0;

                const VkBuffer meshIndirectVk = meshIndirectBuffer.getVkBuffer(frameIndex);
                const VkBuffer fontIndirectVk = fontIndirectBuffer.getVkBuffer(frameIndex);

                int boundDomain = -1; // 0 = Mesh2D, 1 = Font

                for (const DrawBatch& batch : frame.batches) {
                    if (!batch.isFont) {
                        if (boundDomain != 0) {
                            vkCmdBindVertexBuffers(cmd.vkCommandBuffer, 0, 1, &vertexBuffer, &zeroOffset);
                            vkCmdBindIndexBuffer(cmd.vkCommandBuffer, indexBuffer, 0, VK_INDEX_TYPE_UINT32);
                            vkCmdBindDescriptorSets(
                                cmd.vkCommandBuffer,
                                VK_PIPELINE_BIND_POINT_GRAPHICS,
                                mesh2D.getDescriptorSet().getVkPipelineLayout(),
                                0, 1,
                                &mesh2D.getDescriptorSet().getVkDescriptorSet(frameIndex),
                                0, nullptr
                            );
                            boundDomain = 0;
                        }
                        vkCmdBindPipeline(
                            cmd.vkCommandBuffer,
                            VK_PIPELINE_BIND_POINT_GRAPHICS,
                            mesh2D.getPipeline(batch.pipeId).getVkPipeline()
                        );
                        vkCmdDrawIndexedIndirect(
                            cmd.vkCommandBuffer,
                            meshIndirectVk,
                            static_cast<VkDeviceSize>(batch.firstCommand) * sizeof(VkDrawIndexedIndirectCommand),
                            batch.commandCount,
                            sizeof(VkDrawIndexedIndirectCommand)
                        );
                    } else {
                        if (boundDomain != 1) {
                            vkCmdBindDescriptorSets(
                                cmd.vkCommandBuffer,
                                VK_PIPELINE_BIND_POINT_GRAPHICS,
                                font.getDescriptorSet().getVkPipelineLayout(),
                                0, 1,
                                &font.getDescriptorSet().getVkDescriptorSet(frameIndex),
                                0, nullptr
                            );
                            boundDomain = 1;
                        }
                        vkCmdBindPipeline(
                            cmd.vkCommandBuffer,
                            VK_PIPELINE_BIND_POINT_GRAPHICS,
                            font.getPipeline(batch.pipeId).getVkPipeline()
                        );
                        vkCmdDrawIndirect(
                            cmd.vkCommandBuffer,
                            fontIndirectVk,
                            static_cast<VkDeviceSize>(batch.firstCommand) * sizeof(VkDrawIndirectCommand),
                            batch.commandCount,
                            sizeof(VkDrawIndirectCommand)
                        );
                    }
                }
            }
        };
    }
}
