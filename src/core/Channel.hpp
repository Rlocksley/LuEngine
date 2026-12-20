#pragma once

#include <algorithm>
#include "Global.hpp"
#include "flecs.h"
#include "component/Transform.hpp"
#include "component/Material.hpp"
#include "component/MultiMesh.hpp"
#include "component/Light.hpp"
#include "CameraData.hpp"
#include "Camera2DData.hpp"
#include "component/Transform2D.hpp"
#include "component/Text2D.hpp"
#include "component/WorldUI.hpp"
#include "component/Mesh2D.hpp"
#include "component/Clip2D.hpp"
#include "Vertex.hpp"
#include "Texture.hpp"
#include "FontAtlas.hpp"
#include "AnimationLibrary.hpp"
#include "PipelineConfig.hpp"
#include "LodBuilder.hpp"
#include "RenderSceneConfig.hpp"

namespace Lu{

    namespace EcsRequest{
        struct CreateTransform{
            flecs::entity_t entity;            
            Component::WorldTransform transform;
        };

        struct UpdateTransform{
            flecs::entity_t entity;            
            Component::WorldTransform transform;
        };

        struct DestroyTransform{
            flecs::entity_t entity;            
        };

        // MeshTransform of an entity: gets its own slot in the GPU transform buffer.
        struct CreateMeshTransform{
            flecs::entity_t entity;            
            Component::MeshTransform transform;
        };

        struct UpdateMeshTransform{
            flecs::entity_t entity;            
            Component::MeshTransform transform;
        };

        struct DestroyMeshTransform{
            flecs::entity_t entity;            
        };

        struct Material{
            flecs::entity_t textures[5]{};
            glm::vec4 albedo{1.f, 1.f, 1.f, 1.f};
            glm::vec4 ambient{0.f, 0.f, 0.f, 0.f};
            glm::vec4 emission{0.f,0.f,0.f,0.f};
            float roughness{0.f};
            float metallic{0.f};

            Material(const Component::Material& material):
            albedo(material.albedo),
            ambient(material.ambient),
            emission(material.emission),
            roughness(material.roughness),
            metallic(material.metallic)
            {
                for(uint32_t i = 0; i < 5; i++){
                    textures[i] = material.textures[i].id();
                }
            }
        };

        struct CreateMesh{
            flecs::entity_t parent;
            flecs::entity_t entity;            
            flecs::entity_t mesh;            
            flecs::entity_t pipe;
            Material material;
            uint32_t flags{1u}; // BIT0=CastShadow, BIT1=IsStatic, BIT2=AlphaTested, BIT3=TwoSidedShadow
        };


        struct DestroyMesh{
            flecs::entity_t entity;            
        };

        struct CreateMultiMesh{
            flecs::entity_t parent;
            flecs::entity_t entity;            
            flecs::entity_t mesh;            
            flecs::entity_t computePipe;
            flecs::entity_t pipe;
            glm::vec4 cullSphere;
            std::vector<Component::MultiMeshInstance> instances;
            Core::MultiMeshRawPayload rawPayload{};
            Component::MultiMeshMode mode{Component::MultiMeshMode::Static};
            Component::MultiMeshInstanceFormat format{Component::MultiMeshInstanceFormat::Full256};
            bool castShadows{true};
        };

        struct UpdateMultiMeshParams{
            flecs::entity_t entity;
            Core::MultiMeshParams params;
        };

        struct DestroyMultiMesh{
            flecs::entity_t entity;            
        };

        struct CreateLight{
            flecs::entity_t parent;
            flecs::entity_t entity;
            Component::Light light;
            Component::ShadowSettings shadowSettings{};
        };

        struct DestroyLight{
            flecs::entity_t entity;
        };

        struct UpdateCamera{
            CameraData cameraData;
        };

        // ---- 2D / text ---------------------------------------------------------------
        // CreateTransform2D is an upsert (like CreateTransform). UpdateTransform2D is normally sent through the
        // Transform2D triple buffer (TripleBuffers.hpp); it is also accepted through the channel.
        struct CreateTransform2D{
            flecs::entity_t entity;
            Component::WorldTransform2D transform;
        };

        struct UpdateTransform2D{
            flecs::entity_t entity;
            Component::WorldTransform2D transform;
        };

        struct DestroyTransform2D{
            flecs::entity_t entity;
        };

