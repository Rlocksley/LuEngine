#pragma once

#include "Global.hpp"
#include "Constant.hpp"
#include "RenderSceneConfig.hpp"
#include "ShadowRectPacker.hpp"
#include "Buffer.hpp"
#include "Image.hpp"
#include "Command.hpp"
#include "Device.hpp"
#include "PhysicalDevice.hpp"
#include "DescriptorSet.hpp"
#include "ComputePipeline.hpp"
#include "GraphicsPipeline.hpp"
#include "CameraPackage.hpp"
#include "TransformPackage.hpp"
#include "LightPackage.hpp"
#include "GeometryPackage.hpp"
#include "LodPackage.hpp"
#include "instance/MeshInstance.hpp"
#include "component/Light.hpp"
#include "flecs.h"

#include <array>
#include <atomic>
#include <unordered_map>
#include <vector>

namespace Lu {
    namespace Core {

        // Runtime atomic overrides so visual examples / UI can toggle debug & PCF live.
        inline std::atomic<uint32_t> gShadowDebugModeOverride{0xFFFFFFFFu};
        inline std::atomic<uint32_t> gShadowPcfTapOverride{0u};

        inline void SetShadowDebugMode(uint32_t mode) { gShadowDebugModeOverride.store(mode, std::memory_order_relaxed); }
        inline uint32_t GetShadowDebugMode() { return gShadowDebugModeOverride.load(std::memory_order_relaxed); }
        inline void SetShadowPcfTapOverride(uint32_t taps) { gShadowPcfTapOverride.store(taps, std::memory_order_relaxed); }
        inline uint32_t GetShadowPcfTapOverride() { return gShadowPcfTapOverride.load(std::memory_order_relaxed); }

        struct ShadowStats {
            uint32_t activeShadowLights{0u};
            uint32_t occludedLightsSkipped{0u};
            uint32_t renderedViewsThisFrame{0u};
            uint32_t cachedViewsSkipped{0u};
            uint32_t atlasWidth{0u};
            uint32_t atlasHeight{0u};
            float atlasUtilizationPct{0.0f};
            float iterativeScaleFactor{1.0f};
        };

        inline std::atomic<uint32_t> gShadowStatActiveLights{0u};
        inline std::atomic<uint32_t> gShadowStatRenderedViews{0u};
        inline std::atomic<uint32_t> gShadowStatAtlasUtilX10{0u};
        inline std::atomic<uint32_t> gShadowStatScaleX100{100u};

        inline ShadowStats GetLatestShadowStats() {
            ShadowStats s{};
            s.activeShadowLights = gShadowStatActiveLights.load(std::memory_order_relaxed);
            s.renderedViewsThisFrame = gShadowStatRenderedViews.load(std::memory_order_relaxed);
            s.atlasUtilizationPct = static_cast<float>(gShadowStatAtlasUtilX10.load(std::memory_order_relaxed)) * 0.1f;
            s.iterativeScaleFactor = static_cast<float>(gShadowStatScaleX100.load(std::memory_order_relaxed)) * 0.01f;
            return s;
        }

        constexpr uint32_t SHADOW_MAX_TOTAL_MESH_DRAWS = 262144u;

        // GPU uniform layout mirrored in shader/shadow_common.glsl (32 bytes).
        struct alignas(16) ShadowConfigGpu {
            float atlasWidth{1.0f};
            float atlasHeight{1.0f};
            float rcpAtlasWidth{1.0f};
            float rcpAtlasHeight{1.0f};
            uint32_t enabled{0u};
            uint32_t tapCount{16u};
            uint32_t debugMode{0u};
            uint32_t activeLightCount{0u};
        };
        static_assert(sizeof(ShadowConfigGpu) == 32);

