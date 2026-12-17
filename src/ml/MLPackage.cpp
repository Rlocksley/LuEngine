#include "MLPackage.hpp"
#include "PhysicalDevice.hpp"
#include "Queue.hpp"

#include <algorithm>
#include <iostream>

namespace Lu::ML {

    template<class... Ts>
    struct Overloaded : Ts... { using Ts::operator()...; };
    template<class... Ts>
    Overloaded(Ts...) -> Overloaded<Ts...>;

    // =========================================================================
    // MLBurstExecutor (Mode B: Dedicated Command Buffer + TimelineSemaphore)
    // =========================================================================

    MLBurstExecutor::~MLBurstExecutor() {
        shutdown();
    }

    void MLBurstExecutor::init() {
        if (initialized_) return;

        usesDedicatedQueue_ = Core::hasDedicatedComputeQueue &&
                              (Core::computeQueueFamilyIndex != Core::queueFamilyIndex);
        const uint32_t familyIdx = usesDedicatedQueue_
            ? Core::computeQueueFamilyIndex
            : Core::queueFamilyIndex;

        VkCommandPoolCreateInfo poolInfo{};
        poolInfo.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
        poolInfo.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        poolInfo.queueFamilyIndex = familyIdx;
        LU_CHECK_VULKAN(
            vkCreateCommandPool(Core::vkDevice, &poolInfo, nullptr, &cmdPool_),
            "MLBurstExecutor", "vkCreateCommandPool");

        VkCommandBufferAllocateInfo allocInfo{};
        allocInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        allocInfo.commandPool = cmdPool_;
        allocInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        allocInfo.commandBufferCount = 1;
        LU_CHECK_VULKAN(
            vkAllocateCommandBuffers(Core::vkDevice, &allocInfo, &cmdBuffer_),
            "MLBurstExecutor", "vkAllocateCommandBuffers");

        timeline_ = TimelineSemaphore(0);
        nextSignalValue_ = 0;
        initialized_ = true;
    }

    void MLBurstExecutor::shutdown() {
        if (!initialized_) return;
        if (nextSignalValue_ > 0 && timeline_.valid()) {
            timeline_.wait(nextSignalValue_);
        }
        timeline_.destroy();
        if (cmdBuffer_ != VK_NULL_HANDLE && cmdPool_ != VK_NULL_HANDLE) {
            vkFreeCommandBuffers(Core::vkDevice, cmdPool_, 1, &cmdBuffer_);
            cmdBuffer_ = VK_NULL_HANDLE;
        }
        if (cmdPool_ != VK_NULL_HANDLE) {
            vkDestroyCommandPool(Core::vkDevice, cmdPool_, nullptr);
            cmdPool_ = VK_NULL_HANDLE;
        }
        initialized_ = false;
    }

    uint64_t MLBurstExecutor::executeBurst(const std::function<void(VkCommandBuffer)>& recordFn) {
        if (!initialized_) init();
        // Wait for previous burst command buffer reuse.
        if (nextSignalValue_ > 0) {
            timeline_.wait(nextSignalValue_);
        }

        LU_CHECK_VULKAN(vkResetCommandBuffer(cmdBuffer_, 0), "MLBurstExecutor", "vkResetCommandBuffer");
        VkCommandBufferBeginInfo beginInfo{};
        beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
        beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        LU_CHECK_VULKAN(vkBeginCommandBuffer(cmdBuffer_, &beginInfo), "MLBurstExecutor", "vkBeginCommandBuffer");

        recordFn(cmdBuffer_);

        LU_CHECK_VULKAN(vkEndCommandBuffer(cmdBuffer_), "MLBurstExecutor", "vkEndCommandBuffer");

        const uint64_t signalVal = ++nextSignalValue_;
        VkCommandBufferSubmitInfo cmdSubmit{};
        cmdSubmit.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO;
        cmdSubmit.commandBuffer = cmdBuffer_;

        VkSemaphoreSubmitInfo sigSubmit{};
        sigSubmit.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO;
        sigSubmit.semaphore = timeline_.handle();
        sigSubmit.value = signalVal;
        sigSubmit.stageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_2_COPY_BIT;

        VkSubmitInfo2 submitInfo{};
        submitInfo.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2;
        submitInfo.commandBufferInfoCount = 1;
        submitInfo.pCommandBufferInfos = &cmdSubmit;
        submitInfo.signalSemaphoreInfoCount = 1;
        submitInfo.pSignalSemaphoreInfos = &sigSubmit;

        if (usesDedicatedQueue_) {
            std::lock_guard<std::mutex> lock(Core::mlComputeQueueMutex);
            LU_CHECK_VULKAN(
                vkQueueSubmit2(Core::mlComputeQueue, 1, &submitInfo, VK_NULL_HANDLE),
                "MLBurstExecutor", "vkQueueSubmit2(mlComputeQueue)");
        } else {
            std::lock_guard<std::mutex> lock(Core::vkQueueMutex);
            LU_CHECK_VULKAN(
                vkQueueSubmit2(Core::vkQueue, 1, &submitInfo, VK_NULL_HANDLE),
                "MLBurstExecutor", "vkQueueSubmit2(vkQueue)");
        }

        return signalVal;
    }

