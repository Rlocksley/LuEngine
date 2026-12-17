#pragma once

#include "MLFunctionSpace.hpp"
#include "flecs.h"

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <variant>
#include <vector>

namespace Lu::ML {

    // GPU-side burst job executed by MLBurstExecutor (Mode B) with TimelineSemaphore sync.
    using MLBurstJob = std::function<void(VkCommandBuffer cmd,
                                          std::unordered_map<FunctionPointId, std::unique_ptr<FunctionPoint>>& points,
                                          StagingRing& staging,
                                          uint32_t frameIndex)>;

    namespace BridgeCmd {
        struct RegisterFunctionSpace {
            FunctionSpaceId spaceId{kInvalidFunctionSpaceId};
            ComputationalGraphArchitecture architecture{};
        };

        struct CreateFunctionPoint {
            FunctionPointId pointId{kInvalidFunctionPointId};
            FunctionSpaceId spaceId{kInvalidFunctionSpaceId};
            uint32_t maxBatchSize{1};
            uint32_t defaultActiveBatchSize{1};
            ExecutionCadence cadence{ExecutionCadence::everyFrame()};
            std::vector<uint8_t> initialParameters{};
            std::vector<TensorId> readbackOutputs{};
        };

        struct UpdateCadence {
            FunctionPointId pointId{kInvalidFunctionPointId};
            ExecutionCadence cadence{};
        };

        struct UploadInput {
            FunctionPointId pointId{kInvalidFunctionPointId};
            TensorId tensorId{kInvalidTensorId};
            std::vector<uint8_t> bytes{};
        };

        struct UploadParameters {
            FunctionPointId pointId{kInvalidFunctionPointId};
            std::vector<uint8_t> bytes{};
        };

        struct TriggerRun {
            FunctionPointId pointId{kInvalidFunctionPointId};
            uint32_t activeBatchSize{1};
            bool isTraining{false};
        };

        struct BindOutputImageToTexture {
            FunctionPointId pointId{kInvalidFunctionPointId};
            TensorId tensorId{kInvalidTensorId};
            flecs::entity_t textureEntity{0};
            VkFilter filter{VK_FILTER_LINEAR};
        };

        struct ScheduleBurst {
            MLBurstJob job{};
            uint32_t iterations{1};
            float maxBudgetMs{4.0f};
        };

        struct DestroyFunctionPoint {
            FunctionPointId pointId{kInvalidFunctionPointId};
        };

        using Command = std::variant<
            RegisterFunctionSpace,
            CreateFunctionPoint,
            UpdateCadence,
            UploadInput,
            UploadParameters,
            TriggerRun,
            BindOutputImageToTexture,
            ScheduleBurst,
            DestroyFunctionPoint>;
    } // namespace BridgeCmd

    // Non-blocking snapshot of completed GPU->CPU readback output for one FunctionPoint.
    struct ReadbackSnapshot {
        uint64_t sequence{0};
        uint64_t executionCount{0};
        std::unordered_map<TensorId, std::vector<uint8_t>> outputs{};
    };

    // Thread-safe bidirectional channel between ECS threads and MLPackage on the Render thread.
    class MLBridge {
    public:
        FunctionSpaceId allocateSpaceId() noexcept {
            return nextSpaceId_.fetch_add(1u, std::memory_order_relaxed);
        }

        FunctionPointId allocatePointId() noexcept {
            return nextPointId_.fetch_add(1u, std::memory_order_relaxed);
        }

        void enqueue(BridgeCmd::Command cmd) {
            std::lock_guard<std::mutex> lock(cmdMutex_);
            pendingCommands_.push_back(std::move(cmd));
        }

        std::vector<BridgeCmd::Command> drainCommands() {
            std::vector<BridgeCmd::Command> out;
            std::lock_guard<std::mutex> lock(cmdMutex_);
            out.swap(pendingCommands_);
            return out;
        }

        // Called by MLPackage when a frame slot's readback tickets are guaranteed complete.
        void publishReadback(FunctionPointId pointId, TensorId tensorId,
                             uint64_t sequence, uint64_t execCount,
                             const void* data, size_t byteSize) {
            std::lock_guard<std::mutex> lock(readbackMutex_);
            auto& snap = snapshots_[pointId];
            snap.sequence = sequence;
            snap.executionCount = execCount;
            auto& vec = snap.outputs[tensorId];
            vec.resize(byteSize);
            if (byteSize > 0) {
                std::memcpy(vec.data(), data, byteSize);
            }
        }

        // Non-blocking poll called from ECS (MLPreStep). Returns true if newer than lastSeenSeq.
        bool tryGetReadback(FunctionPointId pointId, TensorId tensorId,
                            uint64_t& inOutLastSeenSeq, std::vector<uint8_t>& outBytes,
                            uint64_t* outExecCount = nullptr) const {
            std::lock_guard<std::mutex> lock(readbackMutex_);
            const auto it = snapshots_.find(pointId);
            if (it == snapshots_.end() || it->second.sequence <= inOutLastSeenSeq) {
                return false;
            }
            const auto oit = it->second.outputs.find(tensorId);
            if (oit == it->second.outputs.end()) {
                return false;
            }
            inOutLastSeenSeq = it->second.sequence;
            outBytes = oit->second;
            if (outExecCount) *outExecCount = it->second.executionCount;
            return true;
        }

        // Named persistent registry (survives Lu::RequestLevelTransition between Simulation & Optimization Levels).
        void registerNamedSpace(const std::string& name, FunctionSpaceId id) {
            std::lock_guard<std::mutex> lock(registryMutex_);
            namedSpaces_[name] = id;
        }
        void registerNamedPoint(const std::string& name, FunctionPointId id) {
            std::lock_guard<std::mutex> lock(registryMutex_);
            namedPoints_[name] = id;
        }
        FunctionSpaceId findNamedSpace(const std::string& name) const {
            std::lock_guard<std::mutex> lock(registryMutex_);
            const auto it = namedSpaces_.find(name);
            return (it != namedSpaces_.end()) ? it->second : kInvalidFunctionSpaceId;
        }
        FunctionPointId findNamedPoint(const std::string& name) const {
            std::lock_guard<std::mutex> lock(registryMutex_);
            const auto it = namedPoints_.find(name);
            return (it != namedPoints_.end()) ? it->second : kInvalidFunctionPointId;
        }

        // Burst telemetry
        void recordBurstCompletion(uint64_t steps) noexcept {
            burstStepsCompleted_.fetch_add(steps, std::memory_order_relaxed);
        }
        uint64_t burstStepsCompleted() const noexcept {
            return burstStepsCompleted_.load(std::memory_order_relaxed);
        }

    private:
        std::atomic<FunctionSpaceId> nextSpaceId_{1u};
        std::atomic<FunctionPointId> nextPointId_{1u};

        std::mutex cmdMutex_;
        std::vector<BridgeCmd::Command> pendingCommands_;

        mutable std::mutex readbackMutex_;
        std::unordered_map<FunctionPointId, ReadbackSnapshot> snapshots_;

        mutable std::mutex registryMutex_;
        std::unordered_map<std::string, FunctionSpaceId> namedSpaces_;
        std::unordered_map<std::string, FunctionPointId> namedPoints_;

        std::atomic<uint64_t> burstStepsCompleted_{0};
    };

} // namespace Lu::ML