        struct CreateClip2D { flecs::entity_t entity; Component::Clip2D clip; };
        struct DestroyClip2D { flecs::entity_t entity; };

        // Upsert: the first request creates the text, later requests for the same entity update it
        // (new string -> the n Font structs in the FontBuffer are re-allocated if n changed).
        struct CreateText{
            flecs::entity_t parent;     // entity with the Transform2D
            flecs::entity_t entity;     // entity with the Text component
            flecs::entity_t font;       // registered font
            flecs::entity_t pipe;       // registered font pipeline
            std::string text;
            glm::vec4 color;
            float size;
            float lineSpacing;
            TextAlign align;
            float maxWidth;             // 0 = no word wrapping
            flecs::entity_t clip;       // Clip2D entity, 0 = none
        };

        struct DestroyText{
            flecs::entity_t entity;
        };

        // Upsert: the first request creates the Mesh2D, later requests for the same entity update it.
        struct CreateMesh2D{
            flecs::entity_t parent;     // entity with the Transform2D (+ Transform2DGpu)
            flecs::entity_t entity;     // entity with the Mesh2D component
            flecs::entity_t mesh;       // registered 2D geometry
            flecs::entity_t pipe;       // registered Mesh2D pipeline
            flecs::entity_t texture;    // 0 = none
            glm::vec4 color;
            glm::vec4 uvRect;
            glm::vec4 params;
            flecs::entity_t clip;       // Clip2D entity, 0 = none
            glm::vec4 extra{0.f, 0.f, 0.f, 0.f};
        };

        struct DestroyMesh2D{
            flecs::entity_t entity;
        };

        struct UpdateCamera2D{
            Camera2DData cameraData;
        };

        // ---- skeletons ------------------------------------------------------------
        // CreateSkeleton / CreateSkeletonMesh are "upsert": the first request creates the
        // GPU object, later requests for the same entity update it (new asset, material,
        // pipeline, attach node, ...). Poses are NOT sent as requests but through the
        // skeleton pose triple buffer (see TripleBuffers.hpp) as UpdateSkeletonPose headers.
        struct CreateSkeleton{
            flecs::entity_t entity;     // parent entity (owns Transform + Skeleton)
            flecs::entity_t asset;      // skeleton asset entity (registered by loadSkeletonModel)
        };

        struct DestroySkeleton{
            flecs::entity_t entity;
        };

        struct CreateSkeletonMesh{
            flecs::entity_t parent;     // entity with Transform + Skeleton
            flecs::entity_t entity;
            flecs::entity_t mesh;       // skeleton geometry entity
            flecs::entity_t pipe;
            Material material;
            uint32_t nodeIndex;         // UINT32_MAX = deformed, otherwise attached to that node
        };

        struct DestroySkeletonMesh{
            flecs::entity_t entity;
        };

        // Header of one skeleton pose inside a SkeletonPoseSnapshot.
        struct UpdateSkeletonPose{
            flecs::entity_t entity{0};
            uint32_t firstPose{0};
            uint32_t nodeCount{0};
        };

        // ---- Resource Registration & Unregistration --------------------------------
        struct RegisterMeshGeometry {
            flecs::entity_t entity;
            std::vector<Vertex::Mesh> vertices;
            std::vector<uint32_t> indices;
            std::vector<Core::GeometryLodSlice> lodSlices{};
        };
        struct UnregisterMeshGeometry { flecs::entity_t entity; };

        struct RegisterMesh2DGeometry {
            flecs::entity_t entity;
            std::vector<Vertex::Vertex2D> vertices;
            std::vector<uint32_t> indices;
        };
        struct UnregisterMesh2DGeometry { flecs::entity_t entity; };

        struct RegisterSkeletonGeometry {
            flecs::entity_t entity;
            std::vector<Vertex::Skeleton> vertices;
            std::vector<uint32_t> indices;
            std::vector<Core::GeometryLodSlice> lodSlices{};
        };
        struct UnregisterSkeletonGeometry { flecs::entity_t entity; };

        // Live runtime update of the RenderScene's Tier 1 LOD configuration.
        struct UpdateLodConfig {
            Core::LodConfig config;
        };

        struct RegisterSkeletonAsset {
            flecs::entity_t entity;
            Core::SkeletonAsset asset;
        };
        struct UnregisterSkeletonAsset { flecs::entity_t entity; };

