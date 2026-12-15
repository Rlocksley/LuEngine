#pragma once

#include "Global.hpp"
#include "Constant.hpp"
#include "RenderSceneConfig.hpp"
#include "Buffer.hpp"
#include "Image.hpp"
#include "Command.hpp"
#include "DescriptorSet.hpp"
#include "ComputePipeline.hpp"
#include "GraphicsPipeline.hpp"
#include "CameraPackage.hpp"
#include "TransformPackage.hpp"
#include "LightPackage.hpp"
#include "GeometryPackage.hpp"
#include "LodPackage.hpp"
#include "DepthMaps.hpp"
#include "Vertex.hpp"
#include "flecs.h"

#include <array>
#include <atomic>
#include <unordered_map>
#include <utility>
#include <vector>

namespace Lu {
    namespace Core {

        constexpr uint32_t VSM_MAX_MULTIMESH_DRAWS = 16384u;

        enum class VsmDebugMode : uint32_t {
            Off = 0,
            ClipmapHeatmap = 1,
            CacheStatus = 2,
            PageGrid = 3,
            AtlasInspector = 4
        };

        struct VsmStats {
            uint32_t activeVsmCount{0};
            uint32_t staticPagesCapacity{0};
            uint32_t staticPagesFree{0};
            uint32_t staticPagesCleared{0};
            uint32_t dynamicPagesCapacity{0};
            uint32_t dynamicPagesUsed{0};
            uint32_t staticDraws{0};
            uint32_t dynamicDraws{0};
            uint32_t skeletonDraws{0};
            uint32_t multiMeshStaticDraws{0};
            uint32_t multiMeshDynamicDraws{0};
        };

        // Runtime controls & zero-stall frame-delayed GPU telemetry accessors
        inline std::atomic<uint32_t>& VsmDebugModeState() {
            static std::atomic<uint32_t> mode{0u};
            return mode;
        }
        inline void SetVsmDebugMode(VsmDebugMode mode) {
            VsmDebugModeState().store(static_cast<uint32_t>(mode), std::memory_order_relaxed);
        }
        inline VsmDebugMode GetVsmDebugMode() {
            return static_cast<VsmDebugMode>(VsmDebugModeState().load(std::memory_order_relaxed));
        }

        // -1 = use preset default, 0 = 1-tap, 1 = 16-tap PCF, 2 = SMRT/PCSS
        inline std::atomic<int32_t>& VsmFilterModeOverride() {
            static std::atomic<int32_t> mode{-1};
            return mode;
        }
        inline void SetVsmFilterMode(int32_t mode) {
            VsmFilterModeOverride().store(mode, std::memory_order_relaxed);
        }
        inline int32_t GetVsmFilterModeOverride() {
            return VsmFilterModeOverride().load(std::memory_order_relaxed);
        }

        VsmStats GetLatestVsmStats();

        // Bit flags in VsmPageTableEntry.x (high 16 bits; low 16 bits = staticPhysIdx, 0xFFFF = none)
        constexpr uint32_t VSM_INVALID_PHYS_PAGE = 0xFFFFu;
        constexpr uint32_t VSM_FLAG_REQUESTED    = 1u << 16;
        constexpr uint32_t VSM_FLAG_STATIC_VALID = 1u << 17;
        constexpr uint32_t VSM_FLAG_STATIC_DIRTY = 1u << 18;
        constexpr uint32_t VSM_FLAG_HAS_DYNAMIC  = 1u << 19;

        // Per-frame uniform configuration shared across VSM compute, raster, and PBR shading passes.
        struct VsmConfigGpu {
            glm::mat4 invCameraViewProj{1.0f};
            uint32_t enabled{0};
            uint32_t activeVsmCount{0};
            uint32_t virtualPagesDim{VSM_VIRTUAL_PAGES_DIM};
            uint32_t pageSize{VSM_PAGE_SIZE};
            uint32_t staticPoolPagesX{1};
            uint32_t staticPoolPagesY{1};
            uint32_t dynamicPoolPagesX{1};
            uint32_t dynamicPoolPagesY{1};
            uint32_t frameNumber{0};
            uint32_t invalidationCount{0};
            uint32_t filterMode{2}; // 0 = 1-tap, 1 = 16-tap PCF, 2 = SMRT/PCSS
            float time{0.0f};
        };

