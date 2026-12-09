#pragma once

#include "Global.hpp"
#include "flecs.h"
#include "Vertex.hpp"
#include "CameraPackage.hpp"
#include "TransformPackage.hpp"
#include "GeometryPackage.hpp"
#include "LightPackage.hpp"
#include "MeshPackage.hpp"
#include "MultiMeshPackage.hpp"
#include "SkeletonPackage.hpp"
#include "AnimationLibrary.hpp"
#include "TexturePackage.hpp"
#include "Camera2DPackage.hpp"
#include "Transform2DPackage.hpp"
#include "Clip2DPackage.hpp"
#include "FontPackage.hpp"
#include "TextPackage.hpp"
#include "Mesh2DPackage.hpp"
#include "Transparent2DPackage.hpp"
#include "OitPackage.hpp"
#include "DeferredDeletionQueue.hpp"
#include "WorldRenderBridge.hpp"
#include "FramerateMonitor.hpp"

namespace Lu{
    namespace Core{

    class Renderer{
        public:
            explicit Renderer(WorldRenderBridge& bridge);
            ~Renderer();
            void run(FramerateMonitor& framerateMonitor);
        private:

            void processEcsRequests();
            void record();
            VkResult submit();

            // Recreates the swapchain dependent core resources (incl. the depth maps)
            // and rebinds everything in the packages that references them.
            void recreateSwapchain();

            uint32_t frameIndex{0};
            WorldRenderBridge& bridge;
            std::array<Lu::Core::Command, MAX_FRAMES_IN_FLIGHT> command;

            CameraPackage camera;
            TransformPackage transform;            
            LightPackage lights;
            GeometryPackage<Vertex::Mesh> meshGeometry;
            TexturePackage texture;
            MeshPackage mesh;
            MultiMeshPackage multiMesh;
            GeometryPackage<Vertex::Skeleton> skeletonGeometry;
            SkeletonPackage skeleton;
            std::deque<EcsRequest::CreateMultiMesh> pendingMultiMeshCreates;

            // 2D: Camera2D, Transform2D, fonts (atlas, FontBuffer, font pipelines) and Text
            Camera2DPackage camera2D;
            Transform2DPackage transform2D;
            Clip2DPackage clip2D;
            FontPackage font;
            TextPackage text;

            // 2D meshes (GUI): geometry of the registered 2D shapes + the Mesh2D instances
            GeometryPackage<Vertex::Vertex2D> mesh2DGeometry;
            Mesh2DPackage mesh2D;
            Transparent2DPackage transparent2D;
            OitPackage oit;
            DeferredDeletionQueue deletionQueue;
            
            static void beginRendering(const Command& cmd, bool preserveColor = false, bool preserveDepth = false, bool resolveIfMsaa = true);
            static void beginCompositeRendering(const Command& cmd);
            static void endRendering(const Command& cmd);
            // Depth prepass into depthMaps.images[frameIndex] (sampled by the light culling).
            void beginDepthPrepass(const Command& cmd) const;
            void endDepthPrepass(const Command& cmd) const;
            // Clears the depth attachment of the running dynamic rendering (2D must not interfere with the 3D scene).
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
                VkAccessFlags dstAccess
            );
            static void recordBarrier(
                VkCommandBuffer commandBuffer,
                VkPipelineStageFlags srcStage,
                VkPipelineStageFlags dstStage,
                VkAccessFlags srcAccess,
                VkAccessFlags dstAccess
            );
        };


        
    }
}
