#pragma once

#include "Global.hpp"
#include "MaterialInstance.hpp"
#include "TransformInstance.hpp"
#include <cstddef>
#include <memory>
#include <vector>

namespace Lu{
    namespace Core{

        enum class MultiMeshInstanceFormat : uint32_t {
            Full256    = 0, // 256 B: Material (80 B) + Transform (176 B)
            Particle64 = 1, //  64 B: posSize, velRoll, ageLifeSeedClk, colorFlags
            Foliage48  = 2  //  48 B: posScale, rotBendPhase, colorAoType
        };

        struct MultiMeshMeshInstance {
            Material material{};
            Transform transform{};

            MultiMeshMeshInstance() = default;
            MultiMeshMeshInstance(const Material& material, const Transform& transform)
                : material(material), transform(transform) {}
        };

        struct ParticleInstance {
            glm::vec4 posSize{0.f, 0.f, 0.f, 1.f};        // xyz = local position, w = current size
            glm::vec4 velRoll{0.f, 0.f, 0.f, 0.f};        // xyz = velocity (or anchor), w = roll angle
            glm::vec4 ageLifeSeedClk{0.f, 1.f, 0.f, 0.f}; // x = age, y = life, z = seed, w = clock
            glm::vec4 colorFlags{1.f, 1.f, 1.f, 1.f};     // rgb = tint, w = brightness / packed flags
        };

        struct FoliageInstance {
            glm::vec4 posScale{0.f, 0.f, 0.f, 1.f};       // xyz = local position, w = uniform height/scale
            glm::vec4 rotBendPhase{0.f, 0.f, 1.f, 0.f};   // x = yaw, y = tilt, z = widthScale, w = windPhase/seed
            glm::vec4 colorAoType{1.f, 1.f, 1.f, 1.f};    // rgb = tint variation, w = root AO / blade type
        };

        // Per-MultiMesh shader parameter block (128 B, indexed by gl_DrawID / pc.multiMeshId).
        // params[0..6] = user shader parameters (wind, fire tunables, colors, etc.)
        // params[7]    = culling / thinning / overdraw budget config read by multi_mesh_cull.comp
        struct MultiMeshParams {
            glm::vec4 params[8]{};

            void setDistanceCulling(float maxDrawDist) {
                params[7] = glm::vec4(maxDrawDist, 0.0f, 0.0f, 0.0f);
            }

            // Smoothly reduces drawCmd.instanceCount for shuffled static foliage chunks as distance grows.
            void setDistanceThinning(float thinStartDist, float maxDrawDist,
                                     float minFraction = 0.2f, uint32_t minInstances = 32u) {
                params[7] = glm::vec4(maxDrawDist, thinStartDist, minFraction, static_cast<float>(minInstances));
            }

            // Throttles close-up billboard instanceCount by screen coverage (negative thinStartDist sentinel).
            void setOverdrawBudget(float throttleK, uint32_t minInstances = 32u, float maxDrawDist = 0.0f) {
                params[7] = glm::vec4(maxDrawDist, -1.0f, throttleK, static_cast<float>(minInstances));
            }
        };

        constexpr uint32_t multiMeshInstanceStride(MultiMeshInstanceFormat format) {
            switch (format) {
                case MultiMeshInstanceFormat::Particle64: return sizeof(ParticleInstance);
                case MultiMeshInstanceFormat::Foliage48:  return sizeof(FoliageInstance);
                case MultiMeshInstanceFormat::Full256:
                default:                                  return sizeof(MultiMeshMeshInstance);
            }
        }

        // Zero-copy type-erased GPU-ready instance payload for any supported instance format.
        struct MultiMeshRawPayload {
            std::shared_ptr<const void> owner{};
            const std::byte* data{nullptr};
            uint32_t count{0};
            uint32_t stride{sizeof(MultiMeshMeshInstance)};
            MultiMeshInstanceFormat format{MultiMeshInstanceFormat::Full256};

            bool valid() const { return owner != nullptr && data != nullptr && count > 0 && stride > 0; }
            size_t byteSize() const { return static_cast<size_t>(count) * stride; }

            template<typename T>
            static MultiMeshRawPayload from(std::shared_ptr<const std::vector<T>> vec, MultiMeshInstanceFormat fmt) {
                MultiMeshRawPayload p{};
                if (vec && !vec->empty()) {
                    p.data = reinterpret_cast<const std::byte*>(vec->data());
                    p.count = static_cast<uint32_t>(vec->size());
                    p.stride = sizeof(T);
                    p.format = fmt;
                    p.owner = std::move(vec);
                }
                return p;
            }

            template<typename T>
            static MultiMeshRawPayload from(std::shared_ptr<std::vector<T>> vec, MultiMeshInstanceFormat fmt) {
                return from(std::shared_ptr<const std::vector<T>>(std::move(vec)), fmt);
            }
        };

        using MultiMeshGpuPayload = std::shared_ptr<const std::vector<MultiMeshMeshInstance>>;

        constexpr uint32_t INVALID_MULTI_MESH_COMPUTE_PIPE = UINT32_MAX;

        struct MultiMesh {
            uint32_t transformId{0};
            uint32_t computePipeId{INVALID_MULTI_MESH_COMPUTE_PIPE};
            uint32_t pipelineId{0};
            uint32_t meshInfoId{0};
            uint32_t size{0};
            uint32_t valid{0};
            uint32_t mode{0};   // 0 = Static, 1 = CpuDynamic, 2 = GpuCompute
            uint32_t format{0}; // MultiMeshInstanceFormat (0 = Full256, 1 = Particle64, 2 = Foliage48)
            VkDeviceAddress meshInstanceBufferAddress[2]{0, 0};
            glm::vec4 cullSphere{0.f, 0.f, 0.f, 0.f};
        };

        using MultiMeshId = uint32_t;
        using MultiMeshMeshInstanceRangeId = uint32_t;

        struct MultiMeshInstance {
            MultiMesh mesh{};
            MultiMeshId id{0};
            MultiMeshMeshInstanceRangeId begin{0};
            uint32_t _pad0{0};
            uint32_t _pad1{0};

            MultiMeshInstance() = default;
            MultiMeshInstance(const MultiMesh mesh, MultiMeshId id)
                : mesh(mesh), id(id) {}
            MultiMeshInstance(const MultiMesh mesh, MultiMeshId id,
                              MultiMeshMeshInstanceRangeId begin)
                : mesh(mesh), id(id), begin(begin), _pad0(0), _pad1(0) {}
        };

        static_assert(sizeof(Material) == 80);
        static_assert(sizeof(MultiMeshMeshInstance) == 256);
        static_assert(sizeof(ParticleInstance) == 64);
        static_assert(sizeof(FoliageInstance) == 48);
        static_assert(sizeof(MultiMeshParams) == 128);
        static_assert(offsetof(MultiMesh, meshInstanceBufferAddress) == 32);
        static_assert(offsetof(MultiMesh, cullSphere) == 48);
        static_assert(sizeof(MultiMesh) == 64);
        static_assert(offsetof(MultiMeshInstance, id) == 64);
        static_assert(offsetof(MultiMeshInstance, begin) == 68);
        static_assert(offsetof(MultiMeshInstance, _pad0) == 72);
        static_assert(offsetof(MultiMeshInstance, _pad1) == 76);
        static_assert(sizeof(MultiMeshInstance) == 80);
    }
}