        // Per-virtual-shadow-map projection and metadata (1 per spot, 6 per directional clipmap, 6 per point cubemap).
        struct VsmProjectionData {
            glm::mat4 view{1.0f};
            glm::mat4 proj{1.0f};
            glm::mat4 viewProj{1.0f};
            glm::vec4 frustumPlanes[6]{};
            glm::uvec4 meta{0u};             // x=lightIndex, y=mapType(0=point,1=spot,2=dir), z=pageTableOffset, w=hzbOffset
            glm::ivec4 pageOffsetFlags{0};   // xy=toroidalScrollOffset, z=virtualPagesDim, w=flags (BIT0=invalidateAll, BIT1=dynamicLight, BIT2=toroidalScroll)
            glm::ivec4 scrollDelta{0};       // xy=scrollDelta (newOrigin - prevOrigin), z=clipmapLevelOrFace, w=0
            glm::vec4 shadowParams{0.0f};    // x=sourceRadius, y=normalBias, z=depthBias, w=texelWorldSize
            glm::vec4 lightPosAndMaxDist{0.0f}; // xyz=lightWorldPos, w=maxShadowDistance
        };

        // Metadata for one physical page in the Static physical pool (LRU cache management).
        struct VsmPhysicalPageMeta {
            uint32_t ownerVsmId{0xFFFFFFFFu};
            uint32_t ownerPageXY{0xFFFFFFFFu}; // packed (tY << 16) | tX (toroidal slot)
            uint32_t lastUsedFrame{0};
            uint32_t state{0};                 // 0 = FREE, 1 = STATIC_CACHED
        };

        // Per-draw metadata consumed by vsm_mesh_standard.vert, vsm_skeleton_standard.vert, and vsm_multimesh_*.vert.
        struct VsmDrawInstanceData {
            uint32_t objectId{0};       // MeshId, SkeletonMeshId, or MultiMeshId
            uint32_t vsmId{0};          // Index in VsmProjectionData[]
            uint32_t virtualPageXY{0};  // packed (pageY << 16) | pageX (virtual page coords)
            uint32_t physicalPageXY{0}; // unused (resolved lock-free from pageTable in vertex shader)
        };

        // Global GPU atomic counters + indirect draw commands for tile-clear and tile-copy.
        struct VsmCountersGpu {
            VkDrawIndirectCommand clearTileCmd{3, 0, 0, 0};
            VkDrawIndirectCommand copyTileCmd{3, 0, 0, 0};
            uint32_t freeStaticCount{0};
            uint32_t freeStaticHead{0};
            uint32_t dynamicAllocCount{0};
            uint32_t mmVisibleInstanceCount{0};
            uint32_t staticDrawCount[VSM_MAX_PIPE_SLOTS]{};
            uint32_t dynamicDrawCount[VSM_MAX_PIPE_SLOTS]{};
            uint32_t skeletonDrawCount[VSM_MAX_PIPE_SLOTS]{};
            uint32_t mmStaticDrawCount[VSM_MAX_PIPE_SLOTS]{};
            uint32_t mmDynamicDrawCount[VSM_MAX_PIPE_SLOTS]{};
            VkDispatchIndirectCommand mmStaticCompactCmd[VSM_MAX_PIPE_SLOTS]{
                {0,1,1},{0,1,1},{0,1,1},{0,1,1},{0,1,1},{0,1,1},{0,1,1},{0,1,1}
            };
            VkDispatchIndirectCommand mmDynamicCompactCmd[VSM_MAX_PIPE_SLOTS]{
                {0,1,1},{0,1,1},{0,1,1},{0,1,1},{0,1,1},{0,1,1},{0,1,1},{0,1,1}
            };
        };

        // World-space bounding sphere of a mutated static entity (triggers localized static page invalidation).
        struct VsmInvalidationSphere {
            glm::vec4 sphere{0.0f}; // xyz = world center, w = radius (w < 0 means invalidate all)
        };

        // HZB entries per virtual map for 16x16 pages:
        // Level 0 (16x16) is in pageTable; HZB stores mip 1 (8x8=64), mip 2 (4x4=16),
        // mip 3 (2x2=4), mip 4 (1x1=1) => 85 uints per map.
        constexpr uint32_t VSM_HZB_STRIDE = 64u + 16u + 4u + 1u;

        class VirtualShadowPackage {
        public:
            VirtualShadowPackage(
                const VsmConfig& vsmConfig,
                const CameraPackage& camera,
                const LightPackage& lights,
                const TransformPackage& transforms,
                const GeometryPackage<Vertex::Mesh>& meshGeometry,
                const LodPackage& lod);
            ~VirtualShadowPackage();