    bool MLBurstExecutor::isCompleted(uint64_t value) const {
        return !initialized_ || timeline_.currentValue() >= value;
    }

    void MLBurstExecutor::waitCompleted(uint64_t value) const {
        if (initialized_ && value > 0) {
            timeline_.wait(value);
        }
    }

    // =========================================================================
    // MLPackage
    // =========================================================================

    MLPackage::MLPackage(std::shared_ptr<MLBridge> bridge,
                         VkDeviceSize stagingBytesPerFrame,
                         VkDeviceSize readbackBytesPerFrame)
        : bridge_(std::move(bridge))
        , stagingBytesPerFrame_(stagingBytesPerFrame)
        , readbackBytesPerFrame_(readbackBytesPerFrame) {}

    MLPackage::~MLPackage() {
        shutdown();
    }

    void MLPackage::ensureInitialized() {
        if (initialized_) return;
        caps_ = QueryDeviceCapabilities();
        stagingRing_ = StagingRing(stagingBytesPerFrame_);
        readbackRing_ = ReadbackRing(readbackBytesPerFrame_);
        burstExecutor_.init();
        lastFrameTime_ = std::chrono::steady_clock::now();
        initialized_ = true;
    }

    void MLPackage::shutdown() {
        std::lock_guard<std::mutex> lock(packageMutex_);
        if (!initialized_) return;
        burstExecutor_.shutdown();
        points_.clear();
        spaces_.clear();
        for (auto& vec : frameReadbacks_) vec.clear();
        readbackRing_.destroy();
        stagingRing_.destroy();
        initialized_ = false;
    }

    void MLPackage::processBridgeCommands(
        Core::TexturePackage& textures,
        bool& markDescriptorsDirty) {
        std::lock_guard<std::mutex> lock(packageMutex_);
        ensureInitialized();
        processCommands(0, textures, markDescriptorsDirty);
    }

    void MLPackage::flushCompletedReadbacks(uint32_t frameIndex) {
        auto& records = frameReadbacks_[frameIndex];
        if (records.empty()) return;

        std::vector<uint8_t> scratch;
        for (const auto& rec : records) {
            if (!rec.ticket.valid()) continue;
            scratch.resize(static_cast<size_t>(rec.ticket.size));
            readbackRing_.readBytes(rec.ticket, scratch.data());
            bridge_->publishReadback(
                rec.pointId, rec.tensorId,
                rec.ticket.sequence, rec.executionCount,
                scratch.data(), scratch.size());
        }
        records.clear();
    }

