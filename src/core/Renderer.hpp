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
#include "Channel.hpp"
#include "FramerateMonitor.hpp"

namespace Lu{
    namespace Core{

    class Renderer{
        public:
            Renderer();
            ~Renderer();
            void run(FramerateMonitor& framerateMonitor);

            using MeshPipeEntity = flecs::entity_t;
            void createMeshPipe(const MeshPipeEntity entity, const GraphicsPipelineConfig& config);
            void createTransparentMeshPipe(const MeshPipeEntity entity, const TransparentGraphicsPipelineConfig& config);

            using MeshGeometryEntity = flecs::entity_t;
            void createMeshGeometry(const MeshGeometryEntity entity, const std::vector<Vertex::Mesh>& vb, const std::vector<uint32_t> ib);

            using SkeletonPipeEntity = flecs::entity_t;
            void createSkeletonPipe(const SkeletonPipeEntity entity, const GraphicsPipelineConfig& config);
            void createTransparentSkeletonPipe(const SkeletonPipeEntity entity, const TransparentGraphicsPipelineConfig& config);

            using SkeletonGeometryEntity = flecs::entity_t;
            void createSkeletonGeometry(const SkeletonGeometryEntity entity, const std::vector<Vertex::Skeleton>& vb, const std::vector<uint32_t>& ib);

            using SkeletonAssetEntity = flecs::entity_t;
            void createSkeletonAsset(const SkeletonAssetEntity entity, const SkeletonAsset& asset);

            using MultiMeshPipeEntity = flecs::entity_t;
            void createMultiMeshPipe(const MultiMeshPipeEntity entity, const GraphicsPipelineConfig& config);
            void createTransparentMultiMeshPipe(const MultiMeshPipeEntity entity, const TransparentGraphicsPipelineConfig& config);
            
            using MultiMeshComputePipeEntity = flecs::entity_t;
            void createMultiMeshComputePipe(const MultiMeshComputePipeEntity entity, const ComputePipelineConfig& config);

            using FontPipeEntity = flecs::entity_t;
            void createFontPipe(const FontPipeEntity entity, const TransparentGraphics2DPipelineConfig& config);

            // Rasterizes the font into an atlas that is registered as texture `atlasEntity`.
            using FontEntity = flecs::entity_t;
            void createFont(const FontEntity entity, const flecs::entity_t atlasEntity, const FontConfig& config);
            TextMetrics measureText(const FontEntity entity, const std::string& textStr,
                                    const float size, const float lineSpacing = 1.0f, const float maxWidth = 0.0f) const;
            size_t hitTestTextCaret(const FontEntity entity, const std::string& textStr,
                                    const float size, const float localX) const;

            using Mesh2DPipeEntity = flecs::entity_t;
            void createMesh2DPipe(const Mesh2DPipeEntity entity, const Graphics2DPipelineConfig& config);
            void createTransparentMesh2DPipe(const Mesh2DPipeEntity entity, const TransparentGraphics2DPipelineConfig& config);

            using Mesh2DGeometryEntity = flecs::entity_t;
            void createMesh2DGeometry(const Mesh2DGeometryEntity entity, const std::vector<Vertex::Vertex2D>& vb, const std::vector<uint32_t>& ib);

            using TextureEntity = flecs::entity_t;
            void createTexture(const TextureEntity entity, const std::string& filePath);
            void createTexture(const TextureEntity entity, TextureCpu&& texture);
        private:

            void processEcsRequests();
            void record();
            VkResult submit();

            // Recreates the swapchain dependent core resources (incl. the depth maps)
            // and rebinds everything in the packages that references them.
            void recreateSwapchain();

            uint32_t frameIndex{0};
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
