#pragma once

#include "Global.hpp"
#include "Constant.hpp"
#include "Buffer.hpp"
#include "Command.hpp"
#include "flecs.h"
#include "Vertex.hpp"
#include "LodBuilder.hpp"
#include <algorithm>
#include <optional>

namespace Lu{
    namespace Core{
     
        
        using GeometryInfoId = uint32_t;

        constexpr uint32_t GEOM_FLAG_LOCKED_LOD0  = 1u << 0;
        constexpr uint32_t GEOM_FLAG_HAS_IMPOSTOR = 1u << 1; // Reserved for Tier 1+

        // 96-byte GPU geometry descriptor mirrored in shader/lod_common.glsl (MeshInfo).
        struct GeometryInfo {
            glm::vec4 boundingSphere{0.0f};            // xyz = local center, w = radius
            uint32_t  lodCount{1};                     // 1..MAX_LOD_LEVELS
            uint32_t  vertexCount{0};                  // Shared vertex count
            uint32_t  flags{0};                        // GEOM_FLAG_* (reserved for Tier 1+)
            uint32_t  _pad0{0};                        // Reserved for Tier 1+
            GeometryLodSlice lods[MAX_LOD_LEVELS]{};   // 4 * 16 B = 64 B
        };
        static_assert(sizeof(GeometryInfo) == 96);

        template<typename Vertex>
        struct GeometryPackage  {
        private:

            BufferRanges<Vertex> vertexBuffer;
            BufferRanges<uint32_t> indexBuffer;

            BufferGpuIndexed<GeometryInfo> infoBuffer;
            using GeometryEntity = flecs::entity_t;
            std::unordered_map<GeometryEntity, GeometryInfoId> entityToGeometryInfoId;
            std::vector<GeometryInfo> geometryInfos;
            using VertexRange = typename BufferRanges<Vertex>::Range;
            using IndexRange = typename BufferRanges<uint32_t>::Range;
            struct GeometryAllocation {
                VertexRange vertexRange{};
                IndexRange indexRange{};
                bool alive{false};
            };
            std::vector<GeometryAllocation> geometryAllocations;
            struct GeometryCopy {
                GeometryInfoId infoId;
                VertexRange vertexRange;
                IndexRange indexRange;
                std::vector<Vertex> vertices;
                std::vector<uint32_t> indices;
            };
            std::vector<GeometryCopy> pendingGeometryCopies;
            std::vector<GeometryInfoId> dirtyInfoIds;
            struct StagingBatch {
                BufferInterface<Vertex> vertexInterface;
                BufferInterface<uint32_t> indexInterface;
                BufferInterface<GeometryInfo> infoInterface;

                StagingBatch(uint32_t vertexCount, uint32_t indexCount, uint32_t infoCount)
                    : vertexInterface(std::max(1u, vertexCount), VK_BUFFER_USAGE_TRANSFER_SRC_BIT),
                      indexInterface(std::max(1u, indexCount), VK_BUFFER_USAGE_TRANSFER_SRC_BIT),
                      infoInterface(std::max(1u, infoCount), VK_BUFFER_USAGE_TRANSFER_SRC_BIT) {}
            };
            std::array<std::optional<StagingBatch>, MAX_FRAMES_IN_FLIGHT> frameStaging;
            uint32_t maxSubVertexBufferSize;
            uint32_t maxSubIndexBufferSize;
            
        public:
                GeometryPackage(uint32_t vertexBufferSize, uint32_t indexBufferSize,
                        uint32_t maxSubVertexBufferSize, uint32_t maxSubIndexBufferSize,
                        uint32_t infoBufferSize)
                        : vertexBuffer(vertexBufferSize,
                                VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT),
                            indexBuffer(indexBufferSize,
                                VK_BUFFER_USAGE_INDEX_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT),
                            infoBuffer(infoBufferSize,
                                VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT),
                            maxSubVertexBufferSize(maxSubVertexBufferSize),
                            maxSubIndexBufferSize(maxSubIndexBufferSize)
                {}

