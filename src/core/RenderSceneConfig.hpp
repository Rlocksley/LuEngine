#pragma once

#include "Global.hpp"
#include "Constant.hpp"
#include <algorithm>
#include <cmath>

namespace Lu {
    namespace Core {

        enum class ShadowQualityPreset : uint8_t {
            Disabled = 0,
            Low,
            Medium,
            High,
            Ultra
        };

        struct ShadowConfig {
            ShadowQualityPreset preset{ShadowQualityPreset::High};
            uint32_t maxAtlasDim{8192};           // Max 2D atlas width/height (grows dynamically up to this cap)
            VkFormat atlasFormat{VK_FORMAT_D32_SFLOAT};
            uint32_t maxShadowRes2D{1024};        // Max resolution for directional cascades & spotlights
            uint32_t maxShadowResCube{256};       // Max per-face resolution for point lights
            uint32_t dirCascadeCount{4};          // 1..SHADOW_MAX_DIR_CASCADES
            uint32_t pcfTapCount{16};             // 1, 4, 8, or 16 Vogel-disk taps
            uint32_t maxShadowViewsPerFrame{0};   // 0 = unlimited; >0 = view budget for dense scenes
            bool debugOverlay{false};
            uint32_t debugMode{0};                // 0=off, 1=atlas PiP, 2=cascade tint, 3=light heatmap

            bool enabled() const { return preset != ShadowQualityPreset::Disabled && maxAtlasDim > 0u; }

            static ShadowConfig FromPreset(ShadowQualityPreset p) {
                ShadowConfig c{};
                c.preset = p;
                switch (p) {
                    case ShadowQualityPreset::Disabled:
                        c.maxAtlasDim = 0;
                        c.maxShadowRes2D = 0;
                        c.maxShadowResCube = 0;
                        c.dirCascadeCount = 0;
                        c.pcfTapCount = 0;
                        break;
                    case ShadowQualityPreset::Low:
                        c.maxAtlasDim = 2048;
                        c.atlasFormat = VK_FORMAT_D16_UNORM;
                        c.maxShadowRes2D = 512;
                        c.maxShadowResCube = 128;
                        c.dirCascadeCount = 3;
                        c.pcfTapCount = 4;
                        break;
                    case ShadowQualityPreset::Medium:
                        c.maxAtlasDim = 4096;
                        c.atlasFormat = VK_FORMAT_D16_UNORM;
                        c.maxShadowRes2D = 1024;
                        c.maxShadowResCube = 256;
                        c.dirCascadeCount = 3;
                        c.pcfTapCount = 8;
                        break;
                    case ShadowQualityPreset::High:
                        c.maxAtlasDim = 8192;
                        c.atlasFormat = VK_FORMAT_D32_SFLOAT;
                        c.maxShadowRes2D = 1024;
                        c.maxShadowResCube = 256;
                        c.dirCascadeCount = 4;
                        c.pcfTapCount = 16;
                        break;
                    case ShadowQualityPreset::Ultra:
                        c.maxAtlasDim = 8192;
                        c.atlasFormat = VK_FORMAT_D32_SFLOAT;
                        c.maxShadowRes2D = 2048;
                        c.maxShadowResCube = 512;
                        c.dirCascadeCount = 4;
                        c.pcfTapCount = 16;
                        break;
                }
                return c;
            }
        };

        enum class LodQualityPreset : uint8_t {
            Disabled = 0,
            Low,
            Medium,
            High,
            Ultra
        };

        constexpr uint32_t LOD_CONFIG_FLAG_DEBUG_COLORIZE = 1u << 0;
        constexpr uint32_t LOD_CONFIG_FLAG_CROSS_FADE     = 1u << 1;
        constexpr uint32_t LOD_CONFIG_FLAG_HYSTERESIS     = 1u << 2;