        // Per-shadow-casting-light GPU metadata mirrored in shader/shadow_common.glsl (64 bytes).
        struct alignas(16) ShadowLightData {
            glm::vec4 atlasMulAdd{0.0f};    // xy = (rectW, rectH) / atlasDim, zw = (rectX, rectY) / atlasDim
            glm::vec4 biasParams{0.0f};     // x = normalBias, y = depthBias, z = penumbraScale (sourceRadius), w = maxShadowDistance
            glm::vec4 cubeDepthRemap{0.0f}; // x = remapA, y = remapB, z = texelWorldSize, w = reserved
            uint32_t matrixOffset{0u};      // Base index into ShadowMatrix[] (Dir: N, Spot: 1, Point: unused)
            uint32_t lightType{0u};         // 0 = Point, 1 = Spot, 2 = Directional
            uint32_t cascadeCount{0u};      // 1..4 for Directional, 1 for Spot, 6 for Point
            uint32_t flags{0u};             // BIT0 = ValidThisFrame, BIT1 = StaticCached, bits[8..13] = visibleFaceMask
        };
        static_assert(sizeof(ShadowLightData) == 64);

        // Per-shadow-view GPU data for 16-viewport compute culling & vertex shader routing (208 bytes).
        struct alignas(16) ShadowView {
            glm::mat4 viewProj{1.0f};
            glm::vec4 frustumPlanes[6]{};
            glm::vec4 lightPosAndRange{0.0f}; // xyz = light world pos, w = range (0 for directional)
            glm::vec4 viewportRect{0.0f};     // xy = pixel offset (x, y), zw = pixel size (w, h)
            uint32_t lightType{0u};
            uint32_t cascadeOrFace{0u};
            uint32_t lodBiasBits{0u};
            uint32_t flags{0u};
        };
        static_assert(sizeof(ShadowView) == 208);

        struct ShadowMeshDrawItem {
            uint32_t meshId{0u};
            uint32_t viewportIndex{0u};
        };
        static_assert(sizeof(ShadowMeshDrawItem) == 8);

        struct ShadowCullPush {
            uint32_t batchIndex{0u};
            uint32_t viewStart{0u};
            uint32_t viewCount{0u};
            uint32_t meshCount{0u};
            uint32_t sliceOffset{0u};
            uint32_t sliceCapacity{0u};
        };

        struct ShadowDrawPush {
            uint32_t viewStart{0u};
        };

        struct ShadowEmptyVertex {
            static VkVertexInputBindingDescription getBindingDescription() {
                VkVertexInputBindingDescription b{};
                b.binding = 0;
                b.stride = 0;
                b.inputRate = VK_VERTEX_INPUT_RATE_VERTEX;
                return b;
            }
            static std::vector<VkVertexInputAttributeDescription> getAttributeDescriptions() { return {}; }
            static std::vector<VkVertexInputAttributeDescription> getDepthAttributeDescriptions() { return {}; }
        };

        class ShadowPackage {
        public:
            ShadowPackage(const ShadowConfig& config,
                          const CameraPackage& camera,
                          const LightPackage& lights,
                          const TransformPackage& transforms,
                          const GeometryPackage<Vertex::Mesh>& meshGeometry,
                          const LodPackage& lod);
            ~ShadowPackage();

            ShadowPackage(const ShadowPackage&) = delete;
            ShadowPackage& operator=(const ShadowPackage&) = delete;

            bool isEnabled() const { return config.enabled(); }
            const ShadowConfig& getConfig() const { return config; }
            const ShadowStats& getStats() const { return stats; }

            // Descriptor getters for 3D rendering packages (Mesh, Skeleton, MultiMesh).
            const DualBuffer<ShadowConfigGpu>& getConfigBuffer() const { return configBuffer; }
            const DualBuffer<ShadowLightData>& getLightDataBuffer() const { return lightDataBuffer; }
            const DualBuffer<glm::mat4>& getMatrixBuffer() const { return matrixBuffer; }
            VkSampler getCompareSampler() const { return shadowCompareSampler; }
            VkSampler getNearestSampler() const { return shadowNearestSampler; }
            VkImageView getAtlasView() const { return shadowAtlas.vkImageView; }
            VkImage getAtlasImage() const { return shadowAtlas.vkImage; }

            // Late buffer binding called from RenderScene::Packages constructor after MeshPackage exists.
            void bindMeshBuffer(const SlotBuffer<Mesh>& meshBuffer);

