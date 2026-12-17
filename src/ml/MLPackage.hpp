#pragma once

#include "MLBridge.hpp"
#include "MLDeviceCapabilities.hpp"
#include "Command.hpp"
#include "TexturePackage.hpp"

#include <array>
#include <chrono>
#include <cstdint>
#include <memory>
#include <unordered_map>
#include <vector>

namespace Lu::ML {

    // Mode B Executor: dedicated command buffer + Vulkan 1.2 TimelineSemaphore for heavy
    // Optimization Level burst workloads without stalling or starving the active UI render pass.
    class MLBurstExecutor {
    public:
        MLBurstExecutor() = default;
        ~MLBurstExecutor();

        MLBurstExecutor(const MLBurstExecutor&) = delete;
        MLBurstExecutor& operator=(const MLBurstExecutor&) = delete;

        void init();
        void shutdown();

        // Submits one burst command buffer on mlComputeQueue (or vkQueue under vkQueueMutex)
        // and signals timelineSemaphore_. Returns the signaled timeline value.
        uint64_t executeBurst(
            const std::function<void(VkCommandBuffer)>& recordFn);

        bool isCompleted(uint64_t value) const;
        void waitCompleted(uint64_t value) const;

    private:
        bool initialized_{false};
        bool usesDedicatedQueue_{false};
        VkCommandPool cmdPool_{VK_NULL_HANDLE};
        VkCommandBuffer cmdBuffer_{VK_NULL_HANDLE};
        TimelineSemaphore timeline_{};
        uint64_t nextSignalValue_{0};
    };

    // GPU-side owner of all ML FunctionSpaces, FunctionPoints, Cadence Scheduling,
    // Mode A (Inline RenderScene) and Mode B (Burst Executor) dispatches.
    class MLPackage {
    public:
        explicit MLPackage(std::shared_ptr<MLBridge> bridge,
                           VkDeviceSize stagingBytesPerFrame = 8ull * 1024ull * 1024ull,
                           VkDeviceSize readbackBytesPerFrame = 4ull * 1024ull * 1024ull);
        ~MLPackage();

        MLPackage(const MLPackage&) = delete;
        MLPackage& operator=(const MLPackage&) = delete;

        // Drains MLBridge commands (creating FunctionSpaces/Points and registering external ImageTensor
        // views in TexturePackage) BEFORE RenderScene processes CreateMesh/CreateMesh2D requests.
        // Safe to call from both the Active Render Thread and Background Render Worker Thread.
        void processBridgeCommands(
            Core::TexturePackage& textures,
            bool& markDescriptorsDirty);

        // Called from RenderScene's PreRenderComputeHook each frame on the Active Render Thread.
        void recordInlineFrame(
            uint32_t frameIndex,
            const Core::Command& cmd,
            Core::TexturePackage& textures,
            bool& markDescriptorsDirty);

        void shutdown();

        const MLDeviceCapabilities& capabilities() const noexcept { return caps_; }

    private:
        struct PointRuntime {
            std::unique_ptr<FunctionPoint> point{};
            ExecutionCadence cadence{ExecutionCadence::everyFrame()};
            uint32_t defaultActiveBatchSize{1};
            std::vector<TensorId> readbackOutputs{};

            // Cadence tracking
            double accumulatorSec{0.0};
            uint64_t framesSinceLastRun{0};
            uint64_t executionCount{0};
            bool hasPendingTrigger{false};
            uint32_t triggeredBatchSize{1};
            bool triggeredIsTraining{false};

            // Pending CPU->GPU uploads queued for next execution
            std::unordered_map<TensorId, std::vector<uint8_t>> pendingInputs{};
            std::vector<uint8_t> pendingParameters{};
        };

        struct PendingReadbackRecord {
            FunctionPointId pointId{kInvalidFunctionPointId};
            TensorId tensorId{kInvalidTensorId};
            uint64_t executionCount{0};
            ReadbackRing::Ticket ticket{};
        };

        void ensureInitialized();
        void processCommands(uint32_t frameIndex, Core::TexturePackage& textures, bool& markDescriptorsDirty);
        void flushCompletedReadbacks(uint32_t frameIndex);
        bool shouldExecuteThisFrame(PointRuntime& rt, double dtSec, uint32_t& outBatchSize, bool& outIsTraining);

        std::shared_ptr<MLBridge> bridge_;
        VkDeviceSize stagingBytesPerFrame_;
        VkDeviceSize readbackBytesPerFrame_;

        std::mutex packageMutex_;
        bool initialized_{false};
        MLDeviceCapabilities caps_{};
        StagingRing stagingRing_{};
        ReadbackRing readbackRing_{};
        MLBurstExecutor burstExecutor_{};

        std::unordered_map<FunctionSpaceId, std::shared_ptr<FunctionSpace>> spaces_;
        std::unordered_map<FunctionPointId, PointRuntime> points_;
        std::vector<BridgeCmd::ScheduleBurst> pendingBursts_;

        std::array<std::vector<PendingReadbackRecord>, Core::MAX_FRAMES_IN_FLIGHT> frameReadbacks_{};
        uint64_t readbackSeqCounter_{0};
        std::chrono::steady_clock::time_point lastFrameTime_{std::chrono::steady_clock::now()};
    };

} // namespace Lu::ML
