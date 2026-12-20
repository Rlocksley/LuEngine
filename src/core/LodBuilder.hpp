#pragma once

#include "Global.hpp"
#include "Constant.hpp"
#include "Vertex.hpp"
#include <meshoptimizer.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace Lu {
    namespace Core {

        // 16-byte GPU LOD slice layout mirrored in shader/lod_common.glsl.
        struct GeometryLodSlice {
            uint32_t indexCount{0};
            uint32_t firstIndex{0};     // Relative to geometry's index range on CPU; patched to global offset on GPU
            int32_t  vertexOffset{0};   // Global vertex offset in GeometryPackage vertex buffer
            float    error{0.0f};       // Object-space geometric error (LOD0 = 0.0f, strictly monotonic)
        };
        static_assert(sizeof(GeometryLodSlice) == 16);

        struct LodBuildOptions {
            uint32_t maxLods{MAX_LOD_LEVELS};
            uint32_t minTrianglesForLod{MIN_TRIS_FOR_LOD};
            std::array<float, MAX_LOD_LEVELS> targetRatios{1.0f, 0.50f, 0.25f, 0.12f};
            std::array<float, MAX_LOD_LEVELS> targetErrors{0.0f, 0.05f, 0.12f, 0.25f};
            float minReductionFactor{0.85f};      // Stop generating coarser LODs if triangle count doesn't drop by >= 15%
            float overdrawThreshold{1.05f};
            bool  optimizeLod0{true};
            bool  allowSloppyFallback{true};
            bool  lockBorders{false};
            float errorScale{1.0f};               // Multiplier on reported object-space error (e.g. <1 for disconnected leaf-card canopies)
        };

        struct MeshLodChainCpu {
            std::vector<Vertex::Mesh> vertices;
            std::vector<uint32_t> indices;        // Concatenated [LOD0 | LOD1 | ... | LODk]
            std::vector<GeometryLodSlice> slices; // 1..MAX_LOD_LEVELS
        };

        struct SkeletonLodChainCpu {
            std::vector<Vertex::Skeleton> vertices;
            std::vector<uint32_t> indices;        // Concatenated [LOD0 | LOD1 | ... | LODk]
            std::vector<GeometryLodSlice> slices; // 1..MAX_LOD_LEVELS
        };

        class LodBuilder {
        public:
            // Generates LOD0..LODk for a 3D static/dynamic Vertex::Mesh on the calling thread.
            // All LOD levels share the same vertex buffer; indices are concatenated contiguously.
            static MeshLodChainCpu buildMeshLods(
                const std::vector<Vertex::Mesh>& srcVertices,
                const std::vector<uint32_t>& srcIndices,
                const LodBuildOptions& options = LodBuildOptions{})
            {
                MeshLodChainCpu out{};
                if (srcVertices.empty() || srcIndices.empty()) {
                    return out;
                }

                const uint32_t vertexCount = static_cast<uint32_t>(srcVertices.size());
                const uint32_t lod0IndexCount = static_cast<uint32_t>(srcIndices.size());
                const uint32_t lod0TriCount = lod0IndexCount / 3u;

                out.vertices = srcVertices;
                std::vector<uint32_t> lod0Indices = srcIndices;

                // 1. Optimize LOD0 vertex cache, overdraw, and vertex fetch once for the shared VB.
                if (options.optimizeLod0 && lod0IndexCount >= 3u && (lod0IndexCount % 3u) == 0u) {
                    meshopt_optimizeVertexCache(lod0Indices.data(), lod0Indices.data(), lod0IndexCount, vertexCount);
                    meshopt_optimizeOverdraw(
                        lod0Indices.data(),
                        lod0Indices.data(),
                        lod0IndexCount,
                        &out.vertices[0].position.x,
                        vertexCount,
                        sizeof(Vertex::Mesh),
                        options.overdrawThreshold
                    );
                    const size_t uniqueVerts = meshopt_optimizeVertexFetch(
                        out.vertices.data(),
                        lod0Indices.data(),
                        lod0IndexCount,
                        out.vertices.data(),
                        vertexCount,
                        sizeof(Vertex::Mesh)
                    );
                    out.vertices.resize(uniqueVerts);
                }

                const uint32_t optVertexCount = static_cast<uint32_t>(out.vertices.size());

                // Record LOD0 slice.
                out.indices.reserve(static_cast<size_t>(lod0IndexCount) * 2u);
                out.indices.insert(out.indices.end(), lod0Indices.begin(), lod0Indices.end());
                out.slices.push_back(GeometryLodSlice{
                    lod0IndexCount,
                    0u,
                    0,
                    0.0f
                });

                const uint32_t clampedMaxLods = std::clamp(options.maxLods, 1u, MAX_LOD_LEVELS);
                if (clampedMaxLods <= 1u || lod0TriCount < options.minTrianglesForLod || (lod0IndexCount % 3u) != 0u) {
                    return out;
                }

                // Pack attributes (normal.xyz + texCoord.xy) for attribute-preserving simplification.
                std::vector<float> attributes(static_cast<size_t>(optVertexCount) * 5u);
                for (uint32_t i = 0; i < optVertexCount; ++i) {
                    const Vertex::Mesh& v = out.vertices[i];
                    const size_t base = static_cast<size_t>(i) * 5u;
                    attributes[base + 0] = v.normal.x;
                    attributes[base + 1] = v.normal.y;
                    attributes[base + 2] = v.normal.z;
                    attributes[base + 3] = v.texCoord.x;
                    attributes[base + 4] = v.texCoord.y;
                }
                constexpr float kAttrWeights[5] = { 0.5f, 0.5f, 0.5f, 0.5f, 0.5f };

                // Scale factor converting meshoptimizer's normalized error into object-space units.
                const float meshScale = meshopt_simplifyScale(
                    &out.vertices[0].position.x,
                    optVertexCount,
                    sizeof(Vertex::Mesh)
                );

                const unsigned int simplifyOptions = options.lockBorders ? meshopt_SimplifyLockBorder : 0u;

                uint32_t prevIndexCount = lod0IndexCount;
                float prevObjectError = 0.0f;
                std::vector<uint32_t> scratchIndices(lod0IndexCount);

                for (uint32_t lod = 1u; lod < clampedMaxLods; ++lod) {
                    const uint32_t targetTriCount = std::max(
                        12u,
                        static_cast<uint32_t>(std::round(static_cast<float>(lod0TriCount) * options.targetRatios[lod]))
                    );
                    const size_t targetIndexCount = static_cast<size_t>(targetTriCount) * 3u;
                    if (targetIndexCount >= prevIndexCount) {
                        break;
                    }

                    float resultError = 0.0f;
                    size_t newIndexCount = meshopt_simplifyWithAttributes(
                        scratchIndices.data(),
                        lod0Indices.data(),
                        lod0IndexCount,
                        &out.vertices[0].position.x,
                        optVertexCount,
                        sizeof(Vertex::Mesh),
                        attributes.data(),
                        5u * sizeof(float),
                        kAttrWeights,
                        5u,
                        nullptr,
                        targetIndexCount,
                        options.targetErrors[lod],
                        simplifyOptions,
                        &resultError
                    );

                    // If attribute-weighted simplification stalled (e.g. flat-shaded hard-edge meshes where
                    // split normals create Kind_Locked seam junctions), fall back to geometric meshopt_simplify
                    // with meshopt_SimplifyPermissive to allow collapsing across attribute discontinuities.
                    const uint32_t maxAcceptable = static_cast<uint32_t>(
                        static_cast<float>(prevIndexCount) * options.minReductionFactor
                    );
                    if (newIndexCount > maxAcceptable) {
                        float geomError = 0.0f;
                        const size_t geomCount = meshopt_simplify(
                            scratchIndices.data(),
                            lod0Indices.data(),
                            lod0IndexCount,
                            &out.vertices[0].position.x,
                            optVertexCount,
                            sizeof(Vertex::Mesh),
                            targetIndexCount,
                            options.targetErrors[lod],
                            simplifyOptions | meshopt_SimplifyPermissive,
                            &geomError
                        );
                        if (geomCount >= 3u && geomCount < newIndexCount) {
                            newIndexCount = geomCount;
                            resultError = geomError;
                        }
                    }

                    // Optional sloppy fallback if strict topological simplification stalled
                    // (e.g. disconnected foliage leaf cards with open UV-island boundaries).
                    if (newIndexCount > maxAcceptable && options.allowSloppyFallback) {
                        float sloppyError = 0.0f;
                        const size_t sloppyCount = meshopt_simplifySloppy(
                            scratchIndices.data(),
                            lod0Indices.data(),
                            lod0IndexCount,
                            &out.vertices[0].position.x,
                            optVertexCount,
                            sizeof(Vertex::Mesh),
                            targetIndexCount,
                            options.targetErrors[lod] * 2.0f,
                            &sloppyError
                        );
                        if (sloppyCount >= 3u && sloppyCount < newIndexCount) {
                            newIndexCount = sloppyCount;
                            resultError = std::max(resultError, sloppyError);
                        }
                    }

                    if (newIndexCount < 3u || newIndexCount > maxAcceptable) {
                        break;
                    }

                    // Optimize vertex cache and overdraw for this LOD slice (vertex buffer remains untouched).
                    meshopt_optimizeVertexCache(scratchIndices.data(), scratchIndices.data(), newIndexCount, optVertexCount);
                    meshopt_optimizeOverdraw(
                        scratchIndices.data(),
                        scratchIndices.data(),
                        newIndexCount,
                        &out.vertices[0].position.x,
                        optVertexCount,
                        sizeof(Vertex::Mesh),
                        options.overdrawThreshold
                    );

                    const float objectError = std::max(resultError * meshScale * std::max(options.errorScale, 0.01f), prevObjectError + 1e-4f);
                    const uint32_t sliceOffset = static_cast<uint32_t>(out.indices.size());
                    out.indices.insert(
                        out.indices.end(),
                        scratchIndices.begin(),
                        scratchIndices.begin() + static_cast<std::ptrdiff_t>(newIndexCount)
                    );
                    out.slices.push_back(GeometryLodSlice{
                        static_cast<uint32_t>(newIndexCount),
                        sliceOffset,
                        0,
                        objectError
                    });

                    prevIndexCount = static_cast<uint32_t>(newIndexCount);
                    prevObjectError = objectError;
                }

                return out;
            }

            // Generates LOD0..LODk for a skinned Vertex::Skeleton mesh on the calling thread.
            // Preserves normals, UVs, and skinning bone-weight transitions across joints while
            // sharing a single vertex buffer (all surviving vertices keep exact bones/weights/nodeIndex).
            static SkeletonLodChainCpu buildSkeletonLods(
                const std::vector<Vertex::Skeleton>& srcVertices,
                const std::vector<uint32_t>& srcIndices,
                const LodBuildOptions& options = LodBuildOptions{})
            {
                SkeletonLodChainCpu out{};
                if (srcVertices.empty() || srcIndices.empty()) {
                    return out;
                }

                const uint32_t vertexCount = static_cast<uint32_t>(srcVertices.size());
                const uint32_t lod0IndexCount = static_cast<uint32_t>(srcIndices.size());
                const uint32_t lod0TriCount = lod0IndexCount / 3u;

                out.vertices = srcVertices;
                std::vector<uint32_t> lod0Indices = srcIndices;

                // 1. Optimize LOD0 vertex cache, overdraw, and vertex fetch once for the shared VB.
                if (options.optimizeLod0 && lod0IndexCount >= 3u && (lod0IndexCount % 3u) == 0u) {
                    meshopt_optimizeVertexCache(lod0Indices.data(), lod0Indices.data(), lod0IndexCount, vertexCount);
                    meshopt_optimizeOverdraw(
                        lod0Indices.data(),
                        lod0Indices.data(),
                        lod0IndexCount,
                        &out.vertices[0].position.x,
                        vertexCount,
                        sizeof(Vertex::Skeleton),
                        options.overdrawThreshold
                    );
                    const size_t uniqueVerts = meshopt_optimizeVertexFetch(
                        out.vertices.data(),
                        lod0Indices.data(),
                        lod0IndexCount,
                        out.vertices.data(),
                        vertexCount,
                        sizeof(Vertex::Skeleton)
                    );
                    out.vertices.resize(uniqueVerts);
                }

                const uint32_t optVertexCount = static_cast<uint32_t>(out.vertices.size());

                out.indices.reserve(static_cast<size_t>(lod0IndexCount) * 2u);
                out.indices.insert(out.indices.end(), lod0Indices.begin(), lod0Indices.end());
                out.slices.push_back(GeometryLodSlice{
                    lod0IndexCount,
                    0u,
                    0,
                    0.0f
                });

                const uint32_t clampedMaxLods = std::clamp(options.maxLods, 1u, MAX_LOD_LEVELS);
                if (clampedMaxLods <= 1u || lod0TriCount < options.minTrianglesForLod || (lod0IndexCount % 3u) != 0u) {
                    return out;
                }

                // Pack 9 attributes per vertex: normal.xyz, texCoord.xy, skinning weights.xyzw.
                // Weighting skinning weights discourages collapsing edges across animated joint seams.
                constexpr size_t kAttrCount = 9u;
                std::vector<float> attributes(static_cast<size_t>(optVertexCount) * kAttrCount);
                for (uint32_t i = 0; i < optVertexCount; ++i) {
                    const Vertex::Skeleton& v = out.vertices[i];
                    const size_t base = static_cast<size_t>(i) * kAttrCount;
                    attributes[base + 0] = v.normal.x;
                    attributes[base + 1] = v.normal.y;
                    attributes[base + 2] = v.normal.z;
                    attributes[base + 3] = v.texCoord.x;
                    attributes[base + 4] = v.texCoord.y;
                    attributes[base + 5] = v.weights.x;
                    attributes[base + 6] = v.weights.y;
                    attributes[base + 7] = v.weights.z;
                    attributes[base + 8] = v.weights.w;
                }
                constexpr float kAttrWeights[kAttrCount] = {
                    0.15f, 0.15f, 0.15f,      // normal (gentle so flat-shaded meshes still simplify)
                    0.25f, 0.25f,             // texCoord
                    0.35f, 0.35f, 0.35f, 0.35f // bone weights
                };

                const float meshScale = meshopt_simplifyScale(
                    &out.vertices[0].position.x,
                    optVertexCount,
                    sizeof(Vertex::Skeleton)
                );

                const unsigned int simplifyOptions = options.lockBorders ? meshopt_SimplifyLockBorder : 0u;

                uint32_t prevIndexCount = lod0IndexCount;
                float prevObjectError = 0.0f;
                std::vector<uint32_t> scratchIndices(lod0IndexCount);

                for (uint32_t lod = 1u; lod < clampedMaxLods; ++lod) {
                    const uint32_t targetTriCount = std::max(
                        12u,
                        static_cast<uint32_t>(std::round(static_cast<float>(lod0TriCount) * options.targetRatios[lod]))
                    );
                    const size_t targetIndexCount = static_cast<size_t>(targetTriCount) * 3u;
                    if (targetIndexCount >= prevIndexCount) {
                        break;
                    }

                    float resultError = 0.0f;
                    size_t newIndexCount = meshopt_simplifyWithAttributes(
                        scratchIndices.data(),
                        lod0Indices.data(),
                        lod0IndexCount,
                        &out.vertices[0].position.x,
                        optVertexCount,
                        sizeof(Vertex::Skeleton),
                        attributes.data(),
                        kAttrCount * sizeof(float),
                        kAttrWeights,
                        kAttrCount,
                        nullptr,
                        targetIndexCount,
                        options.targetErrors[lod],
                        simplifyOptions,
                        &resultError
                    );

                    const uint32_t maxAcceptable = static_cast<uint32_t>(
                        static_cast<float>(prevIndexCount) * options.minReductionFactor
                    );
                    if (newIndexCount > maxAcceptable) {
                        float geomError = 0.0f;
                        const size_t geomCount = meshopt_simplify(
                            scratchIndices.data(),
                            lod0Indices.data(),
                            lod0IndexCount,
                            &out.vertices[0].position.x,
                            optVertexCount,
                            sizeof(Vertex::Skeleton),
                            targetIndexCount,
                            options.targetErrors[lod],
                            simplifyOptions | meshopt_SimplifyPermissive,
                            &geomError
                        );
                        if (geomCount >= 3u && geomCount < newIndexCount) {
                            newIndexCount = geomCount;
                            resultError = geomError;
                        }
                    }

                    if (newIndexCount > maxAcceptable && options.allowSloppyFallback) {
                        float sloppyError = 0.0f;
                        const size_t sloppyCount = meshopt_simplifySloppy(
                            scratchIndices.data(),
                            lod0Indices.data(),
                            lod0IndexCount,
                            &out.vertices[0].position.x,
                            optVertexCount,
                            sizeof(Vertex::Skeleton),
                            targetIndexCount,
                            options.targetErrors[lod] * 2.0f,
                            &sloppyError
                        );
                        if (sloppyCount >= 3u && sloppyCount < newIndexCount) {
                            newIndexCount = sloppyCount;
                            resultError = std::max(resultError, sloppyError);
                        }
                    }

                    if (newIndexCount < 3u || newIndexCount > maxAcceptable) {
                        break;
                    }

                    meshopt_optimizeVertexCache(scratchIndices.data(), scratchIndices.data(), newIndexCount, optVertexCount);
                    meshopt_optimizeOverdraw(
                        scratchIndices.data(),
                        scratchIndices.data(),
                        newIndexCount,
                        &out.vertices[0].position.x,
                        optVertexCount,
                        sizeof(Vertex::Skeleton),
                        options.overdrawThreshold
                    );

                    const float objectError = std::max(resultError * meshScale * std::max(options.errorScale, 0.01f), prevObjectError + 1e-4f);
                    const uint32_t sliceOffset = static_cast<uint32_t>(out.indices.size());
                    out.indices.insert(
                        out.indices.end(),
                        scratchIndices.begin(),
                        scratchIndices.begin() + static_cast<std::ptrdiff_t>(newIndexCount)
                    );
                    out.slices.push_back(GeometryLodSlice{
                        static_cast<uint32_t>(newIndexCount),
                        sliceOffset,
                        0,
                        objectError
                    });

                    prevIndexCount = static_cast<uint32_t>(newIndexCount);
                    prevObjectError = objectError;
                }

                return out;
            }
        };

    } // namespace Core
} // namespace Lu