    void MLPackage::processCommands(uint32_t, Core::TexturePackage& textures, bool& markDescriptorsDirty) {
        auto cmds = bridge_->drainCommands();
        for (auto& cmd : cmds) {
            std::visit(Overloaded{
                [&](BridgeCmd::RegisterFunctionSpace& c) {
                    spaces_[c.spaceId] = FunctionSpaceFunctor::realize(c.architecture);
                },
                [&](BridgeCmd::CreateFunctionPoint& c) {
                    const auto sit = spaces_.find(c.spaceId);
                    LU_ASSERT(sit != spaces_.end(), "MLPackage", "CreateFunctionPoint", "Unknown FunctionSpaceId.");
                    PointRuntime rt{};
                    rt.point = std::make_unique<FunctionPoint>(sit->second, c.maxBatchSize);
                    rt.cadence = c.cadence;
                    rt.defaultActiveBatchSize = std::clamp(c.defaultActiveBatchSize, 1u, c.maxBatchSize);
                    rt.readbackOutputs = std::move(c.readbackOutputs);
                    if (!c.initialParameters.empty()) {
                        rt.pendingParameters = std::move(c.initialParameters);
                    }
                    points_[c.pointId] = std::move(rt);
                },
                [&](const BridgeCmd::UpdateCadence& c) {
                    if (auto it = points_.find(c.pointId); it != points_.end()) {
                        it->second.cadence = c.cadence;
                    }
                },
                [&](BridgeCmd::UploadInput& c) {
                    if (auto it = points_.find(c.pointId); it != points_.end()) {
                        it->second.pendingInputs[c.tensorId] = std::move(c.bytes);
                    }
                },
                [&](BridgeCmd::UploadParameters& c) {
                    if (auto it = points_.find(c.pointId); it != points_.end()) {
                        it->second.pendingParameters = std::move(c.bytes);
                    }
                },
                [&](const BridgeCmd::TriggerRun& c) {
                    if (auto it = points_.find(c.pointId); it != points_.end()) {
                        it->second.hasPendingTrigger = true;
                        it->second.triggeredBatchSize =
                            std::clamp(c.activeBatchSize, 1u, it->second.point->maxBatchSize());
                        it->second.triggeredIsTraining = c.isTraining;
                    }
                },
                [&](const BridgeCmd::BindOutputImageToTexture& c) {
                    auto it = points_.find(c.pointId);
                    if (it == points_.end()) return;
                    auto* img = it->second.point->imageTensor(c.tensorId);
                    if (!img || !img->valid()) return;
                    Core::TextureParameters tp{};
                    tp.minFilter = c.filter;
                    tp.magFilter = c.filter;
                    tp.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
                    tp.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
                    tp.anisotropyEnable = VK_FALSE;
                    textures.registerExternalImageView(
                        c.textureEntity,
                        img->extent().width, img->extent().height,
                        img->vkFormat(), img->vkImage(), img->vkImageView(), tp);
                    markDescriptorsDirty = true;
                },
                [&](BridgeCmd::ScheduleBurst& c) {
                    pendingBursts_.push_back(std::move(c));
                },
                [&](const BridgeCmd::DestroyFunctionPoint& c) {
                    points_.erase(c.pointId);
                }
            }, cmd);
        }
    }

    bool MLPackage::shouldExecuteThisFrame(
        PointRuntime& rt, double dtSec, uint32_t& outBatchSize, bool& outIsTraining) {
        if (rt.hasPendingTrigger) {
            rt.hasPendingTrigger = false;
            outBatchSize = rt.triggeredBatchSize;
            outIsTraining = rt.triggeredIsTraining;
            return true;
        }

        outBatchSize = rt.defaultActiveBatchSize;
        outIsTraining = false;

        switch (rt.cadence.mode) {
            case CadenceMode::EveryFrame:
            case CadenceMode::MaxThroughput:
                return true;
            case CadenceMode::FixedHz: {
                if (rt.cadence.targetHz <= 0.0f) return false;
                const double period = 1.0 / static_cast<double>(rt.cadence.targetHz);
                rt.accumulatorSec += dtSec;
                if (rt.accumulatorSec >= period || rt.executionCount == 0) {
                    rt.accumulatorSec = std::fmod(rt.accumulatorSec, period);
                    return true;
                }
                return false;
            }
            case CadenceMode::EveryNFrames: {
                if (rt.executionCount == 0 || (++rt.framesSinceLastRun >= rt.cadence.frameInterval)) {
                    rt.framesSinceLastRun = 0;
                    return true;
                }
                return false;
            }
            case CadenceMode::OnDemand:
                return false;
        }
        return false;
    }