                void addGeometry(
                    const flecs::entity_t& entity,
                        const std::vector<Vertex>& vertices,
                        const std::vector<uint32_t>& indices,
                        const std::vector<GeometryLodSlice>& lodSlices = {}){
                    LU_ASSERT(entityToGeometryInfoId.find(entity) == entityToGeometryInfoId.end(),
                        "GeometryPackage", "addGeometry", "Entity already has geometry.")
                    LU_ASSERT(!vertices.empty(), "GeometryPackage", "addGeometry", "Vertex list is empty.")
                    LU_ASSERT(!indices.empty(), "GeometryPackage", "addGeometry", "Index list is empty.")
                        LU_ASSERT(vertices.size() <= maxSubVertexBufferSize,
                        "GeometryPackage", "addGeometry", "Vertex staging capacity exceeded.")
                        LU_ASSERT(indices.size() <= maxSubIndexBufferSize,
                        "GeometryPackage", "addGeometry", "Index staging capacity exceeded.")

                        const auto vertexRange = vertexBuffer.allocate(static_cast<uint32_t>(vertices.size()));
                        const auto indexRange = indexBuffer.allocate(static_cast<uint32_t>(indices.size()));
                        const GeometryInfoId infoId = infoBuffer.allocate();

                        GeometryInfo info{};
                        info.vertexCount = vertexRange.size;
                        const int32_t globalVertexOffset = static_cast<int32_t>(vertexRange.offset);
                        if (lodSlices.empty()) {
                            info.lodCount = 1u;
                            info.lods[0] = GeometryLodSlice{
                                indexRange.size,
                                indexRange.offset,
                                globalVertexOffset,
                                0.0f
                            };
                        } else {
                            const uint32_t count = std::min(static_cast<uint32_t>(lodSlices.size()), MAX_LOD_LEVELS);
                            info.lodCount = std::max(1u, count);
                            for (uint32_t i = 0; i < info.lodCount; ++i) {
                                const GeometryLodSlice& src = lodSlices[i];
                                LU_ASSERT(src.firstIndex + src.indexCount <= indexRange.size,
                                    "GeometryPackage", "addGeometry", "LOD slice exceeds allocated index range.")
                                info.lods[i] = GeometryLodSlice{
                                    src.indexCount,
                                    indexRange.offset + src.firstIndex,
                                    globalVertexOffset,
                                    src.error
                                };
                            }
                        }
                        if constexpr (requires(const Vertex& vertex) { vertex.position; }) {
                            // position is a vec3 (3D vertices) or a vec2 (Vertex2D, z = 0)
                            const auto toVec3 = [](const auto& position) {
                                if constexpr (requires { position.z; }) {
                                    return glm::vec3(position.x, position.y, position.z);
                                } else {
                                    return glm::vec3(position.x, position.y, 0.0f);
                                }
                            };
                            glm::vec3 minPosition = toVec3(vertices.front().position);
                            glm::vec3 maxPosition = minPosition;
                            for(const Vertex& vertex : vertices){
                                minPosition = glm::min(minPosition, toVec3(vertex.position));
                                maxPosition = glm::max(maxPosition, toVec3(vertex.position));
                            }
                            const glm::vec3 center = (minPosition + maxPosition) * 0.5f;
                            float radius = 0.0f;
                            for(const Vertex& vertex : vertices){
                                radius = glm::max(radius, glm::distance(toVec3(vertex.position), center));
                            }
                            info.boundingSphere = glm::vec4(center, radius);
                        }

                        if(infoId >= geometryInfos.size()) {
                            geometryInfos.resize(std::size_t{infoId} + 1);
                            geometryAllocations.resize(std::size_t{infoId} + 1);
                        }
                        geometryInfos[infoId] = info;
                        geometryAllocations[infoId] = {vertexRange, indexRange, true};
                        pendingGeometryCopies.push_back({
                            infoId, vertexRange, indexRange, vertices, indices
                        });
                        dirtyInfoIds.push_back(infoId);

                        entityToGeometryInfoId.emplace(entity, infoId);
                }