        struct RegisterTexture {
            flecs::entity_t entity;
            Core::TextureCpu texture;
        };
        struct UnregisterTexture { flecs::entity_t entity; };

        struct RegisterFont {
            flecs::entity_t fontEntity;
            flecs::entity_t atlasEntity;
            Core::FontAtlas atlas;
            std::string debugName;
        };
        struct UnregisterFont {
            flecs::entity_t fontEntity;
            flecs::entity_t atlasEntity;
        };

        struct RegisterMeshPipe { flecs::entity_t entity; GraphicsPipelineConfig config; };
        struct RegisterTransparentMeshPipe { flecs::entity_t entity; TransparentGraphicsPipelineConfig config; };
        struct UnregisterMeshPipe { flecs::entity_t entity; };

        struct RegisterSkeletonPipe { flecs::entity_t entity; GraphicsPipelineConfig config; };
        struct RegisterTransparentSkeletonPipe { flecs::entity_t entity; TransparentGraphicsPipelineConfig config; };
        struct UnregisterSkeletonPipe { flecs::entity_t entity; };

        struct RegisterMultiMeshPipe { flecs::entity_t entity; GraphicsPipelineConfig config; };
        struct RegisterTransparentMultiMeshPipe { flecs::entity_t entity; TransparentGraphicsPipelineConfig config; };
        struct RegisterVolumetricMultiMeshPipe { flecs::entity_t entity; VolumetricGraphicsPipelineConfig config; };
        struct UnregisterMultiMeshPipe { flecs::entity_t entity; };

        struct RegisterMultiMeshComputePipe { flecs::entity_t entity; ComputePipelineConfig config; };
        struct UnregisterMultiMeshComputePipe { flecs::entity_t entity; };

        struct RegisterMesh2DPipe { flecs::entity_t entity; Graphics2DPipelineConfig config; };
        struct RegisterTransparentMesh2DPipe { flecs::entity_t entity; TransparentGraphics2DPipelineConfig config; };
        struct UnregisterMesh2DPipe { flecs::entity_t entity; };

        struct RegisterFontPipe { flecs::entity_t entity; TransparentGraphics2DPipelineConfig config; };
        struct UnregisterFontPipe { flecs::entity_t entity; };

        // ---- World-Space 2D UI (WorldSpaceUIStrategy) ------------------------
        // UpsertWorldSprite / UpsertWorldText require ownerTransformEntity to have Component::TransformGpu.
        struct UpsertWorldSprite {
            flecs::entity_t entity{0};
            flecs::entity_t ownerTransformEntity{0}; // entity registered in TransformPackage (mandatory)
            Component::WorldAnchor3D anchor{};
            Component::WorldSprite3D sprite{};
            flecs::entity_t texture{0};              // 0 = none / SDF mode
            glm::vec3 animOffsetDelta{0.0f};
            glm::vec2 animScreenOffsetDelta{0.0f};
            glm::vec2 animScaleMul{1.0f, 1.0f};
            float animRotationOffset{0.0f};
            float animAlphaMul{1.0f};
        };

        struct DestroyWorldSprite {
            flecs::entity_t entity{0};
        };

        struct UpsertWorldText {
            flecs::entity_t entity{0};
            flecs::entity_t ownerTransformEntity{0}; // entity registered in TransformPackage (mandatory)
            Component::WorldAnchor3D anchor{};
            Component::WorldText3D text{};
            flecs::entity_t font{0};                 // registered via App::registerFont
            glm::vec3 animOffsetDelta{0.0f};
            glm::vec2 animScreenOffsetDelta{0.0f};
            glm::vec2 animScaleMul{1.0f, 1.0f};
            float animRotationOffset{0.0f};
            float animAlphaMul{1.0f};
            uint32_t revealCount{UINT32_MAX};
        };

        struct DestroyWorldText {
            flecs::entity_t entity{0};
        };

        // FIFO synchronization barrier processed after all prior requests & GPU uploads complete.
        struct LoadingBarrier { uint64_t token{0}; };