            // ECS light lifecycle registration (returns dense shadowIndex in [0..SHADOW_MAX_LIGHTS-1],
            // or 0xFFFFFFFFu if shadows are disabled / light does not cast shadows / capacity full).
            uint32_t registerOrUpdateLight(flecs::entity_t entity,
                                           const Component::Light& light,
                                           uint32_t transformId,
                                           const Component::ShadowSettings& settings);
            void unregisterLight(flecs::entity_t entity);

            // Runtime hooks wired from RenderScene.
            void onSwapchainRecreated();
            void prepareFrame(uint32_t frameIndex);
            void copy(uint32_t frameIndex, const Command& command);
            void execute(uint32_t frameIndex,
                         const GeometryPackage<Vertex::Mesh>& meshGeometry,
                         uint32_t meshBufferSize,
                         const Command& command);
            void drawDebugOverlay(uint32_t frameIndex, const Command& command);

            void setDebugMode(uint32_t mode) { config.debugMode = mode; }
            void setPcfTapCount(uint32_t taps) { config.pcfTapCount = taps; }

        private:
            struct RegisteredLight {
                flecs::entity_t entity{0};
                Component::Light light{};
                Component::ShadowSettings settings{};
                uint32_t transformId{0};
                uint32_t shadowIndex{0xFFFFFFFFu};
            };

            struct ShadowBatch {
                uint32_t viewStart{0u};
                uint32_t viewCount{0u};
            };

            ShadowConfig config;
            const CameraPackage& camera;
            const LightPackage& lights;
            const TransformPackage& transforms;
            const GeometryPackage<Vertex::Mesh>& meshGeometry;
            const LodPackage& lod;

            VkFormat resolvedAtlasFormat{VK_FORMAT_D16_UNORM};
            Image shadowAtlas;
            VkImageLayout atlasLayout{VK_IMAGE_LAYOUT_UNDEFINED};
            VkSampler shadowCompareSampler{VK_NULL_HANDLE};
            VkSampler shadowNearestSampler{VK_NULL_HANDLE};

            DualBuffer<ShadowConfigGpu> configBuffer;
            DualBuffer<ShadowLightData> lightDataBuffer;
            DualBuffer<glm::mat4> matrixBuffer;
            DualBuffer<ShadowView> viewBuffer;

            // GPU-driven 16-viewport mesh shadow culling & rasterization resources.
            BufferGpu<ShadowMeshDrawItem> meshVisibleItems;
            BufferGpu<VkDrawIndexedIndirectCommand> meshIndirectDraws;
            BufferGpu<uint32_t> meshDrawCounts;
            DescriptorSet meshCullDescrSet;
            ComputePipeline meshCullPipe;
            DescriptorSet meshDrawDescrSet;
            GraphicsPipeline<Vertex::Mesh> meshDrawPipe;
            bool meshPipelinesReady{false};

            // Debug PiP overlay pipeline.
            DescriptorSet debugDescrSet;
            GraphicsPipeline<ShadowEmptyVertex> debugPipe;
            bool debugPipelineReady{false};

            ShadowRectPacker rectPacker;
            std::unordered_map<flecs::entity_t, uint32_t> entityToSlot;
            std::vector<RegisteredLight> registeredLights;
            std::vector<uint32_t> freeSlots;

            std::vector<ShadowLightData> cpuLightData;
            std::vector<glm::mat4> cpuMatrices;
            std::vector<ShadowView> cpuViews;
            std::vector<ShadowBatch> cpuBatches;
            uint32_t usedAtlasWidth{0u};
            uint32_t usedAtlasHeight{0u};
            ShadowConfigGpu cpuConfig{};
            ShadowStats stats{};

            void createSamplers();
            void allocateAtlas(uint32_t width, uint32_t height);
            void createDebugOverlayPipeline();
            void transitionAtlas(VkCommandBuffer cb,
                                 VkImageLayout newLayout,
                                 VkPipelineStageFlags srcStage,
                                 VkPipelineStageFlags dstStage,
                                 VkAccessFlags srcAccess,
                                 VkAccessFlags dstAccess);
            void appendViewToBatches(const ShadowView& view);
        };

    } // namespace Core
} // namespace Lu