                void removeGeometry(const flecs::entity_t entity) {
                    const auto it = entityToGeometryInfoId.find(entity);
                    if (it == entityToGeometryInfoId.end()) return;

                    const GeometryInfoId infoId = it->second;
                    entityToGeometryInfoId.erase(it);

                    std::erase_if(pendingGeometryCopies, [&](const GeometryCopy& c) { return c.infoId == infoId; });
                    std::erase(dirtyInfoIds, infoId);

                    if (infoId < geometryAllocations.size() && geometryAllocations[infoId].alive) {
                        vertexBuffer.free(geometryAllocations[infoId].vertexRange);
                        indexBuffer.free(geometryAllocations[infoId].indexRange);
                        geometryAllocations[infoId].alive = false;
                    }
                    infoBuffer.free(infoId);
                }

                template<typename Cmd>
                void copy(uint32_t frameIndex, const Cmd& cmd) {
                    LU_ASSERT(frameIndex < MAX_FRAMES_IN_FLIGHT,
                        "GeometryPackage", "recordCopies", "Frame index is out of range.")
                    frameStaging[frameIndex].reset();

                    if(pendingGeometryCopies.empty() && dirtyInfoIds.empty()) return;

                    uint32_t vertexCount = 0;
                    uint32_t indexCount = 0;
                    for(const GeometryCopy& copy : pendingGeometryCopies) {
                        vertexCount += copy.vertexRange.size;
                        indexCount += copy.indexRange.size;
                    }

                    frameStaging[frameIndex].emplace(
                        vertexCount, indexCount, static_cast<uint32_t>(dirtyInfoIds.size()));
                    StagingBatch& staging = *frameStaging[frameIndex];

                    uint32_t vertexSourceOffset = 0;
                    uint32_t indexSourceOffset = 0;
                    for(const GeometryCopy& copy : pendingGeometryCopies) {
                        std::memcpy(staging.vertexInterface.pMemory + vertexSourceOffset,
                            copy.vertices.data(), sizeof(Vertex) * copy.vertices.size());
                        std::memcpy(staging.indexInterface.pMemory + indexSourceOffset,
                            copy.indices.data(), sizeof(uint32_t) * copy.indices.size());
                        staging.vertexInterface.recordCopyTo(vertexBuffer,
                            copy.vertexRange.size, cmd, vertexSourceOffset,
                            copy.vertexRange.offset);
                        staging.indexInterface.recordCopyTo(indexBuffer,
                            copy.indexRange.size, cmd, indexSourceOffset,
                            copy.indexRange.offset);
                        vertexSourceOffset += copy.vertexRange.size;
                        indexSourceOffset += copy.indexRange.size;
                    }

                    for(uint32_t i = 0; i < static_cast<uint32_t>(dirtyInfoIds.size()); ++i) {
                        const GeometryInfoId id = dirtyInfoIds[i];
                        staging.infoInterface.pMemory[i] = geometryInfos[id];
                        infoBuffer.recordCopyFrom(staging.infoInterface, i, id, 1, cmd);
                    }

                    dirtyInfoIds.clear();
                    pendingGeometryCopies.clear();
                }

                const GeometryInfoId getGeometryInfoId(GeometryEntity entity) const {
                    auto it = entityToGeometryInfoId.find(entity);
                    LU_ASSERT(it != entityToGeometryInfoId.end(), "GeometryPackage", "getGeometryInfoId", "No GeometryInfoId for given GeometryEntity");
                    return it->second;
                }

                const GeometryInfo& getGeometryInfo(GeometryInfoId id) const {
                    LU_ASSERT(id < geometryInfos.size(), "GeometryPackage", "getGeometryInfo", "GeometryInfoId is out of range.")
                    return geometryInfos[id];
                }

                const GeometryLodSlice& getLodSlice(GeometryInfoId id, uint32_t lod) const {
                    const GeometryInfo& info = getGeometryInfo(id);
                    const uint32_t clamped = std::min(lod, info.lodCount > 0u ? info.lodCount - 1u : 0u);
                    return info.lods[clamped];
                }

                const BufferGpuIndexed<GeometryInfo>& getGeometryInfoBuffer() const { return infoBuffer; }

                const VkBuffer& getVertexBuffer() const { return vertexBuffer.vkBuffer; }
                const VkBuffer& getIndexBuffer() const { return indexBuffer.vkBuffer; }
        };

    }
}