        using EcsRequest = std::variant<
            CreateTransform, DestroyTransform, CreateMeshTransform, DestroyMeshTransform,
            CreateMesh, DestroyMesh, CreateMultiMesh, UpdateMultiMeshParams, DestroyMultiMesh,
            CreateLight, DestroyLight, UpdateCamera,
            CreateSkeleton, DestroySkeleton, CreateSkeletonMesh, DestroySkeletonMesh,
            CreateTransform2D, UpdateTransform2D, DestroyTransform2D,
            CreateClip2D, DestroyClip2D, CreateText, DestroyText, UpdateCamera2D,
            CreateMesh2D, DestroyMesh2D,
            RegisterMeshGeometry, UnregisterMeshGeometry,
            RegisterMesh2DGeometry, UnregisterMesh2DGeometry,
            RegisterSkeletonGeometry, UnregisterSkeletonGeometry,
            RegisterSkeletonAsset, UnregisterSkeletonAsset,
            RegisterTexture, UnregisterTexture,
            RegisterFont, UnregisterFont,
            RegisterMeshPipe, RegisterTransparentMeshPipe, UnregisterMeshPipe,
            RegisterSkeletonPipe, RegisterTransparentSkeletonPipe, UnregisterSkeletonPipe,
            RegisterMultiMeshPipe, RegisterTransparentMultiMeshPipe, RegisterVolumetricMultiMeshPipe, UnregisterMultiMeshPipe,
            RegisterMultiMeshComputePipe, UnregisterMultiMeshComputePipe,
            RegisterMesh2DPipe, RegisterTransparentMesh2DPipe, UnregisterMesh2DPipe,
            RegisterFontPipe, UnregisterFontPipe,
            UpsertWorldSprite, DestroyWorldSprite,
            UpsertWorldText, DestroyWorldText,
            UpdateLodConfig,
            LoadingBarrier>;

    }

    class Channel{
        private:
            std::vector<EcsRequest::EcsRequest> requestQueue;
            std::vector<EcsRequest::EcsRequest> transferredRequests;
            std::mutex queueMutex;

        public:
            void send(const EcsRequest::EcsRequest& request){
                std::lock_guard<std::mutex> lock(queueMutex);
                requestQueue.push_back(request);
            }

            void send(EcsRequest::EcsRequest&& request){
                std::lock_guard<std::mutex> lock(queueMutex);
                requestQueue.push_back(std::move(request));
            }

            void send(const std::vector<EcsRequest::EcsRequest>& requests){
                std::lock_guard<std::mutex> lock(queueMutex);
                requestQueue.reserve(requestQueue.size() + requests.size());
                requestQueue.insert(requestQueue.end(), requests.begin(), requests.end());
            }

            void send(std::vector<EcsRequest::EcsRequest>&& requests){
                std::lock_guard<std::mutex> lock(queueMutex);
                requestQueue.reserve(requestQueue.size() + requests.size());
                requestQueue.insert(requestQueue.end(),
                    std::make_move_iterator(requests.begin()),
                    std::make_move_iterator(requests.end()));
            }

            // Publish all requests produced during one ECS frame together.
            // Requests sent after this call stay private until the next PostFrame.
            void transfer(){
                std::lock_guard<std::mutex> lock(queueMutex);
                transferredRequests.reserve(transferredRequests.size() + requestQueue.size());
                transferredRequests.insert(transferredRequests.end(),
                    std::make_move_iterator(requestQueue.begin()),
                    std::make_move_iterator(requestQueue.end()));
                requestQueue.clear();
            }

            // Drain at most maxRequests from the PostFrame-published request queue.
            std::vector<EcsRequest::EcsRequest> drain(uint32_t maxRequests){
                std::lock_guard<std::mutex> lock(queueMutex);
                const size_t requestCount = std::min<size_t>(transferredRequests.size(), maxRequests);
                std::vector<EcsRequest::EcsRequest> requests;
                requests.reserve(requestCount);
                for(size_t index = 0; index < requestCount; ++index){
                    requests.push_back(std::move(transferredRequests[index]));
                }
                transferredRequests.erase(transferredRequests.begin(), transferredRequests.begin() + requestCount);
                return requests;
            }
    };

    inline thread_local Channel* gThreadChannel{nullptr};
    inline std::atomic<Channel*> gDefaultChannel{nullptr};

    inline Channel& GetChannel(){
        if (gThreadChannel) return *gThreadChannel;
        if (Channel* def = gDefaultChannel.load(std::memory_order_acquire)) return *def;
        static Channel channel;
        return channel;
    }
}