        // GPU uniform layout mirrored in shader/lod_common.glsl (32 bytes, std140/std430).
        struct LodConfigGpu {
            float    pixelErrorThreshold{1.5f};
            float    lodBiasScale{1.0f};             // exp2(lodBias): >1 coarser, <1 finer
            float    hysteresisRatio{0.15f};
            float    shadowTexelErrorThreshold{2.0f};
            uint32_t maxLods{MAX_LOD_LEVELS};        // 1 = force LOD0
            uint32_t flags{LOD_CONFIG_FLAG_HYSTERESIS};
            float    crossFadeDuration{0.25f};
            uint32_t forcedLod{0xFFFFFFFFu};         // 0xFFFFFFFF = automatic SSE; 0..3 = force specific LOD
        };
        static_assert(sizeof(LodConfigGpu) == 32);

        struct LodConfig {
            LodQualityPreset preset{LodQualityPreset::High};
            float    pixelErrorThreshold{1.5f};
            float    lodBias{0.0f};
            float    hysteresisRatio{0.15f};
            float    shadowTexelErrorThreshold{2.0f};
            uint32_t maxLods{MAX_LOD_LEVELS};
            bool     autoGenerateOnRegister{true};
            bool     enableHysteresis{true};
            bool     enableCrossFade{false};
            bool     debugColorizeLods{false};
            float    crossFadeDuration{0.25f};
            uint32_t forcedLod{0xFFFFFFFFu};

            bool enabled() const { return preset != LodQualityPreset::Disabled && maxLods > 1u; }

            LodConfigGpu toGpu() const {
                LodConfigGpu gpu{};
                gpu.pixelErrorThreshold = pixelErrorThreshold;
                gpu.lodBiasScale = std::exp2(lodBias);
                gpu.hysteresisRatio = enableHysteresis ? hysteresisRatio : 0.0f;
                gpu.shadowTexelErrorThreshold = shadowTexelErrorThreshold;
                gpu.maxLods = (preset == LodQualityPreset::Disabled) ? 1u : std::clamp(maxLods, 1u, MAX_LOD_LEVELS);
                gpu.flags = 0u;
                if (debugColorizeLods) gpu.flags |= LOD_CONFIG_FLAG_DEBUG_COLORIZE;
                if (enableCrossFade)   gpu.flags |= LOD_CONFIG_FLAG_CROSS_FADE;
                if (enableHysteresis)  gpu.flags |= LOD_CONFIG_FLAG_HYSTERESIS;
                gpu.crossFadeDuration = std::max(crossFadeDuration, 0.01f);
                gpu.forcedLod = forcedLod;
                return gpu;
            }

            static LodConfig FromPreset(LodQualityPreset p) {
                LodConfig c{};
                c.preset = p;
                switch (p) {
                    case LodQualityPreset::Disabled:
                        c.maxLods = 1u;
                        c.autoGenerateOnRegister = false;
                        break;
                    case LodQualityPreset::Low:
                        c.pixelErrorThreshold = 4.0f;
                        c.shadowTexelErrorThreshold = 4.0f;
                        c.maxLods = MAX_LOD_LEVELS;
                        break;
                    case LodQualityPreset::Medium:
                        c.pixelErrorThreshold = 2.5f;
                        c.shadowTexelErrorThreshold = 3.0f;
                        c.maxLods = MAX_LOD_LEVELS;
                        break;
                    case LodQualityPreset::High:
                        c.pixelErrorThreshold = 1.5f;
                        c.shadowTexelErrorThreshold = 2.0f;
                        c.maxLods = MAX_LOD_LEVELS;
                        break;
                    case LodQualityPreset::Ultra:
                        c.pixelErrorThreshold = 0.75f;
                        c.shadowTexelErrorThreshold = 1.25f;
                        c.maxLods = MAX_LOD_LEVELS;
                        break;
                }
                return c;
            }
        };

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
            uint32_t maxStorageImages{1024};

            // Unified 2D Shadow Atlas configuration (Disabled in LoadingPreset = 0 MB VRAM)
            ShadowConfig shadow{ShadowConfig::FromPreset(ShadowQualityPreset::High)};

            // Tier 1 LOD configuration (Disabled in LoadingPreset)
            LodConfig lod{LodConfig::FromPreset(LodQualityPreset::High)};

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
                cfg.maxStorageImages = 256;
                cfg.shadow = ShadowConfig::FromPreset(ShadowQualityPreset::Disabled);
                cfg.lod = LodConfig::FromPreset(LodQualityPreset::Disabled);
                return cfg;
            }
        };

    } // namespace Core
} // namespace Lu