            VirtualShadowPackage(const VirtualShadowPackage&) = delete;
            VirtualShadowPackage& operator=(const VirtualShadowPackage&) = delete;

            bool isEnabled() const { return config.enabled(); }

            // Assigns or updates contiguous VSM slot(s) for a shadow-casting light.
            // Returns {baseVsmId, mapCount} ({UINT32_MAX, 0} if disabled/non-shadow).
            std::pair<uint32_t, uint32_t> registerOrUpdateLight(
                flecs::entity_t entity,
                const Component::Light& light,
                const Component::ShadowSettings& settings);
            void unregisterLight(flecs::entity_t entity);

            // Records a world-space bounding sphere to invalidate cached static pages overlapping it.
            void pushStaticInvalidation(const glm::vec3& center, float radius);
            void invalidateAllStaticPages();

            // Must be called once after MeshPackage / SkeletonPackage are constructed.
            void bindMeshBuffer(const IBufferResource& meshBuffer);
            void bindSkeletonBuffers(
                const IBufferResource& skeletonMeshBuffer,
                const IBufferResource& skeletonMatrixBuffer,
                const GeometryPackage<Vertex::Skeleton>& skeletonGeometry);
            void bindMultiMeshBuffers(
                const IBufferResource& multiMeshBuffer,
                const IBufferResource& multiMeshParamsBuffer);

            // Registers or unregisters a custom VSM shadow vertex shader for a main pipeline ID.
            // Empty vsmVertexShader maps the pipeline to slot 0 (standard non-deforming VSM shader).
            void registerMeshVsmPipeline(
                uint32_t meshPipeId,
                const std::string& vsmVertexShader,
                VkCullModeFlags cullMode = VK_CULL_MODE_FLAG_BITS_MAX_ENUM);
            void unregisterMeshVsmPipeline(uint32_t meshPipeId);

            void registerSkeletonVsmPipeline(
                uint32_t skeletonPipeId,
                const std::string& vsmVertexShader,
                VkCullModeFlags cullMode = VK_CULL_MODE_FLAG_BITS_MAX_ENUM);
            void unregisterSkeletonVsmPipeline(uint32_t skeletonPipeId);

            void registerMultiMeshVsmPipeline(
                uint32_t multiMeshPipeId,
                const std::string& vsmVertexShader,
                VkCullModeFlags cullMode = VK_CULL_MODE_FLAG_BITS_MAX_ENUM);
            void unregisterMultiMeshVsmPipeline(uint32_t multiMeshPipeId);

            // Recomputes VsmProjectionData for active shadow lights (directional clipmaps, spot, 6-face point cubemaps).
            void prepareFrame(
                uint32_t frameIndex,
                const CameraPackage& camera,
                const LightPackage& lights,
                const TransformPackage& transforms);

            // Copies uniform/projection/invalidation data to GPU (called inside RenderScene::recordCopyAndTransfer).
            void copy(uint32_t frameIndex, const Command& cmd);

            // Executes Phases 4-10 on the GPU (after depth prepass + light_cull, before main opaque pass).
            void execute(
                uint32_t frameIndex,
                const GeometryPackage<Vertex::Mesh>& meshGeometry,
                uint32_t meshBufferSize,
                const GeometryPackage<Vertex::Skeleton>& skeletonGeometry,
                uint32_t skeletonMeshBufferSize,
                uint32_t multiMeshBufferSize,
                const Command& cmd);

            // Phase 12: Draws optional full-screen VSM debug visualization overlay (Clipmap/Cache/Grid/Atlas).
            void drawDebugOverlay(uint32_t frameIndex, const Command& cmd) const;

            void onSwapchainRecreated();

            // Getters for shading descriptor sets (MeshPackage, SkeletonPackage, MultiMeshPackage)
            const DualBuffer<VsmConfigGpu>& getConfigBuffer() const { return configBuffer; }
            const DualBuffer<VsmProjectionData>& getProjectionBuffer() const { return projectionBuffer; }
            const BufferGpu<glm::uvec2>& getPageTableBuffer() const { return pageTableBuffer; }
            VkSampler getNearestSampler() const { return nearestSampler; }
            const VkImageView& getStaticAtlasView() const { return staticAtlas.vkImageView; }
            const VkImageView& getDynamicAtlasView() const { return dynamicAtlas.vkImageView; }

