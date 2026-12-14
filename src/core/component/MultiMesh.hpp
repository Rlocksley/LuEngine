#pragma once

#include "Global.hpp"
#include "flecs.h"
#include "Material.hpp"
#include "Transform.hpp"
#include "../instance/MultiMeshInstance.hpp"

namespace Lu{
    namespace Component{
        struct MultiMeshGpuDirty{};
        struct MultiMeshParamsDirty{};

        using MultiMeshInstanceFormat = Core::MultiMeshInstanceFormat;
        using MultiMeshParams = Core::MultiMeshParams;

        enum class MultiMeshMode : uint8_t {
            Static = 0,     // Uploaded once to a single GPU buffer; no compute pipeline required.
            CpuDynamic = 1, // No compute pipeline; instances updated from CPU.
            GpuCompute = 2  // Ping-pong GPU buffers driven by computePipeId.
        };

        struct MultiMeshInstance{
            Component::Transform transform{};
            Component::Material material{};
            bool useRawTextureIds{false};
            glm::ivec4 rawTextureIds{-1, -1, -1, -1};
        };

        // Companion component for MultiMeshMode::CpuDynamic entities.
        // Supports Full256, Particle64, and Foliage48 contiguous byte storage.
        // User systems mutate instances in-place and call `markDirty(offset, count)` (or `markAllDirty()`)
        // so only the modified byte range is streamed to the GPU via TripleBuffer + partial vkCmdCopyBuffer.
        struct MultiMeshCpuBuffer {
            std::vector<std::byte> storage{};
            uint32_t count{0};
            uint32_t stride{sizeof(Core::MultiMeshMeshInstance)};
            MultiMeshInstanceFormat format{MultiMeshInstanceFormat::Full256};
            uint32_t dirtyOffset{0};
            uint32_t dirtyCount{0};

            MultiMeshCpuBuffer() = default;

            // Backward-compatible Full256 constructor.
            explicit MultiMeshCpuBuffer(const std::vector<Core::MultiMeshMeshInstance>& initialInstances)
                : count(static_cast<uint32_t>(initialInstances.size())),
                  stride(sizeof(Core::MultiMeshMeshInstance)),
                  format(MultiMeshInstanceFormat::Full256) {
                storage.resize(static_cast<size_t>(count) * stride);
                if (count > 0) {
                    std::memcpy(storage.data(), initialInstances.data(), storage.size());
                }
            }

            template<typename T>
            static MultiMeshCpuBuffer create(uint32_t instanceCount, MultiMeshInstanceFormat fmt) {
                MultiMeshCpuBuffer buf{};
                buf.count = instanceCount;
                buf.stride = sizeof(T);
                buf.format = fmt;
                buf.storage.resize(static_cast<size_t>(instanceCount) * sizeof(T));
                return buf;
            }

            template<typename T>
            T* as() { return reinterpret_cast<T*>(storage.data()); }

            template<typename T>
            const T* as() const { return reinterpret_cast<const T*>(storage.data()); }

            Core::MultiMeshMeshInstance* data() { return as<Core::MultiMeshMeshInstance>(); }
            const Core::MultiMeshMeshInstance* data() const { return as<Core::MultiMeshMeshInstance>(); }
            uint32_t size() const { return count; }
            bool empty() const { return count == 0; }

            void markDirty(uint32_t offset, uint32_t dirtyNum) {
                if (dirtyNum == 0 || offset >= count) return;
                const uint32_t clampedCount = std::min(dirtyNum, count - offset);
                if (dirtyCount == 0) {
                    dirtyOffset = offset;
                    dirtyCount = clampedCount;
                } else {
                    const uint32_t end = std::max(dirtyOffset + dirtyCount, offset + clampedCount);
                    dirtyOffset = std::min(dirtyOffset, offset);
                    dirtyCount = end - dirtyOffset;
                }
            }

            void markAllDirty() {
                dirtyOffset = 0;
                dirtyCount = count;
            }

            void clearDirty() {
                dirtyOffset = 0;
                dirtyCount = 0;
            }
        };

        struct MultiMesh{
            flecs::entity meshId;
            flecs::entity computePipeId;
            flecs::entity pipelineId; 
            glm::vec4 cullSphere{0.f, 0.f, 0.f, 0.f}; //xyz = center, w = radius
            std::vector<MultiMeshInstance> instances{};
            Core::MultiMeshRawPayload rawPayload{};   // Zero-copy GPU-ready bytes (Full256, Particle64, or Foliage48)
            MultiMeshMode mode{MultiMeshMode::Static};
            MultiMeshInstanceFormat format{MultiMeshInstanceFormat::Full256};
            bool castShadows{true};

            MultiMesh() = default;

            // General constructor (backward-compatible): infers GpuCompute if computePipeId is valid, else Static.
            MultiMesh(const flecs::entity meshId,
                      const flecs::entity computePipeId,
                      const flecs::entity pipelineId, 
                      std::vector<MultiMeshInstance> instances,
                      const glm::vec4& cullSphere = glm::vec4(0.f)):
                meshId(meshId),
                computePipeId(computePipeId),
                pipelineId(pipelineId),
                cullSphere(cullSphere),
                instances(std::move(instances)),
                mode(computePipeId.id() != 0 ? MultiMeshMode::GpuCompute : MultiMeshMode::Static),
                format(MultiMeshInstanceFormat::Full256)
                {}

            // Explicit mode constructor (e.g. Static or CpuDynamic without a compute pipeline).
            MultiMesh(const flecs::entity meshId,
                      const flecs::entity pipelineId,
                      std::vector<MultiMeshInstance> instances,
                      const glm::vec4& cullSphere = glm::vec4(0.f),
                      const MultiMeshMode mode = MultiMeshMode::Static,
                      const MultiMeshInstanceFormat format = MultiMeshInstanceFormat::Full256):
                meshId(meshId),
                computePipeId(),
                pipelineId(pipelineId),
                cullSphere(cullSphere),
                instances(std::move(instances)),
                mode(mode),
                format(format)
                {}

            // Zero-copy GPU-ready typed payload constructor (Full256, Particle64, or Foliage48).
            MultiMesh(const flecs::entity meshId,
                      const flecs::entity computePipeId,
                      const flecs::entity pipelineId,
                      Core::MultiMeshRawPayload payload,
                      const glm::vec4& cullSphere = glm::vec4(0.f),
                      const MultiMeshMode mode = MultiMeshMode::Static):
                meshId(meshId),
                computePipeId(computePipeId),
                pipelineId(pipelineId),
                cullSphere(cullSphere),
                rawPayload(std::move(payload)),
                mode(computePipeId.id() != 0 ? MultiMeshMode::GpuCompute : mode),
                format(rawPayload.format)
                {}

            // Backward-compatible Full256 shared_ptr payload constructor.
            MultiMesh(const flecs::entity meshId,
                      const flecs::entity computePipeId,
                      const flecs::entity pipelineId,
                      Core::MultiMeshGpuPayload payload,
                      const glm::vec4& cullSphere = glm::vec4(0.f),
                      const MultiMeshMode mode = MultiMeshMode::Static):
                meshId(meshId),
                computePipeId(computePipeId),
                pipelineId(pipelineId),
                cullSphere(cullSphere),
                rawPayload(Core::MultiMeshRawPayload::from(std::move(payload), MultiMeshInstanceFormat::Full256)),
                mode(computePipeId.id() != 0 ? MultiMeshMode::GpuCompute : mode),
                format(MultiMeshInstanceFormat::Full256)
                {}
        };
    }
}