#pragma once

#include "Global.hpp"
#include "Constant.hpp"
#include "DescriptorPool.hpp"
#include "RenderSceneConfig.hpp"
#include "DeferredDeletionQueue.hpp"
#include "WorldRenderBridge.hpp"
#include "Command.hpp"
#include "CameraPackage.hpp"
#include "TransformPackage.hpp"
#include "GeometryPackage.hpp"
#include "LodPackage.hpp"
#include "LightPackage.hpp"
#include "ShadowPackage.hpp"
#include "MeshPackage.hpp"
#include "MultiMeshPackage.hpp"
#include "SkeletonPackage.hpp"
#include "TexturePackage.hpp"
#include "Camera2DPackage.hpp"
#include "Transform2DPackage.hpp"
#include "Clip2DPackage.hpp"
#include "FontPackage.hpp"
#include "TextPackage.hpp"
#include "Mesh2DPackage.hpp"
#include "Transparent2DPackage.hpp"
#include "WorldUIPackage.hpp"
#include "Noise3DPackage.hpp"
#include "VolumetricPackage.hpp"
#include "OitPackage.hpp"
#include "PostProcessPackage.hpp"

#include <atomic>
#include <deque>
#include <functional>
#include <memory>

namespace Lu {
    namespace Core {

        // Self-contained GPU world (all 3D/2D/skeleton/UI/light/OIT packages, its own
        // VkDescriptorPool, and its own DeferredDeletionQueue) paired with one WorldRenderBridge.
        // Renderer owns two independent RenderScenes: gameScene and loadingScene.
        class RenderScene {
        public:
            RenderScene(WorldRenderBridge& renderBridge, const RenderSceneConfig& sceneConfig);
            ~RenderScene();

            RenderScene(const RenderScene&) = delete;
            RenderScene& operator=(const RenderScene&) = delete;

            // Drains up to maxRequests from bridge.channel, applies triple buffers, and collects dirty
            // instances for frameIndex. Returns true if any ECS requests, MultiMesh uploads, or barriers
            // were processed (useful for the Background Render Worker to know when to submit uploads).
            bool processEcsRequests(uint32_t frameIndex,
                                    uint32_t maxRequests = MAX_ECS_REQUESTS_PROCESSED_PER_FRAME,
                                    bool flushAllMultiMesh = false);

            // Records ONLY CPU->GPU staging copies and compute transfers (no swapchain/framebuffer/depthMap).
            // Safe to run on the Background Render Worker Thread for the inactive RenderScene.
            void recordUploadsOnly(uint32_t frameIndex, const Command& cmd);

            // Records a complete frame (uploads + culling + depth prepass + light culling + 3D/OIT + 2D/UI)
            // into the currently acquired swapchain image.
            void recordFullFrame(uint32_t frameIndex, const Command& cmd);

            void flushDeletions(uint32_t frameIndex);
            void flushAllDeletions();
            void onSwapchainRecreated();

            // Barrier synchronization for Phase 5/6 LoadingBarrier handshake.
            // Holds the barrier token until all MAX_FRAMES_IN_FLIGHT frame slots have flushed
            // their dirty GPU transfers so no frame slot ever renders stale level data.
            uint64_t takePendingBarrierToken() {
                if (pendingUploadFrames > 0) {
                    return 0;
                }
                const uint64_t t = pendingBarrierToken;
                pendingBarrierToken = 0;
                return t;
            }
            void publishCompletedBarrier(uint64_t token) {
                if (token > 0) {
                    completedBarrierToken.store(token, std::memory_order_release);
                }
            }
            uint64_t getCompletedBarrierToken() const {
                return completedBarrierToken.load(std::memory_order_acquire);
            }

            WorldRenderBridge& getBridge() { return bridge; }
            const RenderSceneConfig& getConfig() const { return config; }

            using PreEcsRequestsHook = std::function<void(
                TexturePackage& textures,
                bool& markDescriptorsDirty)>;

            using PreRenderComputeHook = std::function<void(
                uint32_t frameIndex,
                const Command& cmd,
                TexturePackage& textures,
                bool& markDescriptorsDirty)>;

            void setPreEcsRequestsHook(PreEcsRequestsHook hook) {
                preEcsRequestsHook_ = std::move(hook);
            }

            void setPreRenderComputeHook(PreRenderComputeHook hook, std::function<void()> shutdownHook = {}) {
                preRenderComputeHook_ = std::move(hook);
                preRenderShutdownHook_ = std::move(shutdownHook);
            }

        private:
            struct Packages {
                CameraPackage camera;
                TransformPackage transform;
                LightPackage lights;
                GeometryPackage<Vertex::Mesh> meshGeometry;
                LodPackage lod;
                ShadowPackage shadow;
                TexturePackage texture;
                Noise3DPackage noise3D;
                MeshPackage mesh;
                MultiMeshPackage multiMesh;
                GeometryPackage<Vertex::Skeleton> skeletonGeometry;
                SkeletonPackage skeleton;

