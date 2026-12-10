#pragma once
#include "TripleBuffer.hpp"
#include "Channel.hpp"
#include "instance/TransformInstance.hpp"
#include "instance/SkeletonInstance.hpp"
#include "instance/MultiMeshInstance.hpp"
#include "Constant.hpp"
#include <atomic>

namespace Lu{
    namespace Core{
        inline TripleBuffer<std::vector<EcsRequest::UpdateTransform>>& GetTransformTripleBuffer(){
        static TripleBuffer<std::vector<EcsRequest::UpdateTransform>> transforms;
        return transforms;
    }

        // Same as above, for the MeshTransform components (local transform of the meshes).
        inline TripleBuffer<std::vector<EcsRequest::UpdateMeshTransform>>& GetMeshTransformTripleBuffer(){
            static TripleBuffer<std::vector<EcsRequest::UpdateMeshTransform>> meshTransforms;
            return meshTransforms;
        }

        // Same as above, for the Transform2D components.
        inline TripleBuffer<std::vector<EcsRequest::UpdateTransform2D>>& GetTransform2DTripleBuffer(){
            static TripleBuffer<std::vector<EcsRequest::UpdateTransform2D>> transforms2D;
            return transforms2D;
        }

        // One ECS frame of skeleton poses. Both arrays are allocated once at full capacity.
        // The ECS worker threads reserve space with the two atomic cursors and write
        // their blended local poses directly into `poses` (no vectors, no locks); a single
        // publish step then stores the counts. The renderer reads the latest snapshot.
        struct SkeletonPoseSnapshot {
            std::vector<EcsRequest::UpdateSkeletonPose> headers;
            std::vector<NodePose> poses;
            std::atomic<uint32_t> headerCursor{0};
            std::atomic<uint32_t> poseCursor{0};
            uint32_t headerCount{0};
            uint32_t poseCount{0};

            SkeletonPoseSnapshot() : headers(MAX_SKELETONS), poses(MAX_SKELETON_POSES_PER_FRAME) {}
        };

        inline TripleBuffer<SkeletonPoseSnapshot>& GetSkeletonPoseTripleBuffer(){
            static TripleBuffer<SkeletonPoseSnapshot> poses;
            return poses;
        }

        // One ECS frame of dirty-range CPU MultiMesh updates (CpuDynamic mode).
        // Supports any compact instance format (Full256, Particle64, Foliage48) as packed bytes.
        struct MultiMeshCpuPatchHeader {
            flecs::entity_t entity{0};
            uint32_t dstByteOffset{0};
            uint32_t srcByteOffset{0};
            uint32_t byteSize{0};
        };

        struct MultiMeshCpuUpdateSnapshot {
            std::vector<MultiMeshCpuPatchHeader> headers;
            std::vector<std::byte> bytes;

            void clear() {
                headers.clear();
                bytes.clear();
            }
        };

        inline TripleBuffer<MultiMeshCpuUpdateSnapshot>& GetMultiMeshCpuTripleBuffer(){
            static TripleBuffer<MultiMeshCpuUpdateSnapshot> patches;
            return patches;
        }
    }
}