    void MLPackage::recordInlineFrame(
        uint32_t frameIndex,
        const Core::Command& cmd,
        Core::TexturePackage& textures,
        bool& markDescriptorsDirty) {
        std::lock_guard<std::mutex> lock(packageMutex_);
        ensureInitialized();

        const auto now = std::chrono::steady_clock::now();
        const double dtSec = std::clamp(
            std::chrono::duration<double>(now - lastFrameTime_).count(), 0.0, 0.25);
        lastFrameTime_ = now;

        // 1. Publish completed readbacks from this frameIndex's previous submission (fence already waited!).
        flushCompletedReadbacks(frameIndex);

        // 2. Drain ECS->ML commands (register spaces, create points, bind textures, queue uploads/bursts).
        processCommands(frameIndex, textures, markDescriptorsDirty);

        stagingRing_.beginFrame(frameIndex);
        readbackRing_.beginFrame(frameIndex);

        // 3. Upload any pending parameter buffers immediately (even if point is idle this frame).
        for (auto& [pid, rt] : points_) {
            if (!rt.pendingParameters.empty() && rt.point->hasParameters()) {
                const VkDeviceSize sz = std::min<VkDeviceSize>(
                    rt.pendingParameters.size(), rt.point->parameterBuffer().byteSize());
                stagingRing_.uploadToBuffer(
                    cmd.vkCommandBuffer, frameIndex,
                    rt.pendingParameters.data(), sz, rt.point->parameterBuffer());
                rt.pendingParameters.clear();
            }
        }

        // 4. Execute Mode B burst jobs (if any) on MLBurstExecutor before inline reads.
        if (!pendingBursts_.empty()) {
            std::unordered_map<FunctionPointId, std::unique_ptr<FunctionPoint>> rawMap;
            rawMap.reserve(points_.size());
            for (auto& [pid, rt] : points_) {
                rawMap.emplace(pid, std::move(rt.point));
            }

            uint64_t totalSteps = 0;
            for (auto& burst : pendingBursts_) {
                const auto burstStart = std::chrono::steady_clock::now();
                for (uint32_t iter = 0; iter < burst.iterations; ++iter) {
                    const uint64_t sig = burstExecutor_.executeBurst([&](VkCommandBuffer burstCmd) {
                        if (burst.job) {
                            burst.job(burstCmd, rawMap, stagingRing_, frameIndex);
                        }
                    });
                    burstExecutor_.waitCompleted(sig);
                    totalSteps++;
                    const double elapsedMs =
                        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - burstStart).count();
                    if (burst.maxBudgetMs > 0.0f && elapsedMs >= burst.maxBudgetMs) {
                        break;
                    }
                }
            }
            pendingBursts_.clear();
            bridge_->recordBurstCompletion(totalSteps);

            for (auto& [pid, ptr] : rawMap) {
                points_[pid].point = std::move(ptr);
            }
        }

        // 5. Mode A: Inline execution of all due FunctionPoints at their decoupled cadences.
        for (auto& [pid, rt] : points_) {
            uint32_t activeBatch = 1;
            bool isTraining = false;
            if (!shouldExecuteThisFrame(rt, dtSec, activeBatch, isTraining)) {
                continue;
            }

            // Upload dirty input buffers right before this point's DAG runs.
            for (auto& [tid, bytes] : rt.pendingInputs) {
                if (auto* buf = rt.point->bufferTensor(tid)) {
                    const VkDeviceSize sz = std::min<VkDeviceSize>(bytes.size(), buf->byteSize());
                    stagingRing_.uploadToBuffer(cmd.vkCommandBuffer, frameIndex, bytes.data(), sz, *buf);
                }
            }
            rt.pendingInputs.clear();

            ExecutionContext ctx{};
            ctx.activeBatchSize = activeBatch;
            ctx.maxBatchSize = rt.point->maxBatchSize();
            ctx.isTraining = isTraining;
            ctx.frameIndex = frameIndex;
            ctx.stepIndex = ++rt.executionCount;
            ctx.deltaTime = static_cast<float>(dtSec);

            rt.point->recordExecute(cmd.vkCommandBuffer, ctx);

            // Schedule non-blocking readback for requested BufferND outputs.
            for (TensorId outTid : rt.readbackOutputs) {
                if (const auto* outBuf = rt.point->bufferTensor(outTid)) {
                    const TensorView tv = rt.point->resolveTensorView(outTid, activeBatch);
                    const uint64_t seq = ++readbackSeqCounter_;
                    auto ticket = readbackRing_.recordReadback(
                        cmd.vkCommandBuffer, frameIndex, *outBuf, 0, tv.byteSize, seq);
                    frameReadbacks_[frameIndex].push_back(
                        PendingReadbackRecord{pid, outTid, rt.executionCount, ticket});
                }
            }
        }
    }

} // namespace Lu::ML