        private:
            struct ShadowLightRecord {
                flecs::entity_t entity{0};
                uint32_t baseVsmId{0};
                uint32_t mapCount{0};
                Component::Light light{};
                Component::ShadowSettings settings{};
                // Per-submap cached state (up to 6 clipmap levels or 6 cubemap faces)
                std::array<glm::mat4, 6> prevViewProj{};
                std::array<glm::ivec2, 6> prevPageOrigin{};
                std::array<bool, 6> hasPrevState{};
                glm::vec3 prevLightDir{0.0f};
                float prevZSnap{0.0f};
                bool hasPrevDirState{false};
            };

            uint32_t allocateVsmRange(uint32_t count);
            void freeVsmRange(uint32_t base, uint32_t count);
            void recomputeActiveVsmUpperBound();

            void createSamplers();
            void createAtlases();
            void initializeGpuState();
            void createComputePipelines(
                const CameraPackage& camera,
                const LightPackage& lights,
                const TransformPackage& transforms,
                const GeometryPackage<Vertex::Mesh>& meshGeometry);
            void createRasterPipelines(const TransformPackage& transforms);

            static void extractFrustumPlanes(const glm::mat4& vp, glm::vec4 outPlanes[6]);
            static glm::mat4 makeReverseZOrtho(float halfExtent, float nearPlane, float farPlane);
            static glm::mat4 makeReverseZPerspective(float fovY, float aspect, float nearPlane, float farPlane);

            static void recordMemoryBarrier(
                VkCommandBuffer cmd,
                VkPipelineStageFlags srcStage,
                VkPipelineStageFlags dstStage,
                VkAccessFlags srcAccess,
                VkAccessFlags dstAccess);
            static void recordImageBarrier(
                VkCommandBuffer cmd,
                VkImage image,
                VkImageLayout oldLayout,
                VkImageLayout newLayout,
                VkPipelineStageFlags srcStage,
                VkPipelineStageFlags dstStage,
                VkAccessFlags srcAccess,
                VkAccessFlags dstAccess);

            VsmConfig config{};
            uint32_t frameCounter{0};
            bool atlasesInitialized{false};
            bool meshBufferBound{false};
            bool skeletonBuffersBound{false};
            bool multiMeshBuffersBound{false};
            bool pendingInvalidateAll{false};
            std::array<bool, MAX_FRAMES_IN_FLIGHT> telemetrySubmitted{};

            std::unordered_map<flecs::entity_t, ShadowLightRecord> shadowLights;
            std::vector<bool> slotOccupied;
            uint32_t activeVsmUpperBound{0};
            std::vector<VsmInvalidationSphere> pendingInvalidations;
            std::vector<std::pair<uint32_t, uint32_t>> pendingFreedVsmRanges;

            // Samplers & Physical Page Pool Atlases (1x1 dummy when Disabled)
            VkSampler nearestSampler{VK_NULL_HANDLE};
            Image staticAtlas{};
            Image dynamicAtlas{};

            // Core GPU Buffers
            DualBuffer<VsmConfigGpu> configBuffer;
            DualBuffer<VsmProjectionData> projectionBuffer;
            DualBuffer<VsmInvalidationSphere> invalidationBuffer;

            // Persistent GPU cache state (bufferCount = 1 so static cache persists across frames)
            BufferGpu<glm::uvec2> pageTableBuffer;
            BufferGpu<VsmPhysicalPageMeta> physicalMetaBuffer;
            BufferGpu<uint32_t> freeStaticPageList;
            BufferGpu<uint32_t> dirtyStaticPageList;
            BufferGpu<glm::uvec2> dynamicCopyList; // x = dynPhysIdx, y = staticPhysIdx (0xFFFF if none)
            BufferGpu<uint32_t> pageHzbBuffer;
            BufferGpu<VsmCountersGpu> countersBuffer;

            // Per-domain pipeline-ID -> VSM slot lookup tables (slot 0 = standard, 1..7 = custom)
            struct CustomVsmPipeKey {
                std::string vertexShader;
                VkCullModeFlags cullMode{VK_CULL_MODE_BACK_BIT};
            };
            std::vector<uint32_t> meshPipeToVsmSlot;
            std::vector<uint32_t> skeletonPipeToVsmSlot;
            std::vector<uint32_t> multiMeshPipeToVsmSlot;
            std::vector<CustomVsmPipeKey> meshVsmPipeKeys;
            std::vector<CustomVsmPipeKey> skeletonVsmPipeKeys;
            std::vector<CustomVsmPipeKey> multiMeshVsmPipeKeys;
            DualBuffer<uint32_t> meshPipeMapBuffer;
            DualBuffer<uint32_t> skeletonPipeMapBuffer;
            DualBuffer<uint32_t> multiMeshPipeMapBuffer;

