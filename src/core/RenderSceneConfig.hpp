#pragma once

#include "Global.hpp"
#include "Constant.hpp"

namespace Lu {
    namespace Core {

        // Configurable per-RenderScene GPU buffer & descriptor pool capacities.
        // Allows the Loading RenderScene to use leaner VRAM budgets while still supporting
        // full 3D meshes, skinned characters, lights, OIT, and 2D/UI rendering.
        struct RenderSceneConfig {
            // 3D Static Mesh geometry
            uint32_t maxMeshVertexBufferSize{MAX_MESH_VERTEX_BUFFER_SIZE};
            uint32_t maxMeshIndexBufferSize{MAX_MESH_INDEX_BUFFER_SIZE};
            uint32_t maxVerticesPerMesh{MAX_VERTICES_PER_MESH};
            uint32_t maxIndicesPerMesh{MAX_INDICES_PER_MESH};
            uint32_t maxMeshInfos{MAX_MESH_INFOS};

            // 3D Skinned Mesh geometry
            uint32_t maxSkeletonVertexBufferSize{MAX_SKELETON_VERTEX_BUFFER_SIZE};
            uint32_t maxSkeletonIndexBufferSize{MAX_SKELETON_INDEX_BUFFER_SIZE};
            uint32_t maxVerticesPerSkeletonMesh{MAX_VERTICES_PER_MESH};
            uint32_t maxIndicesPerSkeletonMesh{MAX_INDICES_PER_MESH};
            uint32_t maxSkeletonMeshInfos{MAX_SKELETON_MESH_INFOS};

            // 2D Mesh geometry
            uint32_t maxMesh2DVertexBufferSize{MAX_MESH2D_VERTEX_BUFFER_SIZE};
            uint32_t maxMesh2DIndexBufferSize{MAX_MESH2D_INDEX_BUFFER_SIZE};
            uint32_t maxVerticesPerMesh2D{MAX_VERTICES_PER_MESH_2D};
            uint32_t maxIndicesPerMesh2D{MAX_INDICES_PER_MESH_2D};
            uint32_t maxMesh2DInfos{MAX_MESH2D_INFOS};

            // Per-scene VkDescriptorPool capacities (must cover MAX_MULTI_MESH_PIPELINES /
            // MAX_MESH_PIPELINES / MAX_TEXTURES descriptor arrays x MAX_FRAMES_IN_FLIGHT).
            uint32_t maxDescriptorSets{4096};
            uint32_t maxUniformBuffers{4096};
            uint32_t maxStorageBuffers{16384};
            uint32_t maxCombinedImageSamplers{16384};

            static RenderSceneConfig GameDefault() {
                return RenderSceneConfig{};
            }

            static RenderSceneConfig LoadingPreset() {
                RenderSceneConfig cfg{};
                cfg.maxMeshVertexBufferSize = 1024 * 64;
                cfg.maxMeshIndexBufferSize = 1024 * 128;
                cfg.maxVerticesPerMesh = 1024 * 32;
                cfg.maxIndicesPerMesh = 1024 * 64;
                cfg.maxMeshInfos = 128;

                cfg.maxSkeletonVertexBufferSize = 1024 * 64;
                cfg.maxSkeletonIndexBufferSize = 1024 * 128;
                cfg.maxVerticesPerSkeletonMesh = 1024 * 32;
                cfg.maxIndicesPerSkeletonMesh = 1024 * 64;
                cfg.maxSkeletonMeshInfos = 128;

                cfg.maxMesh2DVertexBufferSize = 1024 * 32;
                cfg.maxMesh2DIndexBufferSize = 1024 * 64;
                cfg.maxVerticesPerMesh2D = 1024 * 16;
                cfg.maxIndicesPerMesh2D = 1024 * 32;
                cfg.maxMesh2DInfos = 128;

                cfg.maxDescriptorSets = 2048;
                cfg.maxUniformBuffers = 2048;
                cfg.maxStorageBuffers = 16384;
                cfg.maxCombinedImageSamplers = 16384;
                return cfg;
            }
        };

    } // namespace Core
} // namespace Lu