                Camera2DPackage camera2D;
                Transform2DPackage transform2D;
                Clip2DPackage clip2D;
                FontPackage font;
                TextPackage text;

                GeometryPackage<Vertex::Vertex2D> mesh2DGeometry;
                Mesh2DPackage mesh2D;
                Transparent2DPackage transparent2D;
                WorldUIPackage worldUI;
                VolumetricPackage volumetric;
                OitPackage oit;
                PostProcessPackage postProcess;

                explicit Packages(const RenderSceneConfig& cfg)
                    : camera(),
                      transform(),
                      lights(camera, transform),
                      meshGeometry(
                          cfg.maxMeshVertexBufferSize,
                          cfg.maxMeshIndexBufferSize,
                          cfg.maxVerticesPerMesh,
                          cfg.maxIndicesPerMesh,
                          cfg.maxMeshInfos),
                      lod(cfg.lod),
                      shadow(cfg.shadow, camera, lights, transform, meshGeometry, lod),
                      texture(),
                      noise3D(),
                      mesh(camera, lights, transform, texture, meshGeometry, shadow, lod),
                      multiMesh(camera, lights, transform, texture, meshGeometry, noise3D, shadow, lod),
                      skeletonGeometry(
                          cfg.maxSkeletonVertexBufferSize,
                          cfg.maxSkeletonIndexBufferSize,
                          cfg.maxVerticesPerSkeletonMesh,
                          cfg.maxIndicesPerSkeletonMesh,
                          cfg.maxSkeletonMeshInfos),
                      skeleton(camera, lights, transform, texture, skeletonGeometry, shadow, lod),
                      camera2D(),
                      transform2D(),
                      clip2D(),
                      font(camera2D, transform2D, clip2D, texture),
                      text(font),
                      mesh2DGeometry(
                          cfg.maxMesh2DVertexBufferSize,
                          cfg.maxMesh2DIndexBufferSize,
                          cfg.maxVerticesPerMesh2D,
                          cfg.maxIndicesPerMesh2D,
                          cfg.maxMesh2DInfos),
                      mesh2D(camera2D, transform2D, clip2D, texture, mesh2DGeometry),
                      transparent2D(),
                      worldUI(camera, transform, font, texture),
                      oit(),
                      postProcess() {
                    shadow.bindMeshBuffer(mesh.getMeshBuffer(), texture);
                    shadow.bindSkeletonBuffers(skeleton.getMeshBuffer(), skeleton.getSkeletonBuffer(), skeletonGeometry);
                    shadow.bindMultiMeshBuffers(multiMesh.getMultiMeshBuffer(), multiMesh.getMultiMeshParamsBuffer());
                }
            };

            WorldRenderBridge& bridge;
            RenderSceneConfig config;
            // Declared BEFORE pkg so it outlives all DescriptorSets allocated from it.
            SceneDescriptorPool descriptorPool;
            std::unique_ptr<Packages> pkg;
            std::deque<EcsRequest::CreateMultiMesh> pendingMultiMeshCreates;
            DeferredDeletionQueue deletionQueue;
            std::array<bool, MAX_FRAMES_IN_FLIGHT> descriptorWritesDirty{};
            uint64_t pendingBarrierToken{0};
            uint32_t pendingUploadFrames{0};
            std::atomic<uint64_t> completedBarrierToken{0};
            PreEcsRequestsHook preEcsRequestsHook_{};
            PreRenderComputeHook preRenderComputeHook_{};
            std::function<void()> preRenderShutdownHook_{};

            // Internal upload helper shared by recordUploadsOnly and recordFullFrame.
            Camera2D recordCopyAndTransfer(uint32_t frameIndex, const Command& cmd, bool prepareTransparent2D);

            static void beginRendering(uint32_t frameIndex, const Command& cmd, bool preserveColor = false, bool preserveDepth = false, bool resolveIfMsaa = true);
            static void beginCompositeRendering(const Command& cmd);
            static void endRendering(const Command& cmd);
            static void beginDepthPrepass(uint32_t frameIndex, const Command& cmd);
            static void endDepthPrepass(uint32_t frameIndex, const Command& cmd);
            static void clearDepth(const Command& cmd);

            static void copyBarrier(const Command& cmd);
            static void transferBarrier(const Command& cmd);
            static void cullBarrier(const Command& cmd);
            static void beginRendereringBarrier(const Command& cmd);
            static void recordImageBarrier(
                VkCommandBuffer commandBuffer,
                VkImage image,
                VkImageAspectFlags aspectMask,
                VkImageLayout oldLayout,
                VkImageLayout newLayout,
                VkPipelineStageFlags srcStage,
                VkPipelineStageFlags dstStage,
                VkAccessFlags srcAccess,
                VkAccessFlags dstAccess);
            static void recordBarrier(
                VkCommandBuffer commandBuffer,
                VkPipelineStageFlags srcStage,
                VkPipelineStageFlags dstStage,
                VkAccessFlags srcAccess,
                VkAccessFlags dstAccess);
        };

    } // namespace Core
} // namespace Lu