            // Shadow draw indirect & per-draw metadata buffers (strided across VSM_MAX_PIPE_SLOTS)
            BufferGpu<VkDrawIndexedIndirectCommand> staticIndirectBuffer;
            BufferGpu<VsmDrawInstanceData> staticDrawDataBuffer;
            BufferGpu<VkDrawIndexedIndirectCommand> dynamicIndirectBuffer;
            BufferGpu<VsmDrawInstanceData> dynamicDrawDataBuffer;
            BufferGpu<VkDrawIndexedIndirectCommand> skeletonIndirectBuffer;
            BufferGpu<VsmDrawInstanceData> skeletonDrawDataBuffer;
            BufferGpu<VkDrawIndexedIndirectCommand> mmStaticIndirectBuffer;
            BufferGpu<VsmDrawInstanceData> mmStaticDrawDataBuffer;
            BufferGpu<VkDrawIndexedIndirectCommand> mmDynamicIndirectBuffer;
            BufferGpu<VsmDrawInstanceData> mmDynamicDrawDataBuffer;
            BufferGpu<uint32_t> mmVisibleInstancesBuffer;

            // Phase 12: Zero-stall per-frame host-visible telemetry readback
            std::array<BufferInterface<VsmCountersGpu>, MAX_FRAMES_IN_FLIGHT> telemetryReadback;

            // Cached references for deferred binding
            const TransformPackage* transformRef{nullptr};
            const GeometryPackage<Vertex::Mesh>* meshGeometryRef{nullptr};
            const LodPackage* lodRef{nullptr};

            // Compute Pipelines (Phases 4, 5, 6, 9)
            DescriptorSet invalidateDescrSet{};
            ComputePipeline invalidatePipe{};

            DescriptorSet markPagesDescrSet{};
            ComputePipeline markPagesPipe{};

            DescriptorSet pageManageDescrSet{};
            ComputePipeline pageManagePipe{};

            DescriptorSet allocPagesDescrSet{};
            ComputePipeline allocPagesPipe{};

            DescriptorSet buildHzbDescrSet{};
            ComputePipeline buildHzbPipe{};

            DescriptorSet cullMeshDescrSet{};
            ComputePipeline cullMeshPipe{};

            DescriptorSet cullSkeletonDescrSet{};
            ComputePipeline cullSkeletonPipe{};

            DescriptorSet cullMultiMeshDescrSet{};
            ComputePipeline cullMultiMeshPipe{};

            DescriptorSet compactMultiMeshStaticDescrSet{};
            DescriptorSet compactMultiMeshDynamicDescrSet{};
            ComputePipeline compactMultiMeshPipe{};

            // Graphics Pipelines (Phase 6, 9, 10, 12)
            DescriptorSet clearTileDescrSet{};
            GraphicsPipeline<Vertex::Glyph> clearTilePipe{};

            DescriptorSet copyTileDescrSet{};
            GraphicsPipeline<Vertex::Glyph> copyTilePipe{};

            DescriptorSet staticMeshRasterDescrSet{};
            DescriptorSet dynamicMeshRasterDescrSet{};
            std::array<GraphicsPipeline<Vertex::Mesh>, VSM_MAX_PIPE_SLOTS> meshRasterPipes{};
            uint32_t meshRasterPipeCount{0};

            DescriptorSet skeletonRasterDescrSet{};
            std::array<GraphicsPipeline<Vertex::Skeleton>, VSM_MAX_PIPE_SLOTS> skeletonRasterPipes{};
            uint32_t skeletonRasterPipeCount{0};

            DescriptorSet mmStaticRasterDescrSet{};
            DescriptorSet mmDynamicRasterDescrSet{};
            std::array<GraphicsPipeline<Vertex::Mesh>, VSM_MAX_PIPE_SLOTS> multiMeshRasterPipes{};
            uint32_t multiMeshRasterPipeCount{0};

            DescriptorSet debugOverlayDescrSet{};
            GraphicsPipeline<Vertex::Glyph> debugOverlayPipe{};
        };

    } // namespace Core
} // namespace Lu
